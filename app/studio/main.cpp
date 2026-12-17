// Deathcore Studio — escritorio (macOS y Windows). Interfaz Qt Quick sobre el
// núcleo C++ y el motor Vulkan.
//
//   dcore_studio                       (escena de prueba: carta de ajuste + capa)
//   dcore_studio --video clip.mp4      (abre ese video como clip principal)
//   dcore_studio --capture ui.png --capture-after 2500   (captura la ventana y sale)
//   dcore_studio --effect sepia --effect vignette --seek 3.5 --play   (estado inicial, útil para capturas)
#include "studio_controller.h"
#include "expressions.h"
#include "commands.h"
#include <QJsonDocument>
#include <QJsonObject>
#include "fx_thumbs.h"
#include "app_log.h"
#include "magic_controller.h"
#include "text_editing.h"
#include "mcp_server.h"
#include "vosk_transcriber.h"
#include <QTextStream>
#include "media_strips.h"
#include "../../platform/desktop/audio_decoder.h"
#include <QSysInfo>
#include <QLibraryInfo>
#include <QCommandLineParser>
#include <QLocale>
#include <QSettings>
#include <QTranslator>
#include <QDir>
#include <QRegularExpression>
#include <algorithm>
#include <QFileInfo>
#include <QFile>
#include <QMouseEvent>
#include <QUrl>
#include <functional>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQuickItem>
#include <QTimer>
#include <memory>
extern "C" {
#include <libavcodec/avcodec.h>
}

#ifndef DCORE_ASSETS_DIR
#define DCORE_ASSETS_DIR "assets"
#endif

namespace {
// Paquete autónomo: los shaders van en la carpeta de recursos del paquete.
//   macOS   → Contents/Resources/shaders (dentro del .app)
//   Windows → assets/shaders (junto al ejecutable)
//   Linux   → assets/shaders (junto al ejecutable)
// Sin ellos (compilación de desarrollo) se usa el árbol de fuentes.
QString defaultAssetsDir() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates{appDir + QStringLiteral("/../Resources"),
                                 appDir + QStringLiteral("/assets"),
                                 appDir};
    for (const QString& c : candidates) {
        const QDir res(c);
        if (res.exists(QStringLiteral("shaders/fullscreen.vert.spv"))) return res.absolutePath();
    }
    return QStringLiteral(DCORE_ASSETS_DIR);
}
// MoltenVK empaquetado: el cargador de Vulkan lo encuentra por su manifiesto ICD.
// Se fija antes de crear la instancia Vulkan y solo si el usuario no eligió otro.
void useBundledVulkanDriver() {
    const QString icd = QCoreApplication::applicationDirPath()
                      + QStringLiteral("/../Resources/vulkan/icd.d/MoltenVK_icd.json");
    if (!QFileInfo::exists(icd) || qEnvironmentVariableIsSet("VK_DRIVER_FILES") || qEnvironmentVariableIsSet("VK_ICD_FILENAMES")) return;
    qputenv("VK_DRIVER_FILES", QFileInfo(icd).absoluteFilePath().toUtf8());
}
}  // namespace

int main(int argc, char* argv[]) {
    // QApplication (no solo QGuiApplication): en Windows los menús de clic
    // derecho y la barra de menús de Qt.labs.platform se dibujan con QMenu.
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(":/qt/qml/DeathcoreStudio/icons/app_icon.png")));
    useBundledVulkanDriver();
    // Perfil aislado: ajustes, registros y autoguardado propios (otra carpeta
    // de datos). "--profile nombre" o DCORE_PROFILE; las capturas automáticas
    // (--capture) usan el perfil "Pruebas" por defecto para no tocar jamás la
    // sesión del usuario.
    QString profile = qEnvironmentVariable("DCORE_PROFILE");
    {
        const QStringList a = app.arguments();
        for (int i = 1; i < a.size(); ++i) {
            if (a[i] == QLatin1String("--profile") && i + 1 < a.size()) profile = a[i + 1];
            else if (a[i].startsWith(QLatin1String("--profile="))) profile = a[i].mid(10);
        }
        if (profile.isEmpty() && (a.contains(QLatin1String("--capture")) || std::any_of(a.begin(), a.end(), [](const QString& x) { return x.startsWith(QLatin1String("--capture=")); })))
            profile = QStringLiteral("Pruebas");
        profile.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _-]")));
    }
    QGuiApplication::setApplicationName(profile.isEmpty() ? QStringLiteral("Deathcore Studio")
                                                          : QStringLiteral("Deathcore Studio (%1)").arg(profile));
    QGuiApplication::setOrganizationName(QStringLiteral("Deathcore"));
    QGuiApplication::setApplicationVersion(QStringLiteral(DCORE_VERSION));

    // La plataforma instala las fábricas que el núcleo usa: la de efectos y
    // la de decodificadores de audio (el núcleo no sabe de GPU ni de
    // decodificación: solo consume lo que le dan).
    dcore::installAudioDecoderFactory();

    // El registro va primero: así recoge también lo que pase al arrancar.
    using dcore::studio::AppLog;
    AppLog::install();
    AppLog::post(AppLog::Info, QStringLiteral("App"), QStringLiteral("Deathcore Studio %1 · Qt %2 · %3 (%4) · %5")
        .arg(QCoreApplication::applicationVersion(), QLibraryInfo::version().toString(), QSysInfo::prettyProductName(),
             QSysInfo::currentCpuArchitecture(), QGuiApplication::platformName()));
    AppLog::post(AppLog::Info, QStringLiteral("App"), QStringLiteral("Registro de esta sesión: %1")
        .arg(AppLog::instance()->filePath().isEmpty() ? QStringLiteral("(no se pudo crear el archivo)") : AppLog::instance()->filePath()));

    // ── Idioma ─────────────────────────────────────────────────────────
    // La interfaz usa qsTr() en todo (1170 cadenas), pero hasta ahora no
    // había catálogos: solo se podía publicar en español. El idioma sale de
    // los ajustes ("ui/language": system|es|en), y se puede forzar con la
    // variable DCORE_LANG.
    {
        const QString forced = qEnvironmentVariable("DCORE_LANG");
        QString lang = forced;
        if (lang.isEmpty()) {
            const QString stored = QSettings().value(QStringLiteral("ui/language"), QStringLiteral("system")).toString();
            lang = (stored == QLatin1String("system") || stored.isEmpty())
                       ? QLocale::system().name().section(QLatin1Char('_'), 0, 0)
                       : stored;
        }
        if (lang.isEmpty() || lang == QLatin1String("es")) {
            // El español es el idioma de origen: no hace falta traductor.
            dcore::studio::AppLog::post(dcore::studio::AppLog::Info, QStringLiteral("App"),
                                         QStringLiteral("Idioma: es (idioma de origen)"));
        } else {
            auto* tr = new QTranslator(&app);
            if (tr->load(QStringLiteral(":/i18n/deathcore_%1.qm").arg(lang))) {
                app.installTranslator(tr);
                dcore::studio::AppLog::post(dcore::studio::AppLog::Info, QStringLiteral("App"),
                                             QStringLiteral("Idioma: %1").arg(lang));
            } else {
                delete tr;
                dcore::studio::AppLog::post(dcore::studio::AppLog::Warning, QStringLiteral("App"),
                                             QStringLiteral("No se encontro la traduccion para «%1»; se usa el español.").arg(lang));
            }
        }
    }
    {   // licencia del FFmpeg enlazado: la de distribución debe ser LGPL
        const QString lic = QString::fromUtf8(avcodec_license());
        AppLog::post(lic.startsWith(QLatin1String("GPL")) ? AppLog::Warning : AppLog::Info, QStringLiteral("App"),
            QStringLiteral("FFmpeg %1 · licencia: %2").arg(QString::fromUtf8(av_version_info()), lic));
    }
    if (argc > 1) AppLog::post(AppLog::Debug, QStringLiteral("App"), QStringLiteral("Argumentos: %1").arg(app.arguments().mid(1).join(' ')));
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] {
        AppLog::post(AppLog::Info, QStringLiteral("App"), QStringLiteral("Cierre de la aplicación."));
        dcore::studio::MediaStrips::instance()->shutdown();
    });

    QCommandLineParser cli;
    cli.addHelpOption();
    QCommandLineOption videoOpt("video", "Video para el clip principal.", "archivo");
    QCommandLineOption sizeOpt("preview-size", "Tamaño interno de la vista previa (1280x720).", "AxB", "1280x720");
    QCommandLineOption captureOpt("capture", "Guarda una captura de la ventana y sale.", "png");
    QCommandLineOption afterOpt("capture-after", "Milisegundos antes de capturar.", "ms", "2500");
    QCommandLineOption assetsOpt("assets", "Carpeta de shaders del motor.", "dir", defaultAssetsDir());
    QCommandLineOption effectOpt("effect", "Efecto inicial sobre el clip principal (repetible).", "nombre");
    QCommandLineOption seekOpt("seek", "Segundo en el que se sitúa el cabezal al abrir.", "s");
    QCommandLineOption playOpt("play", "Empieza a reproducir al abrir.");
    QCommandLineOption captureLogOpt("capture-log", "Guarda también una captura de la ventana Log (si está abierta).", "png");
    QCommandLineOption actionOpt("action", "Acción de prueba (repetible, en orden, cada 400 ms): "
        "import:ruta | seek:s | split[:clip] | remove:clip[:ripple] | dup:clip | effect:clip:nombre | "
        "move:clip:s | trim:clip:left|right:s | track:clip:n | speed:clip:x | undo | redo | log | logfilter:nivel[:texto] | "
        "hidetimeline | asserttimeline", "acción");
    QCommandLineOption profileOpt("profile", "Perfil aislado (ajustes, registros y autoguardado propios).", "nombre");
    QCommandLineOption mcpOpt("mcp", "Habla MCP (Model Context Protocol) por la entrada/salida estandar: la app queda como servidor de herramientas para un agente.");
    QCommandLineOption bridgeOpt("bridge", "Con --mcp: reenvía stdin/stdout al servidor MCP HTTP de la ventana viva de Deathcore Studio (y la abre si está cerrada).");
    QCommandLineOption fromOpt("from", "Con --mcp --bridge: identifica qué cliente conecta (claude-app, codex, antigravity).", "cliente");
    QCommandLineOption voskOpt("vosk-transcribe", "Modo interno: transcribe un audio con el motor de voz (la app lo llama en un proceso aparte, para que una biblioteca ajena no tumbe la app).",
        "idioma|pcm");
    cli.addOptions({profileOpt, videoOpt, sizeOpt, captureOpt, captureLogOpt, afterOpt, assetsOpt, effectOpt, seekOpt, playOpt, actionOpt, mcpOpt, bridgeOpt, fromOpt, voskOpt});
    cli.process(app);

    // Puente stdio -> HTTP: sin ventana ni motor Vulkan; habla con la instancia viva.
    if (cli.isSet(mcpOpt) && cli.isSet(bridgeOpt)) {
        return dcore::studio::McpServer::runStdioBridge(
            dcore::studio::McpServer::kDefaultHttpPort, cli.value(fromOpt));
    }

    // El modo de transcripción: sin ventana y sin interfaz (lo llama la propia
    // app en un proceso aparte ✓).
    if (cli.isSet(voskOpt)) {
        const QStringList parts = cli.value(voskOpt).split(QLatin1Char(','));
        QTextStream out(stdout);
        if (parts.size() != 2) {
            out << QStringLiteral("{\"error\":\"Faltan el modelo y el audio.\"}") << Qt::endl;
            return 1;
        }
        return dcore::studio::runVoskTranscribe(parts.at(0), parts.at(1), 42, out);
    }

    int pw = 1280, ph = 720;
    if (const auto parts = cli.value(sizeOpt).split('x'); parts.size() == 2) {
        pw = std::max(16, parts[0].toInt());
        ph = std::max(16, parts[1].toInt());
    }

    // Tipografías de la marca, incrustadas en el ejecutable.
    for (const char* f : {"Manrope-Variable.ttf", "IBMPlexMono-Regular.ttf", "IBMPlexMono-Medium.ttf"})
        QFontDatabase::addApplicationFont(QStringLiteral(":/qt/qml/DeathcoreStudio/fonts/") + QLatin1String(f));
    QFont base(QStringLiteral("Manrope"));
    base.setPixelSize(13);
    QGuiApplication::setFont(base);

    // Estilo base de Qt Quick Controls: todos los controles se redibujan con
    // los tokens de Theme.qml; Basic es el único que lo permite por completo.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    const bool isAutomated = cli.isSet(actionOpt) || cli.isSet(captureOpt) || cli.isSet(mcpOpt);
    const bool loadDemo = isAutomated || !cli.value(videoOpt).isEmpty() || !cli.values(effectOpt).isEmpty();
    dcore::studio::StudioController studio(cli.value(assetsOpt), pw, ph, cli.value(videoOpt), cli.values(effectOpt), loadDemo);
    // Registro único de órdenes: lo usan ⌘P, el servidor MCP y --action cmd:…
    dcore::studio::registerBuiltinCommands(*dcore::studio::Commands::instance(), studio);
    // En modo prueba (--action / --capture / --mcp) no salen la pantalla de inicio ni la bienvenida.
    studio.setTestMode(isAutomated);
    if (cli.isSet(seekOpt) || cli.isSet(playOpt)) {
        const double us = cli.value(seekOpt).toDouble() * 1e6;
        const bool play = cli.isSet(playOpt);
        auto once = std::make_shared<QMetaObject::Connection>();
        *once = QObject::connect(&studio, &dcore::studio::StudioController::projectChanged, &studio, [&studio, us, play, once] {
            QObject::disconnect(*once);
            studio.seek(us);
            if (play) studio.setPlaying(true);
        });
    }

    dcore::studio::installExpressions();   // tipo «Expresión» + evaluador (antes de la interfaz)
    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("fx"), new dcore::studio::FxThumbProvider);   // el motor QML se queda con él
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("DeathcoreStudio", "Main");

    // Servidor MCP: la aplicación se convierte en un servidor de herramientas
    // para un agente. Las órdenes son las del mismo registro que usa la paleta
    // ⌘K, así que un agente puede hacer exactamente lo mismo que la persona
    // (ni más ni menos).
    std::unique_ptr<dcore::studio::McpServer> mcp;
    if (cli.isSet(mcpOpt)) {
        mcp = std::make_unique<dcore::studio::McpServer>(&engine, &app);
        mcp->start();
        // La ventana tiene que tener el foco: los atajos de teclado (y las
        // teclas que el agente mande) solo saltan si la ventana está activa.
        for (QWindow* w : QGuiApplication::allWindows()) {
            if (w->isVisible()) { w->requestActivate(); w->raise(); }
        }
        AppLog::post(AppLog::Info, QStringLiteral("MCP"), QStringLiteral("Servidor MCP escuchando por la entrada/salida estándar."));
    } else if (!isAutomated) {
        // Modo escritorio normal: servidor MCP HTTP en vivo (127.0.0.1:47930/mcp)
        // conectado al controlador Magic para ver en tiempo real lo que editan
        // Claude, Claude Code, ChatGPT/Codex y Antigravity.
        mcp = std::make_unique<dcore::studio::McpServer>(&engine, &app);
        dcore::studio::MagicController::instance()->attachServer(mcp.get());
    }

    // Acciones de prueba: recorren el mismo camino que la interfaz (señales en
    // cola hacia el hilo del motor). Sirven para verificar la edición sin ratón.
    //
    // El código de salida cuando una acción de prueba FALLA (la línea de tiempo
    // oculta, …). Vive aquí, fuera del bloque de acciones, para que lo vean
    // el temporizador de la captura y el final de app.exec(): el proceso sale
    // con un código ≠ 0 y la prueba lo ve. Sin esto, una app que siempre
    // devuelve 0 parecería correcta aunque la acción hubiera fallado.
    auto actionFailure = std::make_shared<int>(0);
    if (cli.isSet(actionOpt)) {
        auto actions = std::make_shared<QStringList>(cli.values(actionOpt));
        auto run = std::make_shared<std::function<void()>>();
        *run = [&studio, &engine, actions, run, actionFailure] {
            if (actions->isEmpty()) return;
            const QString raw = actions->takeFirst();
            const QStringList a = raw.split(':');
            int delay = 400;
            const QString op = a.value(0);
            auto num = [&](int i) { return a.value(i).toDouble(); };
            if (op == "import") studio.importMedia(QUrl::fromLocalFile(QFileInfo(a.mid(1).join(':')).absoluteFilePath()));
            else if (op == "seek") studio.seek(num(1) * 1e6);
            else if (op == "scrub") {        // scrub:desde:hasta:pasos:ms  (arrastre del cabezal)
                const double a0 = num(1), a1 = num(2);
                const int steps = std::max(2, a.value(3).toInt()), every = std::max(5, a.value(4).toInt());
                for (int i = 0; i < steps; ++i)
                    QTimer::singleShot(i * every, &studio, [&studio, a0, a1, i, steps] { studio.seek((a0 + (a1 - a0) * i / (steps - 1)) * 1e6); });
                delay = steps * every + 100;
            }
            else if (op == "split") studio.split(a.value(1).toInt());
            else if (op == "remove") studio.removeClip(a.value(1).toInt(), a.value(2) == "ripple");
            else if (op == "dup") studio.duplicateClip(a.value(1).toInt());
            else if (op == "effect") studio.addEffect(a.value(1).toInt(), a.value(2));
            else if (op == "move") { studio.beginGesture(); studio.moveClip(a.value(1).toInt(), num(2) * 1e6); studio.endGesture(true); }
            else if (op == "trim") { studio.beginGesture(); studio.trimClip(a.value(1).toInt(), a.value(2) == "left", num(3) * 1e6); studio.endGesture(true); }
            else if (op == "track") studio.moveClipToTrack(a.value(1).toInt(), a.value(2).toInt());
            else if (op == "speed") studio.setClipSpeed(a.value(1).toInt(), num(2));
            else if (op == "export") {
                // export:ruta:ancho:alto:fps:h264|hevc|prores|png|wav|mp3[:calidad[:noaudio]]
                // (con "png" la ruta es una carpeta: una imagen por fotograma;
                //  con "wav"/"mp3" el archivo es de SOLO AUDIO)
                const QString path = QFileInfo(a.value(1)).absoluteFilePath();
                const QString fmt = a.value(5);
                const QString formato = fmt == "prores" ? "prores" : (fmt == "png" ? "png"
                                       : (fmt == "wav" ? "wav" : (fmt == "mp3" ? "mp3" : "")));
                studio.startExport(QVariantMap{{"path", path}, {"width", a.value(2).toInt()}, {"height", a.value(3).toInt()},
                    {"fps", num(4)}, {"hevc", fmt == "hevc"},
                    {"format", formato},
                    {"quality", a.size() > 6 ? a.value(6).toInt() : 1},
                    {"audio", a.value(7) != "noaudio"}});
            }
            else if (op == "manual") {   // manual[:sección]  (capturas y pruebas de interfaz)
                if (!engine.rootObjects().isEmpty())
                    if (auto* d = engine.rootObjects().first()->findChild<QObject*>("manualDialog"))
                        QMetaObject::invokeMethod(d, "openAt", Q_ARG(QVariant, a.value(1).toInt()));
            }
            else if (op == "settingsdialog") {   // abre Preferencias (para capturas y pruebas de interfaz)
                if (!engine.rootObjects().isEmpty())
                    if (auto* d = engine.rootObjects().first()->findChild<QObject*>("settingsDialog")) QMetaObject::invokeMethod(d, "open");
            }
            else if (op == "shortcutsdialog") {  // abre el registro de atajos (idem)
                if (!engine.rootObjects().isEmpty())
                    if (auto* d = engine.rootObjects().first()->findChild<QObject*>("shortcutsDialog")) QMetaObject::invokeMethod(d, "open");
            }
            else if (op == "magicpopover") {     // magicpopover[:claude|codex|antigravity|local]  abre el panel Magic (capturas y pruebas)
                if (!a.value(1).isEmpty()) dcore::studio::MagicController::instance()->setActiveTab(a.value(1));
                if (!engine.rootObjects().isEmpty())
                    if (auto* d = engine.rootObjects().first()->findChild<QObject*>("magicPopover")) QMetaObject::invokeMethod(d, "open");
            }
            else if (op == "magicconnect") {     // magicconnect:<claudeDesktop|claudeCode|codex|antigravity>[:off]  (pruebas)
                if (a.value(2) == "off") dcore::studio::MagicController::instance()->disconnectClient(a.value(1));
                else dcore::studio::MagicController::instance()->connectClient(a.value(1));
            }
            else if (op == "exportdialog") {
                // exportdialog[:formato]  (abre el diálogo de exportación; con
                // formato, lo deja puesto: wav, mp3, h264…)
                if (!engine.rootObjects().isEmpty())
                    if (auto* d = engine.rootObjects().first()->findChild<QObject*>("exportDialog")) {
                        QMetaObject::invokeMethod(d, "openSetup");
                        if (!a.value(1).isEmpty()) d->setProperty("format", a.value(1));
                    }
            }
            else if (op == "compdialog") {
                if (!engine.rootObjects().isEmpty())
                    if (auto* d = engine.rootObjects().first()->findChild<QObject*>("compDialog")) QMetaObject::invokeMethod(d, "openSetup");
            }
            else if (op == "cancelexport") studio.cancelExport();
            else if (op == "save") studio.saveProjectAs(QUrl::fromLocalFile(QFileInfo(a.mid(1).join(':')).absoluteFilePath()));
            else if (op == "open") studio.openProject(QUrl::fromLocalFile(QFileInfo(a.mid(1).join(':')).absoluteFilePath()));
            else if (op == "new") studio.newProject();
            else if (op == "text") studio.addText();
            else if (op == "textstyle") {   // textstyle:clip:clave=valor[:clave=valor...]
                QVariantMap m;
                for (const QString& kv : a.mid(2)) m[kv.section('=', 0, 0)] = kv.section('=', 1).replace("\\n", "\n");
                studio.setTextStyle(a.value(1).toInt(), m);
            }
            else if (op == "anim") studio.setClipAnimation(a.value(1).toInt(), QVariantMap{{"animIn", a.value(2)}, {"animOut", a.value(3)}, {"loop", a.value(4, "none")}});
            else if (op == "fit") studio.setFitMode(a.value(1).toInt(), a.value(2).toInt());
            else if (op == "interp") studio.setKeyInterp(a.value(1).toInt(), -1, "*", a.value(2).toInt(), true);
            else if (op == "movekey") studio.moveKeyframes(a.value(1).toInt(), num(2) * 1e6, num(3) * 1e6);
            else if (op == "precomp") { QVariantList ids; for (const QString& x : a.value(1).split(',')) ids << x.toInt(); studio.precompose(ids, a.value(2)); }
            else if (op == "opencomp") studio.openComp(a.value(1).toInt());
            else if (op == "closecomp") studio.closeComp(1);
            else if (op == "canvas") studio.setCanvas(a.value(1).toInt(), a.value(2).toInt());
            else if (op == "ducking") studio.setDucking(a.value(1) != "0", a.size() > 2 ? num(2) : studio.duckingAmount());
            else if (op == "import_subtitles") studio.importSubtitles(QFileInfo(a.mid(1).join(':')).absoluteFilePath());
            else if (op == "export_subtitles") studio.exportSubtitles(QFileInfo(a.mid(1).join(':')).absoluteFilePath());
            else if (op == "panel") {        // panel:id  (abre un panel acoplable a la derecha)
                if (auto* w = engine.singletonInstance<QObject*>("DeathcoreStudio", "WorkspaceLayout"))
                    QMetaObject::invokeMethod(w, "focusPanel", Q_ARG(QVariant, a.value(1)), Q_ARG(QVariant, "right"));
            }
            else if (op == "insptab") {      // insptab:transform|text|color|effects|animation|masks|3d|audio|clip|subs|track
                if (!engine.rootObjects().isEmpty())
                    if (auto* i = engine.rootObjects().first()->findChild<QObject*>("inspector"))
                        QMetaObject::invokeMethod(i, "showTab", Q_ARG(QVariant, a.value(1)));
            }
            else if (op == "tracker") {      // tracker:on|off|region  (la herramienta del seguimiento)
                // Enciende o apaga la herramienta del seguimiento en el visor
                // (el recuadro y el punto) ✓, y con «region» escribe un
                // recuadro en el motor para comprobarlo ✓.
                if (!engine.rootObjects().isEmpty()) {
                    if (auto* v = engine.rootObjects().first()->findChild<QObject*>("trackerOverlay")) {
                        if (a.value(1) == "on") QMetaObject::invokeMethod(v, "beginTool");
                        else QMetaObject::invokeMethod(v, "endTool");
                    }
                }
            }
            else if (op == "hidetimeline") {
                // hidetimeline  (simula la falla que la guardia tiene que
                // arreglar: la línea de tiempo oculta y sin altura guardada).
                // Se rearma la MISMA guardia del arranque (runTimelineGuard):
                // así la prueba mide la guardia de verdad, no una llamada
                // suelta a la reparación.
                if (!engine.rootObjects().isEmpty()) {
                    auto* root = engine.rootObjects().first();
                    if (auto* tl = root->findChild<QObject*>("timelinePanel"))
                        tl->setProperty("visible", false);
                    if (auto* wl = engine.singletonInstance<QObject*>("DeathcoreStudio", "WorkspaceLayout"))
                        wl->setProperty("timelineHeight", 0);
                    if (!QMetaObject::invokeMethod(root, "runTimelineGuard")) {
                        AppLog::post(AppLog::Error, QStringLiteral("Prueba"),
                                     QStringLiteral("hidetimeline: la ventana no tiene guardia de arranque"));
                        if (*actionFailure == 0) *actionFailure = 4;
                    }
                }
            }
            else if (op == "asserttimeline") {
                // asserttimeline  (la línea de tiempo tiene que verse al
                // arrancar: visible, con altura ≥ 160 px y con la guardia de
                // arranque evaluada). Si no se cumple, la acción FALLA:
                // queda en el registro con un texto inequívoco y el proceso
                // sale con un código ≠ 0 (así la prueba no puede pasar por
                // alto un fallo).
                //
                // Reintenta: el panel puede tardar en maquetarse (en una
                // máquina cargada, el primer repartoido de altura llega
                // tarde) y la guardia necesita ese primer repartoido.
                auto check = std::make_shared<std::function<void(int)>>();
                *check = [&engine, check, actionFailure](int attempt) {
                    bool panelOk = false;
                    bool guardOk = false;
                    QString detail;
                    if (!engine.rootObjects().isEmpty()) {
                        auto* root = engine.rootObjects().first();
                        if (auto* obj = root->findChild<QObject*>("timelinePanel")) {
                            auto* item = qobject_cast<QQuickItem*>(obj);
                            const bool vis = item && item->isVisible();
                            const double h = item ? item->height() : 0.0;
                            panelOk = vis && h >= 160.0;
                            detail = QStringLiteral("visible=%1 · altura=%2 px")
                                         .arg(vis ? QStringLiteral("sí") : QStringLiteral("no"))
                                         .arg(h, 0, 'f', 1);
                        } else {
                            detail = QStringLiteral("no se encontró el panel «timelinePanel»");
                        }
                        // La guardia de arranque tiene que haber evaluado el
                        // panel: si desaparece, esto se queda en false y la
                        // acción falla (la protección se ha perdido).
                        guardOk = root->property("timelineGuardChecked").toBool();
                    } else {
                        detail = QStringLiteral("no hay ventana");
                    }
                    const bool ok = panelOk && guardOk;
                    if (!ok && attempt < 8) {
                        QTimer::singleShot(300, &engine, [check, attempt] { (*check)(attempt + 1); });
                        return;
                    }
                    if (ok) {
                        AppLog::post(AppLog::Info, QStringLiteral("Prueba"),
                                     QStringLiteral("asserttimeline OK · %1 · guardia=%2")
                                         .arg(detail, guardOk ? QStringLiteral("evaluada")
                                                             : QStringLiteral("NO evaluada")));
                    } else {
                        AppLog::post(AppLog::Error, QStringLiteral("Prueba"),
                                     QStringLiteral("asserttimeline FALLÓ · %1 · guardia=%2")
                                         .arg(detail, guardOk ? QStringLiteral("evaluada")
                                                             : QStringLiteral("NO evaluada")));
                        if (*actionFailure == 0) *actionFailure = 3;
                    }
                };
                (*check)(0);
            }
            else if (op == "seltrack") {     // seltrack:índice[:a]  elegir la cabecera de una pista
                if (!engine.rootObjects().isEmpty())
                    QMetaObject::invokeMethod(engine.rootObjects().first(), "selectTrack",
                                              Q_ARG(QVariant, a.value(1).toInt()), Q_ARG(QVariant, a.value(2) == QLatin1String("a")));
            }
            else if (op == "select") {
                // Elegir un clip (como si se hubiera hecho clic): lo que
                // depende de la selección (el inspector, los atajos) lo ve.
                if (!engine.rootObjects().isEmpty())
                    QMetaObject::invokeMethod(engine.rootObjects().first(), "select",
                                              Q_ARG(QVariant, a.value(1).toInt()));
            }
            else if (op == "key") {
                // key:Right[:Shift][:Ctrl][:Alt] — se synthesiza la pulsación
                // en la ventana: sirve para probar los atajos de teclado sin
                // ratón (y para que un agente pueda usarlos).
                static const QHash<QString, int> keys{
                    {"Left", Qt::Key_Left}, {"Right", Qt::Key_Right}, {"Up", Qt::Key_Up}, {"Down", Qt::Key_Down},
                    {"Space", Qt::Key_Space}, {"Return", Qt::Key_Return}, {"Enter", Qt::Key_Enter}, {"Tab", Qt::Key_Tab},
                    {"Escape", Qt::Key_Escape}, {"Delete", Qt::Key_Delete}, {"Backspace", Qt::Key_Backspace},
                    {"Home", Qt::Key_Home}, {"End", Qt::Key_End}, {"PgUp", Qt::Key_PageUp}, {"PgDown", Qt::Key_PageDown},
                    {"F9", Qt::Key_F9}, {"F3", Qt::Key_F3}, {"BracketLeft", Qt::Key_BracketLeft},
                    {"BracketRight", Qt::Key_BracketRight}, {"Comma", Qt::Key_Comma}, {"Period", Qt::Key_Period}};
                const QString name = a.value(1);
                int code = keys.value(name, 0);
                if (code == 0 && name.size() == 1) {
                    const QChar c = name.at(0).toUpper();
                    if (c.isLetterOrNumber()) code = c.toLatin1();
                }
                if (code == 0) { AppLog::post(AppLog::Warning, QStringLiteral("Prueba"), QStringLiteral("Tecla desconocida: %1").arg(name)); }
                else {
                    Qt::KeyboardModifiers mods = Qt::NoModifier;
                    for (int i = 2; i < a.size(); ++i) {
                        const QString m = a.value(i);
                        if (m.compare(QLatin1String("Shift"), Qt::CaseInsensitive) == 0) mods |= Qt::ShiftModifier;
                        else if (m.compare(QLatin1String("Ctrl"), Qt::CaseInsensitive) == 0) mods |= Qt::ControlModifier;
                        else if (m.compare(QLatin1String("Alt"), Qt::CaseInsensitive) == 0) mods |= Qt::AltModifier;
                    }
                    // Sin ventana con el foco (una prueba sin pantalla), la
                    // tecla va a la ventana principal: así llega a quien tenga
                    // el foco dentro de ella.
                    QWindow* w = QGuiApplication::focusWindow();
                    if (!w && !engine.rootObjects().isEmpty())
                        w = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
                    if (w) {
                        QKeyEvent press(QEvent::KeyPress, code, mods);
                        QKeyEvent release(QEvent::KeyRelease, code, mods);
                        QGuiApplication::sendEvent(w, &press);
                        QGuiApplication::sendEvent(w, &release);
                    }
                }
            }
            else if (op == "focustext") {
                // focustext  (enfoca el primer campo de texto VISIBLE de la
                // ventana principal: para probar que los atajos se apartan
                // mientras se escribe, sin ratón).
                if (!engine.rootObjects().isEmpty()) {
                    auto* qwin = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
                    for (auto* o : engine.rootObjects().first()->findChildren<QObject*>()) {
                        auto* item = qobject_cast<QQuickItem*>(o);
                        if (!item || !item->isVisible()) continue;
                        if (item->window() != qwin) continue;
                        if (!dcore::studio::isTextEditingObject(item)) continue;
                        if (qwin) qwin->requestActivate();
                        item->forceActiveFocus();
                        item->setProperty("focus", true);
                        const bool ok = qwin && qwin->activeFocusItem() == item;
                        if (!ok) {
                            // La ventana no puede tomar el foco del sistema
                            // (en una prueba automatizada lo tiene el
                            // terminal): el estado se pone a mano. Lo que se
                            // prueba aquí es el GUARDIÁN (el atajo se aparta),
                            // no la detección del foco (que tiene su propia
                            // prueba unitaria).
                            studio.setTextEditing(true);
                        }
                        AppLog::post(AppLog::Info, "Prueba",
                                     QStringLiteral("focustext → %1 · %2").arg(
                                         QString::fromLatin1(item->metaObject()->className()),
                                         ok ? QStringLiteral("con el foco del teclado")
                                            : QStringLiteral("sin foco del sistema (estado puesto a mano)")));
                        break;
                    }
                }
            }
            else if (op == "play") studio.setPlaying(true);
            else if (op == "pause") studio.setPlaying(false);
            else if (op == "wait") {}
            else if (op == "sleep") delay = std::max(0, a.value(1).toInt());   // sleep:ms
            else if (op == "undo") studio.undo();
            else if (op == "redo") studio.redo();
            else if (op == "prop") studio.setProperty(a.value(1).toInt(), a.value(2).toInt(), a.value(3), num(4));
            else if (op == "trans") studio.setTransition(a.value(1).toInt(), a.value(2).toInt(), a.value(3).toInt(), num(4) * 1e6);
            else if (op == "key") studio.toggleKeyframe(a.value(1).toInt(), a.value(2).toInt(), a.value(3));
            else if (op == "inspscroll") {   // inspscroll:y  (desplaza el inspector, para capturas)
                if (!engine.rootObjects().isEmpty())
                    if (auto* f = engine.rootObjects().first()->findChild<QObject*>("inspectorScroll")) f->setProperty("contentY", num(1));
            }
            else if (op == "animtab") {      // animtab:in|loop|out
                if (!engine.rootObjects().isEmpty())
                    if (auto* p = engine.rootObjects().first()->findChild<QObject*>("animPanel")) p->setProperty("tab", a.value(1));
            }
            else if (op == "cmd") {          // cmd:nombre[:{json}]  (cualquier orden del registro)
                const QJsonObject args = QJsonDocument::fromJson(a.mid(2).join(':').toUtf8()).object();
                const QVariantMap r = dcore::studio::Commands::instance()->run(a.value(1), args.toVariantMap());
                AppLog::post(r.value("ok").toBool() ? AppLog::Info : AppLog::Warning, QStringLiteral("Prueba"),
                             QStringLiteral("cmd %1 → %2").arg(a.value(1), QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(r)).toJson(QJsonDocument::Compact)).left(400)));
            }
            else if (op == "workspace") {    // workspace:0..3  (Editar, Color, Audio, Subtítulos)
                if (!engine.rootObjects().isEmpty())
                    if (auto* t = engine.rootObjects().first()->findChild<QObject*>("topBar")) t->setProperty("workspace", a.value(1).toInt());
            }
            else if (op == "layers") studio.setLayerMode(a.value(1) != QLatin1String("0"));   // layers:1 = modo capas
            else if (op == "expand") {        // expand:clipId[:all|P|S|R|T|A|anim]
                if (!engine.rootObjects().isEmpty())
                    for (auto* o : engine.rootObjects().first()->findChildren<QObject*>())
                        if (o->metaObject()->className() == QByteArray("LayerTimeline_QMLTYPE_0") || o->property("leftW").isValid()) {
                            QVariantMap e = o->property("expanded").toMap(); e[a.value(1)] = a.value(2, QStringLiteral("all")); o->setProperty("expanded", e); break;
                        }
            }
            else if (op == "scopes") {        // scopes:0|1  (panel de scopes del visor)
                if (!engine.rootObjects().isEmpty())
                    if (auto* v = engine.rootObjects().first()->findChild<QObject*>("viewerPanel")) v->setProperty("scopesOpen", a.value(1) != QLatin1String("0"));
            }
            else if (op == "copy") { QVariantList ids; for (int i = 1; i < a.size(); ++i) ids << a[i].toInt(); studio.copyClips(ids); }
            else if (op == "paste") studio.pasteClips();
            else if (op == "pasteattr") studio.pasteAttributes(a.value(1).toInt());
            else if (op == "mute") studio.setClipMuted(a.value(1).toInt(), true);
            else if (op == "layer") studio.addSourceAsLayer(a.value(1).toInt());
            else if (op == "rename") studio.renameMedia(a.value(1).toInt(), a.mid(2).join(':'));
            else if (op == "silences") studio.removeSilences(a.value(1).toInt(), a.size() > 2 ? a.value(2).toDouble() : 0.35, 0.12);
            else if (op == "resetxf") studio.resetTransform(a.value(1).toInt());
            else if (op == "palette") {      // palette[:texto]
                if (!engine.rootObjects().isEmpty())
                    if (auto* p = engine.rootObjects().first()->findChild<QObject*>("commandPalette")) {
                        if (a.size() > 1) p->setProperty("initialText", a.mid(1).join(':'));
                        QMetaObject::invokeMethod(p, "open");
                    }
            }
            else if (op == "tab") {          // tab[:id,id…]  pestaña de composición ([] = proyecto)
                QVariantList path;
                for (const QString& x : a.value(1).split(',', Qt::SkipEmptyParts)) path << x.toInt();
                studio.activateComp(path);
            }
            else if (op == "select") {
                if (!engine.rootObjects().isEmpty()) QMetaObject::invokeMethod(engine.rootObjects().first(), "select", Q_ARG(QVariant, a.value(1).toInt()));
            }
            else if (op == "log") {
                if (!engine.rootObjects().isEmpty()) QMetaObject::invokeMethod(engine.rootObjects().first(), "showLog");
            }
            else if (op == "shortcuts") {
                // shortcuts:assign:<id>:<secuencia> | shortcuts:reset:<id> |
                // shortcuts:resetall | shortcuts:dump:<fichero>
                // El registro de atajos vive en el QML (ShortcutRegistry): aquí
                // se lee y se cambia, para las pruebas y para los agentes.
                if (!engine.rootObjects().isEmpty()) {
                    QObject* reg = engine.rootObjects().first()->property("shortcutRegistry").value<QObject*>();
                    if (!reg) qWarning("no hay registro de atajos");
                    else {
                        const QString sub = a.value(1);
                        if (sub == QLatin1String("assign"))
                            QMetaObject::invokeMethod(reg, "assign", Q_ARG(QVariant, a.value(2)), Q_ARG(QVariant, a.value(3)));
                        else if (sub == QLatin1String("reset"))
                            QMetaObject::invokeMethod(reg, "reset", Q_ARG(QVariant, a.value(2)));
                        else if (sub == QLatin1String("resetall"))
                            QMetaObject::invokeMethod(reg, "resetAll");
                        else if (sub == QLatin1String("capture")) {
                            // Empieza a capturar una tecla para ese atajo (pruebas).
                            if (auto* d = engine.rootObjects().first()->findChild<QObject*>("shortcutsDialog"))
                                QMetaObject::invokeMethod(d, "startCapture", Q_ARG(QVariant, a.value(2)));
                        }
                        else if (sub == QLatin1String("search")) {
                            // Busca en el registro de atajos (pruebas y agentes).
                            if (auto* d = engine.rootObjects().first()->findChild<QObject*>("shortcutsDialog"))
                                QMetaObject::invokeMethod(d, "search", Q_ARG(QVariant, a.mid(2).join(':')));
                        }
                        else if (sub == QLatin1String("dump")) {
                            QVariant json;
                            QMetaObject::invokeMethod(reg, "toJson", Q_RETURN_ARG(QVariant, json));
                            // La ruta es el RESTO de la acción (como en save/open):
                            // en Windows lleva la unidad ("C:\..."), cuyos dos
                            // puntos partían la ruta en dos.
                            const QString dumpPath = a.mid(2).join(':');
                            QFile out(dumpPath);
                            if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
                                out.write(json.toString().toUtf8());
                            else
                                qWarning("no se pudo escribir el volcado de atajos: %s", qPrintable(dumpPath));
                        } else {
                            qWarning("acción de atajos desconocida: %s", qPrintable(sub));
                        }
                    }
                }
            }
            else if (op == "home") {
                if (!engine.rootObjects().isEmpty()) engine.rootObjects().first()->setProperty("showHome", a.value(1) != QLatin1String("0"));
            }
            else if (op == "logfilter") {
                AppLog::instance()->setMinLevel(a.value(1).toInt());
                AppLog::instance()->setFilter(a.mid(2).join(':'));
            }
            else if (op == "drag" || op == "click") {
                // Arrastre sintético sobre la línea de tiempo. Se llaman a las
                // MISMAS funciones que usa el ratón (beginDrag / dragMoveTo /
                // endDrag): lo que se prueba es la lógica del gesto, no el
                // ratón de verdad. (Los eventos de ratón sintéticos no llegan
                // al QML en modo «offscreen»: la ventana solo reenvía a la
                // plataforma los que son espontáneos, y ahí no hay plataforma.)
                if (!engine.rootObjects().isEmpty()) {
                    auto* root = engine.rootObjects().first();
                    // La vista que esté visible: pistas o capas.
                    // La vista que esté visible: en modo capas, la de capas.
                    QObject* panel = studio.layerMode()
                        ? root->findChild<QObject*>(QStringLiteral("layerTimeline"))
                        : root->findChild<QObject*>(QStringLiteral("timelinePanel"));
                    if (panel) {
                        const double x1 = num(1), y1 = num(2);
                        const double x2 = op == "drag" ? num(3) : x1, y2 = op == "drag" ? num(4) : y1;
                        if (panel->objectName() == QLatin1String("layerTimeline")) {
                            // En capas el gesto es por clip: hay que decir cuál.
                            QMetaObject::invokeMethod(panel, "beginDragByPoint", Q_ARG(QVariant, x1), Q_ARG(QVariant, y1),
                                                      Q_ARG(QVariant, int(Qt::LeftButton)), Q_ARG(QVariant, int(Qt::NoModifier)));
                            for (int i = 1; i <= 12; ++i) {
                                const double f = i / 12.0;
                                QMetaObject::invokeMethod(panel, "moveDrag", Q_ARG(QVariant, x1 + (x2 - x1) * f), Q_ARG(QVariant, false));
                            }
                            QMetaObject::invokeMethod(panel, "endDrag");
                        } else {
                            QMetaObject::invokeMethod(panel, "beginDrag", Q_ARG(QVariant, x1), Q_ARG(QVariant, y1),
                                                      Q_ARG(QVariant, int(Qt::LeftButton)), Q_ARG(QVariant, int(Qt::NoModifier)));
                            for (int i = 1; i <= 12; ++i) {
                                const double f = i / 12.0;
                                QMetaObject::invokeMethod(panel, "dragMoveTo", Q_ARG(QVariant, x1 + (x2 - x1) * f),
                                                          Q_ARG(QVariant, y1 + (y2 - y1) * f));
                            }
                            QMetaObject::invokeMethod(panel, "endDrag");
                        }
                    }
                }
            }
            else qWarning("acción desconocida: %s", qPrintable(op));
            QTimer::singleShot(delay, &studio, *run);
        };
        auto once = std::make_shared<QMetaObject::Connection>();
        auto started = std::make_shared<bool>(false);
        auto fallback = std::make_shared<QTimer>();
        fallback->setInterval(400);
        *once = QObject::connect(&studio, &dcore::studio::StudioController::projectChanged, &studio,
                                 [run, once, started, fallback] {
            if (*started) return;
            *started = true;
            fallback->stop();
            QObject::disconnect(*once);
            QTimer::singleShot(400, *run);
        });
        // El motor publica el proyecto desde SU hilo: si el proyecto llega
        // antes de que la conexión de arriba esté puesta, la señal se pierde
        // y las acciones no se ejecutan nunca (la prueba se queda sin hacer
        // nada y falla sin explicación). Este temporizador de respaldo las
        // arranca en cuanto el motor está listo, si la señal no llegó.
        QObject::connect(fallback.get(), &QTimer::timeout, &studio, [run, once, started, fallback, &studio] {
            if (*started || !studio.engineReady()) return;
            *started = true;
            fallback->stop();
            QObject::disconnect(*once);
            QTimer::singleShot(400, *run);
        });
        fallback->start(2500);
    }


    if (cli.isSet(captureOpt)) {
        const QString out = cli.value(captureOpt);
        const QString outLog = cli.value(captureLogOpt);
        QTimer::singleShot(cli.value(afterOpt).toInt(), &app, [&engine, out, outLog, actionFailure] {
            int rc = 1;
            if (!engine.rootObjects().isEmpty())
                if (auto* w = qobject_cast<QQuickWindow*>(engine.rootObjects().first())) {
                    rc = w->grabWindow().save(out) ? 0 : 1;
                    if (!outLog.isEmpty()) {
                        QQuickWindow* lw = nullptr;
                        for (QWindow* tw : QGuiApplication::topLevelWindows())
                            if (tw->objectName() == QLatin1String("logWindow")) lw = qobject_cast<QQuickWindow*>(tw);
                        if (!lw || !lw->isVisible() || !lw->grabWindow().save(outLog)) rc = 2;
                    }
                }
            // Una acción de prueba que falló manda en el código de salida: la
            // captura puede haber ido bien, pero el fallo es el fallo.
            if (*actionFailure != 0) rc = *actionFailure;
            QCoreApplication::exit(rc);
        });
    }
    const int rc = app.exec();
    // Lo mismo al final: si la app terminó por otra vía, el fallo de la
    // acción sigue siendo el código de salida.
    return (*actionFailure != 0) ? *actionFailure : rc;
}
