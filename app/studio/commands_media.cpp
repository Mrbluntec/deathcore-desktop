// ESCRITORIO · Estudio: órdenes de percepción para el agente.
//
// Aquí viven las órdenes con las que un agente (Claude Code, Claude Desktop,
// Codex…) puede VER el material, no sólo manejarlo: la hoja de contactos de
// un tramo, lo que se mide en él, lo que se dice y lo que se ve en el visor.
//
// Estas órdenes SUSTITUYEN a las de fábrica (commands_builtin.cpp), que eran
// huecas: la implementación de verdad vivía dentro del asistente embebido y
// sólo él la alcanzaba. Ahora lo compartido vive en perception.{h,cpp} y las
// dos puertas —la interfaz y el servidor MCP— lo usan.
//
// El servidor MCP atiende a un agente por la entrada estándar, así que una
// orden que necesita el visor o el hilo de render ESPERA CON TOPE (QEventLoop
// con tiempo máximo). Si el motor no contesta, la orden falla y el servidor
// responde: nunca se queda colgado.
//
// Las órdenes de este fichero no tocan el motor de la línea de tiempo:
// leen. Por eso no llevan el rasgo Mutating.
#include "commands.h"
#include "perception.h"
#include "studio_controller.h"
#include "../../core/media/media_analysis.h"
#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <vector>

namespace dcore::studio {
namespace {
CommandParam P(const char* name, const char* type, const QString& desc, bool required = false, QStringList choices = {}) {
    return CommandParam{QString::fromLatin1(name), QString::fromLatin1(type), desc, required, std::move(choices), {}};
}
double r2(double v) { return std::round(v * 100.0) / 100.0; }

// Segundos → microsegundos: el tiempo del motor es en µs, pero quien llama
// habla en segundos (que es lo que ve en el visor).
qlonglong usSec(const QVariant& v) { return qlonglong(std::max(0.0, v.toDouble()) * 1e6); }

// El tiempo máximo de una orden que espera al motor (ms), del parámetro
// "timeout" (segundos). Acotado: ni tan corto que no sirva, ni tan largo que
// el cliente se quede mirando.
int timeoutMs(const QVariantMap& a, int defSeconds) {
    const double s = a.value(QStringLiteral("timeout"), double(defSeconds)).toDouble();
    return std::clamp(int(s * 1000.0), 1000, 600000);
}

// Una imagen en PNG (base64) con su tipo MIME: es lo que el protocolo MCP
// lleva como bloque propio y lo que un cliente puede ver sin más herramientas.
QVariantMap imagePayload(const QImage& img, int maxW, int maxH) {
    if (img.isNull()) return {};
    const QImage small = (img.width() > maxW || img.height() > maxH)
                             ? img.scaled(maxW, maxH, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                             : img;
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    if (!small.save(&buf, "PNG")) return {};
    return QVariantMap{{QStringLiteral("mime"), QStringLiteral("image/png")},
                        {QStringLiteral("width"), small.width()},
                        {QStringLiteral("height"), small.height()},
                        {QStringLiteral("bytes"), int(png.size())},
                        {QStringLiteral("data"), QString::fromLatin1(png.toBase64())}};
}

// La medida de cada muestra: su tiempo, su brillo y cuánto cambia la imagen
// respecto a la anterior (vacío en la primera: no hay con qué compararla).
QVariantList frameList(const Perception& p) {
    QVariantList out;
    for (const PerceptFrame& f : p.frames) {
        out << QVariantMap{{QStringLiteral("t"), r2(f.t)},
                            {QStringLiteral("brightness"), r2(f.luma)},
                            {QStringLiteral("change"), f.hasMotion ? QVariant(r2(f.motion)) : QVariant()}};
    }
    return out;
}
} // namespace

void registerMediaCommands(Commands& R, StudioController& S) {
    using enum CmdTraits;
    // ── Ver y escuchar un tramo ─────────────────────────────────────────────
    // Sustituye a la orden de fábrica (que solo devolvía un "ok" vacío: la
    // implementación de verdad vivía en el asistente embebido y solo él la alcanzaba).
    R.add({"watch_clip", "Ver y escuchar un clip", "Medios",
           "Mira y escucha un clip o un tramo: devuelve una hoja de contactos con fotogramas repartidos y su tiempo, "
           "por muestra el brillo y cuánto cambia la imagen (cortes de plano, movimiento) y lo que se dice en frases cortas con tiempos. "
           "Úsalo ANTES de cortar o editar un video por su contenido. start/end: tramo en segundos de la línea de tiempo (por defecto todo el clip). "
           "Sin clip: mira la SECUENCIA completa tal como quedó (para revisar un montaje ya cortado en varios trozos; solo imagen). "
           "Espera a que el motor entregue los fotogramas: si tarda más que timeout (segundos, 30) la orden falla en vez de quedarse colgada.",
           {P("clip", "integer", "id del clip (omitir = toda la secuencia)"), P("start", "number", "segundos"), P("end", "number", "segundos"),
            P("frames", "integer", "muestras, 4-16 (12)"), P("listen", "boolean", "también escuchar (por defecto sí)"),
            P("language", "string", "es, en… o auto"), P("timeout", "number", "segundos de espera máxima (30)"),
            P("image", "boolean", "incluir la hoja de contactos en PNG (por defecto sí)"),
            P("cut_threshold", "number", "cambio de imagen que se toma como corte (0.15)")},
           Agent,
           [&S](const QVariantMap& a) {
               const int clipId = a.value(QStringLiteral("clip")).toInt();
               const int frames = std::clamp(a.value(QStringLiteral("frames"), 12).toInt(), 4, 16);
               const int ms = timeoutMs(a, 30);
               // el tramo: el del clip, o la secuencia entera
               ClipSpan c;
               double cs = 0.0, ce = 0.0;
               if (clipId > 0) {
                   c = clipSpan(S, clipId);
                   if (!c.ok)
                       return Commands::fail(QStringLiteral("No existe el clip %1 (tras cortar, los trozos tienen ids nuevos: mira el estado del proyecto). "
                                                           "Sin clip, watch_clip mira la secuencia completa.").arg(clipId));
                   cs = double(c.start) / 1e6;
                   ce = double(c.start + c.dur) / 1e6;
               } else {
                   cs = 0.0;
                   ce = double(S.duration()) / 1e6;
               }
               if (ce - cs < 0.05) return Commands::fail(QStringLiteral("La línea de tiempo está vacía: no hay nada que mirar."));
               const double from = std::clamp(a.value(QStringLiteral("start"), cs).toDouble(), cs, ce);
               const double to = std::clamp(a.value(QStringLiteral("end"), ce).toDouble(), from, ce);
               if (to - from < 0.05)
                   return Commands::fail(QStringLiteral("El tramo pedido (%1–%2 s) es demasiado corto: pide al menos 0.05 s.")
                                             .arg(from, 0, 'f', 2).arg(to, 0, 'f', 2));
               // las muestras, repartidas por el tramo
               QVariantList times;
               for (int i = 0; i < frames; ++i) times << qint64((from + (to - from) * (i + 0.5) / frames) * 1e6);
               const Perception p = perceiveRange(S, times, ms);
               if (!p.ok) return Commands::fail(p.error);
               // la medida del material (núcleo puro): cortes, planos y contraste
               std::vector<media::Sample> samples;
               for (const PerceptFrame& f : p.frames) {
                   media::Sample s;
                   s.t = f.t;
                   s.luma = f.luma;
                   s.motion = f.motion;
                   samples.push_back(s);
               }
               const double cutAt = std::clamp(a.value(QStringLiteral("cut_threshold"), 0.15).toDouble(), 0.01, 1.0);
               const auto cuts = media::detectMotionCuts(samples, cutAt);
               const auto shots = media::scoreShotsByMotion(samples, media::cutTimes(cuts));
               QVariantList cutList, shotList;
               for (const auto& cut : cuts) cutList << QVariantMap{{QStringLiteral("t"), r2(cut.t)}, {QStringLiteral("strength"), r2(cut.strength)}};
               for (const auto& sh : shots)
                   shotList << QVariantMap{{QStringLiteral("start"), r2(sh.start)}, {QStringLiteral("end"), r2(sh.end)},
                                            {QStringLiteral("score"), r2(sh.score)}, {QStringLiteral("best_from"), r2(sh.bestFrom)},
                                            {QStringLiteral("best_to"), r2(sh.bestTo)}};
               QVariantMap res{{QStringLiteral("from"), r2(from)}, {QStringLiteral("to"), r2(to)},
                                {QStringLiteral("frames"), frameList(p)}, {QStringLiteral("cuts"), cutList},
                                {QStringLiteral("shots"), shotList},
                                {QStringLiteral("average_brightness"), r2(media::averageLuma(samples))},
                                {QStringLiteral("contrast"), r2(media::lumaSpread(samples))},
                                {QStringLiteral("motion"), r2(media::meanMotion(samples))}};
               if (clipId > 0) res[QStringLiteral("clip")] = clipId;
               if (a.value(QStringLiteral("image"), true).toBool()) {
                   const QVariantMap img = imagePayload(p.sheet, 1280, 1280);
                   if (!img.isEmpty()) res[QStringLiteral("image")] = img;
               }
               res[QStringLiteral("note")] =
                   QStringLiteral("change: cuánto cambia la imagen respecto a la muestra anterior (0-1; alto = otro plano o movimiento fuerte). "
                                  "cuts: los planos que se adivinan por un cambio de imagen mayor que cut_threshold. image: la hoja de contactos en PNG.");
               // y lo que se dice
               if (clipId > 0 && a.value(QStringLiteral("listen"), true).toBool() && !c.path.isEmpty()) {
                   ClipSpan part = c;                       // solo el tramo pedido
                   part.in = c.in + qint64((from - cs) * 1e6 * c.speed);
                   part.start = qint64(from * 1e6);
                   part.dur = qint64((to - from) * 1e6);
                   const QString lang = a.value(QStringLiteral("language")).toString();
                   Worker worker;                            // transcribir tarda: fuera del hilo de la interfaz
                   const bool finished = worker.run(ms, [&part, lang] {
                       QString err;
                       int phrases = 0;
                       const QJsonObject o = listenSpan(part, lang, false, &err, &phrases);
                       QJsonObject r = o;
                       r[QStringLiteral("_phrases")] = phrases;
                       if (!err.isEmpty()) r[QStringLiteral("_error")] = err;
                       return r;
                   });
                   if (!finished) {
                       res[QStringLiteral("listen_note")] =
                           QStringLiteral("La transcripción no terminó a tiempo (%1 s): se ha devuelto solo la imagen.").arg(ms / 1000);
                   } else {
                       QJsonObject heard = worker.result();
                       const int phrases = heard.value(QStringLiteral("_phrases")).toInt();
                       const QString err = heard.value(QStringLiteral("_error")).toString();
                       heard.remove(QStringLiteral("_phrases"));
                       heard.remove(QStringLiteral("_error"));
                       for (auto it = heard.begin(); it != heard.end(); ++it) res[it.key()] = it.value().toVariant();
                       if (heard.contains(QStringLiteral("segments")))
                           res[QStringLiteral("phrases")] = phrases;
                       else if (err.isEmpty() && !heard.contains(QStringLiteral("speech")))
                           res[QStringLiteral("listen_note")] = QStringLiteral("No se oye voz en este tramo.");
                   }
               }
               return Commands::ok(res);
           }});

    // ── Transcribir ─────────────────────────────────────────────────────────
    R.add({"transcribe_clip", "Transcribir el audio de un clip", "Medios",
           "Escucha el clip (video o audio) y devuelve lo que se dice en frases cortas (unidades de corte) con inicio y fin en segundos de la LÍNEA DE TIEMPO; "
           "words=true añade cada palabra [inicio, fin, texto]. Base para cortes por contenido (keep_ranges), títulos con frases clave o subtítulos. "
           "Tarda unos segundos: si pasa de timeout (segundos, 120) la orden falla en vez de quedarse colgada.",
           {P("clip", "integer", "id del clip (ver tracks en el estado del proyecto)", true), P("language", "string", "es, en… o auto"),
            P("words", "boolean", "incluir cada palabra con sus tiempos"), P("timeout", "number", "segundos de espera máxima (120)")},
           Agent,
           [&S](const QVariantMap& a) {
               const int clipId = a.value(QStringLiteral("clip")).toInt();
               const ClipSpan c = clipSpan(S, clipId);
               if (!c.ok) return Commands::fail(QStringLiteral("No existe el clip %1.").arg(clipId));
               if (c.path.isEmpty()) return Commands::fail(QStringLiteral("Ese clip no tiene un archivo con audio."));
               const QString lang = a.value(QStringLiteral("language")).toString();
               const bool words = a.value(QStringLiteral("words")).toBool();
               const int ms = timeoutMs(a, 120);
               Worker worker;                            // whisper tarda: fuera del hilo de la interfaz
               const bool finished = worker.run(ms, [&c, lang, words] {
                   QString err;
                   int phrases = 0;
                   QJsonObject r = listenSpan(c, lang, words, &err, &phrases);
                   r[QStringLiteral("_phrases")] = phrases;
                   if (!err.isEmpty()) r[QStringLiteral("_error")] = err;
                   return r;
               });
               if (!finished)
                   return Commands::fail(QStringLiteral("La transcripción no terminó a tiempo (%1 s).").arg(ms / 1000));
               QJsonObject o = worker.result();
               const int phrases = o.value(QStringLiteral("_phrases")).toInt();
               const QString err = o.value(QStringLiteral("_error")).toString();
               o.remove(QStringLiteral("_phrases"));
               o.remove(QStringLiteral("_error"));
               if (!o.contains(QStringLiteral("segments")) && !o.contains(QStringLiteral("speech")))
                   return Commands::fail(err.isEmpty() ? QStringLiteral("No se entendió voz en el clip.") : err);
               QVariantMap res = o.toVariantMap();
               res[QStringLiteral("phrases")] = phrases;
               if (o.contains(QStringLiteral("segments")))
                   res[QStringLiteral("note")] = QStringLiteral("Frases cortas (unidades de corte) con tiempos en segundos de la línea de tiempo.");
               return Commands::ok(res);
           }});

    // ── Los scopes ──────────────────────────────────────────────────────────
    R.add({"read_scopes", "Leer los scopes", "Color",
           "Mide el fotograma actual del visor (con su etalonaje): black_point y white_point (0-1, lo ideal ~0.02-0.05 y ~0.92-0.98), "
           "mean_luma, % de negros y blancos recortados, mean_saturation y la dominante de color (color_cast, cast_cb azul+/amarillo−, cast_cr rojo+/cian−). "
           "Úsalo antes y después de corregir color. time (s) mide ese instante; times [s,…] mide varios de una vez (hasta 12, "
           "p. ej. el centro de cada clip para igualar el tono entre planos) y devuelve measurements en el mismo orden.",
           {P("time", "number", "segundos de la línea de tiempo"), P("times", "array", "[segundos, …]"),
            P("timeout", "number", "segundos de espera máxima (30)")},
           Agent,
           [&S](const QVariantMap& a) {
               const int ms = timeoutMs(a, 30);
               QList<double> times;
               if (a.contains(QStringLiteral("time"))) times << a.value(QStringLiteral("time")).toDouble();
               for (const QVariant& v : a.value(QStringLiteral("times")).toList())
                   if (times.size() < 12) times << v.toDouble();
               if (times.isEmpty()) {
                   // el fotograma del cabezal, tal como está
                   QVariantMap st;
                   const int seq = S.requestScopes();
                   Waiter w(ms);
                   w.watch(&S, &StudioController::scopesStats, [&](int n, const QVariantMap& s) {
                       if (n != seq) return false;
                       st = s;
                       return true;
                   });
                   if (!w.exec()) return Commands::fail(QStringLiteral("Los scopes no llegaron a tiempo (%1 s).").arg(ms / 1000));
                   st[QStringLiteral("at")] = r2(double(S.position()) / 1e6);
                   return Commands::ok(st);
               }
               const QVariantList measured = measureScopes(S, times, ms);
               if (measured.isEmpty()) return Commands::fail(QStringLiteral("Los scopes no llegaron a tiempo (%1 s).").arg(ms / 1000));
               if (times.size() == 1) {
                   QVariantMap st = measured.first().toMap();
                   st[QStringLiteral("at")] = r2(times.first());
                   return Commands::ok(st);
               }
               return Commands::ok({{QStringLiteral("measurements"), measured}});
           }});

    // ── Mirar el visor ──────────────────────────────────────────────────────
    R.add({"look_at_viewer", "Mirar el visor", "Interfaz",
           "Devuelve una imagen del fotograma del visor (lo que se ve en el cabezal, o en time si lo pasas) en PNG. Úsalo para comprobar el resultado visual. "
           "Espera a que el motor entregue el fotograma: si tarda más que timeout (segundos, 30) la orden falla en vez de quedarse colgada.",
           {P("time", "number", "segundos (opcional): mover el cabezal ahí antes de mirar"),
            P("timeout", "number", "segundos de espera máxima (30)")},
           Agent,
           [&S](const QVariantMap& a) {
               const int ms = timeoutMs(a, 30);
               double at = -1.0;
               if (a.contains(QStringLiteral("time"))) {
                   at = a.value(QStringLiteral("time")).toDouble();
                   S.seek(at * 1e6);
               }
               QImage img;
               if (!grabViewerFrame(S, img, ms))
                   return Commands::fail(QStringLiteral("El visor no entregó el fotograma a tiempo (%1 s).").arg(ms / 1000));
               const QVariantMap payload = imagePayload(img, 1024, 1024);
               if (payload.isEmpty()) return Commands::fail(QStringLiteral("El fotograma llegó vacío."));
               return Commands::ok({{QStringLiteral("at"), r2(at >= 0 ? at : double(S.position()) / 1e6)},
                                    {QStringLiteral("image"), payload}});
           }});

    // ── Bloque 1: Sólido, Objeto Nulo, Capa de Ajuste, Congelar, Invertir, Separar audio ──
    constexpr CmdTraits MutAll = CmdTraits::Mutating | CmdTraits::Agent | CmdTraits::Palette;
    constexpr CmdTraits MutClip = MutAll | CmdTraits::NeedsClip;

    R.add({"add_solid", "Añadir capa sólida", "Clip",
           "Añade una capa de color sólido en el cabezal (color HEX opcional y duración en segundos).",
           {P("color", "string", "Color HEX, ej. #1e1b4b"), P("duration", "number", "Duración en segundos (5)")},
           MutAll,
           [&S](const QVariantMap& a) {
               const QString col = a.value(QStringLiteral("color"), QStringLiteral("#1e1b4b")).toString();
               const double dur = a.value(QStringLiteral("duration"), 5.0).toDouble();
               S.addSolid(col, dur);
               return Commands::ok({{QStringLiteral("color"), col}, {QStringLiteral("duration"), dur}});
           }});

    R.add({"set_solid_color", "Cambiar color de sólido", "Clip",
           "Cambia el color HEX de una capa sólida existente.",
           {P("clip", "integer", "ID del clip sólido", true), P("color", "string", "Nuevo color HEX", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               const QString col = a.value(QStringLiteral("color")).toString();
               if (id <= 0 || col.isEmpty()) return Commands::fail(QStringLiteral("Falta clip o color."));
               S.setSolidColor(id, col);
               return Commands::ok({{QStringLiteral("clip"), id}, {QStringLiteral("color"), col}});
           }});

    R.add({"add_null", "Añadir Objeto Nulo", "Clip",
           "Añade un Objeto Nulo 3D invisible para controlar múltiples capas emparentadas.",
           {P("duration", "number", "Duración en segundos (5)")},
           MutAll,
           [&S](const QVariantMap& a) {
               const double dur = a.value(QStringLiteral("duration"), 5.0).toDouble();
               S.addNullLayer(dur);
               return Commands::ok({{QStringLiteral("duration"), dur}});
           }});

    R.add({"add_adjustment", "Añadir Capa de Ajuste", "Clip",
           "Añade una Capa de Ajuste que aplica su cadena de efectos sobre todas las capas inferiores.",
           {P("duration", "number", "Duración en segundos (5)")},
           MutAll,
           [&S](const QVariantMap& a) {
               const double dur = a.value(QStringLiteral("duration"), 5.0).toDouble();
               S.addAdjustmentLayer(dur);
               return Commands::ok({{QStringLiteral("duration"), dur}});
           }});

    R.add({"freeze_frame", "Congelar fotograma", "Clip",
           "Captura el fotograma actual en el cabezal y lo inserta como imagen congelada.",
           {P("clip", "integer", "ID del clip (opcional)"), P("duration", "number", "Duración en segundos (2)")},
           MutAll,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip"), 0).toInt();
               const double dur = a.value(QStringLiteral("duration"), 2.0).toDouble();
               S.freezeFrame(id, dur);
               return Commands::ok({{QStringLiteral("clip"), id}, {QStringLiteral("duration"), dur}});
           }});

    R.add({"reverse_clip", "Invertir clip (reversa)", "Clip",
           "Invierte el sentido de reproducción del clip seleccionado (o lo restaura a normal).",
           {P("clip", "integer", "ID del clip", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip."));
               S.reverseClip(id);
               return Commands::ok({{QStringLiteral("clip"), id}});
           }});

    R.add({"detach_audio", "Separar audio", "Clip",
           "Silencia el audio del clip de video y crea una pista de audio independiente sincronizada.",
           {P("clip", "integer", "ID del clip de video", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip."));
               S.detachAudio(id);
               return Commands::ok({{QStringLiteral("clip"), id}});
           }});

    // ── Bloque 2: Rampa de velocidad y Empaquetado de proyecto ──
    R.add({"set_speed_ramp", "Rampa de velocidad", "Clip",
           "Aplica una curva de velocidad variable al clip. keys: [{t: segundos, speed: factor}] o [{frac: 0..1, speed: factor}]. Lista vacía restaura 1×.",
           {P("clip", "integer", "ID del clip", true), P("keys", "array", "Puntos de velocidad [{t|frac, speed}]", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip."));
               const QVariantList keys = a.value(QStringLiteral("keys")).toList();
               S.setSpeedRamp(id, keys);
               return Commands::ok({{QStringLiteral("clip"), id}, {QStringLiteral("points"), keys.size()}});
           }});

    R.add({"package_project", "Empaquetar proyecto (Collect Files)", "Proyecto",
           "Copia todos los medios, imágenes y modelos 3D referenciados a <dest>/media/ y genera un .dcproj autocontenido.",
           {P("dest", "string", "Carpeta de destino", true)},
           CmdTraits::Agent | CmdTraits::Palette,
           [&S](const QVariantMap& a) {
               const QString dest = a.value(QStringLiteral("dest")).toString();
               if (dest.isEmpty()) return Commands::fail(QStringLiteral("Falta la carpeta de destino (dest)."));
               S.packageProject(dest);
               return Commands::ok({{QStringLiteral("dest"), dest}});
           }});

    // ── Bloque 4: Camera Tracker 3D ──
    R.add({"track_camera_3d", "Rastrear Cámara 3D (Camera Tracker)", "3D",
           "Analiza el movimiento de cámara del clip de vídeo (homografía RANSAC) y genera una capa de Cámara 3D animada.",
           {P("clip", "integer", "ID del clip de vídeo", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip de vídeo."));
               S.trackCamera3D(id);
               return Commands::ok({{QStringLiteral("clip"), id}, {QStringLiteral("status"), QStringLiteral("tracking_started")}});
           }});

    R.add({"add_light_layer", "Añadir capa de Luz 3D (After Effects)", "3D",
           "Añade una capa de Luz 3D independiente al timeline (light_type: 0=Puntual, 1=Foco/Spot, 2=Direccional, 3=Ambiente; color_r/g/b; pos_x/y/z; intensity; casts_shadows).",
           {P("light_type", "integer", "0=Puntual, 1=Foco, 2=Direccional, 3=Ambiente"),
            P("intensity", "number", "Intensidad (1.5)"),
            P("casts_shadows", "number", "1 = proyecta sombras, 0 = no")},
           MutAll,
           [&S](const QVariantMap& a) {
               S.addLightLayer(a);
               return Commands::ok({{QStringLiteral("ok"), true}});
           }});

    R.add({"orbit_camera", "Orbitar Cámara 3D", "3D",
           "Orbita la Cámara 3D activa alrededor de su Punto de Interés (dYaw y dPitch en grados).",
           {P("yaw", "number", "Giro horizontal en grados", true), P("pitch", "number", "Elevación vertical en grados", true)},
           MutAll,
           [&S](const QVariantMap& a) {
               S.orbitCamera(a.value(QStringLiteral("yaw")).toDouble(), a.value(QStringLiteral("pitch")).toDouble());
               return Commands::ok({{QStringLiteral("ok"), true}});
           }});

    // ── El bloque 3D, alcanzable también por el agente ──────────────────────
    // Estas operaciones existían SÓLO en la interfaz: sin orden, el MCP no las
    // alcanza. Un archivo .obj/.glb, un texto extruido, extruir un clip, mover
    // la cámara con el ratón o cambiar una propiedad de la capa eran cosas que
    // sólo se podían hacer a mano.

    R.add({"add_model_3d", "Añadir modelo 3D", "3D",
           "Añade una capa 3D: un modelo importado (ruta .obj/.glb) o una primitiva "
           "('primitive:toroide', 'primitive:esfera', 'primitive:cubo', 'primitive:plano'). "
           "Opciones en 'options': color, metallic, roughness, scale, rotX, rotY, rotZ, pos_x, pos_y, "
           "shadow, shadowColor, shadowDist, spinSpeed, wireframe, tint, rimIntensity, lightIntensity, "
           "lightAzimuth, lightElevation.",
           {P("source", "string", "ruta del .obj/.glb, o 'primitive:<nombre>'", true),
            P("options", "object", "opciones del modelo (ver descripción)"),
            P("start", "number", "inicio en segundos"),
            P("duration", "number", "duración en segundos (5)")},
           MutAll,
           [&S](const QVariantMap& a) {
               const QString src = a.value(QStringLiteral("source")).toString();
               if (src.isEmpty()) return Commands::fail(QStringLiteral("Falta la fuente del modelo."));
               QVariantMap o = a.value(QStringLiteral("options")).toMap();
               if (a.contains(QStringLiteral("start"))) o[QStringLiteral("startUs")] = qlonglong(usSec(a.value(QStringLiteral("start"))));
               if (a.contains(QStringLiteral("duration"))) o[QStringLiteral("durationUs")] = qlonglong(usSec(a.value(QStringLiteral("duration"))));
               S.addModel3D(src, o);
               return Commands::ok({{QStringLiteral("source"), src}});
           }});

    R.add({"set_model_3d_style", "Cambiar el estilo de un modelo 3D", "3D",
           "Cambia material y aspecto de una capa 3D: color, metallic, roughness, wireframe, shadow, "
           "shadowColor, shadowDist, tint, rimIntensity, lightIntensity, lightAzimuth, lightElevation.",
           {P("clip", "integer", "id del clip 3D", true), P("changes", "object", "cambios (ver descripción)")},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip 3D."));
               S.setModel3DStyle(id, a.value(QStringLiteral("changes")).toMap());
               return Commands::ok({{QStringLiteral("clip"), id}});
           }});

    R.add({"add_text_3d", "Añadir texto 3D extruido", "3D",
           "Añade una capa de texto 3D extruido (letras, formas y logos con volumen). "
           "Opciones en 'options': font, bold, size, depth, color, fill, stroke, strokeWidth, "
           "bevel, spinSpeed, startUs, durationUs.",
           {P("text", "string", "texto (por defecto DEATHCORE)"),
            P("options", "object", "opciones (ver descripción)"),
            P("start", "number", "inicio en segundos"),
            P("duration", "number", "duración en segundos (5)")},
           MutAll,
           [&S](const QVariantMap& a) {
               QVariantMap o = a.value(QStringLiteral("options")).toMap();
               if (a.contains(QStringLiteral("start"))) o[QStringLiteral("startUs")] = qlonglong(usSec(a.value(QStringLiteral("start"))));
               if (a.contains(QStringLiteral("duration"))) o[QStringLiteral("durationUs")] = qlonglong(usSec(a.value(QStringLiteral("duration"))));
               const QString txt = a.value(QStringLiteral("text"), QStringLiteral("DEATHCORE")).toString();
               S.addText3D(txt, o);
               return Commands::ok({{QStringLiteral("text"), txt}});
           }});

    R.add({"extrude_clip_3d", "Extruir un clip a 3D", "3D",
           "Convierte una capa 2D en una capa 3D extruida, con profundidad.",
           {P("clip", "integer", "id del clip", true), P("depth", "number", "profundidad de la extrusión (0.28)")},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip."));
               S.extrudeClipTo3D(id, a.value(QStringLiteral("depth"), 0.28).toDouble());
               return Commands::ok({{QStringLiteral("clip"), id}});
           }});

    R.add({"pan_camera", "Mover la cámara 3D", "3D",
           "Desplaza la cámara 3D en el visor (lo que hace arrastrar con el ratón), en píxeles.",
           {P("dx", "number", "desplazamiento horizontal en píxeles", true),
            P("dy", "number", "desplazamiento vertical en píxeles", true)},
           MutAll,
           [&S](const QVariantMap& a) {
               S.panCamera(a.value(QStringLiteral("dx")).toDouble(), a.value(QStringLiteral("dy")).toDouble());
               return Commands::ok();
           }});

    R.add({"dolly_camera", "Acercar o alejar la cámara 3D", "3D",
           "Mueve la cámara 3D hacia delante o atrás (lo que hace la rueda del ratón), en píxeles. "
           "Positivo acerca, negativo aleja.",
           {P("dz", "number", "desplazamiento en profundidad", true)},
           MutAll,
           [&S](const QVariantMap& a) {
               S.dollyCamera(a.value(QStringLiteral("dz")).toDouble());
               return Commands::ok();
           }});

    R.add({"set_layer_property", "Cambiar una propiedad de la capa", "Animación",
           "Cambia una propiedad de la CAPA (la pista), no de un clip: opacidad, modo de fusión, "
           "volumen… El clip sólo sirve para saber a qué pista pertenece.",
           {P("clip", "integer", "id de un clip de esa pista", true),
            P("prop", "string", "nombre de la propiedad", true),
            P("value", "number", "valor", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip."));
               S.setLayerProperty(id, a.value(QStringLiteral("prop")).toString(), a.value(QStringLiteral("value")).toDouble());
               return Commands::ok({{QStringLiteral("clip"), id}});
           }});

    R.add({"set_light_layer_property", "Cambiar una propiedad de una capa de luz 3D", "3D",
           "Cambia una propiedad de una capa de luz: intensity, color_r, color_g, color_b, pos_x, "
           "pos_y, pos_z, casts_shadows, cone_angle, cone_feather.",
           {P("clip", "integer", "id del clip de luz", true),
            P("prop", "string", "propiedad", true),
            P("value", "number", "valor", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip de luz."));
               S.setLightLayerProperty(id, a.value(QStringLiteral("prop")).toString(), a.value(QStringLiteral("value")).toDouble());
               return Commands::ok({{QStringLiteral("clip"), id}});
           }});

    // ── Elementos de shader: también se crean desde aquí ─────────────────────
    R.add({"add_shader_element", "Añadir elemento de shader procedural", "Efectos",
           "Añade una capa generativa (elemento de shader): audio_spectrum, audio_waveform, aurora, "
           "cyber_grid, halftone_scan, light_rays, liquid_waves, neon_rings, plasma, starfield.",
           {P("preset", "string", "elemento a añadir", true,
              {"audio_spectrum", "audio_waveform", "aurora", "cyber_grid", "halftone_scan",
               "light_rays", "liquid_waves", "neon_rings", "plasma", "starfield"}),
            P("options", "object", "opciones del elemento"),
            P("start", "number", "inicio en segundos"),
            P("duration", "number", "duración en segundos (5)")},
           MutAll,
           [&S](const QVariantMap& a) {
               const QString preset = a.value(QStringLiteral("preset")).toString();
               if (preset.isEmpty()) return Commands::fail(QStringLiteral("Falta el preset del shader."));
               QVariantMap o = a.value(QStringLiteral("options")).toMap();
               if (a.contains(QStringLiteral("start"))) o[QStringLiteral("startUs")] = qlonglong(usSec(a.value(QStringLiteral("start"))));
               if (a.contains(QStringLiteral("duration"))) o[QStringLiteral("durationUs")] = qlonglong(usSec(a.value(QStringLiteral("duration"))));
               S.addShaderElement(preset, o);
               return Commands::ok({{QStringLiteral("preset"), preset}});
           }});

    // ── Consultas: lo que la interfaz sabe y el agente no podía preguntar ───
    constexpr CmdTraits Only = CmdTraits::Agent | CmdTraits::Palette;

    R.add({"list_fonts", "Listar las fuentes disponibles", "Interfaz",
           "Devuelve las familias tipográficas instaladas que el editor puede usar.",
           {}, Only,
           [&S](const QVariantMap&) {
               const QStringList f = S.fontFamilies();
               QVariantList out;
               for (const QString& s : f) out << s;
               return Commands::ok({{QStringLiteral("fonts"), out}, {QStringLiteral("count"), out.size()}});
           }});

    R.add({"list_voice_models", "Listar las voces de locución", "Interfaz",
           "Devuelve las voces de síntesis de voz disponibles para la locución.",
           {}, Only,
           [&S](const QVariantMap&) {
               const QVariantList v = S.voiceModels();
               return Commands::ok({{QStringLiteral("voices"), v}, {QStringLiteral("count"), v.size()}});
           }});

    R.add({"select_track", "Elegir la pista de destino", "Interfaz",
           "Elige la pista sobre la que actúan las órdenes que no llevan clip (las de la capa). "
           "Es lo que hace la persona al pinchar la cabecera de una pista.",
           {P("track", "integer", "índice de la pista (0 = la primera)")},
           Only,
           [&S](const QVariantMap& a) {
               const int t = a.value(QStringLiteral("track")).toInt();
               S.setActiveTrackTarget(t);
               return Commands::ok({{QStringLiteral("track"), t}});
           }});

    R.add({"set_mask_path", "Fijar el camino de una máscara", "Máscaras",
           "Sustituye el camino de una máscara por los puntos dados (en coordenadas de la capa). "
           "Cada punto es [x, y]. Es lo que hace la persona al dibujar el contorno.",
           {P("clip", "integer", "id del clip", true),
            P("points", "array", "puntos del camino [[x, y], …]", true)},
           MutClip,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip."));
               S.addMaskPath(id, a.value(QStringLiteral("points")).toList());
               return Commands::ok({{QStringLiteral("clip"), id}});
           }});

    // ── Proyectos: los recientes y la recuperación ───────────────────────────
    R.add({"open_recent_project", "Abrir un proyecto reciente", "Proyecto",
           "Abre uno de los proyectos recientes (la misma lista que muestra la pantalla de inicio).",
           {P("path", "string", "ruta del proyecto", true)},
           Mutating | Agent | FileAccess,
           [&S](const QVariantMap& a) {
               const QString p = a.value(QStringLiteral("path")).toString();
               if (p.isEmpty()) return Commands::fail(QStringLiteral("Falta la ruta del proyecto."));
               S.openRecentProject(p);
               return Commands::ok({{QStringLiteral("path"), p}});
           }});

    R.add({"remove_recent_project", "Quitar un proyecto de la lista de recientes", "Proyecto",
           "Quita un proyecto de la lista de recientes (no borra el archivo).",
           {P("path", "string", "ruta del proyecto", true)},
           Agent | FileAccess,
           [&S](const QVariantMap& a) {
               const QString p = a.value(QStringLiteral("path")).toString();
               if (p.isEmpty()) return Commands::fail(QStringLiteral("Falta la ruta del proyecto."));
               S.removeRecentProject(p);
               return Commands::ok({{QStringLiteral("path"), p}});
           }});

    R.add({"open_recovered_project", "Abrir un proyecto recuperado", "Proyecto",
           "Abre un proyecto de la carpeta de recuperación (tras un cierre inesperado).",
           {P("path", "string", "ruta del proyecto recuperado", true)},
           Mutating | Agent | FileAccess,
           [&S](const QVariantMap& a) {
               const QString p = a.value(QStringLiteral("path")).toString();
               if (p.isEmpty()) return Commands::fail(QStringLiteral("Falta la ruta del proyecto recuperado."));
               S.openRecovered(p);
               return Commands::ok({{QStringLiteral("path"), p}});
           }});

    R.add({"reveal_in_finder", "Mostrar un archivo en el Finder", "Medios",
           "Abre el Finder con el archivo seleccionado.",
           {P("path", "string", "ruta del archivo", true)},
           Agent | FileAccess,
           [&S](const QVariantMap& a) {
               const QString p = a.value(QStringLiteral("path")).toString();
               if (p.isEmpty()) return Commands::fail(QStringLiteral("Falta la ruta del archivo."));
               S.revealInFinder(p);
               return Commands::ok({{QStringLiteral("path"), p}});
           }});

    R.add({"clear_error", "Limpiar el error mostrado", "Interfaz",
           "Quita el mensaje de error que esté mostrando la interfaz.",
           {}, Only,
           [&S](const QVariantMap&) {
               S.clearError();
               return Commands::ok();
           }});

    R.add({"eval_curve", "Evaluar una curva de animación", "Animación",
           "Evalúa una curva (Catmull-Rom) en un punto: devuelve el valor de la curva en x. "
           "Los puntos van como [[x, y], …].",
           {P("points", "array", "puntos de la curva [[x, y], …]", true),
            P("x", "number", "punto donde se evalúa", true)},
           Only,
           [&S](const QVariantMap& a) {
               const double v = S.evalCurve(a.value(QStringLiteral("points")).toList(), a.value(QStringLiteral("x")).toDouble());
               return Commands::ok({{QStringLiteral("value"), v}});
           }});

    R.add({"animation_pose", "Consultar la pose de un clip animado", "Animación",
           "Devuelve cómo está la animación de un clip en una fase dada (0..1): posición, rotación, "
           "escala y opacidad. Sirve para saber qué hace la animación sin tener que mirarla.",
           {P("clip", "integer", "id del clip", true),
            P("style", "string", "estilo de animación (pop, fade, typewriter, …)"),
            P("phase", "number", "fase de la animación (0..1)"),
            P("mode", "integer", "modo de la animación"),
            P("cycle", "number", "segundos por ciclo"),
            P("amount", "number", "intensidad")},
           Only,
           [&S](const QVariantMap& a) {
               const int id = a.value(QStringLiteral("clip")).toInt();
               if (id <= 0) return Commands::fail(QStringLiteral("Falta el ID del clip."));
               const QVariantMap pose = S.animationPose(quint32(id),
                                                       a.value(QStringLiteral("style")).toString(),
                                                       a.value(QStringLiteral("phase")).toDouble(),
                                                       a.value(QStringLiteral("mode")).toInt(),
                                                       a.value(QStringLiteral("cycle")).toDouble(),
                                                       a.value(QStringLiteral("amount")).toDouble());
               return Commands::ok({{QStringLiteral("pose"), pose}});
           }});

    R.add({"ease_curve", "Evaluar una curva de facilidad", "Animación",
           "Devuelve el valor de una curva de facilidad (easing) en f (0..1). "
           "Modos: 0=Lineal, 1=Mantener, 2=Suave, 3=Entrada, 4=Salida, 5=Rebote, 6=Elástico, 7=Saltito.",
           {P("mode", "integer", "modo de la curva", true), P("f", "number", "posición en la curva (0..1)", true)},
           Only,
           [&S](const QVariantMap& a) {
               const double v = S.easeCurve(a.value(QStringLiteral("mode")).toInt(), a.value(QStringLiteral("f")).toDouble());
               return Commands::ok({{QStringLiteral("value"), v}});
           }});

    R.add({"export_bitrate", "Calcular el bitrate de una exportación", "Exportar e importar",
           "Calcula los bits por segundo de una exportación con los mismos criterios que usa el editor.",
           {P("width", "integer", "ancho en píxeles", true), P("height", "integer", "alto en píxeles", true),
            P("fps", "number", "cuadros por segundo", true),
            P("hevc", "boolean", "1 = HEVC, 0 = H.264"),
            P("quality", "integer", "calidad (0..3)"),
            P("format", "string", "formato", false, {"h264", "hevc", "prores", "prores422", "png", "wav", "mp3"})},
           Only,
           [&S](const QVariantMap& a) {
               const double bps = S.exportBitrate(a.value(QStringLiteral("width")).toInt(),
                                                 a.value(QStringLiteral("height")).toInt(),
                                                 a.value(QStringLiteral("fps")).toDouble(),
                                                 a.value(QStringLiteral("hevc")).toBool(),
                                                 a.value(QStringLiteral("quality")).toInt(),
                                                 a.value(QStringLiteral("format"), QStringLiteral("h264")).toString());
               return Commands::ok({{QStringLiteral("bitrate_bps"), bps}});
           }});
}

} // namespace dcore::studio
