// ESCRITORIO · Estudio: órdenes de fábrica (ver commands.h). Cada bloque es
// un grupo; añadir una orden = añadir un Command aquí (o en otro módulo).
// Las órdenes solo llaman a StudioController: no tocan el motor directamente.
#include "commands.h"
#include "app_log.h"
#include "studio_controller.h"
#include "perception.h"
#include "../../core/media/color_match.h"
#include "../../core/timeline/behavior.h"
#include <QDateTime>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QWindow>
#include <QDir>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>
#include <QFileInfo>
#include <QSettings>
#include <QUrl>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

namespace {

constexpr double kUs = 1e6;
double us(const QVariant& seconds) { return seconds.toDouble() * kUs; }
double rad(double deg) { return deg * M_PI / 180.0; }

CommandParam P(const char* name, const char* type, const QString& desc, bool required = false, QStringList choices = {}) {
    return CommandParam{QString::fromLatin1(name), QString::fromLatin1(type), desc, required, std::move(choices), {}};
}
// Nombres de la API (snake_case) a las claves del estilo (camelCase).
QVariantMap lettersFromArgs(QVariantMap L) {
    if (L.contains("duration")) L["dur"] = L.take("duration");
    if (L.contains("out_duration")) L["outDur"] = L.take("out_duration");
    if (L.contains("loop_amount")) L["loopAmt"] = L.take("loop_amount");
    if (L.contains("range_start")) L["rangeStart"] = L.take("range_start");
    if (L.contains("range_end")) L["rangeEnd"] = L.take("range_end");
    if (L.contains("series")) {
        QVariantList out;
        for (const QVariant& v : L.value("series").toList())
            if (v.canConvert<QVariantMap>()) out << lettersFromArgs(v.toMap());
        L["series"] = out;
    }
    return L;
}

struct Trans { int type; const char* id; const char* name; };
const Trans kTransitions[] = {
    {1, "fade", "Fundido"}, {118, "flash", "Destello"}, {128, "blur", "Desenfoque"}, {102, "slide", "Deslizar"},
    {113, "push", "Empujar"}, {114, "drop", "Caída"}, {103, "wipe", "Barrido"}, {110, "diagonal_wipe", "Barrido diagonal"},
    {111, "color_push", "Empuje de color"}, {104, "zoom", "Zoom"}, {109, "cross_zoom", "Zoom cruzado"}, {122, "vertigo", "Vértigo"},
    {116, "whip", "Latigazo"}, {115, "spin", "Giro"}, {125, "roll", "Enrollar"}, {105, "glitch", "Glitch"}, {126, "neon", "Neón"},
    {107, "burn", "Quemado"}, {108, "pixels", "Píxeles"}, {123, "mosaic", "Mosaico"}, {127, "burst", "Estallido"},
    {106, "iris", "Iris"}, {121, "heart", "Corazón"}, {124, "star", "Estrella"}, {112, "pinwheel", "Molinete"},
    {117, "page_turn", "Pasar página"}, {119, "curtain", "Telón"}, {129, "wavy_curtain", "Cortina ondulada"},
    {120, "kaleidoscope", "Caleidoscopio"}, {130, "diamond", "Rombo"}, {139, "box", "Caja"}, {138, "aperture", "Apertura"},
    {131, "blinds_h", "Persiana horizontal"}, {132, "blinds_v", "Persiana vertical"}, {133, "checker", "Damero"},
    {134, "spiral", "Espiral"}, {135, "clock", "Reloj"}, {136, "stripes", "Rayas"}, {137, "bricks", "Ladrillos"},
    {140, "zigzag", "Zigzag"}, {141, "noise", "Ruido"},
};
QStringList transitionIds() { QStringList l; for (const auto& t : kTransitions) l << QString::fromLatin1(t.id); return l; }

// Estilos de animación (los mismos del panel Animación).
QVariantMap styleFor(const QString& s) {
    if (s == "comercial") return {{"animIn", "pop"}, {"inDur", 0.5}, {"loop", "pulse"}, {"loopAmt", 0.5}, {"animOut", "pop"}, {"outDur", 0.35}};
    if (s == "elegante") return {{"animIn", "rise"}, {"inDur", 0.8}, {"loop", "float"}, {"loopAmt", 0.6}, {"animOut", "fade"}, {"outDur", 0.6}};
    if (s == "impacto") return {{"animIn", "stamp"}, {"inDur", 0.35}, {"loop", "wiggle"}, {"loopAmt", 0.6}, {"animOut", "zoom"}, {"outDur", 0.3}};
    if (s == "precio") return {{"animIn", "elastic"}, {"inDur", 0.75}, {"loop", "pulse"}, {"loopAmt", 1.0}, {"animOut", "drop"}, {"outDur", 0.4}};
    if (s == "historia") return {{"animIn", "slide_right"}, {"inDur", 0.5}, {"loop", "kenburns"}, {"loopAmt", 1.0}, {"animOut", "slide_left"}, {"outDur", 0.4}};
    if (s == "maquina") return {{"animIn", "typewriter"}, {"inDur", 1.2}, {"loop", "none"}, {"animOut", "fade"}, {"outDur", 0.4}};
    return {};
}

// Animación en nombres de fuera → nombres del motor.
QVariantMap animFromArgs(const QVariantMap& a) {
    QVariantMap m;
    if (a.contains("in")) m["animIn"] = a.value("in");
    if (a.contains("out")) m["animOut"] = a.value("out");
    if (a.contains("loop")) m["loop"] = a.value("loop");
    if (a.contains("in_duration")) m["inDur"] = a.value("in_duration");
    if (a.contains("out_duration")) m["outDur"] = a.value("out_duration");
    if (a.contains("loop_amount")) m["loopAmt"] = a.value("loop_amount");
    return m;
}

const QJsonObject kTextStyleSchema{
    {"type", "object"},
    {"description", "Estilo del título; solo lo que cambia. Colores en #RRGGBB o #AARRGGBB."},
    {"properties", QJsonObject{
        {"family", QJsonObject{{"type", "string"}, {"description", "fuente instalada (p. ej. Manrope, Helvetica Neue, Futura)"}}},
        {"size", QJsonObject{{"type", "number"}, {"description", "px sobre el lado corto de 1080 (96 = titular, 48 = subtítulo)"}}},
        {"weight", QJsonObject{{"type", "integer"}, {"description", "100-900 (800 = extra negrita)"}}},
        {"color", QJsonObject{{"type", "string"}}},
        {"align", QJsonObject{{"type", "integer"}, {"description", "0 izquierda, 1 centro, 2 derecha"}}},
        {"lineHeight", QJsonObject{{"type", "number"}}},
        {"tracking", QJsonObject{{"type", "number"}, {"description", "espacio extra entre letras"}}},
        {"stroke", QJsonObject{{"type", "boolean"}}}, {"strokeColor", QJsonObject{{"type", "string"}}}, {"strokeWidth", QJsonObject{{"type", "number"}}},
        {"shadow", QJsonObject{{"type", "boolean"}}}, {"shadowColor", QJsonObject{{"type", "string"}}},
        {"box", QJsonObject{{"type", "boolean"}, {"description", "caja de fondo detrás del texto"}}}, {"boxColor", QJsonObject{{"type", "string"}}},
        {"onPath", QJsonObject{{"type", "boolean"}, {"description", "texto sobre un camino (una línea)"}}},
        {"pathStart", QJsonObject{{"type", "number"}, {"description", "0-1: dónde empieza el texto en el camino"}}},
        {"path", QJsonObject{{"type", "array"}, {"description", "camino: puntos {x,y,inX,inY,outX,outY,closed} en fracciones del lado corto, origen en el centro"}}},
    }}};

QJsonObject animSchema() {
    return QJsonObject{{"type", "object"}, {"description", "Animación: in, out, loop (nombres del catálogo), in_duration, out_duration (s), loop_amount (0.25-3)"},
                       {"properties", QJsonObject{{"in", QJsonObject{{"type", "string"}}}, {"out", QJsonObject{{"type", "string"}}},
                                                  {"loop", QJsonObject{{"type", "string"}}}, {"in_duration", QJsonObject{{"type", "number"}}},
                                                  {"out_duration", QJsonObject{{"type", "number"}}}, {"loop_amount", QJsonObject{{"type", "number"}}}}}};
}

} // namespace

QJsonArray transitionCatalog() {
    QJsonArray a;
    for (const auto& t : kTransitions) a.append(QJsonObject{{"id", QString::fromLatin1(t.id)}, {"name", QString::fromUtf8(t.name)}});
    return a;
}

void registerBuiltinCommands(Commands& R, StudioController& S) {
    using enum CmdTraits;
    StudioController* s = &S;
    auto clipOk = [](const QVariantMap& a, QVariantMap* st) {
        *st = Commands::instance()->findClipState(a.value("clip").toInt());
        return !st->isEmpty();
    };
    const QString noClip = QObject::tr("Ese clip no existe en el proyecto (o no está en la composición abierta).");

    // ── lectura ─────────────────────────────────────────────────────
    R.add({"get_project", "Ver el estado del proyecto", "Proyecto",
           "Devuelve el proyecto: lienzo, duración, pistas con sus clips (ids, tiempos, transformación, animación, comportamientos, texto, efectos) y la biblioteca de medios.",
           {}, Agent,
           [](const QVariantMap&) { return Commands::ok({{"project", Commands::instance()->projectState().toVariantMap()}}); }});
    R.add({"get_catalog", "Ver catálogos", "Proyecto",
           "Lista efectos, presets de animación, estilos, comportamientos, curvas, transiciones y formatos de lienzo disponibles.",
           {}, Agent,
           [](const QVariantMap&) {
               QJsonObject c = Commands::instance()->catalog();
               c["transitions"] = transitionCatalog();
               return Commands::ok({{"catalog", c.toVariantMap()}});
           }});
    R.add({"get_clip", "Ver un clip en detalle", "Proyecto",
           "Detalle completo de un clip, incluidos los parámetros de cada efecto con su rango (unidades del motor).",
           {clipP()}, Agent | NeedsClip,
           [noClip](const QVariantMap& a) {
               QVariantMap st = Commands::instance()->findClipState(a.value("clip").toInt());
               if (st.isEmpty()) return Commands::fail(noClip);
               return Commands::ok({{"clip", st}});
           }});

    // ── transporte e historial ──────────────────────────────────────
    R.add({"seek", "Ir a un instante", "Reproducción", "Mueve el cabezal.",
           {P("time", "number", "segundos", true)}, Agent,
           [s](const QVariantMap& a) { s->seek(us(a.value("time"))); return Commands::ok(); }});
    R.add({"play", "Reproducir", "Reproducción", "Reproduce desde el cabezal.", {}, Agent | Palette,
           [s](const QVariantMap&) { s->setPlaying(true); return Commands::ok(); }});
    R.add({"pause", "Pausa", "Reproducción", "Detiene la reproducción.", {}, Agent | Palette,
           [s](const QVariantMap&) { s->setPlaying(false); return Commands::ok(); }});
    R.add({"capture_window", "Capturar la ventana", "Interfaz",
           "Guarda una captura de la ventana de Deathcore Studio en PNG (por defecto en Imágenes/Deathcore Studio). Devuelve la ruta.",
           {P("path", "string", "ruta del PNG (opcional)")}, Agent | Palette,
           [s](const QVariantMap& a) {
               const QString saved = s->captureWindow(a.value("path").toString());
               if (saved.isEmpty()) return Commands::fail(QObject::tr("No se pudo guardar la captura."));
               return Commands::ok({{"path", saved}});
           }});
    R.add({"undo", "Deshacer", "Edición", "Deshace el último paso.", {}, Mutating | Agent | Palette,
           [s](const QVariantMap&) { s->undo(); return Commands::ok(); }});
    R.add({"redo", "Rehacer", "Edición", "Rehace el último paso deshecho.", {}, Mutating | Agent | Palette,
           [s](const QVariantMap&) { s->redo(); return Commands::ok(); }});

    // ── títulos ─────────────────────────────────────────────────────
    {
        CommandParam style = P("style", "object", "estilo del texto");
        style.schema = kTextStyleSchema;
        CommandParam anim = P("animation", "object", "animación");
        anim.schema = animSchema();
        R.add({"add_title", "Añadir título", "Títulos",
               "Crea un título (texto animado) en una capa libre. Todo en un paso: texto, estilo, animación, inicio, duración y posición. "
               "Saltos de línea con \\n. Por defecto: en el cabezal, 3 s, centrado, animación pop/fade.",
               {P("text", "string", "texto del título", true), P("start", "number", "inicio en segundos"), P("duration", "number", "segundos"),
                P("x", "number", "posición horizontal −1..1 (0 = centro)"), P("y", "number", "posición vertical −1..1 (0 = centro, positivo = abajo)"),
                style, anim, [] { CommandParam l = P("letters", "object", "animación por letra: {in, out, by, stagger, duration, loop, range_start, range_end} (ver set_text_letters)"); return l; }()},
               Mutating | Agent | Palette,
               [s](const QVariantMap& a) {
                   QVariantMap o{{"text", a.value("text")}};
                   if (a.contains("start")) o["startUs"] = qlonglong(us(a.value("start")));
                   if (a.contains("duration")) o["durationUs"] = qlonglong(us(a.value("duration")));
                   if (a.contains("x")) o["pos_x"] = a.value("x");
                   if (a.contains("y")) o["pos_y"] = a.value("y");
                   if (a.contains("style")) o["style"] = a.value("style");
                   if (a.contains("animation")) o["anim"] = animFromArgs(a.value("animation").toMap());
                   if (a.contains("letters")) o["letters"] = lettersFromArgs(a.value("letters").toMap());
                   s->addTitle(o);
                   return Commands::ok({{"note", "El id del título nuevo aparece en created_clips y en el estado del proyecto."}});
               }});
        R.add({"import_subtitles", "Importar subtítulos (.srt/.vtt)", "Títulos",
               "Convierte un archivo SRT o WebVTT en clips de texto, uno por subtítulo, abajo y centrados. "
               "La importación entera es UN paso de deshacer. Después se corrigen y se estilan como cualquier título.",
               {P("path", "string", "ruta del archivo .srt o .vtt", true)},
               Mutating | Agent | NeedsClip,
               [s](const QVariantMap& a) {
                   const QString path = a.value("path").toString().trimmed();
                   if (path.isEmpty()) return Commands::fail(QObject::tr("Falta la ruta del archivo de subtítulos."));
                   if (!QFileInfo::exists(path)) return Commands::fail(QObject::tr("No existe el archivo %1.").arg(path));
                   s->importSubtitles(path);
                   return Commands::ok({{"path", path}});
               }});
        R.add({"export_subtitles", "Exportar subtítulos (.srt)", "Títulos",
               "Escribe todos los textos del proyecto en un archivo SRT, en orden cronológico, para entregarlo con el video "
               "o subirlo a un reproductor. Si no se da ruta, se usa la carpeta de exportación y el nombre del proyecto.",
               {P("path", "string", "ruta del .srt (opcional)"), P("name", "string", "nombre, sin extensión")},
               Agent,
               [s](const QVariantMap& a) {
                   QString path = a.value("path").toString().trimmed();
                   if (path.isEmpty()) {
                       QString name = a.value("name").toString().trimmed();
                       if (name.isEmpty()) name = s->projectName() + QStringLiteral("_subtitulos");
                       name.replace(QRegularExpression(QStringLiteral("[/\\\\:]")), QStringLiteral("-"));
                       const QString dir = s->defaultExportFolder();
                       QDir().mkpath(dir);
                       path = QDir(dir).filePath(name + QStringLiteral(".srt"));
                   } else if (!path.endsWith(QStringLiteral(".srt"), Qt::CaseInsensitive)) {
                       path += QStringLiteral(".srt");
                   }
                   s->exportSubtitles(path);
                   return Commands::ok({{"path", path}});
               }});
        R.add({"set_text", "Cambiar el texto del título", "Títulos", "Sustituye el texto de un título.",
               {clipP(), P("text", "string", "texto nuevo", true)}, Mutating | Agent | NeedsClip,
               [s, clipOk, noClip](const QVariantMap& a) {
                   QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
                   if (st.value("kind").toString() != "text") return Commands::fail(QObject::tr("Ese clip no es un título."));
                   s->setTextStyle(a.value("clip").toInt(), {{"text", a.value("text")}});
                   return Commands::ok();
               }});
        CommandParam style2 = style; style2.required = true;
        R.add({"set_text_style", "Estilo del título", "Títulos", "Cambia fuente, tamaño, peso, color, contorno, sombra, caja o el camino de un título.",
               {clipP(), style2}, Mutating | Agent | NeedsClip,
               [s, clipOk, noClip](const QVariantMap& a) {
                   QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
                   if (st.value("kind").toString() != "text") return Commands::fail(QObject::tr("Ese clip no es un título."));
                   s->setTextStyle(a.value("clip").toInt(), a.value("style").toMap());
                   return Commands::ok();
               }});
    }

    // ── animación por letra (títulos) ───────────────────────────────
    R.add({"set_text_letters", "Animación por letra", "Títulos",
           "Anima un título letra a letra (o por palabra o línea), como los animadores de texto de After Effects. "
           "in/out: none, fade, rise, cascade, pop, drop, flip, spin, spread, scramble (descifrar), typewriter. "
           "loop: none, wave, bounce, jitter. stagger = s entre letras (0.03-0.1 típico; typewriter 0.05-0.08 con duration 0.05). "
           "range_start/range_end (0-1) limitan qué grupos se animan, como el selector de rango de AE; el retardo se cuenta dentro del rango. "
           "series apila más pases (máx. 8) que se aplican a la vez; cada pase lleva su propio rango. "
           "Se combina con set_animation (que mueve el bloque entero).",
           {clipP(), P("in", "string", "entrada por letra"), P("out", "string", "salida por letra (none o la misma)"),
            P("by", "string", "agrupar por", false, {"letter", "word", "line"}), P("stagger", "number", "s entre grupos"),
            P("duration", "number", "s de la entrada de cada grupo"), P("out_duration", "number", "s de la salida de cada grupo"),
            P("loop", "string", "movimiento mientras está quieto", false, {"none", "wave", "bounce", "jitter"}), P("loop_amount", "number", "0-3"),
            P("range_start", "number", "0-1, primer grupo animado"), P("range_end", "number", "0-1, último grupo animado"),
            P("series", "array", "pases apilados; cada uno admite las mismas claves que este objeto")},
           Mutating | Agent | NeedsClip,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               if (st.value("kind").toString() != "text") return Commands::fail(QObject::tr("Ese clip no es un título."));
               QVariantMap L = st.value("text").toMap().value("letters").toMap();
               if (a.contains("in")) L["in"] = a.value("in");
               if (a.contains("out")) L["out"] = a.value("out");
               if (a.contains("by")) L["by"] = a.value("by");
               if (a.contains("stagger")) L["stagger"] = a.value("stagger");
               if (a.contains("duration")) L["dur"] = a.value("duration");
               if (a.contains("out_duration")) L["outDur"] = a.value("out_duration");
               if (a.contains("loop")) L["loop"] = a.value("loop");
               if (a.contains("loop_amount")) L["loopAmt"] = a.value("loop_amount");
               if (a.contains("range_start")) L["rangeStart"] = a.value("range_start");
               if (a.contains("range_end")) L["rangeEnd"] = a.value("range_end");
               if (a.contains("series")) L["series"] = lettersFromArgs({{"series", a.value("series")}}).value("series");
               s->setTextStyle(a.value("clip").toInt(), {{"letters", L}});
               return Commands::ok();
           }});

    // El camino del texto sobre un trazado: los mismos gestos que el camino
    // libre de las formas (fracciones del lado corto, origen en el centro).
    R.add({"edit_text_path_point", "Mover un punto del camino del título", "Títulos",
           "Mueve un punto del camino sobre el que va un título. Coordenadas en fracciones del lado corto del lienzo, con el origen en el centro (1 = todo el lado corto).",
           {clipP(), P("point", "number", "número de punto"), P("x", "number", "posición X"), P("y", "number", "posición Y")},
           Mutating | Agent,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               if (st.value("kind").toString() != "text") return Commands::fail(QObject::tr("Ese clip no es un título."));
               s->editTextPathPoint(a.value("clip").toInt(), a.value("point", 0).toInt(),
                                    a.value("x").toDouble(), a.value("y").toDouble());
               return Commands::ok();
           }});
    R.add({"edit_text_path_tangent", "Mover una tangente del camino del título", "Títulos",
           "Mueve la tangente de entrada o de salida de un punto del camino de un título (mismas coordenadas que edit_text_path_point).",
           {clipP(), P("point", "number", "número de punto"),
            P("which", "string", "tangente", false, {"in", "out"}),
            P("x", "number", "posición X"), P("y", "number", "posición Y"),
            P("symmetric", "boolean", "mover la otra tangente en sentido contrario (nodo de curva)")},
           Mutating | Agent,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               if (st.value("kind").toString() != "text") return Commands::fail(QObject::tr("Ese clip no es un título."));
               s->editTextPathTangent(a.value("clip").toInt(), a.value("point", 0).toInt(),
                                      a.value("which", "out").toString() != QLatin1String("in"),
                                      a.value("x").toDouble(), a.value("y").toDouble(),
                                      a.value("symmetric", false).toBool());
               return Commands::ok();
           }});
    R.add({"add_text_path_point", "Añadir un punto al camino del título", "Títulos",
           "Añade un punto al final del camino de un título.",
           {clipP(), P("x", "number", "posición X"), P("y", "number", "posición Y")},
           Mutating | Agent,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               if (st.value("kind").toString() != "text") return Commands::fail(QObject::tr("Ese clip no es un título."));
               s->addTextPathPoint(a.value("clip").toInt(), a.value("x").toDouble(), a.value("y").toDouble());
               return Commands::ok();
           }});
    R.add({"remove_text_path_point", "Quitar un punto del camino del título", "Títulos",
           "Quita un punto del camino de un título (si quedan menos de dos, no se quita).",
           {clipP(), P("point", "number", "número de punto")},
           Mutating | Agent,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               if (st.value("kind").toString() != "text") return Commands::fail(QObject::tr("Ese clip no es un título."));
               s->removeTextPathPoint(a.value("clip").toInt(), a.value("point", 0).toInt());
               return Commands::ok();
           }});

    // ── formas ──────────────────────────────────────────────────────
    {
        // El degradado de una forma (el gf/gs de Lottie): el tipo, sus dos
        // puntos (en fracciones del lado corto, con el origen en el centro) y
        // sus paradas (posición y color, en hexadecimal con alfa).
        const auto gradientSchema = [] {
            return QJsonObject{
                {"type", "object"},
                {"description", "Degradado: lineal o radial, con sus puntos y sus paradas"},
                {"properties", QJsonObject{
                    {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"linear", "radial"}}}},
                    {"p0", QJsonObject{{"type", "array"}, {"description", "punto de inicio (o el centro del radial)"}}},
                    {"p1", QJsonObject{{"type", "array"}, {"description", "punto final (o el radio del radial)"}}},
                    {"stops", QJsonObject{{"type", "array"}, {"description", "paradas: {pos, color}"}}},
                }}};
        };
        const QJsonObject shapeSchema{
            {"type", "object"},
            {"description", "Estilo de la forma; solo lo que cambia. Tamaños en fracciones del lado corto del lienzo (1 = todo el lado corto)."},
            {"properties", QJsonObject{
                {"w", QJsonObject{{"type", "number"}, {"description", "ancho (0.05-2)"}}}, {"h", QJsonObject{{"type", "number"}, {"description", "alto"}}},
                {"radius", QJsonObject{{"type", "number"}, {"description", "esquinas del rectángulo 0-0.5"}}},
                {"points", QJsonObject{{"type", "integer"}, {"description", "puntas de la estrella / lados del polígono"}}},
                {"fill", QJsonObject{{"type", "boolean"}}}, {"fillColor", QJsonObject{{"type", "string"}}},
                {"stroke", QJsonObject{{"type", "boolean"}}}, {"strokeColor", QJsonObject{{"type", "string"}}},
                {"strokeWidth", QJsonObject{{"type", "number"}, {"description", "px sobre 1080"}}},
                {"strokeCap", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"round", "butt", "square"}}, {"description", "remate de las puntas"}}},
                {"strokeJoin", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"round", "miter", "bevel"}}, {"description", "unión de esquinas"}}},
                {"miterLimit", QJsonObject{{"type", "number"}, {"description", "límite de inglete (1-50)"}}},
                {"dashLength", QJsonObject{{"type", "number"}, {"description", "longitud de guion en px (0 = continuo)"}}},
                {"dashGap", QJsonObject{{"type", "number"}, {"description", "hueco entre guiones en px"}}},
                {"dashOffset", QJsonObject{{"type", "number"}, {"description", "desplazamiento del guion en px"}}},
                {"taperStartLength", QJsonObject{{"type", "number"}, {"description", "taper de inicio (0-100 %)"}}},
                {"taperEndLength", QJsonObject{{"type", "number"}, {"description", "taper de fin (0-100 %)"}}},
                {"taperStartWidth", QJsonObject{{"type", "number"}, {"description", "ancho en la punta de inicio (0-100 %)"}}},
                {"taperEndWidth", QJsonObject{{"type", "number"}, {"description", "ancho en la punta final (0-100 %)"}}},
                {"waveAmount", QJsonObject{{"type", "number"}, {"description", "ondulación AE sobre el trazo (0-100 %)"}}},
                {"waveLength", QJsonObject{{"type", "number"}, {"description", "longitud de onda en px"}}},
                {"wavePhase", QJsonObject{{"type", "number"}, {"description", "fase de onda en grados"}}},
                {"draw", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"none", "in", "inout"}}, {"description", "Dibujar trazo: el contorno se dibuja al entrar (in) y se recoge al salir (inout)"}}},
                {"drawIn", QJsonObject{{"type", "number"}}}, {"drawOut", QJsonObject{{"type", "number"}}},
                {"trim", QJsonObject{{"type", "boolean"}, {"description", "recorte de trazados (el tm de Lottie)"}}},
                {"trimStart", QJsonObject{{"type", "number"}, {"description", "inicio del recorte (0-1)"}}},
                {"trimEnd", QJsonObject{{"type", "number"}, {"description", "fin del recorte (0-1)"}}},
                {"trimOffset", QJsonObject{{"type", "number"}, {"description", "giro del recorte, en grados"}}},
                {"fillGradient", gradientSchema()},
                {"strokeGradient", gradientSchema()},
                {"merge", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"none", "subtract", "intersect"}},
                                      {"description", "booleano del grupo (el mm de Lottie): cada parte borra (subtract) o acota (intersect) el relleno de lo que hay debajo"}}},
            }}};
        CommandParam st = P("style", "object", "estilo");
        st.schema = shapeSchema;
        CommandParam anim = P("animation", "object", "animación del bloque");
        anim.schema = animSchema();
        R.add({"add_shape", "Añadir forma", "Formas",
               "Crea una forma animada en una capa libre: rectángulo (fondos de rótulos, barras), elipse, línea (subrayados), estrella, polígono, flecha o camino libre (editable en el lienzo). "
               "Combine con títulos para rótulos de precio, lower thirds o llamadas a la acción.",
               {P("type", "string", "forma", true, {"rect", "ellipse", "line", "star", "polygon", "arrow", "path"}), P("start", "number", "s"), P("duration", "number", "s"),
                P("x", "number", "−1..1"), P("y", "number", "−1..1"), st, anim},
               Mutating | Agent | Palette,
               [s](const QVariantMap& a) {
                   QVariantMap o{{"type", a.value("type")}};
                   if (a.contains("start")) o["startUs"] = qlonglong(us(a.value("start")));
                   if (a.contains("duration")) o["durationUs"] = qlonglong(us(a.value("duration")));
                   if (a.contains("x")) o["pos_x"] = a.value("x");
                   if (a.contains("y")) o["pos_y"] = a.value("y");
                   if (a.contains("style")) o["style"] = a.value("style");
                   if (a.contains("animation")) o["anim"] = animFromArgs(a.value("animation").toMap());
                   s->addShape(o);
                   return Commands::ok({{"note", "El id de la forma nueva aparece en created_clips."}});
               }});
        CommandParam st2 = st; st2.required = true;
        R.add({"add_mask", "Añadir máscara", "Máscaras",
           "Añade una máscara vectorial a una capa (como en After Effects): recorta el alfa de la capa con un camino.",
           {clipP()}, Mutating | Agent,
           [s](const QVariantMap& a) {
               s->addMask(a.value("clip").toInt());
               return Commands::ok();
           }});
    R.add({"set_mask", "Cambiar una máscara", "Máscaras",
           "Cambia una máscara de una capa: difuminado (feather), engorde (expansion), opacidad, inversión o modo (sumar, restar, intersecar, diferencia). Con posZ, rotX y rotY la máscara recibe PLANO PROPIO (3D ✓): su profundidad y sus giros, relativos a la capa ✓ (solo si la capa es 3D ✓).",
           {clipP(), P("index", "number", "número de máscara (0 = la primera)"),
            P("feather", "number", "difuminado del borde, en píxeles"),
            P("expansion", "number", "engorde (+) o adelgazamiento (−), en píxeles"),
            P("opacity", "number", "opacidad (0..1)"), P("inverted", "boolean", "invertir"),
            P("mode", "string", "modo", false, {"add", "subtract", "intersect", "difference"}),
            P("posZ", "number", "profundidad de la máscara, relativa a la capa (px del mundo)"),
            P("rotX", "number", "giro de la máscara en X, en grados"),
            P("rotY", "number", "giro de la máscara en Y, en grados")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               QVariantMap ch;
               for (const char* k : {"feather", "expansion", "opacity", "inverted"}) {
                   if (a.contains(k)) ch[k] = a.value(k);
               }
               for (const char* k : {"posZ", "rotX", "rotY"}) {
                   if (a.contains(k)) ch[k] = a.value(k);
               }
               if (a.contains("mode")) {
                   const QString m = a.value("mode").toString();
                   int mode = 0;
                   if (m == QLatin1String("subtract")) mode = 1;
                   else if (m == QLatin1String("intersect")) mode = 2;
                   else if (m == QLatin1String("difference")) mode = 3;
                   ch["mode"] = mode;
               }
               s->setMask(a.value("clip").toInt(), a.value("index", 0).toInt(), ch);
               return Commands::ok();
           }});
    R.add({"remove_mask", "Quitar una máscara", "Máscaras",
           "Quita una máscara vectorial de una capa.",
           {clipP(), P("index", "number", "número de máscara (0 = la primera)")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->removeMask(a.value("clip").toInt(), a.value("index", 0).toInt());
               return Commands::ok();
           }});
    R.add({"edit_mask_point", "Mover un punto de la máscara", "Máscaras",
           "Mueve un punto del camino de una máscara (las coordenadas son las de la capa, con el origen en el centro del lienzo).",
           {clipP(), P("mask", "number", "número de máscara"), P("point", "number", "número de punto"),
            P("x", "number", "posición X"), P("y", "number", "posición Y")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->editMaskPoint(a.value("clip").toInt(), a.value("mask", 0).toInt(), a.value("point", 0).toInt(),
                                a.value("x").toDouble(), a.value("y").toDouble());
               return Commands::ok();
           }});
    R.add({"edit_mask_tangent", "Mover una tangente de la máscara", "Máscaras",
           "Mueve la tangente de entrada o de salida de un punto del camino de una máscara (las coordenadas son las de la capa).",
           {clipP(), P("mask", "number", "número de máscara"), P("point", "number", "número de punto"),
            P("which", "string", "tangente", false, {"in", "out"}),
            P("x", "number", "posición X"), P("y", "number", "posición Y"),
            P("symmetric", "boolean", "mover la otra tangente en sentido contrario (nodo de curva)")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->editMaskTangent(a.value("clip").toInt(), a.value("mask", 0).toInt(), a.value("point", 0).toInt(),
                                  a.value("which", "out").toString() != QLatin1String("in"),
                                  a.value("x").toDouble(), a.value("y").toDouble(), a.value("symmetric", false).toBool());
               return Commands::ok();
           }});
    R.add({"add_mask_point", "Añadir un punto a la máscara", "Máscaras",
           "Añade un punto al final del camino de una máscara.",
           {clipP(), P("mask", "number", "número de máscara"), P("x", "number", "posición X"), P("y", "number", "posición Y")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->addMaskPoint(a.value("clip").toInt(), a.value("mask", 0).toInt(), a.value("x").toDouble(), a.value("y").toDouble());
               return Commands::ok();
           }});
    R.add({"remove_mask_point", "Quitar un punto de la máscara", "Máscaras",
           "Quita un punto del camino de una máscara (si quedan menos de tres, no se quita: un camino necesita tres para tener área).",
           {clipP(), P("mask", "number", "número de máscara"), P("point", "number", "número de punto")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->removeMaskPoint(a.value("clip").toInt(), a.value("mask", 0).toInt(), a.value("point", 0).toInt());
               return Commands::ok();
           }});
    // El camino libre de las formas: los mismos gestos que la máscara, pero
    // en coordenadas de la forma (fracciones del lado corto, origen centro).
    R.add({"convert_shape_to_path", "Convertir la forma en camino", "Formas",
           "Convierte una forma paramétrica (rectángulo, elipse, estrella…) en un camino Bézier editable con sus curvas. "
           "Después, los puntos se mueven con edit_shape_point y las tangentes con edit_shape_tangent.",
           {clipP()},
           Mutating | Agent | NeedsClip,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               if (st.value("kind").toString() != "shape") return Commands::fail(QObject::tr("Ese clip no es una forma."));
               s->setShapeStyle(a.value("clip").toInt(), {{"type", "path"}});
               return Commands::ok();
           }});
    R.add({"edit_shape_point", "Mover un punto de la forma", "Formas",
           "Mueve un punto del camino libre de una forma. Las coordenadas son fracciones del lado corto del lienzo, con el origen en el centro (1 = todo el lado corto).",
           {clipP(), P("point", "number", "número de punto"), P("x", "number", "posición X"), P("y", "number", "posición Y")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->editShapePoint(a.value("clip").toInt(), a.value("point", 0).toInt(),
                                 a.value("x").toDouble(), a.value("y").toDouble());
               return Commands::ok();
           }});
    R.add({"edit_shape_tangent", "Mover una tangente de la forma", "Formas",
           "Mueve la tangente de entrada o de salida de un punto del camino libre (mismas coordenadas que edit_shape_point).",
           {clipP(), P("point", "number", "número de punto"),
            P("which", "string", "tangente", false, {"in", "out"}),
            P("x", "number", "posición X"), P("y", "number", "posición Y"),
            P("symmetric", "boolean", "mover la otra tangente en sentido contrario (nodo de curva)")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->editShapeTangent(a.value("clip").toInt(), a.value("point", 0).toInt(),
                                   a.value("which", "out").toString() != QLatin1String("in"),
                                   a.value("x").toDouble(), a.value("y").toDouble(),
                                   a.value("symmetric", false).toBool());
               return Commands::ok();
           }});
    R.add({"add_shape_point", "Añadir un punto a la forma", "Formas",
           "Añade un punto al final del camino libre de una forma.",
           {clipP(), P("x", "number", "posición X"), P("y", "number", "posición Y")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->addShapePoint(a.value("clip").toInt(), a.value("x").toDouble(), a.value("y").toDouble());
               return Commands::ok();
           }});
    R.add({"remove_shape_point", "Quitar un punto de la forma", "Formas",
           "Quita un punto del camino libre de una forma (si quedan menos de dos, no se quita: un camino necesita dos para dibujarse).",
           {clipP(), P("point", "number", "número de punto")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->removeShapePoint(a.value("clip").toInt(), a.value("point", 0).toInt());
               return Commands::ok();
           }});
    R.add({"set_shape_style", "Estilo de la forma", "Formas",
           "Cambia tamaño, colores, contorno, el trazo animado, el recorte de trazados o el degradado de una forma (también type). "
           "Una forma puede ser un GRUPO: con add_part se le añade otra forma encima (queda seleccionada), "
           "con remove_part se quita, con part se elige a cuál de las formas del grupo se aplican los cambios (−1 = la principal) "
           "y con move_part se cambia el ORDEN (el z) de dos formas del grupo. "
           "El estilo admite fillGradient y strokeGradient (el degradado, lineal o radial, con sus paradas) "
           "y merge (el booleano del grupo: none, subtract o intersect).",
           {clipP(), st2, P("type", "string", "cambiar de forma", false, {"rect", "ellipse", "line", "star", "polygon", "arrow", "path"}),
            P("add_part", "object", "añade una forma al grupo (con su estilo)"),
            P("remove_part", "integer", "quita la forma del grupo"),
            P("part", "integer", "forma del grupo a la que se aplican los cambios (−1 = la principal)"),
            P("move_part", "object", "mueve una forma del grupo: {from, to} (el orden es el z: la última se dibuja encima)")},
           Mutating | Agent | NeedsClip,
           [s, clipOk, noClip](const QVariantMap& a) {
                   QVariantMap stt; if (!clipOk(a, &stt)) return Commands::fail(noClip);
                   if (stt.value("kind").toString() != "shape") return Commands::fail(QObject::tr("Ese clip no es una forma."));
                   QVariantMap m = a.value("style").toMap();
                   if (a.contains("type")) m["type"] = a.value("type");
                   if (a.contains("add_part")) m["addPart"] = a.value("add_part");
                   if (a.contains("remove_part")) m["removePart"] = a.value("remove_part");
                   if (a.contains("part")) m["partIndex"] = a.value("part");
                   if (a.contains("move_part")) m["movePart"] = a.value("move_part");
                   s->setShapeStyle(a.value("clip").toInt(), m);
                   return Commands::ok();
               }});
    }

    // ── animación ───────────────────────────────────────────────────
    R.add({"set_animation", "Animación de entrada/salida/bucle", "Animación",
           "Presets de animación del clip (genera keyframes reales). in/out/loop con los nombres del catálogo; duraciones en s.",
           {clipP(), P("in", "string", "entrada"), P("out", "string", "salida"), P("loop", "string", "movimiento continuo"),
            P("in_duration", "number", "s"), P("out_duration", "number", "s"), P("loop_amount", "number", "intensidad 0.25-3")},
           Mutating | Agent | NeedsClip,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               s->setClipAnimation(a.value("clip").toInt(), animFromArgs(a));
               return Commands::ok();
           }});
    R.add({"apply_animation_style", "Aplicar estilo de animación", "Animación",
           "Aplica un estilo completo (entrada + bucle + salida) a uno o varios clips.",
           {clipsP(), P("style", "string", "estilo", true, {"comercial", "elegante", "impacto", "precio", "historia", "maquina"})},
           Mutating | Agent | Palette,
           [s](const QVariantMap& a) {
               const QVariantMap m = styleFor(a.value("style").toString());
               for (const QVariant& id : a.value("clips").toList()) s->setClipAnimation(id.toInt(), m);
               return Commands::ok();
           }});
    R.add({"add_behavior", "Añadir comportamiento", "Animación",
           "Añade un comportamiento (movimiento sin keyframes, no destructivo) a la propiedad de un clip. "
           "amount = intensidad (1 = sobrio, 2-3 = fuerte); speed = ciclos por segundo.",
           {clipP(), P("type", "string", "tipo", true, [] { QStringList l; for (auto& t : behaviorTypes()) l << QString::fromLatin1(t.id); return l; }()),
            P("target", "string", "propiedad", false, {"pos_x", "pos_y", "scale", "rotation", "opacity"}),
            P("amount", "number", "intensidad"), P("speed", "number", "velocidad"),
            P("from", "number", "inicio en s desde el inicio del clip"), P("to", "number", "fin en s desde el inicio del clip (0 = hasta el final)")},
           Mutating | Agent | NeedsClip,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               QVariantList list = st.value("behaviors").toList();
               QVariantMap b{{"type", a.value("type")}};
               for (const char* k : {"target", "amount", "speed"}) if (a.contains(k)) b[k] = a.value(k);
               if (a.contains("from")) b["from"] = qlonglong(us(a.value("from")));
               if (a.contains("to")) b["to"] = qlonglong(us(a.value("to")));
               list << b;
               s->setBehaviors(a.value("clip").toInt(), list);
               return Commands::ok({{"index", list.size() - 1}});
           }});
    R.add({"remove_behavior", "Quitar comportamiento", "Animación", "Quita el comportamiento n.º index (0 = el primero).",
           {clipP(), P("index", "integer", "posición en la pila", true)}, Mutating | Agent | NeedsClip,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               QVariantList list = st.value("behaviors").toList();
               const int i = a.value("index").toInt();
               if (i < 0 || i >= list.size()) return Commands::fail(QObject::tr("No hay comportamiento n.º %1.").arg(i));
               list.removeAt(i);
               s->setBehaviors(a.value("clip").toInt(), list);
               return Commands::ok();
           }});
    R.add({"clear_behaviors", "Quitar todos los comportamientos", "Animación", "Vacía la pila de comportamientos del clip.",
           {clipP()}, Mutating | Agent | Palette | NeedsClip,
           [s](const QVariantMap& a) { s->setBehaviors(a.value("clip").toInt(), {}); return Commands::ok(); }});
    R.add({"add_keyframe", "Poner keyframe", "Animación",
           "Pone una clave en un instante exacto. property: x, y (−1..1), scale, scale_x, scale_y (factor), rotation (grados), opacity (0..1), "
           "pos_z, anchor_z (píxeles), rot_x, rot_y, rot_z (grados), trim_start (0..1), trim_end (0..1), trim_offset (grados). "
           "Para animar, pon al menos dos claves. curve: 0-7 (ver catálogo; 2 = suave, 4 = frenar al llegar).",
           {clipP(), P("property", "string", "propiedad", true, {"x", "y", "scale", "scale_x", "scale_y", "rotation", "opacity", "pos_z", "rot_x", "rot_y", "rot_z", "anchor_z", "trim_start", "trim_end", "trim_offset"}),
            P("time", "number", "segundos en la línea de tiempo", true), P("value", "number", "valor", true), P("curve", "integer", "curva 0-7")},
           Mutating | Agent | NeedsClip,
           [s, clipOk, noClip](const QVariantMap& a) {
               QVariantMap st; if (!clipOk(a, &st)) return Commands::fail(noClip);
               const QString p = a.value("property").toString();
               double v = a.value("value").toDouble();
               QString prop = p == "x" ? "pos_x" : p == "y" ? "pos_y" : p;
               if (p == "rotation") v = rad(v);
               s->setKeyAt(a.value("clip").toInt(), -1, prop, us(a.value("time")), v, a.value("curve", 2).toInt());
               return Commands::ok();
           }});
    R.add({"set_keyframe_curve", "Curva de todos los keyframes", "Animación", "Cambia la curva de todas las claves del clip (0-7).",
           {clipP(), P("curve", "integer", "0 lineal · 1 mantener · 2 suave · 3 acelerar · 4 frenar · 5 pasarse · 6 muelle · 7 rebote", true)},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->setKeyInterp(a.value("clip").toInt(), -1, "*", std::clamp(a.value("curve").toInt(), 0, 7), true); return Commands::ok(); }});
    R.add({"set_transform", "Posición, escala, giro u opacidad fijos", "Animación",
           "Fija el valor de una propiedad (si ya está animada, escribe la clave en el cabezal). Mismas unidades que add_keyframe. "
           "Con layer=true el transform se aplica a la CAPA entera (todos los clips de la pista del clip), que es como se anima una pista en la vista de capas. "
           "Las propiedades 3D (pos_z, rot_x, rot_y, rot_z, anchor_z) solo hacen falta en una capa 3D ✓ "
           "(la profundidad y el pivote Z en píxeles, y las orientaciones en GRADOS ✓).",
           {clipP(), P("property", "string", "propiedad", true,
                       {"x", "y", "scale", "scale_x", "scale_y", "rotation", "opacity", "pos_z", "rot_x", "rot_y", "rot_z", "anchor_z"}), P("value", "number", "valor", true),
            P("layer", "boolean", "aplicarlo a la capa (la pista) entera")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const QString p = a.value("property").toString();
               double v = a.value("value").toDouble();
               if (p == "rotation") v = rad(v);
               const int id = a.value("clip").toInt();
               const QString prop = p == "x" ? "pos_x" : p == "y" ? "pos_y" : p;
               if (a.value("layer").toBool()) s->setLayerTransform(id, prop, v);
               else s->setProperty(id, -1, prop, v);
               return Commands::ok();
           }});
    R.add({"stagger", "Escalonar clips", "Animación",
           "Reparte varios clips en el tiempo: el primero se queda y cada siguiente empieza `step` segundos después (en el orden dado).",
           {clipsP(), P("step", "number", "segundos entre uno y otro", true)}, Mutating | Agent | Palette,
           [s](const QVariantMap& a) {
               const QVariantList ids = a.value("clips").toList();
               if (ids.size() < 2) return Commands::fail(QObject::tr("Elija al menos dos clips (⇧clic en la línea de tiempo)."));
               s->stagger(ids, us(a.value("step", 0.1)));
               return Commands::ok();
           }});

    // ── Motion Tools ────────────────────────────────────────────────
    const auto motion = [s](const QString& op) {
        return [s, op](const QVariantMap& a) { s->motionTool(op, a); return Commands::ok(); };
    };
    R.add({"motion_sequence", "Secuenciar capas", "Animación",
           "Reparte las capas en el tiempo: down = de arriba abajo, up = de abajo arriba, random = al azar, "
           "chain = cada una empieza donde acaba la anterior.",
           {clipsP(), P("action", "string", "orden", true, {"down", "up", "random", "chain"}),
            P("offset", "integer", "fotogramas entre grupos (5)"), P("step", "integer", "capas por grupo (1)")},
           Mutating | Agent, motion("sequence")});
    R.add({"motion_keys", "Operar sobre los keyframes", "Animación",
           "Sobre TODAS las claves de las capas: curva (linear, hold, ease, ease_in, ease_out, back, elastic, bounce), "
           "snap = al fotograma más cercano, clone / clone_reverse = copiar la animación a partir de 'at' (o del cabezal), "
           "bezier = ease con influencia 'in' y 'out' en %, cycle / pingpong / offset / continue = repetir la animación hasta el final de la capa.",
           {clipsP(), P("action", "string", "operación", true,
                        {"linear", "hold", "ease", "ease_in", "ease_out", "back", "elastic", "bounce", "snap", "clone", "clone_reverse", "bezier", "cycle", "pingpong", "offset", "continue"}),
            P("in", "number", "influencia de entrada, 1-100"), P("out", "number", "influencia de salida, 1-100"),
            P("at", "number", "segundos")},
           Mutating | Agent, motion("keys")});
    R.add({"motion_anchor", "Anclaje sin mover la capa", "Animación",
           "Mueve el pivote y compensa la posición. x,y en unidades del lienzo: -1 izquierda/arriba, 0 centro, 1 derecha/abajo.",
           {clipsP(), P("x", "number", "-1..1", true), P("y", "number", "-1..1", true)},
           Mutating | Agent, motion("anchor")});
    R.add({"motion_depth", "Profundidad y 3D", "Animación",
           "distribute = repartir en Z por orden de capas; toggle_3d = alternar capa 3D; reset_rotation = poner a cero la rotación.",
           {clipsP(), P("action", "string", "operación", true, {"distribute", "toggle_3d", "reset_rotation"}),
            P("step", "number", "paso en Z (200)")},
           Mutating | Agent, motion("depth")});

    // ── línea de tiempo ─────────────────────────────────────────────
    R.add({"add_media", "Añadir medio de la biblioteca", "Línea de tiempo",
           "Pone en la línea de tiempo un medio ya importado (source de media_library). Video: al final de la pista principal; imagen o precomposición: capa en el cabezal; audio: pista de música y voz. "
           "Con 'in' y 'out' (segundos) se recorta el trozo del medio que se usa.",
           {P("source", "integer", "id del medio", true),
            P("in", "number", "inicio del trozo, en segundos"),
            P("out", "number", "fin del trozo, en segundos")}, Mutating | Agent,
           [s](const QVariantMap& a) {
               const int src = a.value("source").toInt();
               // Con rango se recorta el medio; sin él, se añade entero.
               if (a.contains("in") && a.contains("out")) {
                   s->addSourceToTimelineRange(src, qlonglong(std::max(0.0, a.value("in").toDouble()) * 1e6),
                                               qlonglong(std::max(0.0, a.value("out").toDouble()) * 1e6));
               } else {
                   s->addSourceToTimeline(src);
               }
               return Commands::ok();
           }});
    R.add({"import_media", "Importar archivo", "Línea de tiempo", "Importa un archivo (ruta absoluta del Mac) y lo añade a la línea de tiempo.",
           {P("path", "string", "ruta absoluta", true)}, Mutating | Agent | FileAccess,
           [s](const QVariantMap& a) { s->importMedia(QUrl::fromLocalFile(a.value("path").toString())); return Commands::ok(); }});   // lee un archivo de una ruta arbitraria: la IA necesita permiso
    R.add({"move_clip", "Mover clip", "Línea de tiempo", "Mueve un clip a otro inicio (no se monta sobre sus vecinos).",
           {clipP(), P("start", "number", "segundos", true)}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->beginGesture(); s->moveClip(a.value("clip").toInt(), us(a.value("start"))); s->endGesture(true); return Commands::ok(); }});
    R.add({"trim_clip", "Recortar clip", "Línea de tiempo", "Mueve el inicio y/o el final de un clip (segundos en la línea de tiempo).",
           {clipP(), P("start", "number", "nuevo inicio"), P("end", "number", "nuevo final")}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               s->beginGesture();
               if (a.contains("start")) s->trimClip(id, true, us(a.value("start")));
               if (a.contains("end")) s->trimClip(id, false, us(a.value("end")));
               s->endGesture(true);
               return Commands::ok();
           }});
    R.add({"split_clip", "Dividir clip", "Línea de tiempo", "Corta el clip en un instante (por defecto, en el cabezal).",
           {clipP(), P("time", "number", "segundos")}, Mutating | Agent | Palette | NeedsClip,
           [s](const QVariantMap& a) { if (a.contains("time")) s->seek(us(a.value("time"))); s->split(a.value("clip").toInt()); return Commands::ok(); }});
    R.add({"delete_clip", "Eliminar clip", "Línea de tiempo", "Elimina un clip; close_gap = cerrar el hueco.",
           {clipP(), P("close_gap", "boolean", "cerrar el hueco")}, Mutating | Agent | Palette | NeedsClip,
           [s](const QVariantMap& a) { s->removeClip(a.value("clip").toInt(), a.value("close_gap").toBool()); return Commands::ok(); }});
    R.add({"duplicate_clip", "Duplicar clip", "Línea de tiempo", "Duplica el clip a continuación.",
           {clipP()}, Mutating | Agent | Palette | NeedsClip,
           [s](const QVariantMap& a) { s->duplicateClip(a.value("clip").toInt()); return Commands::ok(); }});
    R.add({"set_speed", "Velocidad del clip", "Línea de tiempo", "Velocidad de reproducción (0.25-4; 0.5 = cámara lenta).",
           {clipP(), P("speed", "number", "factor", true)}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->setClipSpeed(a.value("clip").toInt(), std::clamp(a.value("speed").toDouble(), 0.1, 8.0)); return Commands::ok(); }});
    R.add({"set_visible", "Mostrar u ocultar clip", "Línea de tiempo", "Oculta o muestra un clip sin borrarlo.",
           {clipP(), P("visible", "boolean", "visible", true)}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->setClipHidden(a.value("clip").toInt(), !a.value("visible").toBool()); return Commands::ok(); }});
    R.add({"set_fit", "Encuadre: ajustar o rellenar", "Línea de tiempo", "fill = rellena el lienzo (recorta), fit = cabe entero.",
           {clipP(), P("mode", "string", "modo", true, {"fit", "fill"})}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->setFitMode(a.value("clip").toInt(), a.value("mode").toString() == "fill" ? 1 : 0); return Commands::ok(); }});
    R.add({"set_transition", "Transición entre dos clips", "Línea de tiempo",
           "Pone una transición entre dos clips pegados de la misma pista (a termina donde empieza b).",
           {P("clip_a", "integer", "clip de la izquierda", true), P("clip_b", "integer", "clip de la derecha", true),
            P("type", "string", "transición (si no se indica: fade)", false, transitionIds()), P("duration", "number", "segundos (0.1-3)"),
            P("align", "string", "center = centrada en el corte (por defecto), end = al final de A", false, {"center", "end"})},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               int type = 1;                                   // por defecto, fundido
               for (const auto& t : kTransitions) if (a.value("type").toString() == QLatin1String(t.id)) type = t.type;
               const QString al = a.value("align").toString();
               s->setTransition(a.value("clip_a").toInt(), a.value("clip_b").toInt(), type, us(a.value("duration", 0.5)),
                                al == QLatin1String("end") ? 0 : al == QLatin1String("center") ? 1 : -1);
               return Commands::ok();
           }});

    R.add({"set_blend_mode", "Modo de fusión de la capa", "Efectos",
           "Cómo se mezcla la capa con lo de debajo, como en Photoshop/After Effects. multiply oscurece (sombras, texturas), "
           "screen aclara (luces, destellos, humo sobre negro), overlay y soft_light dan contraste y textura, add suma luz, difference invierte.",
           {clipP(), P("mode", "string", "modo", true, {"normal", "dissolve", "dancing_dissolve", "darken", "multiply", "color_burn",
                                                         "classic_color_burn", "linear_burn", "darker_color", "add", "lighten", "screen",
                                                         "color_dodge", "classic_color_dodge", "linear_dodge", "lighter_color", "overlay",
                                                         "soft_light", "hard_light", "linear_light", "vivid_light", "pin_light", "hard_mix",
                                                         "difference", "classic_difference", "exclusion", "subtract", "divide", "hue",
                                                         "saturation", "color", "luminosity"})},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               // Los 32 modos de After Effects, en el MISMO orden que el enum
               // BlendMode del núcleo (los números son el formato del
               // proyecto: cambiarlos rompería los proyectos guardados).
               static const QStringList ids{"normal", "add", "multiply", "screen", "darken", "lighten", "overlay", "hard_light",
                                            "soft_light", "color_dodge", "color_burn", "difference", "exclusion",
                                            "darker_color", "lighter_color", "linear_burn", "classic_color_burn", "classic_color_dodge",
                                            "linear_dodge", "linear_light", "vivid_light", "pin_light", "hard_mix", "classic_difference",
                                            "subtract", "divide", "dissolve", "dancing_dissolve", "hue", "saturation", "color", "luminosity"};
               const int m = ids.indexOf(a.value("mode").toString());
               if (m < 0) return Commands::fail(QStringLiteral("modo desconocido"));
               s->setBlendMode(a.value("clip").toInt(), m);
               return Commands::ok();
           }});

    R.add({"set_parent", "Seguir a otra capa", "Animación",
           "Emparentar (After Effects): la capa hereda movimiento, escala y giro de parent (otro clip). parent 0 la suelta. "
           "Ideal para que un texto o logo acompañe a una forma o a otro título que se mueve.",
           {clipP(), P("parent", "integer", "id del clip padre (0 = ninguno)", true)}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->setParentClip(a.value("clip").toInt(), a.value("parent").toInt()); return Commands::ok(); }});
    R.add({"set_motion_blur", "Desenfoque de movimiento", "Animación",
           "Activa o apaga la estela de movimiento de la capa (obturador 180°). Útil en entradas rápidas, latigazos y giros.",
           {clipP(), P("on", "boolean", "activado", true)}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->setMotionBlur(a.value("clip").toInt(), a.value("on").toBool()); return Commands::ok(); }});
    R.add({"set_anchor", "Punto de anclaje", "Animación",
           "Pivote del giro y la escala respecto al centro de la capa, en unidades del lienzo (-1..1; x -1 = medio lienzo a la izquierda, "
           "y 1 = medio lienzo abajo). Para girar desde la esquina superior izquierda de un contenido que llena el lienzo: x -1, y -1. No desplaza la capa.",
           {clipP(), P("x", "number", "-1..1"), P("y", "number", "-1..1")}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               if (a.contains("x")) s->setProperty(a.value("clip").toInt(), -1, "anchor_x", std::clamp(a.value("x").toDouble(), -1.0, 1.0));
               if (a.contains("y")) s->setProperty(a.value("clip").toInt(), -1, "anchor_y", std::clamp(a.value("y").toDouble(), -1.0, 1.0));
               return Commands::ok();
           }});

    R.add({"keep_ranges", "Dejar solo estos tramos (cortes)", "Línea de tiempo",
           "Cortes dinámicos: de un clip de video o audio deja SOLO los tramos indicados (segundos de la línea de tiempo) y cierra los huecos. "
           "Úsalo con transcribe_clip para quedarte con las mejores frases, quitar muletillas o repeticiones, o acortar a una duración. Un solo paso de deshacer.",
           {clipP(), P("ranges", "array", "[[inicio, fin], …] en segundos de la línea de tiempo, dentro del clip", true)}, Mutating | Agent,
           [s](const QVariantMap& a) {
               QVariantList us;
               for (const QVariant& v : a.value("ranges").toList()) {
                   const QVariantList r = v.toList();
                   if (r.size() >= 2) us << QVariant(QVariantList{r[0].toDouble() * kUs, r[1].toDouble() * kUs});
               }
               if (us.isEmpty()) return Commands::fail(QStringLiteral("ranges vacío"));
               // Validar contra el tramo REAL del clip: si nada cae dentro, decirlo
               // (con dónde está el clip) en vez de fingir que se hizo.
               const int id = a.value("clip").toInt();
               const QVariantMap c = s->findClip(id).value("clip").toMap();
               if (c.isEmpty()) return Commands::fail(QStringLiteral("No existe el clip %1 (tras cortar, los trozos tienen ids nuevos: mira project_after).").arg(id));
               const double cs = c.value("start").toDouble(), ce = cs + c.value("duration").toDouble();
               double kept = 0;
               for (const QVariant& v : us) { const QVariantList r = v.toList(); kept += std::max(0.0, std::min(ce, r[1].toDouble()) - std::max(cs, r[0].toDouble())); }
               if (kept < 40'000)
                   return Commands::fail(QStringLiteral("Ningún tramo cae dentro del clip %1, que va de %2 s a %3 s de la línea de tiempo. Los tramos son tiempos de la LÍNEA DE TIEMPO dentro de ESE clip; "
                                                        "si el video ya está cortado en varios trozos, cada trozo es otro clip (src_in/src_out dicen qué parte del archivo muestra).")
                                             .arg(id).arg(cs / kUs, 0, 'f', 2).arg(ce / kUs, 0, 'f', 2));
               s->keepRanges(id, us);
               return Commands::ok({{"kept_seconds", std::round(kept / kUs * 100) / 100},
                                    {"note", QStringLiteral("Hecho. El clip quedó en varios trozos (ids nuevos) y lo que venía detrás se corrió para cerrar los huecos: mira project_after.")}});
           }});
    R.add({"remove_silences", "Quitar silencios", "Línea de tiempo",
           "Quita las pausas sin voz de un clip de video o audio (jump cut) y cierra los huecos. min_silence: pausas más largas que esto (s, por defecto 0.35); "
           "padding: margen que se deja alrededor de la voz (s, por defecto 0.12).",
           {clipP(), P("min_silence", "number", "segundos"), P("padding", "number", "segundos")}, Mutating | Agent | Palette | NeedsClip,
           [s](const QVariantMap& a) {
               s->removeSilences(a.value("clip").toInt(), a.value("min_silence", 0.35).toDouble(), a.value("padding", 0.12).toDouble());
               return Commands::ok();
           }});
    R.add({"lock_track", "Bloquear o desbloquear una pista", "Línea de tiempo",
           "Una pista bloqueada no se mueve cuando otra cierra un hueco (borrar con cierre, cambiar velocidad). track: índice 0 = V1 (o A1 con audio=true).",
           {P("track", "integer", "pista", true), P("audio", "boolean", "pista de audio"), P("locked", "boolean", "bloqueada", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) { s->setTrackLocked(a.value("track").toInt(), a.value("audio").toBool(), a.value("locked").toBool()); return Commands::ok(); }});

    R.add({"duck_track", "Marcar una pista como música que cede", "Audio",
           "Con el ducking activado, la pista marcada como «cede» baja cuando hay voz (sidechain): la música se aparta y deja sitio a la locución. "
           "Si no se marca ninguna pista, el ducking funciona como hasta ahora (la música importada cede y el audio de los videos es la voz). "
           "track: índice 0 = V1 (o A1 con audio=true).",
           {P("track", "integer", "pista", true), P("audio", "boolean", "pista de audio"), P("ducked", "boolean", "cede ante la voz", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) { s->setTrackDucked(a.value("track").toInt(), a.value("audio").toBool(), a.value("ducked").toBool()); return Commands::ok(); }});

    R.add({"set_layer_transition", "Entrada o salida de la capa", "Animación",
           "La capa entera (la pista V) entra al empezar su primer clip y sale al terminar el último, por encima de los cortes entre sus clips. "
           "track: índice 0 = V1. which: in (entrada) u out (salida). type: none, fade, slide_left, slide_right, slide_up, slide_down (el lado por el que entra o sale) o zoom.",
           {P("track", "integer", "capa (0 = V1)", true), P("which", "string", "entrada o salida", true, {"in", "out"}),
            P("type", "string", "transición", true, {"none", "fade", "slide_left", "slide_right", "slide_up", "slide_down", "zoom"}),
            P("seconds", "number", "duración en segundos (0,05 a 10; por defecto 0,5)")},
           Mutating | Agent | Palette,
           [s](const QVariantMap& a) {
               static const QStringList kTypes = {"none", "fade", "slide_left", "slide_right", "slide_up", "slide_down", "zoom"};
               const int type = kTypes.indexOf(a.value("type").toString());
               if (type < 0) return Commands::fail(QObject::tr("Transición desconocida: %1").arg(a.value("type").toString()));
               s->setLayerTransition(a.value("track").toInt(), a.value("which").toString() != QLatin1String("out"), type,
                                     a.value("seconds", 0.5).toDouble());
               return Commands::ok();
           }});

    R.add({"set_track_matte", "Usar la capa de arriba como máscara", "Línea de tiempo",
           "Mate de seguimiento (After Effects): el clip solo se ve donde la capa de ARRIBA (o matte_clip) tiene forma (alpha) o luz (luma). "
           "El mate se oculta solo y conserva su animación. Ej.: video dentro de las letras de un título; revelar con una forma que se dibuja. mode none lo quita.",
           {clipP(), P("mode", "string", "modo", true, {"none", "alpha", "alpha_inverted", "luma", "luma_inverted"}),
            P("matte_clip", "integer", "clip que hace de mate (por defecto, el de la pista de arriba)")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const QString m = a.value("mode").toString();
               const int mode = m == "alpha" ? 1 : m == "alpha_inverted" ? 2 : m == "luma" ? 3 : m == "luma_inverted" ? 4 : 0;
               s->setTrackMatte(a.value("clip").toInt(), mode, a.value("matte_clip").toInt());
               return Commands::ok();
           }});

    // ── efectos ─────────────────────────────────────────────────────
    R.add({"add_effect", "Añadir efecto", "Efectos", "Añade un efecto del catálogo al final de la cadena del clip.",
           {clipP(), P("effect", "string", "nombre del efecto (catálogo)", true)}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               if (!s->effectNames().contains(a.value("effect").toString())) return Commands::fail(QObject::tr("No existe el efecto «%1».").arg(a.value("effect").toString()));
               s->addEffect(a.value("clip").toInt(), a.value("effect").toString());
               return Commands::ok();
           }});
    R.add({"remove_effect", "Quitar efecto", "Efectos", "Quita el efecto n.º index (0 = el primero) de la cadena.",
           {clipP(), P("index", "integer", "posición", true)}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) { s->removeEffect(a.value("clip").toInt(), a.value("index").toInt()); return Commands::ok(); }});
    R.add({"set_effect_param", "Parámetro de efecto", "Efectos",
           "Cambia un parámetro del efecto n.º index (nombres y rangos con get_clip). Con time, pone una clave en ese instante.",
           {clipP(), P("index", "integer", "posición del efecto", true), P("param", "string", "nombre del parámetro", true),
            P("value", "number", "valor (unidades del motor)", true), P("time", "number", "segundos (opcional, para animarlo)")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const int id = a.value("clip").toInt(), fx = a.value("index").toInt();
               if (a.contains("time")) s->setKeyAt(id, fx, a.value("param").toString(), us(a.value("time")), a.value("value").toDouble(), 2);
               else s->setProperty(id, fx, a.value("param").toString(), a.value("value").toDouble());
               return Commands::ok();
           }});

    // ── etalonaje y audio del clip ───────────────────────────────────
    R.add({"grade_stack", "Preparar etalonaje", "Efectos",
           "Crea en el clip las herramientas de etalonaje que falten (ruedas de color, curvas y LUT) en un solo paso de deshacer; "
           "no duplica las que ya existan. Es lo que hace la pestaña Color al entrar.",
           {clipP()}, Mutating | Agent | Palette | NeedsClip,
           [s](const QVariantMap& a) {
               s->ensureColorGrade(a.value("clip").toInt());
               return Commands::ok();
           }});
    R.add({"set_audio", "Mezcla de audio del clip", "Audio",
           "Fija una propiedad de audio del clip (si ya está animada, escribe la clave en el cabezal; con time, en ese instante). "
           "Unidades del motor: volume 0..2 (1 = sin cambio), eq_low/eq_mid/eq_high en dB (−15..15), pitch en semitonos (−12..12), "
           "reverb_room y reverb_wet 0..1, gate_amount 0..1, fade_in y fade_out en milisegundos (0..5000), "
           "duck_attack (1..500 ms) y duck_release (20..3000 ms) para la envolvente del sidechain del clip. "
           "La reverb y la puerta solo suenan si sus interruptores están activos (set_audio_flags).",
           {clipP(), P("property", "string", "propiedad", true,
                       {"volume", "eq_low", "eq_mid", "eq_high", "pitch", "reverb_room", "reverb_wet", "gate_amount", "fade_in", "fade_out", "duck_attack", "duck_release"}),
            P("value", "number", "valor (unidades del motor)", true), P("time", "number", "segundos (opcional, para animarlo)")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               const QString prop = a.value("property").toString();
               const double v = a.value("value").toDouble();
               if (a.contains("time")) s->setKeyAt(id, -1, prop, us(a.value("time")), v, 2);
               else s->setProperty(id, -1, prop, v);
               return Commands::ok();
           }});
    R.add({"set_audio_flags", "Interruptores de audio del clip", "Audio",
           "Activa o desactiva el silencio, la reverb, la puerta de ruido y el sidechain del clip (solo se cambian los que se envíen). "
           "Los valores ya ajustados (sala, mezcla, cantidad, ataque/relajación) se conservan al apagar.",
           {clipP(), P("mute", "boolean", "silenciar el audio"), P("reverb", "boolean", "activar la reverb"), P("gate", "boolean", "activar la puerta de ruido"),
            P("duck_role", "string", "rol en el ducking: track (según pista), voice (manda), music (cede)", false, {"track", "voice", "music"}),
            P("sidechain_clip", "integer", "ID del clip de voz ante el que cede (0 = cualquier voz)")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (a.contains("mute")) s->setClipMuted(id, a.value("mute").toBool());
               if (a.contains("reverb") || a.contains("gate")) {
                   const QVariantMap c = s->findClip(id).value("clip").toMap();
                   const bool reverb = a.contains("reverb") ? a.value("reverb").toBool() : c.value("reverbOn").toBool();
                   const bool gate = a.contains("gate") ? a.value("gate").toBool() : c.value("gateOn").toBool();
                   s->setClipAudioFlags(id, reverb, gate);
               }
               if (a.contains("duck_role") || a.contains("sidechain_clip")) {
                   const QVariantMap c = s->findClip(id).value("clip").toMap();
                   int role = c.value("duckRole", 0).toInt();
                   if (a.contains("duck_role")) {
                       const QString r = a.value("duck_role").toString();
                       role = (r == QLatin1String("voice")) ? 1 : (r == QLatin1String("music")) ? 2 : 0;
                   }
                   const int src = a.contains("sidechain_clip") ? a.value("sidechain_clip").toInt() : c.value("sidechainSource", 0).toInt();
                   s->setClipSidechain(id, role, src);
               }
               return Commands::ok();
           }});

    R.add({"set_expression", "Expresión en una propiedad", "Animación",
           "Expresión JavaScript estilo After Effects en pos_x, pos_y, scale, rotation u opacity (se evalúa en cada fotograma, sin hornear claves). "
           "Variables: value (valor actual: posición en px desde el centro, giro en grados, escala y opacidad en %, escala 100 = la que ya tiene), "
           "time (s desde el inicio del clip), dur. Funciones: wiggle(frec, amp), linear(t,t0,t1,v0,v1), ease, easeIn, easeOut, clamp, random, noise, Math.*. "
           "La última línea es el resultado. Ej.: \"wiggle(3, 15)\", \"value + Math.sin(time*2*Math.PI)*40\", \"ease(time, 0, 0.6, 0, 100)\" (opacidad). "
           "expression vacía = quitarla.",
           {clipP(), P("property", "string", "propiedad", true, {"pos_x", "pos_y", "scale", "rotation", "opacity"}), P("expression", "string", "código (vacío = quitar)", true)},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               const QVariantMap c = s->findClip(id).value("clip").toMap();
               if (c.isEmpty()) return Commands::fail(QStringLiteral("No existe el clip %1.").arg(id));
               const QString prop = a.value("property").toString(), code = a.value("expression").toString().trimmed();
               if (!code.isEmpty()) if (const QString err = s->checkExpression(code); !err.isEmpty())
                   return Commands::fail(QStringLiteral("La expresión no compila: %1").arg(err));
               QVariantList list;
               for (const QVariant& v : c.value("behaviors").toList()) {
                   const QVariantMap b = v.toMap();
                   if (b.value("type").toString() == QLatin1String("expression") && b.value("target").toString() == prop) continue;
                   list << b;
               }
               if (!code.isEmpty()) list << QVariantMap{{"type", "expression"}, {"target", prop}, {"expr", code}, {"enabled", true}};
               s->setBehaviors(id, list);
               return Commands::ok();
           }});

    // ── etalonaje ───────────────────────────────────────────────────
    // Índice del efecto `name` en el clip; si no lo tiene, lo añade al final.
    auto ensureFx = [s](int clipId, const QString& name) -> int {
        const QVariantList fx = s->findClip(clipId).value("clip").toMap().value("fx").toList();
        for (int i = 0; i < fx.size(); ++i) if (fx[i].toMap().value("name").toString() == name) return i;
        s->addEffect(clipId, name);
        return int(fx.size());
    };
    R.add({"set_color_wheels", "Ruedas de color", "Color",
           "Etalonaje primario con ruedas (añade el efecto si falta). Cada rueda: r, g, b (−1..1, desplazamiento de color; usa valores pequeños, 0.02-0.15) "
           "e y (brillo de ese rango, −1..1). lift = sombras, gamma = medios, gain = luces; saturation 0-2 (1 = neutra). "
           "Para quitar una dominante, empuja en sentido contrario (p. ej. dominante azul en sombras → lift con b negativo y r positivo).",
           {clipP(), P("lift", "object", "{r,g,b,y}"), P("gamma", "object", "{r,g,b,y}"), P("gain", "object", "{r,g,b,y}"),
            P("saturation", "number", "0-2")}, Mutating | Agent | NeedsClip,
           [s, ensureFx](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (s->findClip(id).value("clip").toMap().isEmpty()) return Commands::fail(QStringLiteral("No existe el clip %1.").arg(id));
               const int fx = ensureFx(id, QStringLiteral("color_wheels"));
               s->beginGesture();                                 // todo en un paso de deshacer
               for (const char* w : {"lift", "gamma", "gain"}) {
                   const QVariantMap m = a.value(QString::fromLatin1(w)).toMap();
                   for (const char* k : {"r", "g", "b", "y"})
                       if (m.contains(QString::fromLatin1(k)))
                           s->setProperty(id, fx, QStringLiteral("%1_%2").arg(QString::fromLatin1(w), QString::fromLatin1(k)), std::clamp(m.value(QString::fromLatin1(k)).toDouble(), -1.0, 1.0));
               }
               if (a.contains("saturation")) s->setProperty(id, fx, QStringLiteral("saturation"), std::clamp(a.value("saturation").toDouble(), 0.0, 2.0));
               s->endGesture(true);
               return Commands::ok({{"effect_index", fx}});
           }});
    // Color Match: mide dos planos y escribe las ruedas que igualan el primero al segundo.
    // La matemática (núcleo puro, con prueba) vive en core/media/color_match.*.
    R.add({"color_match", "Igualar color (Color Match)", "Color",
           "Iguala el color del clip al de otro clip (reference). Mide el fotograma de cada uno en su centro "
           "(sombras, medios y luces de cada canal + saturación) y escribe las ruedas de color (lift, gamma, gain y saturación) "
           "que llevan el primero hacia el segundo; luego puedes afinarlas con set_color_wheels. strength 0-1 (1 = igualar del todo, 0,5 = a medias). "
           "time / reference_time (s) miden otro instante. Cada instante debe verse sin otras capas encima: se mide el visor. "
           "Sustituye las ruedas que el clip ya tuviera. Devuelve lo medido y lo aplicado; un solo paso de deshacer.",
           {clipP(), P("reference", "integer", "id del clip cuyo color se copia", true), P("strength", "number", "0-1 (1)"),
            P("time", "number", "segundos: instante a medir en el clip (omitir = su centro)"),
            P("reference_time", "number", "segundos: instante a medir en la referencia (omitir = su centro)"),
            P("timeout", "number", "segundos de espera máxima (30)")},
           Mutating | Agent | NeedsClip,
           [s, ensureFx](const QVariantMap& a) {
               using media::ColorMatch;
               using media::ColorStats;
               const int id = a.value("clip").toInt(), refId = a.value("reference").toInt();
               if (id == refId) return Commands::fail(QStringLiteral("La referencia tiene que ser otro clip."));
               const QVariantMap tc = s->findClip(id).value("clip").toMap();
               const QVariantMap rc = s->findClip(refId).value("clip").toMap();
               if (tc.isEmpty()) return Commands::fail(QStringLiteral("No existe el clip %1.").arg(id));
               if (rc.isEmpty()) return Commands::fail(QStringLiteral("No existe el clip de referencia %1.").arg(refId));
               auto centre = [](const QVariantMap& c) { return (c.value("start").toDouble() + c.value("duration").toDouble() / 2.0) / 1e6; };
               const double tTarget = a.contains("time") ? a.value("time").toDouble() : centre(tc);
               const double tRef = a.contains("reference_time") ? a.value("reference_time").toDouble() : centre(rc);
               const double strength = std::clamp(a.value("strength", 1.0).toDouble(), 0.0, 1.0);
               const int ms = std::clamp(a.value("timeout", 30).toInt(), 5, 120) * 1000;
               auto r3 = [](double v) { return std::round(v * 1000.0) / 1000.0; };
               auto toStats = [](const QVariantMap& m) {
                   ColorStats cs;
                   if (!m.contains(QStringLiteral("r_p50"))) return cs;     // fotograma vacío: nada que medir
                   static const char* const kCh[3] = {"r", "g", "b"};
                   for (int c = 0; c < 3; ++c) {
                       const QString k = QString::fromLatin1(kCh[c]);
                       cs.ch[c] = {m.value(k + QStringLiteral("_p05")).toDouble(), m.value(k + QStringLiteral("_p50")).toDouble(),
                                   m.value(k + QStringLiteral("_p95")).toDouble()};
                   }
                   cs.saturation = m.value(QStringLiteral("mean_saturation")).toDouble();
                   cs.valid = true;
                   return cs;
               };

               const int fx = ensureFx(id, QStringLiteral("color_wheels"));
               s->beginGesture();                                 // todo en un paso de deshacer
               // El clip se mide SIN sus ruedas: si no, la corrección se sumaría a la anterior.
               const char* const kProps[] = {"lift_r", "lift_g", "lift_b", "lift_y", "gamma_r", "gamma_g", "gamma_b", "gamma_y",
                                             "gain_r", "gain_g", "gain_b", "gain_y"};
               for (const char* p : kProps) s->setProperty(id, fx, QString::fromLatin1(p), 0.0);
               s->setProperty(id, fx, QStringLiteral("saturation"), 1.0);

               const QVariantList both = measureScopes(*s, {tRef, tTarget}, ms);
               if (both.size() < 2) {
                   s->endGesture(false);
                   return Commands::fail(QStringLiteral("No llegaron las mediciones a tiempo (%1 s).").arg(ms / 1000));
               }
               const ColorStats refStats = toStats(both[0].toMap()), tgtStats = toStats(both[1].toMap());
               if (!refStats.valid || !tgtStats.valid) {
                   s->endGesture(false);
                   return Commands::fail(QStringLiteral("El fotograma de %1 está vacío (¿no hay imagen en ese instante?).")
                                             .arg(refStats.valid ? QStringLiteral("el clip") : QStringLiteral("la referencia")));
               }
               const ColorMatch m = media::matchColor(tgtStats, refStats, strength);
               const struct { const char* name; const media::WheelValues* w; } wheels[] = {{"lift", &m.lift}, {"gamma", &m.gamma}, {"gain", &m.gain}};
               QVariantMap applied;
               for (const auto& wh : wheels) {
                   const QString n = QString::fromLatin1(wh.name);
                   s->setProperty(id, fx, n + QStringLiteral("_r"), wh.w->r);
                   s->setProperty(id, fx, n + QStringLiteral("_g"), wh.w->g);
                   s->setProperty(id, fx, n + QStringLiteral("_b"), wh.w->b);
                   s->setProperty(id, fx, n + QStringLiteral("_y"), wh.w->y);
                   applied[n] = QVariantMap{{"r", r3(wh.w->r)}, {"g", r3(wh.w->g)}, {"b", r3(wh.w->b)}, {"y", r3(wh.w->y)}};
               }
               // Segunda pasada: la saturación se mide con las ruedas ya puestas.
               double sat = 1.0;
               QString satNote;
               const QVariantList again = measureScopes(*s, {tTarget}, ms);
               const ColorStats after = again.isEmpty() ? ColorStats{} : toStats(again.first().toMap());
               if (after.valid) sat = media::saturationAfterWheels(tgtStats.saturation, after.saturation, refStats.saturation, strength);
               else satNote = QStringLiteral("La saturación no se pudo medir tras corregir: queda neutra.");
               s->setProperty(id, fx, QStringLiteral("saturation"), sat);
               s->endGesture(true);
               applied[QStringLiteral("saturation")] = r3(sat);

               QVariantMap out{{"effect_index", fx}, {"strength", r3(strength)}, {"applied", applied},
                               {"clip_levels", QVariantMap{{"r", QVariantList{r3(tgtStats.ch[0].low), r3(tgtStats.ch[0].mid), r3(tgtStats.ch[0].high)}},
                                                           {"g", QVariantList{r3(tgtStats.ch[1].low), r3(tgtStats.ch[1].mid), r3(tgtStats.ch[1].high)}},
                                                           {"b", QVariantList{r3(tgtStats.ch[2].low), r3(tgtStats.ch[2].mid), r3(tgtStats.ch[2].high)}}}},
                               {"reference_levels", QVariantMap{{"r", QVariantList{r3(refStats.ch[0].low), r3(refStats.ch[0].mid), r3(refStats.ch[0].high)}},
                                                                {"g", QVariantList{r3(refStats.ch[1].low), r3(refStats.ch[1].mid), r3(refStats.ch[1].high)}},
                                                                {"b", QVariantList{r3(refStats.ch[2].low), r3(refStats.ch[2].mid), r3(refStats.ch[2].high)}}}},
                               {"levels_order", QStringLiteral("[sombras p5, medios p50, luces p95] por canal, 0-1")}};
               QStringList notes;
               if (m.flatChannel) notes << QStringLiteral("Algún canal del clip es casi plano (p. ej. negro puro): ese canal no se corrigió.");
               if (!satNote.isEmpty()) notes << satNote;
               if (!notes.isEmpty()) out[QStringLiteral("note")] = notes.join(QLatin1Char(' '));
               return Commands::ok(out);
           }});
    R.add({"set_curve", "Curva de color", "Color",
           "Curva de tono (añade el efecto «curves» si falta). channel: master, red, green o blue. points: [[x,y],…] de 0 a 1, de 2 a 8 puntos "
           "(con [0,0] y [1,1] = neutra; contraste suave en S: [[0,0],[0.25,0.2],[0.75,0.8],[1,1]]).",
           {clipP(), P("channel", "string", "canal", false, {"master", "red", "green", "blue"}), P("points", "array", "[[x,y],…]", true)}, Mutating | Agent | NeedsClip,
           [s, ensureFx](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (s->findClip(id).value("clip").toMap().isEmpty()) return Commands::fail(QStringLiteral("No existe el clip %1.").arg(id));
               const QVariantList pts = a.value("points").toList();
               if (pts.size() < 2) return Commands::fail(QStringLiteral("points necesita al menos 2 puntos [x,y]."));
               const QString ch = a.value("channel", QStringLiteral("master")).toString();
               const int chi = ch == QLatin1String("red") ? 1 : ch == QLatin1String("green") ? 2 : ch == QLatin1String("blue") ? 3 : 0;
               const int fx = ensureFx(id, QStringLiteral("curves"));
               s->setCurvePoints(id, fx, chi, pts);
               return Commands::ok({{"effect_index", fx}});
           }});
    R.add({"load_lut", "Cargar una LUT", "Color",
           "Aplica una LUT de color desde un archivo .cube (o una tira Hald 512×512) al clip (añade el efecto «lut» si falta). intensity 0-1.",
           {clipP(), P("path", "string", "ruta del archivo", true), P("intensity", "number", "0-1")}, Mutating | Agent | NeedsClip | FileAccess,
           [s, ensureFx](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               const QString path = a.value("path").toString();
               if (!QFileInfo::exists(path)) return Commands::fail(QStringLiteral("No existe el archivo %1.").arg(path));
               const int fx = ensureFx(id, QStringLiteral("lut"));
               s->loadLut(id, fx, QUrl::fromLocalFile(path));
               if (a.contains("intensity")) s->setProperty(id, fx, QStringLiteral("intensity"), std::clamp(a.value("intensity").toDouble(), 0.0, 1.0));
               return Commands::ok({{"effect_index", fx}});
           }});   // lee un archivo de una ruta arbitraria: la IA necesita permiso
    R.add({"set_language", "Idioma de la interfaz", "Interfaz",
           "Cambia el idioma de la interfaz: system (el del sistema), es o en. Se aplica al reiniciar.",
           {P("language", "string", "idioma", true, {"system", "es", "en"})},
           Mutating | Agent,
           [](const QVariantMap& a) {
               const QString lang = a.value("language").toString();
               if (lang != QLatin1String("system") && lang != QLatin1String("es") && lang != QLatin1String("en"))
                   return Commands::fail(QStringLiteral("idioma desconocido: %1 (usa system, es o en)").arg(lang));
               QSettings().setValue(QStringLiteral("ui/language"), lang);
               return Commands::ok({{"language", lang},
                                    {"note", QStringLiteral("Se aplica al reiniciar la aplicación.")}});
           }});

    R.add({"remove_media", "Quitar un medio de la biblioteca", "Medios",
           "Quita un medio (un video, un audio o una imagen) de la biblioteca del proyecto. El archivo del disco NO se borra. "
           "Si el medio está en uso en la línea de tiempo, no se quita: hay que quitar antes sus clips.",
           {P("media", "integer", "id del medio (lo da la lista de medios)", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               const int id = a.value("media").toInt();
               if (id <= 0) return Commands::fail(QObject::tr("Falta el id del medio."));
               s->removeMedia(id);
               return Commands::ok();
           }});

    R.add({"delete_media_file", "Borrar el archivo de un medio del disco", "Medios",
           "Borra el ARCHIVO de un medio del disco y lo quita de la biblioteca. No se puede deshacer: úsala solo con archivos "
           "que de verdad quieras perder (una copia de trabajo, un render que ya no vale).",
           {P("media", "integer", "id del medio (lo da la lista de medios)", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               const int id = a.value("media").toInt();
               if (id <= 0) return Commands::fail(QObject::tr("Falta el id del medio."));
               s->deleteMediaFile(id);
               return Commands::ok();
           }});

    R.add({"set_layer_3d", "Capa 3D", "Animación",
           "Convierte una capa en 3D (o la deja en 2D). Una capa 3D tiene PROFUNDIDAD, PROYECCIÓN PERSPECTIVA y SOMBREADO 3D: se ordena con las demás capas 3D "
           "por su distancia real a la cámara (las más lejos, detrás), se proyecta en perspectiva real y puede recibir la luz 3D de la composición (accept_lights). "
           "Sus propiedades 3D (pos_z, rot_x, rot_y, rot_z, anchor_z) se cambian con set_transform.",
           {clipP(), P("enabled", "boolean", "3D (true) o 2D (false)", true),
            P("accept_lights", "boolean", "recibir la luz 3D de la composición (por defecto true)")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               s->beginGesture();
               s->setLayer3D(id, a.value("enabled").toBool());
               if (a.contains("accept_lights")) s->setLayerAcceptLights(id, a.value("accept_lights").toBool());
               s->endGesture(true);
               return Commands::ok();
           }});

    R.add({"add_camera", "Añadir capa de cámara", "Animación",
           "Crea una CAPA DE CÁMARA (la cámara de After Effects como capa): se anima, se emparenta (set_parent) y entra en una precomposición como las demás. "
           "Sin valores se hace cargo de la vista justo tras crearla (queda activa desde su inicio). Después se anima y se ajusta con set_camera, que edita la "
           "cámara activa de la composición abierta. Si el proyecto ya tenía la cámara de la línea de tiempo, la capa de cámara manda donde cubre el tramo.",
           {P("start", "number", "inicio en segundos (por defecto 0)"),
            P("duration", "number", "segundos que dura (por defecto toda la duración fija de la composición, o 5 s)"),
            P("pos_x", "number", "posición X en píxeles (0 = centro)"), P("pos_y", "number", "posición Y en píxeles (positivo = arriba)"),
            P("pos_z", "number", "posición Z en píxeles (por defecto −1000)"),
            P("poi_x", "number", "punto de interés X en píxeles"), P("poi_y", "number", "punto de interés Y en píxeles"),
            P("poi_z", "number", "punto de interés Z en píxeles"),
            P("rot_x", "number", "orientación X en grados"), P("rot_y", "number", "orientación Y en grados"), P("rot_z", "number", "orientación Z (alabeo) en grados"),
            P("fov", "number", "campo de visión vertical en grados (5..160, por defecto 50)"),
            P("dof", "boolean", "profundidad de campo activada"),
            P("dof_focus", "number", "distancia de foco en píxeles desde la cámara (por defecto 1000)"),
            P("dof_aperture", "number", "apertura en píxeles (por defecto 25)"),
            P("dof_blur", "number", "nivel del desenfoque en % (por defecto 100)"),
            P("iris_sides", "number", "forma del iris: 0 = disco, 3..10 = polígono"),
            P("iris_rotation", "number", "giro del iris en grados")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               QVariantMap o;
               if (a.contains("start")) o["startUs"] = qlonglong(us(a.value("start")));
               if (a.contains("duration")) o["durationUs"] = qlonglong(us(a.value("duration")));
               for (const char* k : {"pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z", "rot_x", "rot_y", "rot_z", "fov",
                                     "dof_focus", "dof_aperture", "dof_blur", "iris_rotation", "dof", "iris_sides"})
                   if (a.contains(QString::fromLatin1(k))) o[QString::fromLatin1(k)] = a.value(QString::fromLatin1(k));
               s->addCamera(o);
               return Commands::ok({{"note", "El id de la capa de cámara nueva aparece en created_clips y en el estado del proyecto."}});
           }});

    R.add({"set_camera", "Cámara 3D de la composición", "Animación",
           "Configura la cámara 3D ACTIVA (posición, punto de interés, orientación y campo de visión): si el proyecto tiene CAPAS DE CÁMARA edita la capa de cámara "
           "más alta (la que cubre el cabezal a ser posible) y si no, la cámara de la línea de tiempo de las versiones anteriores. "
           "Si el punto de interés es distinto de la posición, la cámara mira hacia él; si coinciden, manda la orientación (rot_x, rot_y, rot_z).",
           {P("enabled", "boolean", "activar o desactivar la cámara 3D"),
            P("pos_x", "number", "posición X en píxeles (0 = centro)"),
            P("pos_y", "number", "posición Y en píxeles (0 = centro, positivo = arriba)"),
            P("pos_z", "number", "posición Z en píxeles (por defecto −1000)"),
            P("poi_x", "number", "punto de interés X en píxeles"),
            P("poi_y", "number", "punto de interés Y en píxeles"),
            P("poi_z", "number", "punto de interés Z en píxeles"),
            P("rot_x", "number", "orientación X en grados"),
            P("rot_y", "number", "orientación Y en grados"),
            P("rot_z", "number", "orientación Z (alabeo) en grados"),
            P("fov", "number", "campo de visión vertical en grados (5..160, por defecto 50)"),
            P("dof", "boolean", "profundidad de campo: las capas 3D se desenfocan según su distancia al plano de foco"),
            P("dof_focus", "number", "distancia de foco en píxeles desde la cámara (por defecto 1000)"),
            P("dof_aperture", "number", "apertura en píxeles (0..2000, por defecto 25): más apertura, más desenfoque"),
            P("dof_blur", "number", "nivel del desenfoque en % (0..1000, por defecto 100)"),
            P("iris_sides", "number", "forma del iris: 0 = disco, 3..10 = polígono (bokeh hexagonal con 6)"),
            P("iris_rotation", "number", "giro del iris en grados")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->beginGesture();
               if (a.contains("enabled")) s->setCameraEnabled(a.value("enabled").toBool());
               if (a.contains("dof") || a.contains("iris_sides")) {
                   const QVariantMap cam = s->composition().value("camera").toMap();
                   const bool dof = a.contains("dof") ? a.value("dof").toBool() : cam.value("dof").toBool();
                   const int sides = a.contains("iris_sides") ? a.value("iris_sides").toInt() : cam.value("iris_sides").toInt();
                   s->setCameraDof(dof, sides);
               }
               for (const char* k : {"pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z", "rot_x", "rot_y", "rot_z", "fov",
                                     "dof_focus", "dof_aperture", "dof_blur", "iris_rotation"}) {
                   const QString key = QString::fromLatin1(k);
                   if (a.contains(key)) s->setCameraProperty(key, a.value(key).toDouble());
               }
               s->endGesture(true);
               return Commands::ok();
           }});

    R.add({"set_light", "Luz 3D de la composición", "Animación",
           "Configura la luz puntual 3D de la composición (posición X/Y/Z, intensidad difusa, luz ambiental, brillo especular y dureza del reflejo). "
           "Ilumina las capas 3D con sombreado Lambertiano + especular Blinn-Phong según el ángulo de su superficie respecto a la luz y la cámara.",
           {P("enabled", "boolean", "activar o desactivar la luz 3D"),
            P("pos_x", "number", "posición X de la luz en píxeles (por defecto −400)"),
            P("pos_y", "number", "posición Y de la luz en píxeles (por defecto 300, positivo = arriba)"),
            P("pos_z", "number", "posición Z de la luz en píxeles (por defecto −900, delante del plano Z=0)"),
            P("intensity", "number", "intensidad difusa (0..3, por defecto 1.0)"),
            P("ambient", "number", "luz ambiental mínima (0..1, por defecto 0.35)"),
            P("specular", "number", "brillo especular Blinn-Phong (0..2, por defecto 0.25)"),
            P("shininess", "number", "dureza del reflejo especular (2..128, por defecto 24)")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->beginGesture();
               if (a.contains("enabled")) s->setLightEnabled(a.value("enabled").toBool());
               for (const char* k : {"pos_x", "pos_y", "pos_z", "intensity", "ambient", "specular", "shininess"}) {
                   const QString key = QString::fromLatin1(k);
                   if (a.contains(key)) s->setLightProperty(key, a.value(key).toDouble());
               }
               s->endGesture(true);
               return Commands::ok();
           }});

    R.add({"set_posterize_time", "Posterize Time (cuantizar el tiempo)", "Animación",
           "Cuantiza el tiempo del clip: la imagen solo cambia las veces por segundo que se indiquen (0 = apagado). "
           "Es el efecto «Posterize Time» de After Effects: no necesita historial de fotogramas, porque lo que se cuantiza "
           "es el instante que se le pide a la fuente (12 fps da el aspecto de una película rodada a 12).",
           {clipP(), P("fps", "number", "cuántos fotogramas por segundo (0 = apagado)", true)},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               const double fps = a.value("fps").toDouble();
               if (fps < 0 || fps > 240) return Commands::fail(QObject::tr("Los fps van de 0 a 240."));
               s->setPosterizeFps(a.value("clip").toInt(), fps);
               return Commands::ok();
           }});

    R.add({"set_ducking", "Ducking de la música", "Audio",
           "Baja automáticamente la música cuando hay voz, como el «ducking» de una radio: la voz manda y la música cede. "
           "amount es cuánto baja (0 = nada, 1 = silencio); sin amount se conserva el actual. Es un ajuste del proyecto: "
           "lo usan el visor y la exportación, así que el archivo suena igual que lo que se oye.",
           {P("on", "boolean", "activado"), P("amount", "number", "0-1 (cuánto baja)")},
           Agent,
           [s](const QVariantMap& a) {
               const double amount = a.contains("amount") ? a.value("amount").toDouble() : s->duckingAmount();
               if (amount < 0.0 || amount > 1.0) return Commands::fail(QStringLiteral("amount debe estar entre 0 y 1."));
               s->setDucking(a.value("on").toBool(), amount);
               return Commands::ok({{"ducking", s->ducking()}, {"duckingAmount", s->duckingAmount()}});
           }});
    R.add({"set_subtitle_style", "Estilo de los subtítulos", "Títulos",
           "Cambia el estilo que comparten los subtítulos: el tamaño, la alineación, el ancho de línea (caracteres por "
           "línea), el número máximo de líneas, la velocidad de lectura (caracteres por segundo, para avisar de un "
           "subtítulo demasiado rápido) y la animación de entrada y salida. Los doce preajustes de animación: none, "
           "fade, rise, sink, grow, shrink, bounce, pop, typewriter, words, wipe, slide y shake. Con apply=true se "
           "aplica además a todos los subtítulos que ya hay (un paso de deshacer).",
           {P("apply", "boolean", "aplicarlo además a todos los subtítulos", false),
            P("size", "number", "tamaño en px"),
            P("align", "integer", "alineación: 0 izquierda, 1 centro, 2 derecha"),
            P("max_chars", "integer", "caracteres por línea (0 = sin límite)"),
            P("max_lines", "integer", "líneas como máximo (0 = sin límite)"),
            P("reading_speed", "number", "caracteres por segundo (0 = no avisar)"),
            P("anim", "string", "la animación de entrada y salida",
              false, {"none", "fade", "rise", "sink", "grow", "shrink", "bounce", "pop",
                      "typewriter", "words", "wipe", "slide", "shake"}),
            P("anim_duration", "number", "duración de la animación (s)")},
           Agent,
           [s](const QVariantMap& a) {
               QVariantMap ch;
               if (a.contains("size")) ch["size"] = a.value("size").toDouble();
               if (a.contains("align")) ch["align"] = a.value("align").toInt();
               if (a.contains("max_chars")) ch["maxCharsPerLine"] = a.value("max_chars").toInt();
               if (a.contains("max_lines")) ch["maxLines"] = a.value("max_lines").toInt();
               if (a.contains("reading_speed")) ch["readingSpeed"] = a.value("reading_speed").toDouble();
               if (a.contains("anim")) ch["subAnim"] = a.value("anim").toString();
               if (a.contains("anim_duration")) ch["subAnimDur"] = a.value("anim_duration").toDouble();
               s->setSubtitleStyle(ch);
               if (a.value("apply").toBool()) s->applySubtitleStyleToAll();
               return Commands::ok({{"subtitleStyle", s->subtitleStyle()}});
           }});
    R.add({"transcribe_subtitles", "Transcribir con el motor de voz", "Títulos",
           "Transcribe el audio del clip con el motor de voz (Vosk ✓, sin conexión ✓) y convierte lo que reconozca "
           "en subtítulos (unos clips de texto con su tiempo ✓). El modelo del idioma tiene que estar descargado "
           "antes: se baja con download_voice_model ✓.",
           {clipP(), P("language", "string", "el idioma del modelo", true,
                       {"ar", "ca", "zh", "cs", "de", "en", "es", "fa", "fr", "gu", "hi", "it", "ja", "ka", "ko",
                        "ky", "kz", "nl", "pl", "pt", "ru", "sv", "te", "tg", "tr", "uk", "uz", "vi"})},
           Agent,
           [s](const QVariantMap& a) {
               s->transcribeMedia(a.value("clip").toInt(), a.value("language").toString());
               return Commands::ok();
           }});
    R.add({"download_voice_model", "Bajar el modelo de voz", "Títulos",
           "Descarga el modelo de voz del idioma (el que se usará para transcribir ✓) o, sin idioma, el motor "
           "completo. Es una descarga de unos 40-50 MB (el modelo) ✓; después, la transcripción funciona sin "
           "conexión ✓.",
           {P("language", "string", "el idioma (o vacío para el motor completo)", false,
               {"ar", "ca", "zh", "cs", "de", "en", "es", "fa", "fr", "gu", "hi", "it", "ja", "ka", "ko",
                "ky", "kz", "nl", "pl", "pt", "ru", "sv", "te", "tg", "tr", "uk", "uz", "vi"})},
           Agent,
           [s](const QVariantMap& a) {
               s->downloadVoiceModel(a.value("language").toString());
               return Commands::ok();
           }});
    R.add({"set_tracker_region", "Recuadro del seguimiento", "Seguimiento",
           "Marca el recuadro del rasgo a seguir en un clip (después, track_point o stabilize_motion lo siguen ✓). "
           "Las medidas son PORCENTAJES del fotograma (0-100 ✓): cx y cy el CENTRO del recuadro, w y h su ancho y alto ✓. "
           "El recuadro se guarda en el proyecto ✓.",
           {clipP(), P("cx", "number", "centro X en % del fotograma"), P("cy", "number", "centro Y en % del fotograma"),
            P("w", "number", "ancho en % del fotograma"), P("h", "number", "alto en % del fotograma")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               QVariantMap r;
               const QStringList axes = {"cx", "cy", "w", "h"};
               for (const QString& k : axes)
                   if (a.contains(k)) r[k] = std::clamp(a.value(k).toDouble(), 0.0, 100.0) / 100.0;
               if (r.isEmpty()) return Commands::fail(QStringLiteral("Falta cx, cy, w o h."));
               s->setTrackerRegion(a.value("clip").toInt(), r);
               return Commands::ok();
           }});
    R.add({"track_point", "Seguir un rasgo", "Seguimiento",
           "Sigue el rasgo del recuadro del seguimiento a lo largo del clip (el tracker de un punto de After Effects ✓) "
           "y escribe las claves del resultado: por defecto CLAVA el rasgo (claves de posición x, y ✓ para que el rasgo "
           "quede quieto en el lienzo ✓); con «mask» (índice de máscara del clip, desde 1 ✓) la MÁSCARA elegida persigue "
           "al rasgo (desplazamiento del camino ✓; sin mover el contenido ✓). El análisis corre en un hilo del motor: la "
           "orden vuelve enseguida y el resultado llega con el mensaje del estado («Seguimiento» del inspector ✓). "
           "Si no hay recuadro, se usa el del centro del fotograma ✓. Con region opcional se marca el recuadro antes "
           "de analizar ✓.",
           {clipP(), P("cx", "number", "centro X en % (opcional; 0-100)"), P("cy", "number", "centro Y en % (opcional; 0-100)"),
            P("w", "number", "ancho en % (opcional; 0-100)"), P("h", "number", "alto en % (opcional; 0-100)"),
            P("mask", "integer", "índice de la máscara a mover (desde 1; opcional; sin él se clava al rasgo)")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               if (a.contains("cx") || a.contains("cy") || a.contains("w") || a.contains("h")) {
                   QVariantMap r;
                   const QStringList axes = {QStringLiteral("cx"), QStringLiteral("cy"), QStringLiteral("w"), QStringLiteral("h")};
                   for (const QString& k : axes)
                       if (a.contains(k)) r[k] = std::clamp(a.value(k).toDouble(), 0.0, 100.0) / 100.0;
                   s->setTrackerRegion(a.value("clip").toInt(), r);
               }
               s->trackPoint(a.value("clip").toInt(), std::max(-1, a.value("mask", -1).toInt() - 1));
               return Commands::ok();
           }});
    R.add({"stabilize_motion", "Estabilizar la cámara", "Seguimiento",
           "Estabiliza el temblor de la cámara en un clip (como «Warp Stabilizer» de After Effects ✓): sigue el "
           "contenido entero del recuadro, SUAVIZA la trayectoria (ventana de 15 fotogramas ✓) y escribe las claves "
           "que deshacen el temblor. Cada fotograma corre con la ventana centrada (con retraso, como los "
           "estabilizadores de verdad ✓). El análisis corre aparte; el resultado llega con el mensaje del estado ✓. "
           "La región opcional (cx, cy, w, h en %) marca de dónde toma la referencia ✓. Con `planar` a true "
           "(planar completo ✓) corrige además el GIRO y el ZOOM de la cámara (homografía por malla de parches ✓); "
           "pide un vídeo sin giro de la fuente y sin rueda de escaneo, o cae al modo de posición ✓.",
           {clipP(), P("cx", "number", "centro X en % (opcional; 0-100)"), P("cy", "number", "centro Y en % (opcional; 0-100)"),
            P("w", "number", "ancho en % (opcional; 0-100)"), P("h", "number", "alto en % (opcional; 0-100)"),
            P("planar", "boolean", "planar completo: además giro y zoom (opcional; defecto false)")},
           Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               if (a.contains("cx") || a.contains("cy") || a.contains("w") || a.contains("h")) {
                   QVariantMap r;
                   const QStringList axes = {QStringLiteral("cx"), QStringLiteral("cy"), QStringLiteral("w"), QStringLiteral("h")};
                   for (const QString& k : axes)
                       if (a.contains(k)) r[k] = std::clamp(a.value(k).toDouble(), 0.0, 100.0) / 100.0;
                   s->setTrackerRegion(a.value("clip").toInt(), r);
               }
               s->stabilizeMotion(a.value("clip").toInt(), a.value("planar").toBool());
               return Commands::ok();
           }});
    R.add({"clear_tracking", "Quitar el seguimiento", "Seguimiento",
           "Borra las claves del seguimiento dentro del rango del clip (posición x, y ✓, y con el planar: giro, "
           "escala x e y ✓; lo que escribieron track_point o stabilize_motion ✓). Lo demás (una base constante u "
           "otras claves fuera del clip ✓) se conserva ✓.",
           {clipP()}, Mutating | Agent | NeedsClip,
           [s](const QVariantMap& a) {
               s->clearTracking(a.value("clip").toInt());
               return Commands::ok();
           }});
    R.add({"set_float_workspace", "Espacio de trabajo flotante", "Proyecto",
           "Activa o desactiva el espacio de trabajo flotante (RGBA16F): el lienzo de trabajo guarda valores por encima de 1.0, así el video HDR conserva sus altas luces en vez de recortarlas.",
           {P("on", "boolean", "activado")},
           Agent,
           [s](const QVariantMap& a) {
               s->setFloatWorkspace(a.value("on").toBool());
               return Commands::ok({{"floatWorkspace", s->floatWorkspace()}});
           }});
    R.add({"set_canvas", "Formato del lienzo", "Composición", "Cambia el formato: 16:9 (YouTube, TV), 9:16 (Reels, TikTok, Shorts), 1:1, 4:5 (feed), 21:9 (ultrawide).",
           {P("format", "string", "formato", true, {"16:9", "9:16", "1:1", "4:5", "21:9"})}, Mutating | Agent | Palette,
           [s](const QVariantMap& a) {
               const QString f = a.value("format").toString();
               if (f == "16:9") s->setCanvas(1280, 720);
               else if (f == "9:16") s->setCanvas(720, 1280);
               else if (f == "1:1") s->setCanvas(960, 960);
               else if (f == "21:9") s->setCanvas(2520, 1080);
               else s->setCanvas(864, 1080);
               return Commands::ok();
           }});
    R.add({"set_composition", "Ajustes de composición", "Composición",
           "Como «Ajustes de composición» de After Effects: width y height en píxeles (p. ej. 1920×1080, 1080×1920, 3840×2160), "
           "fps (0 = el del video), duration en segundos (0 = automática, según el contenido), background \"#RRGGBB\" (\"\" = transparente) "
           "y preview (\"auto\", \"full\", \"half\", \"third\", \"quarter\"). Solo los campos que pases cambian.",
           {P("width", "integer", "px"), P("height", "integer", "px"), P("fps", "number", "0 = automático"),
            P("duration", "number", "segundos; 0 = automática"), P("background", "string", "#RRGGBB o vacío"),
            P("preview", "string", "resolución de previsualización", false, {"auto", "full", "half", "third", "quarter"})}, Mutating | Agent | Palette,
           [s](const QVariantMap& a) {
               QVariantMap m;
               if (a.contains("width")) m["width"] = a.value("width").toInt();
               if (a.contains("height")) m["height"] = a.value("height").toInt();
               if (a.contains("fps")) m["fps"] = a.value("fps").toDouble();
               if (a.contains("duration")) m["durationUs"] = qlonglong(a.value("duration").toDouble() * kUs);
               if (a.contains("background")) m["background"] = a.value("background").toString();
               if (a.contains("preview")) {
                   const QString pr = a.value("preview").toString().toLower();
                   const int pVal = pr == "full" ? 1 : pr == "half" ? 2 : pr == "third" ? 3 : pr == "quarter" ? 4 : 0;
                   m["preview"] = pVal;
               }
               if (m.isEmpty()) return Commands::fail(QStringLiteral("Nada que cambiar."));
               s->setComposition(m);
               return Commands::ok();
           }});
    R.add({"viewer_controls", "Controles y vista del visor AE", "Interfaz",
           "Consulta o cambia la resolución de previsualización del visor (auto/full/half/third/quarter), "
           "si se dibujan los controles/manijas de capa y el tablero de transparencia alfa.",
           {P("preview_resolution", "string", "resolución del visor", false, {"auto", "full", "half", "third", "quarter"}),
            P("show_layer_controls", "boolean", "mostrar caja, manijas y gizmo de la capa"),
            P("show_transparency_grid", "boolean", "mostrar cuadrícula de transparencia alfa")},
           Agent,
           [s](const QVariantMap& a) {
               if (a.contains("preview_resolution")) {
                   const QString pr = a.value("preview_resolution").toString().toLower();
                   const int pVal = pr == "full" ? 1 : pr == "half" ? 2 : pr == "third" ? 3 : pr == "quarter" ? 4 : 0;
                   s->setComposition({{"preview", pVal}});
               }
               if (a.contains("show_layer_controls")) s->setShowLayerControls(a.value("show_layer_controls").toBool());
               if (a.contains("show_transparency_grid")) s->setShowTransparencyGrid(a.value("show_transparency_grid").toBool());
               const int pIdx = s->composition().value("preview").toInt();
               static const char* kResNames[] = {"auto", "full", "half", "third", "quarter"};
               return Commands::ok({
                   {"preview_resolution", QString::fromLatin1(kResNames[std::clamp(pIdx, 0, 4)])},
                   {"show_layer_controls", s->showLayerControls()},
                   {"show_transparency_grid", s->showTransparencyGrid()}
               });
           }});
    R.add({"split_tracks_to_layers", "Separar las pistas en capas", "Línea de tiempo",
           "Reparte cada clip de una pista en su propia capa (el modelo de After Effects: capas independientes que se pisan). "
           "En la vista de capas, por defecto, una PISTA es una CAPA (sus clips son segmentos de la misma fila y se mueven y animan juntos); "
           "con esta orden se pasa al modelo de capas sueltas. Los clips unidos por una transición siguen juntos.",
           {}, Mutating | Agent,
           [s](const QVariantMap&) { s->splitTracksToLayers(); return Commands::ok(); }});

    R.add({"set_work_area", "Área de trabajo", "Línea de tiempo",
           "Como el área de trabajo de After Effects: la reproducción se repite dentro de ella y puede exportarse solo ese tramo. "
           "start y end en segundos; sin end (o end 0) = toda la composición.",
           {P("start", "number", "segundos"), P("end", "number", "segundos; 0 = quitar el área")}, Agent | Palette,
           [s](const QVariantMap& a) {
               const double st = a.value("start", 0).toDouble() * kUs, en = a.value("end", 0).toDouble() * kUs;
               if (en > 0 && en - st < 1000) return Commands::fail(QStringLiteral("end debe ser mayor que start."));
               s->setWorkArea(en > 0 ? st : 0, en > 0 ? en : 0);
               return Commands::ok();
           }});
    R.add({"add_marker", "Marcador de composición", "Línea de tiempo",
           "Pone marcadores en la regla (como ⇧8 en After Effects) para señalar momentos: time en segundos y name opcional. "
           "Para varios a la vez usa markers: [{time, name}]. clear: true borra los existentes antes.",
           {P("time", "number", "segundos"), P("name", "string", "texto del marcador"),
            P("markers", "array", "[{time, name}] para poner varios"), P("clear", "boolean", "borrar los anteriores")}, Agent | Palette,
           [s](const QVariantMap& a) {
               QVariantList cur = a.value("clear").toBool() ? QVariantList{} : s->markers();
               QVariantList add = a.value("markers").toList();
               if (a.contains("time")) add.push_back(QVariantMap{{"time", a.value("time")}, {"name", a.value("name")}});
               if (add.isEmpty() && !a.value("clear").toBool()) return Commands::fail(QStringLiteral("Falta time o markers."));
               for (const QVariant& v : add) {
                   const QVariantMap m = v.toMap();
                   cur.push_back(QVariantMap{{"t", m.value("time").toDouble() * kUs}, {"name", m.value("name").toString()}});
               }
               s->setMarkers(cur);
               return Commands::ok({{"count", int(cur.size())}});
           }});
    R.add({"precompose", "Precomponer", "Composición", "Agrupa varios clips en una precomposición (se anima y mueve como uno).",
           {clipsP(), P("name", "string", "nombre")}, Mutating | Agent | Palette,
           [s](const QVariantMap& a) { s->precompose(a.value("clips").toList(), a.value("name").toString()); return Commands::ok(); }});
    R.add({"open_comp", "Entrar en una precomposición", "Composición", "Abre una precomposición para editarla por dentro (source del clip de comp).",
           {P("source", "integer", "source de la precomposición", true)}, Agent,
           [s](const QVariantMap& a) { s->openComp(a.value("source").toInt()); return Commands::ok(); }});
    R.add({"close_comp", "Salir de la precomposición", "Composición", "Vuelve al nivel de arriba.",
           {}, Agent | Palette,
           [s](const QVariantMap&) { s->closeComp(1); return Commands::ok(); }});
    R.add({"import_lottie", "Importar una animación Lottie", "Exportar e importar",
           "Abre un archivo Lottie (.json) como capas del proyecto: texto, imágenes y sus transformaciones animadas.",
           {P("path", "string", "ruta del .json", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               const QString path = a.value("path").toString().trimmed();
               if (path.isEmpty()) return Commands::fail(QObject::tr("Falta la ruta del archivo Lottie."));
               if (!QFileInfo::exists(path)) return Commands::fail(QObject::tr("No existe el archivo %1.").arg(path));
               s->startLottieImport(path);
               return Commands::ok({{"path", path}});
           }});

    R.add({"export_lottie", "Exportar a Lottie", "Exportar e importar",
           "Exporta la composición a un archivo Lottie (.json), el formato de animación que usan la web y las apps. "
           "Las capas de texto, imagen y sus transformaciones animadas se exportan; lo que no se pueda expresar (vídeo, efectos, máscaras) se avisa.",
           {P("name", "string", "nombre del archivo, sin extensión"),
            P("path", "string", "ruta completa del .json (si no, se usa la carpeta de exportación)")},
           Agent,
           [s](const QVariantMap& a) {
               QString name = a.value("name").toString().trimmed();
               if (name.isEmpty()) name = s->projectName() + QDateTime::currentDateTime().toString(QStringLiteral("_yyyyMMdd_HHmm"));
               name.replace(QRegularExpression(QStringLiteral("[/\\:]")), QStringLiteral("-"));
               QString path = a.value("path").toString().trimmed();
               if (path.isEmpty()) {
                   const QString dir = s->defaultExportFolder();
                   QDir().mkpath(dir);
                   path = QDir(dir).filePath(name + QStringLiteral(".json"));
               }
               s->startLottieExport(path);
               return Commands::ok({{"path", path}});
           }});

    R.add({"select_clip", "Elegir un clip", "Interfaz",
           "Elige un clip (como si se hubiera hecho clic): el inspector lo sigue y los atajos de teclado trabajan sobre él.",
           {clipP()}, Mutating | Agent,
           [s](const QVariantMap& a) {
               s->selectClip(a.value("clip").toInt());
               return Commands::ok();
           }});
    R.add({"nudge_clip", "Mover un clip", "Animación",
           "Mueve el clip unos píxeles de la composición (como las flechas de After Effects).",
           {clipP(), P("dx", "number", "eje X (-1..1)"), P("dy", "number", "eje Y (-1..1)"),
            P("pixels", "number", "píxeles de la composición", false, {"1", "10"})},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->nudgeClip(a.value("clip").toInt(), a.value("dx").toDouble(), a.value("dy").toDouble(),
                            a.value("pixels", 1).toDouble());
               return Commands::ok();
           }});
    R.add({"press_key", "Pulsar una tecla", "Interfaz",
           "Pulsa una tecla como si la pulsara la persona (para los atajos de teclado).",
           {P("key", "string", "tecla", true, {"Left", "Right", "Up", "Down", "Space", "Return", "Enter", "Tab", "Escape",
                                               "Delete", "Backspace", "Home", "End", "PgUp", "PgDown", "F9", "?"}),
            P("shift", "boolean", "con ⇧"), P("ctrl", "boolean", "con ⌘")},
           None,
           [](const QVariantMap& a) {
               static const QHash<QString, int> keys{
                   {"Left", Qt::Key_Left}, {"Right", Qt::Key_Right}, {"Up", Qt::Key_Up}, {"Down", Qt::Key_Down},
                   {"Space", Qt::Key_Space}, {"Return", Qt::Key_Return}, {"Enter", Qt::Key_Enter},
                   {"Tab", Qt::Key_Tab}, {"Escape", Qt::Key_Escape}, {"Delete", Qt::Key_Delete},
                   {"Backspace", Qt::Key_Backspace}, {"Home", Qt::Key_Home}, {"End", Qt::Key_End},
                   {"PgUp", Qt::Key_PageUp}, {"PgDown", Qt::Key_PageDown}, {"F9", Qt::Key_F9}};
               const QString name = a.value("key").toString();
               int code = keys.value(name, 0);
               if (code == 0 && name.size() == 1) {
                   const QChar c = name.at(0).toUpper();
                   if (c.isLetterOrNumber()) code = c.toLatin1();
               }
               if (code == 0) return Commands::fail(QObject::tr("Tecla desconocida: %1").arg(name));
               Qt::KeyboardModifiers mods = Qt::NoModifier;
               if (a.value("shift").toBool()) mods |= Qt::ShiftModifier;
               if (a.value("ctrl").toBool()) mods |= Qt::ControlModifier;
               // A la ventana activa (o a la primera, si no hay ninguna con el
               // foco): los atajos de QML viven en su mapa de atajos.
               QWindow* target = QGuiApplication::focusWindow();
               if (!target)
                   for (QWindow* w : QGuiApplication::allWindows())
                       if (!target) { target = w; break; }
               if (!target) return Commands::fail(QObject::tr("No hay ventana para la tecla."));
               // Los atajos solo saltan si la ventana tiene el foco: sin ella
               // (por ejemplo en modo «offscreen») hay que activarla.
               if (!target->isActive()) {
                   target->requestActivate();
               }
               QKeyEvent press(QEvent::KeyPress, code, mods);
               QKeyEvent release(QEvent::KeyRelease, code, mods);
               AppLog::post(AppLog::Info, QStringLiteral("Tecla"), QStringLiteral("%1").arg(name));
               // A la ventana y, si hay, al elemento con el foco (que es quien
               // recibe las teclas de verdad).
               QGuiApplication::sendEvent(target, &press);
               if (QObject* fo = target->focusObject()) {
                   QGuiApplication::sendEvent(fo, &press);
                   QGuiApplication::sendEvent(fo, &release);
               }
               QGuiApplication::sendEvent(target, &release);
               return Commands::ok();
           }});
    R.add({"set_preference", "Cambiar una preferencia", "Interfaz",
           "Cambia un ajuste de la aplicación (no del proyecto): el idioma, la carpeta de exportación, la calidad por defecto, "
           "si se normaliza la sonoridad y a qué nivel, si los proyectos nuevos usan el espacio de trabajo flotante, "
           "la GPU preferida ('gpu', vacía = automática) o si se enciende el panel de scopes ('scopes'). "
           "Los ajustes se guardan al instante. El idioma y la GPU se aplican al reiniciar.",
           {P("name", "string", "ajuste", true, {"language", "export_folder", "export_quality", "loudness", "loudness_target", "float_workspace", "gpu", "scopes"}),
            P("value", "string", "valor (texto; para calidad: 0 normal, 1 alta, 2 máxima)")},
           Agent,
           [s](const QVariantMap& a) {
               const QString name = a.value("name").toString().trimmed();
               const QString value = a.value("value").toString().trimmed();
               if (name == QLatin1String("language")) {
                   if (value != QLatin1String("system") && value != QLatin1String("es") && value != QLatin1String("en"))
                       return Commands::fail(QObject::tr("El idioma puede ser «system», «es» o «en»."));
                   s->setLanguage(value);
                   return Commands::ok({{"language", value}});
               }
               if (name == QLatin1String("export_folder")) {
                   if (value.isEmpty()) return Commands::fail(QObject::tr("Falta la carpeta de exportación."));
                   s->setExportFolder(value);
                   return Commands::ok({{"export_folder", value}});
               }
               if (name == QLatin1String("export_quality")) {
                   const int q = value.toInt();
                   if (q < 0 || q > 2) return Commands::fail(QObject::tr("La calidad va de 0 (normal) a 2 (máxima)."));
                   s->setExportQuality(q);
                   return Commands::ok({{"export_quality", q}});
               }
               if (name == QLatin1String("loudness")) {
                   const bool on = (value == QLatin1String("1") || value.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
                   s->setExportLoudness(on);
                   return Commands::ok({{"loudness", on}});
               }
               if (name == QLatin1String("loudness_target")) {
                   bool ok = false;
                   const double l = value.toDouble(&ok);
                   if (!ok || l > 0) return Commands::fail(QObject::tr("El objetivo de sonoridad va en LUFS negativos (−14, −16, −23)."));
                   s->setLoudnessTarget(l);
                   return Commands::ok({{"loudness_target", l}});
               }
               if (name == QLatin1String("float_workspace")) {
                   const bool on = (value == QLatin1String("1") || value.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
                   s->setFloatWorkspaceDefault(on);
                   return Commands::ok({{"float_workspace", on}});
               }
               // El selector de GPU: se aplica al volver a abrir la app.
               if (name == QLatin1String("gpu")) {
                   s->setPreferredGpu(value);
                   return Commands::ok({{"gpu", value}});
               }
               // El panel de scopes (audio/video): se enciende o se apaga.
               if (name == QLatin1String("scopes")) {
                   const bool on = (value == QLatin1String("1") || value.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
                   s->setScopesEnabled(on);
                   return Commands::ok({{"scopes", on}});
               }
               return Commands::fail(QObject::tr("Ajuste desconocido: %1.").arg(name));
           }});

    R.add({"export_video", "Exportar video", "Exportar e importar",
           "Exporta el proyecto completo en la carpeta de exportación (1080 en el lado corto). Formatos: h264, hevc, prores (ProRes 4444 con alfa) o png (secuencia de imágenes). "
           "Con loudness=true el audio se normaliza a un nivel de sonoridad (EBU R128): -14 LUFS para redes, -16 para música, -23 para podcast. "
           "Se mide el programa antes de exportar y se ajusta sin saturar. "
           "Para exportar SOLO el audio usa export_audio, no esta orden.",
           {P("quality", "string", "calidad", false, {"normal", "alta", "maxima"}), P("name", "string", "nombre del archivo, sin extensión"),
            P("work_area", "boolean", "solo el área de trabajo (si hay una)"),
            P("loudness", "boolean", "normalizar la sonoridad del audio"),
            P("loudness_target", "number", "objetivo en LUFS (-14 redes, -16 música, -23 podcast)"),
            P("format", "string", "formato", false, {"h264", "hevc", "prores", "prores422", "png"})},
           Agent,
           [s](const QVariantMap& a) {
               if (s->exporting()) return Commands::fail(QObject::tr("Ya hay una exportación en curso."));
               const int w = s->frameWidth(), h = s->frameHeight();
               const double k = 1080.0 / std::max(1, std::min(w, h));
               const int W = int(std::lround(w * k / 2)) * 2, H = int(std::lround(h * k / 2)) * 2;
               QString name = a.value("name").toString().trimmed();
               if (name.isEmpty()) name = s->projectName() + QDateTime::currentDateTime().toString(QStringLiteral("_yyyyMMdd_HHmm"));
               name.replace(QRegularExpression(QStringLiteral("[/\\\\:]")), QStringLiteral("-"));
               const QString fmt = a.value("format", "h264").toString();
               const bool sequence = fmt == QLatin1String("png");
               // ProRes va en .mov; la secuencia de PNG es una carpeta.
               const QString ext = sequence ? QString()
                                   : ((fmt == QLatin1String("prores") || fmt == QLatin1String("prores422"))
                                          ? QStringLiteral(".mov") : QStringLiteral(".mp4"));
               const QString path = QDir(s->defaultExportFolder()).filePath(name + ext);
               const QString q = a.value("quality", "alta").toString();
               QVariantMap opts{{"path", path}, {"width", W}, {"height", H}, {"fps", s->fps()},
                                {"hevc", fmt == QLatin1String("hevc")}, {"format", fmt},
                                {"quality", q == "normal" ? 0 : q == "maxima" ? 2 : 1}, {"audio", !sequence},
                                {"start", a.value("work_area").toBool() && s->workEnd() > 0 ? s->workStart() : 0.0},
                                {"end", a.value("work_area").toBool() && s->workEnd() > 0 ? s->workEnd() : 0.0}};
               if (a.value("loudness").toBool() && !sequence) {
                   const double target = a.contains("loudness_target") ? a.value("loudness_target").toDouble() : -14.0;
                   if (target > 0) return Commands::fail(QObject::tr("El objetivo de sonoridad va en LUFS negativos (−14, −16, −23)."));
                   opts["loudness"] = true;
                   opts["loudnessTarget"] = target;
               }
               s->startExport(opts);
               return Commands::ok({{"path", path}});
           }});

    // El SOLO AUDIO tiene su propia orden: exportar el audio por una orden
    // que se llama «export_video» es una mentira de nombre (y con la
    // extensión .mp4 sería un archivo roto). Esta prepara las opciones y
    // llama al MISMO exportador que el diálogo de exportar —el que decide
    // el códec, el bitrate y la sonoridad—; aquí no se duplica nada de eso.
    R.add({"export_audio", "Exportar solo el audio", "Exportar e importar",
           "Exporta SOLO el audio del proyecto, sin video: «wav» (PCM 24-bit estéreo, 48 kHz, sin pérdida) o «mp3» (MPEG-1 Layer III, 48 kHz, 128/192/320 kb/s según la calidad). "
           "Para audio usa esta orden, no export_video (esa exporta video). "
           "Con loudness=true el audio se normaliza a un nivel de sonoridad (EBU R128): -14 LUFS para redes, -16 para música, -23 para podcast; se mide el programa antes de exportar y se ajusta sin saturar. "
           "Pedir loudness_target ya implica la normalización (el objetivo va en LUFS negativos). "
           "Con work_area=true sale solo el tramo del área de trabajo. "
           "Si el FFmpeg de esta máquina no lleva codificador MP3 (ni libmp3lame ni shine), la orden falla con un mensaje claro en vez de dejar un archivo roto.",
           {P("format", "string", "formato del archivo de audio", false, {"wav", "mp3"}),
            P("name", "string", "nombre del archivo, sin extensión"),
            P("quality", "string", "calidad", false, {"normal", "alta", "maxima"}),
            P("work_area", "boolean", "solo el área de trabajo (si hay una)"),
            P("loudness", "boolean", "normalizar la sonoridad del audio"),
            P("loudness_target", "number", "objetivo en LUFS (-14 redes, -16 música, -23 podcast)")},
           Agent,
           [s](const QVariantMap& a) {
               if (s->exporting()) return Commands::fail(QObject::tr("Ya hay una exportación en curso."));
               const QString fmt = a.value("format", "wav").toString();
               if (fmt != QLatin1String("wav") && fmt != QLatin1String("mp3"))
                   return Commands::fail(QObject::tr("El formato del audio debe ser «wav» o «mp3»."));
               // El códec MP3 no se da por hecho: depende de cómo se compiló
               // el FFmpeg. Si no hay ninguno, se dice AHORA (con el mensaje
               // que dice qué recompilar) y no al final de la exportación.
               if (fmt == QLatin1String("mp3") && s->exportMp3Encoder().isEmpty())
                   return Commands::fail(QObject::tr(
                       "Este FFmpeg no lleva codificador MP3 (ni libmp3lame ni shine): recompílalo con --enable-libmp3lame "
                       "(LAME es LGPL-2.0) para poder exportar MP3."));
               QString name = a.value("name").toString().trimmed();
               if (name.isEmpty()) name = s->projectName() + QDateTime::currentDateTime().toString(QStringLiteral("_yyyyMMdd_HHmm"));
               name.replace(QRegularExpression(QStringLiteral("[/\\\\:]")), QStringLiteral("-"));
               // La extensión la manda el formato: .wav o .mp3. Nunca .mp4.
               const QString path =
                   QDir(s->defaultExportFolder()).filePath(name + (fmt == QLatin1String("mp3") ? QStringLiteral(".mp3")
                                                                                          : QStringLiteral(".wav")));
               const QString q = a.value("quality", "alta").toString();
               const bool workArea = a.value("work_area").toBool() && s->workEnd() > 0;
               QVariantMap opts{{"path", path}, {"format", fmt}, {"fps", s->fps()},
                                {"quality", q == "normal" ? 0 : q == "maxima" ? 2 : 1}, {"audio", true},
                                {"start", workArea ? s->workStart() : 0.0},
                                {"end", workArea ? s->workEnd() : 0.0}};
               if (a.value("loudness").toBool() || a.contains("loudness_target")) {
                   // Un objetivo pedido SIN loudness=true ya es una petición de
                   // normalización: ignorarlo en silencio haría creer al agente
                   // que normalizó el archivo cuando no lo hizo.
                   const double target = a.contains("loudness_target") ? a.value("loudness_target").toDouble() : -14.0;
                   if (target > 0) return Commands::fail(QObject::tr("El objetivo de sonoridad va en LUFS negativos (−14, −16, −23)."));
                   opts["loudness"] = true;
                   opts["loudnessTarget"] = target;
               }
               s->startExport(opts);
               return Commands::ok({{"path", path}});
           }});

    // Los dominios que tienen su propio fichero: la percepción para el
    // agente, la auto-edición determinista y el intercambio con otros
    // editores. Se registran al final para que su orden en la paleta sea el
    // de la última palabra.
    registerMediaCommands(R, S);
    registerAutoEditCommands(R, S);
    registerInterchangeCommands(R, S);
    registerRotoCommands(R, S);
    registerHistoryCommands(R, S);
    registerWorkspaceCommands(R, S);
}

} // namespace dcore::studio
