// ESCRITORIO · Estudio: órdenes de proyecto, edición avanzada, keyframes y
// control de flujo que completan la cobertura del servidor MCP.
//
// Las órdenes solo llaman a StudioController (nunca tocan el motor directo) y
// heredan la puerta de rutas (FileAccess / checkCommandPath en perception.cpp).
#include "commands.h"
#include "studio_controller.h"
#include <QFileInfo>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <limits>
#include <QGuiApplication>
#include <QJSValue>
#include <QQmlEngine>
#include <QWindow>

namespace dcore::studio {

namespace {

constexpr double kUs = 1e6;
double us(const QVariant& seconds) { return seconds.toDouble() * kUs; }
double rad(double deg) { return deg * M_PI / 180.0; }

CommandParam P(const char* name, const char* type, const QString& desc, bool required = false, QStringList choices = {}) {
    return CommandParam{QString::fromLatin1(name), QString::fromLatin1(type), desc, required, std::move(choices), {}};
}


// Las acciones que viven en la interfaz (zoom, herramientas, imán, desplegar
// propiedades…) son los `Shortcut {}` del registro de atajos. En vez de simular
// teclas —que exigen que la ventana tenga el foco— se busca el Shortcut y se
// activa: el agente hace exactamente lo que haría la persona.
QObject* shortcutRegistry(QObject** root) {
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        QQmlEngine* engine = qmlEngine(w);
        if (!engine || !w->property("showHome").isValid()) continue;   // la ventana principal
        *root = w;
        return engine->singletonInstance<QObject*>("DeathcoreStudio", "ShortcutRegistry");
    }
    return nullptr;
}

QStringList shortcutKeys(const QVariant& v) {
    const QVariant plain = v.userType() == qMetaTypeId<QJSValue>() ? v.value<QJSValue>().toVariant() : v;
    QStringList out;
    for (const QVariant& k : plain.toList()) out << k.toString();
    return out;
}

QVariantMap runAction(const QVariantMap& a) {
    QObject* root = nullptr;
    QObject* registry = shortcutRegistry(&root);
    if (!registry) return Commands::fail(QStringLiteral("La interfaz no está cargada."));
    const QVariantList entries = registry->property("entries").value<QJSValue>().isArray()
                                     ? registry->property("entries").value<QJSValue>().toVariant().toList()
                                     : registry->property("entries").toList();
    const QString id = a.value(QStringLiteral("id")).toString();
    if (id.isEmpty()) {
        QVariantList list;
        for (const QVariant& e : entries) {
            const QVariantMap m = e.toMap();
            const QString scope = m.value(QStringLiteral("scope")).toString();
            if (scope == QLatin1String("log") || m.value(QStringLiteral("id")) == QLatin1String("nav.arrow")) continue;
            list << QVariantMap{{QStringLiteral("id"), m.value(QStringLiteral("id"))},
                                {QStringLiteral("description"), m.value(QStringLiteral("description"))},
                                {QStringLiteral("scope"), scope}};
        }
        return Commands::ok({{QStringLiteral("actions"), list}});
    }
    QVariant keys;
    QMetaObject::invokeMethod(registry, "allSequences", Q_RETURN_ARG(QVariant, keys), Q_ARG(QVariant, id));
    const QStringList wanted = shortcutKeys(keys);
    if (wanted.isEmpty() || id.startsWith(QLatin1String("log.")) || id == QLatin1String("nav.arrow"))
        return Commands::fail(QStringLiteral("Acción desconocida: %1").arg(id));

    QList<QObject*> matches, enabled;
    for (QObject* o : root->findChildren<QObject*>()) {
        if (!o->inherits("QQuickShortcut") || shortcutKeys(o->property("sequences")) != wanted) continue;
        QObject* owner = o->parent();                 // las de otra ventana (el registro) no cuentan
        while (owner && !qobject_cast<QWindow*>(owner)) owner = owner->parent();
        if (owner != root) continue;
        matches << o;
        if (o->property("enabled").toBool()) enabled << o;
    }
    // En macOS estos los lleva el menú nativo y su Shortcut está apagado.
    static const QStringList nativeMenu{"media.import", "edit.undo", "edit.redo", "edit.precompose", "anim.easyEase",
                                        "file.export", "file.save", "file.saveAs", "file.open", "file.new", "view.log"};
    if (enabled.isEmpty() && nativeMenu.contains(id)) enabled = matches;
    if (enabled.size() != 1)
        return Commands::fail(enabled.isEmpty()
            ? QStringLiteral("«%1» no está disponible ahora (revisa la selección o el modo Editor/Animador).").arg(id)
            : QStringLiteral("«%1» es ambigua en este momento.").arg(id));
    QMetaObject::invokeMethod(enabled.first(), "activated");
    return Commands::ok();
}

const QStringList kAnimProps = {
    QStringLiteral("x"),          QStringLiteral("y"),           QStringLiteral("scale"),
    QStringLiteral("scale_x"),    QStringLiteral("scale_y"),     QStringLiteral("rotation"),
    QStringLiteral("opacity"),    QStringLiteral("pos_z"),       QStringLiteral("rot_x"),
    QStringLiteral("rot_y"),      QStringLiteral("rot_z"),       QStringLiteral("anchor_z"),
    QStringLiteral("trim_start"), QStringLiteral("trim_end"),    QStringLiteral("trim_offset"),
};

QString mapPropName(const QString& p) {
    if (p == QLatin1String("x")) return QStringLiteral("pos_x");
    if (p == QLatin1String("y")) return QStringLiteral("pos_y");
    return p;
}

bool clipExists(StudioController* s, int id) {
    return id > 0 && !s->findClip(id).isEmpty();
}

} // namespace

void registerWorkspaceCommands(Commands& R, StudioController& S) {
    using enum CmdTraits;
    auto* s = &S;
    const QString noClip = QObject::tr("No existe ese clip.");

    // ── proyecto (.dcproj) ──────────────────────────────────────────
    R.add({"run_action", "Ejecutar una acción de la interfaz", "Interfaz",
           "Ejecuta una acción de la interfaz por su id (zoom, herramientas, imán, desplegar propiedades de capa, "
           "diálogos…). Sin 'id' devuelve la lista de acciones disponibles.",
           {P("id", "string", "id de la acción, p. ej. view.zoomIn")},
           CmdTraits::Mutating | CmdTraits::Agent,
           [](const QVariantMap& a) { return runAction(a); }});
    R.add({"new_project", "Nuevo proyecto", "Proyecto",
           "Crea un proyecto vacío. Opcionalmente fija el tamaño del lienzo (width y height en píxeles).",
           {P("width", "integer", "ancho del lienzo en píxeles (opcional)"),
            P("height", "integer", "alto del lienzo en píxeles (opcional)")},
           Mutating | Agent | Palette,
           [s](const QVariantMap& a) {
               const int w = a.value("width").toInt();
               const int h = a.value("height").toInt();
               if (w > 0 && h > 0) s->createNewProject(w, h);
               else s->newProject();
               return Commands::ok({{"width", w > 0 ? w : s->frameWidth()},
                                    {"height", h > 0 ? h : s->frameHeight()}});
           }});

    R.add({"open_project", "Abrir proyecto", "Proyecto",
           "Abre un proyecto .dcproj desde la zona del proyecto (carpeta de exportación o del proyecto actual).",
           {P("path", "string", "ruta absoluta del archivo .dcproj", true)},
           Mutating | Agent | FileAccess,
           [s](const QVariantMap& a) {
               const QString path = a.value("path").toString().trimmed();
               if (path.isEmpty()) return Commands::fail(QObject::tr("Falta la ruta del proyecto."));
               if (!path.endsWith(QLatin1String(".dcproj"), Qt::CaseInsensitive))
                   return Commands::fail(QObject::tr("El archivo debe tener extensión .dcproj."));
               if (!QFileInfo::exists(path))
                   return Commands::fail(QObject::tr("No existe el archivo %1.").arg(path));
               s->openProject(QUrl::fromLocalFile(path));
               return Commands::ok({{"path", path}});
           }});

    R.add({"save_project", "Guardar proyecto", "Proyecto",
           "Guarda el proyecto actual. Si se pasa path, guarda una copia (.dcproj) dentro de la zona del proyecto.",
           {P("path", "string", "ruta destino .dcproj (opcional; si se omite guarda en el archivo actual)")},
           Agent | Palette,
           [s](const QVariantMap& a) {
               QString path = a.value("path").toString().trimmed();
               if (!path.isEmpty()) {
                   if (!path.endsWith(QLatin1String(".dcproj"), Qt::CaseInsensitive))
                       path += QStringLiteral(".dcproj");
                   s->saveProjectAs(QUrl::fromLocalFile(path));
                   return Commands::ok({{"path", path}});
               }
               if (!s->saveProject())
                   return Commands::fail(QObject::tr("El proyecto aún no tiene archivo; indique path para guardar."));
               return Commands::ok({{"path", s->projectPath()}});
           }});

    // ── animación y keyframes ───────────────────────────────────────
    R.add({"edit_keyframe", "Editar o quitar keyframe", "Animación",
           "Mueve, modifica, cambia la curva o borra una clave concreta de una propiedad del clip. "
           "Mismas unidades que add_keyframe (tiempo en segundos, rotation en grados).",
           {clipP(), P("property", "string", "propiedad", true, kAnimProps),
            P("time", "number", "instante actual de la clave en segundos", true),
            P("new_time", "number", "nuevo instante en segundos (si se mueve)"),
            P("value", "number", "nuevo valor (si se cambia)"),
            P("curve", "integer", "curva 0-7 para esta clave"),
            P("remove", "boolean", "true para borrar esta clave")},
           Mutating | Agent | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               const QString p = a.value("property").toString();
               const QString prop = mapPropName(p);
               const double fromUs = us(a.value("time"));
               const double toUs = a.contains("new_time") ? us(a.value("new_time")) : fromUs;
               const bool remove = a.value("remove").toBool();
               double val = std::numeric_limits<double>::quiet_NaN();
               if (a.contains("value")) {
                   val = a.value("value").toDouble();
                   if (p == QLatin1String("rotation")) val = rad(val);
               }
               s->editKey(id, prop, fromUs, toUs, val, remove);
               if (!remove && a.contains("curve")) {
                   s->setKeyInterpAt(id, prop, std::clamp(a.value("curve").toInt(), 0, 7), toUs);
               }
               return Commands::ok();
           }});

    R.add({"move_keyframes", "Mover keyframes en bloque", "Animación",
           "Desplaza todas las claves del clip situadas en `from` segundos al instante `to` segundos.",
           {clipP(), P("from", "number", "instante origen en segundos", true),
            P("to", "number", "instante destino en segundos", true)},
           Mutating | Agent | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               s->moveKeyframes(id, us(a.value("from")), us(a.value("to")));
               return Commands::ok();
           }});

    R.add({"reset_property", "Restablecer propiedad", "Animación",
           "Devuelve una propiedad del clip, de un efecto o de la capa a su valor por defecto y borra sus claves.",
           {clipP(), P("property", "string", "nombre de la propiedad", true),
            P("effect", "integer", "índice del efecto (-1 o ausente = propiedad del clip)"),
            P("layer", "boolean", "true para restablecer la propiedad de la capa (pista)")},
           Mutating | Agent | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               const QString prop = mapPropName(a.value("property").toString());
               if (a.value("layer").toBool()) s->resetLayerProperty(id, prop);
               else s->resetProperty(id, a.value("effect", -1).toInt(), prop);
               return Commands::ok();
           }});

    R.add({"reset_transform", "Restablecer transformación", "Animación",
           "Restablece posición, escala, giro, ancla y opacidad del clip a sus valores iniciales.",
           {clipP()}, Mutating | Agent | Palette | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               s->resetTransform(id);
               return Commands::ok();
           }});

    R.add({"toggle_layer_keyframe", "Alternar keyframe de capa", "Animación",
           "Pone o quita una clave en el cabezal para una propiedad de transformación de la capa (pista).",
           {clipP(), P("property", "string", "propiedad", true, kAnimProps)},
           Mutating | Agent | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               s->toggleLayerKeyframe(id, mapPropName(a.value("property").toString()));
               return Commands::ok();
           }});

    R.add({"step_frames", "Avanzar o retroceder fotogramas", "Reproducción",
           "Mueve el cabezal un número exacto de fotogramas (positivo avanza, negativo retrocede).",
           {P("frames", "integer", "número de fotogramas", true)},
           Agent,
           [s](const QVariantMap& a) {
               s->stepFrames(a.value("frames").toInt());
               return Commands::ok();
           }});

    // ── edición NLE, capas, portapapeles y medios ───────────────────
    R.add({"roll_clips", "Recorte roll entre dos clips", "Línea de tiempo",
           "Mueve el punto de corte compartido entre dos clips adyacentes sin cambiar la duración total.",
           {P("left", "integer", "id del clip izquierdo", true),
            P("right", "integer", "id del clip derecho", true),
            P("time", "number", "nuevo instante del corte en segundos", true)},
           Mutating | Agent,
           [s, noClip](const QVariantMap& a) {
               const int l = a.value("left").toInt(), r = a.value("right").toInt();
               if (!clipExists(s, l) || !clipExists(s, r)) return Commands::fail(noClip);
               s->rollClips(l, r, us(a.value("time")));
               return Commands::ok();
           }});

    R.add({"slide_clip", "Deslizar clip (slide)", "Línea de tiempo",
           "Desliza un clip a un nuevo inicio ajustando los cortes de sus clips vecinos.",
           {clipP(), P("start", "number", "nuevo inicio en segundos", true)},
           Mutating | Agent | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               s->slideClip(id, us(a.value("start")));
               return Commands::ok();
           }});

    R.add({"move_clip_to_track", "Mover clip a otra pista", "Línea de tiempo",
           "Cambia el clip a la pista indicada por índice.",
           {clipP(), P("track", "integer", "índice de pista destino (0 = inferior)", true)},
           Mutating | Agent | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               s->moveClipToTrack(id, a.value("track").toInt());
               return Commands::ok();
           }});

    R.add({"move_layer", "Reordenar capa", "Línea de tiempo",
           "Mueve una capa de vídeo de la posición `from` a `to` para cambiar el orden de apilado.",
           {P("from", "integer", "índice actual de la capa", true),
            P("to", "integer", "índice destino de la capa", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->moveLayer(a.value("from").toInt(), a.value("to").toInt());
               return Commands::ok();
           }});

    R.add({"set_solo", "Aislar capas en solo", "Línea de tiempo",
           "Muestra únicamente los clips/capas indicados. Con lista vacía [] quita el modo solo.",
           {P("clips", "array", "ids de clips en solo ([] para desactivar)")},
           Agent | Palette,
           [s](const QVariantMap& a) {
               const QVariantList ids = a.value("clips").toList();
               s->setSolo(ids);
               return Commands::ok({{"solo_count", int(ids.size())}});
           }});

    R.add({"mute_track", "Silenciar o activar pista", "Línea de tiempo",
           "Silencia o reactiva una pista de vídeo o de audio.",
           {P("track", "integer", "índice de la pista", true),
            P("muted", "boolean", "true para silenciar, false para activar", true),
            P("audio", "boolean", "true si es pista de audio (false = vídeo)")},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               s->setTrackMuted(a.value("track").toInt(), a.value("audio").toBool(), a.value("muted").toBool());
               return Commands::ok();
           }});

    R.add({"clear_transition", "Quitar transición", "Línea de tiempo",
           "Elimina la transición entre dos clips adyacentes.",
           {P("a", "integer", "id del primer clip", true),
            P("b", "integer", "id del segundo clip", true)},
           Mutating | Agent,
           [s, noClip](const QVariantMap& a) {
               const int idA = a.value("a").toInt(), idB = a.value("b").toInt();
               if (!clipExists(s, idA) || !clipExists(s, idB)) return Commands::fail(noClip);
               s->clearTransition(idA, idB);
               return Commands::ok();
           }});

    R.add({"copy_clips", "Copiar clips", "Edición",
           "Copia los clips indicados al portapapeles interno del editor.",
           {clipsP()}, Agent,
           [s](const QVariantMap& a) {
               const QVariantList ids = a.value("clips").toList();
               if (ids.isEmpty()) return Commands::fail(QObject::tr("Indique al menos un clip para copiar."));
               s->copyClips(ids);
               return Commands::ok({{"count", int(ids.size())}});
           }});

    R.add({"paste_clips", "Pegar clips", "Edición",
           "Pega los clips del portapapeles en la posición actual del cabezal.",
           {}, Mutating | Agent | Palette,
           [s](const QVariantMap&) {
               s->pasteClips();
               return Commands::ok();
           }});

    R.add({"paste_attributes", "Pegar atributos", "Edición",
           "Copia transformación, efectos y estilo del clip en portapapeles al clip indicado.",
           {clipP()}, Mutating | Agent | Palette | NeedsClip,
           [s, noClip](const QVariantMap& a) {
               const int id = a.value("clip").toInt();
               if (!clipExists(s, id)) return Commands::fail(noClip);
               s->pasteAttributes(id);
               return Commands::ok();
           }});

    R.add({"add_media_as_layer", "Añadir medio como capa", "Línea de tiempo",
           "Añade un medio ya importado de la biblioteca como nueva capa encima de las existentes.",
           {P("source", "integer", "id del medio en la biblioteca (ver media en el proyecto)", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               const int id = a.value("source").toInt();
               if (id <= 0) return Commands::fail(QObject::tr("Falta el id del medio (source)."));
               s->addSourceAsLayer(id);
               return Commands::ok();
           }});

    R.add({"rename_media", "Renombrar medio", "Medios",
           "Cambia el nombre visible de un recurso en la biblioteca del proyecto.",
           {P("source", "integer", "id del medio en la biblioteca", true),
            P("name", "string", "nuevo nombre", true)},
           Mutating | Agent,
           [s](const QVariantMap& a) {
               const int id = a.value("source").toInt();
               const QString name = a.value("name").toString().trimmed();
               if (id <= 0 || name.isEmpty()) return Commands::fail(QObject::tr("Indique source y un nombre no vacío."));
               s->renameMedia(id, name);
               return Commands::ok();
           }});

    // ── vista, espacio de trabajo, subtítulos y control de trabajos ─
    R.add({"set_layer_mode", "Cambiar vista Editor / Animador", "Interfaz",
           "Conmuta entre la línea de tiempo por capas (Animador, true) y la edición por pistas (Editor, false).",
           {P("enabled", "boolean", "true = Animador (capas), false = Editor (pistas)", true)},
           Agent | Palette,
           [s](const QVariantMap& a) {
               const bool on = a.value("enabled").toBool();
               s->setLayerMode(on);
               return Commands::ok({{"layer_mode", on}});
           }});

    R.add({"activate_comp", "Activar composición por ruta", "Composición",
           "Salta directamente a la composición indicada por ruta de ids de precomposición ([] = proyecto principal).",
           {P("comp_path", "array", "lista de source ids desde la raíz ([] = proyecto principal)", true)},
           Agent,
           [s](const QVariantMap& a) {
               s->activateComp(a.value("comp_path").toList());
               return Commands::ok();
           }});

    R.add({"set_proxy_mode", "Modo de proxies", "Medios",
           "Activa o desactiva la reproducción con proxies para material pesado (off, half, quarter).",
           {P("mode", "string", "modo de proxy", true, {"off", "half", "quarter"})},
           Agent | Palette,
           [s](const QVariantMap& a) {
               const QString m = a.value("mode").toString();
               const int idx = m == QLatin1String("quarter") ? 2 : m == QLatin1String("half") ? 1 : 0;
               s->setProxyMode(idx);
               return Commands::ok({{"mode", m}, {"index", idx}});
           }});

    R.add({"apply_subtitle_style_to_all", "Aplicar estilo a todos los subtítulos", "Subtítulos",
           "Aplica el estilo global de subtítulos actual a todos los clips de subtítulo del proyecto.",
           {}, Mutating | Agent | Palette,
           [s](const QVariantMap&) {
               s->applySubtitleStyleToAll();
               return Commands::ok();
           }});

    R.add({"cancel_export", "Cancelar exportación", "Exportar e importar",
           "Detiene la exportación de vídeo en curso, si hay una activa.",
           {}, Agent,
           [s](const QVariantMap&) {
               const bool was = s->exporting();
               s->cancelExport();
               return Commands::ok({{"cancelled", was}});
           }});

    R.add({"cancel_tracking", "Cancelar seguimiento", "Seguimiento",
           "Detiene el análisis de seguimiento o estabilización en curso, si hay uno activo.",
           {}, Agent,
           [s](const QVariantMap&) {
               const bool was = s->tracking();
               s->cancelTracking();
               return Commands::ok({{"cancelled", was}});
           }});
}

} // namespace dcore::studio
