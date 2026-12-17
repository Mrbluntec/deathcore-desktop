// Deathcore Studio · El servidor MCP, de extremo a extremo y en todas las
// plataformas.
//
// Sustituye a tools/mcp_test.sh: aquel script componía las peticiones con
// `echo` y rutas de Unix (en Git Bash, «/c/Users/...», que la app de Windows no
// reconoce como suya) y esperaba al proceso con `kill`. Aquí la app se lanza
// sin shell (studio_process.h), las peticiones se escriben con QJsonDocument
// (las barras y comillas de una ruta de Windows quedan bien escapadas) y las
// rutas salen de QStandardPaths, igual que en la app.
//
// Tres puertas, las tres con la app de verdad:
//   1. stdio (`--mcp`): el protocolo completo, la puerta de las rutas y las
//      órdenes del registro (initialize, tools/list, tools/call, resources/*).
//   2. HTTP en vivo (127.0.0.1:47930/mcp): la ventana normal, con un perfil
//      aparte; /health, initialize con sesión, tools/call y el filtro de
//      origen (solo loopback).
//   3. El puente (`--mcp --bridge`): stdio → HTTP contra esa misma ventana, y
//      su respuesta local cuando no hay ninguna ventana escuchando.
//   El puente usa SIEMPRE el puerto 47930. Si lo tiene otra copia de la app
//   (la de la persona), el puente no se prueba: hablaría con la sesión de la
//   persona. Se dice por qué y el resto de la prueba sigue.
#include "gpu_skip.h"
#include "studio_process.h"
#include "../render/vk/vulkan_context.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace {

constexpr const char* kProfile = "Pruebas MCP";
constexpr quint16 kBridgePort = 47930;

int g_fail = 0;
int g_checks = 0;

void report(bool ok, const std::string& what, const std::string& detail = {}) {
    ++g_checks;
    if (ok) {
        std::cout << "  ✓ " << what << "\n";
        return;
    }
    ++g_fail;
    std::cout << "  x " << what << "\n";
    if (!detail.empty()) std::cout << "      " << detail << "\n";
}

std::string head(const QByteArray& line, qsizetype n = 220) { return line.left(n).toStdString(); }

// ── Peticiones JSON-RPC ─────────────────────────────────────────────────
QByteArray rpcLine(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'; }
QJsonObject request(int id, const QString& method, const QJsonObject& params = {}) {
    QJsonObject o{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
    if (!params.isEmpty()) o["params"] = params;
    return o;
}
QJsonObject notification(const QString& method) { return QJsonObject{{"jsonrpc", "2.0"}, {"method", method}}; }
QJsonObject toolCall(int id, const QString& tool, const QJsonObject& args = {}) {
    QJsonObject params{{"name", tool}};
    if (!args.isEmpty()) params["arguments"] = args;
    return request(id, QStringLiteral("tools/call"), params);
}
QJsonObject exec(int id, const QString& command, const QJsonObject& params = {}) {
    return toolCall(id, QStringLiteral("execute_command"), QJsonObject{{"command", command}, {"params", params}});
}
QJsonObject initialize(int id) {
    return request(id, QStringLiteral("initialize"),
        QJsonObject{{"clientInfo",
            QJsonObject{{"name", "dcore-mcp-tests"}, {"protocolVersions", QJsonArray{"2025-06-18", "2024-11-05"}}}}});
}

// ── Respuestas ───────────────────────────────────────────────────────────
// Cada línea de la salida es una respuesta; se indexa por su id. Se guarda la
// línea tal cual (las comprobaciones buscan texto, como un cliente que lee el
// bloque de texto) y el objeto ya leído.
struct Responses {
    QHash<int, QByteArray> raw;
    QHash<int, QJsonObject> obj;
    int lines = 0;
};

Responses parseResponses(const QByteArray& out) {
    Responses r;
    for (const QByteArray& l : out.split('\n')) {
        const QByteArray line = l.trimmed();
        if (line.isEmpty()) continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject()) continue;
        ++r.lines;
        const QJsonValue id = doc.object().value("id");
        if (!id.isDouble()) continue;
        r.raw.insert(id.toInt(), line);
        r.obj.insert(id.toInt(), doc.object());
    }
    return r;
}

void expectHas(const Responses& r, int id, const std::string& what, const QByteArray& pattern) {
    if (!r.raw.contains(id)) return report(false, what, "no llegó respuesta");
    const QByteArray& line = r.raw.value(id);
    report(line.contains(pattern), what, "esperaba: " + pattern.toStdString() + "\n      obtuvo:   " + head(line));
}
void expectLacks(const Responses& r, int id, const std::string& what, const QByteArray& pattern) {
    if (!r.raw.contains(id)) return report(false, what, "no llegó respuesta");
    const QByteArray& line = r.raw.value(id);
    report(!line.contains(pattern), what,
        "no debía aparecer: " + pattern.toStdString() + "\n      obtuvo:   " + head(line));
}

// El JSON que una herramienta devuelve dentro de su primer bloque de texto.
QJsonDocument toolText(const QJsonObject& resp) {
    const QJsonArray content = resp.value("result").toObject().value("content").toArray();
    for (const QJsonValue& c : content) {
        const QJsonObject b = c.toObject();
        if (b.value("type").toString() == QLatin1String("text"))
            return QJsonDocument::fromJson(b.value("text").toString().toUtf8());
    }
    return {};
}
QStringList commandNames(const QJsonArray& arr) {
    QStringList out;
    for (const QJsonValue& v : arr) out << v.toObject().value("name").toString();
    return out;
}
QStringList toolNames(const QJsonObject& toolsListResp) {
    return commandNames(toolsListResp.value("result").toObject().value("tools").toArray());
}

// Las ocho herramientas que publica el servidor (mcp_server.cpp, toolList).
const QStringList kMetaTools{
    "list_commands", "describe_command", "execute_command", "get_project", "get_catalog", "undo", "redo", "screenshot"};

// ── Perfil aislado ───────────────────────────────────────────────────────
void wipeProfile() {
    QSettings s(
        QString::fromLatin1(dcore::test::kStudioOrg), QString::fromStdString(dcore::test::studioAppName(kProfile)));
    s.clear();
    s.sync();
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(dcore::test::studioLocalDataDir(kProfile)) / "autosave", ec);
}

// ── HTTP mínimo (el servidor responde y cierra) ──────────────────────────
struct HttpReply {
    int status = 0;
    QHash<QByteArray, QByteArray> headers; // nombres en minúsculas
    QByteArray body;
};

HttpReply httpRequest(quint16 port, const QByteArray& method, const QByteArray& path, const QByteArray& body,
    const QList<QPair<QByteArray, QByteArray>>& extra = {}, int timeoutMs = 60000) {
    HttpReply r;
    QTcpSocket sock;
    sock.setProxy(QNetworkProxy::NoProxy);
    sock.connectToHost(QStringLiteral("127.0.0.1"), port);
    if (!sock.waitForConnected(3000)) return r;
    QByteArray req = method + ' ' + path + " HTTP/1.1\r\n";
    bool hostGiven = false;
    for (const auto& h : extra) hostGiven = hostGiven || h.first.toLower() == "host";
    if (!hostGiven) req += "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n";
    for (const auto& h : extra) req += h.first + ": " + h.second + "\r\n";
    req += "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) +
           "\r\nConnection: close\r\n\r\n" + body;
    sock.write(req);
    sock.waitForBytesWritten(5000);
    QByteArray raw;
    QElapsedTimer t;
    t.start();
    while (sock.state() != QAbstractSocket::UnconnectedState && t.elapsed() < timeoutMs) {
        if (sock.waitForReadyRead(500)) raw += sock.readAll();
    }
    raw += sock.readAll();
    const qsizetype sep = raw.indexOf("\r\n\r\n");
    if (sep < 0) return r;
    const QList<QByteArray> lines = raw.left(sep).split('\n');
    const QList<QByteArray> status = lines.value(0).trimmed().split(' ');
    r.status = status.value(1).toInt();
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QByteArray l = lines[i].trimmed();
        const qsizetype colon = l.indexOf(':');
        if (colon > 0) r.headers.insert(l.left(colon).trimmed().toLower(), l.mid(colon + 1).trimmed());
    }
    r.body = raw.mid(sep + 4);
    return r;
}

bool portAnswers(quint16 port) {
    QTcpSocket s;
    s.setProxy(QNetworkProxy::NoProxy);
    s.connectToHost(QStringLiteral("127.0.0.1"), port);
    const bool ok = s.waitForConnected(1000);
    s.abort();
    return ok;
}

// El puerto en el que escucha la ventana: lo dice su registro (en el puerto
// habitual, o en uno libre si otra copia ya lo tenía).
std::optional<quint16> waitForLivePort(const QString& logPath, QProcess& app, int timeoutMs) {
    static const QRegularExpression listening(QStringLiteral(R"(escuchando en http://127\.0\.0\.1:(\d+)/mcp)"));
    static const QRegularExpression fallback(QStringLiteral(R"(esta escucha en (\d+))"));
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs && app.state() != QProcess::NotRunning) {
        QFile f(logPath);
        if (f.open(QIODevice::ReadOnly)) {
            const QString text = QString::fromUtf8(f.readAll());
            for (const QRegularExpression* re : {&fallback, &listening}) {
                const QRegularExpressionMatch m = re->match(text);
                if (m.hasMatch()) return quint16(m.captured(1).toUInt());
            }
        }
        app.waitForFinished(250);
    }
    return std::nullopt;
}

// ── 1. stdio ─────────────────────────────────────────────────────────────
int listCommandsCount = -1; // lo reutilizan las otras puertas

void testStdio(const std::string& appPath, const QTemporaryDir& work) {
    std::cout << "mcp: stdio (--mcp)\n";
    const QString outsideMp4 = work.filePath(QStringLiteral("puerta-de-prueba.mp4"));
    {
        QFile f(outsideMp4);
        report(f.open(QIODevice::WriteOnly) && f.write("archivo de prueba") > 0,
            "se prepara el archivo de fuera de la zona del proyecto", outsideMp4.toStdString());
    }
    QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pictures.isEmpty()) pictures = QDir::homePath();
    const QString insideShot = QDir(pictures).filePath(QStringLiteral("Deathcore Studio/prueba-puerta.png"));
    const QString outsideProj = work.filePath(QStringLiteral("fuera.dcproj"));

    const QList<QJsonObject> reqs{
        initialize(1),
        notification(QStringLiteral("notifications/initialized")),
        request(2, QStringLiteral("tools/list")),
        toolCall(3, QStringLiteral("list_commands"), {{"filter", "blend"}}),
        toolCall(4, QStringLiteral("get_project")),
        exec(5, QStringLiteral("set_blend_mode"), {{"clip", 1}, {"mode", "modo_que_no_existe"}}),
        exec(6, QStringLiteral("set_blend_mode"), {{"clip", 1}, {"mode", "overlay"}, {"parametro_inventado", 1}}),
        request(7, QStringLiteral("metodo_que_no_existe")),
        request(8, QStringLiteral("resources/read"), {{"uri", "deathcore://commands"}}),
        // Percepción: un agente tiene que poder VER el material, no solo manejarlo.
        exec(9, QStringLiteral("look_at_viewer"), {{"timeout", 20}}),
        exec(10, QStringLiteral("read_scopes"), {{"timeout", 20}}),
        exec(11, QStringLiteral("watch_clip"), {{"frames", 4}, {"listen", false}, {"timeout", 40}}),
        // La puerta de las rutas: ni leer un archivo de cualquier sitio ni
        // escribir fuera de la zona del proyecto.
        exec(12, QStringLiteral("capture_window"), {{"path", work.filePath(QStringLiteral("captura-fuera.png"))}}),
        exec(13, QStringLiteral("capture_window"), {{"path", insideShot}}),
        exec(14, QStringLiteral("import_media"), {{"path", outsideMp4}}),
        toolCall(15, QStringLiteral("get_project")),
        toolCall(16, QStringLiteral("list_commands"), {{"filter", "keyframe"}}),
        exec(17, QStringLiteral("open_project"), {{"path", outsideProj}}),
        exec(18, QStringLiteral("save_project"), {{"path", outsideProj}}),
        exec(19, QStringLiteral("set_layer_mode"), {{"enabled", true}}),
        exec(20, QStringLiteral("set_proxy_mode"), {{"mode", "half"}}),
        exec(21, QStringLiteral("step_frames"), {{"frames", 2}}),
        exec(22, QStringLiteral("set_solo"), {{"clips", QJsonArray{}}}),
        exec(23, QStringLiteral("cancel_export")),
        exec(24, QStringLiteral("cancel_tracking")),
        // Las acciones que solo existen en la interfaz, y el transporte.
        exec(25, QStringLiteral("run_action")),
        exec(26, QStringLiteral("run_action"), {{"id", "tool.cut"}}),
        exec(27, QStringLiteral("run_action"), {{"id", "no.existe"}}),
        exec(28, QStringLiteral("play")),
        exec(29, QStringLiteral("pause")),
        // El registro completo y la descripción de una orden.
        toolCall(30, QStringLiteral("list_commands")),
        toolCall(31, QStringLiteral("describe_command"), {{"command", "set_blend_mode"}}),
        request(32, QStringLiteral("resources/list")),
        request(33, QStringLiteral("ping")),
        // La orden de SOLO AUDIO: tiene que estar en el registro con su
        // esquema, y sus errores tienen que explicarse (un formato que no
        // existe, un objetivo de sonoridad con el signo cambiado, un
        // parámetro inventado). NINGUNA de estas llamadas exporta nada: las
        // tres fallan antes de tocar el exportador.
        toolCall(34, QStringLiteral("describe_command"), {{"command", "export_audio"}}),
        exec(35, QStringLiteral("export_audio"), {{"format", "ogg"}}),
        exec(36, QStringLiteral("export_audio"), {{"format", "mp3"}, {"loudness_target", 14}}),
        exec(37, QStringLiteral("export_audio"), {{"parametro_inventado", 1}}),
        toolCall(38, QStringLiteral("describe_command"), {{"command", "export_video"}}),
    };
    QByteArray input;
    for (const QJsonObject& r : reqs) input += rpcLine(r);

    dcore::test::RunOptions opt;
    opt.input = input;
    opt.captureOutput = true;
    opt.timeoutMs = 90000;
    const std::vector<std::string> args{"--profile", kProfile, "--mcp"};
    dcore::test::RunResult run = dcore::test::runStudio(appPath, args, opt);
    // Si otra instancia todavía no soltó el audio o la GPU, el arranque se
    // queda esperando: se reintenta una vez (fallo de entorno, no del protocolo).
    if (run.out.trimmed().isEmpty()) {
        std::cout << "  (sin respuestas: se reintenta)\n";
        QThread::msleep(3000);
        run = dcore::test::runStudio(appPath, args, opt);
    }
    report(run.ok(), "el servidor sale limpio al cerrarse la entrada estándar", run.describe());
    const Responses r = parseResponses(run.out);

    expectHas(r, 1, "initialize responde con la versión del protocolo", R"("protocolVersion":"2025-06-18")");
    expectHas(r, 2, "tools/list devuelve herramientas", R"("execute_command")");
    expectHas(r, 3, "list_commands encuentra la orden de fusión", "set_blend_mode");
    expectHas(r, 4, "get_project devuelve el estado", "tracks_top_to_bottom");
    expectHas(r, 5, "un modo inválido se explica", "no es válido para mode");
    expectHas(r, 6, "un parámetro desconocido se rechaza", "parámetro desconocido");
    expectHas(r, 7, "un método desconocido da error JSON-RPC", R"("code":-32601)");
    expectHas(r, 8, "resources/read devuelve el registro", "set_blend_mode");
    expectHas(r, 9, "look_at_viewer devuelve una imagen", "image/png");
    expectHas(r, 9, "la imagen va como bloque de contenido", R"("type":"image")");
    expectHas(r, 10, "read_scopes devuelve las cifras", "mean_luma");
    expectHas(r, 11, "watch_clip devuelve los fotogramas", "brightness");
    expectHas(r, 11, "watch_clip devuelve la hoja de contactos", R"("type":"image")");
    expectHas(r, 12, "escribir fuera de la zona del proyecto se rechaza", "fuera de la zona del proyecto");
    expectLacks(r, 13, "escribir dentro de la zona del proyecto se permite", "fuera de la zona del proyecto");
    expectHas(r, 14, "importar un archivo de fuera se rechaza", "biblioteca del proyecto");
    expectLacks(r, 15, "el archivo rechazado no queda importado", "puerta-de-prueba");
    expectHas(r, 16, "list_commands incluye edit_keyframe y move_keyframes", "edit_keyframe");
    expectHas(r, 17, "open_project fuera de la zona del proyecto se rechaza", "biblioteca del proyecto");
    expectHas(r, 18, "save_project fuera de la zona del proyecto se rechaza", "fuera de la zona del proyecto");
    expectHas(r, 19, "set_layer_mode conmuta a modo capas", "layer_mode");
    expectHas(r, 20, "set_proxy_mode acepta half", "half");
    expectHas(r, 21, "step_frames responde ok", R"(\"ok\":true)");
    expectHas(r, 22, "set_solo devuelve solo_count", "solo_count");
    expectHas(r, 23, "cancel_export responde ok", "cancelled");
    expectHas(r, 24, "cancel_tracking responde ok", "cancelled");
    expectHas(r, 25, "run_action lista las acciones de la interfaz", "view.zoomIn");
    expectHas(r, 26, "run_action activa una herramienta", R"(\"ok\":true)");
    expectHas(r, 27, "run_action rechaza un id desconocido", "desconocida");
    expectHas(r, 28, "play está disponible para el agente", R"(\"ok\":true)");
    expectHas(r, 29, "pause está disponible para el agente", R"(\"ok\":true)");

    // tools/list publica las herramientas del servidor; las órdenes del
    // registro se alcanzan con list_commands / execute_command.
    const QStringList tools = toolNames(r.obj.value(2));
    QStringList missing;
    for (const QString& t : kMetaTools)
        if (!tools.contains(t)) missing << t;
    report(missing.isEmpty() && tools.size() == kMetaTools.size(),
        "tools/list publica las " + std::to_string(kMetaTools.size()) + " herramientas del servidor",
        "faltan: " + missing.join(", ").toStdString() + " · recibidas: " + std::to_string(tools.size()));

    const QStringList all = commandNames(toolText(r.obj.value(30)).object().value("commands").toArray());
    listCommandsCount = int(all.size());
    report(
        all.size() > 100, "list_commands devuelve el registro completo (" + std::to_string(all.size()) + " órdenes)");
    report(QSet<QString>(all.begin(), all.end()).size() == all.size(), "ningún nombre de orden se repite");

    const QJsonArray contents = r.obj.value(8).value("result").toObject().value("contents").toArray();
    const QStringList agent =
        commandNames(QJsonDocument::fromJson(contents.at(0).toObject().value("text").toString().toUtf8()).array());
    QStringList orphan;
    for (const QString& n : agent)
        if (!all.contains(n)) orphan << n;
    report(!agent.isEmpty() && orphan.isEmpty(),
        "deathcore://commands (" + std::to_string(agent.size()) + " órdenes del agente) sale del mismo registro",
        "no están en list_commands: " + orphan.join(", ").toStdString());

    const QJsonObject described = toolText(r.obj.value(31)).object();
    report(described.value("schema").toObject().value("properties").toObject().contains("mode"),
        "describe_command da el esquema de parámetros", head(r.raw.value(31)));
    expectHas(r, 32, "resources/list anuncia el registro", "deathcore://commands");
    report(r.obj.value(33).contains("result"), "ping responde", head(r.raw.value(33)));

    // ── la orden de SOLO AUDIO ──────────────────────────────────────────
    // El agente tiene que poder exportar el audio (WAV/MP3) por su cuenta:
    // la orden está en el registro, con su esquema, y se explica.
    expectHas(r, 30, "list_commands incluye export_audio", "export_audio");
    {
        const QJsonObject audio = toolText(r.obj.value(34)).object();
        const QJsonObject props = audio.value("schema").toObject().value("properties").toObject();
        QStringList faltan;
        for (const char* p : {"format", "name", "quality", "work_area", "loudness", "loudness_target"})
            if (!props.contains(QString::fromLatin1(p))) faltan << p;
        report(faltan.isEmpty(),
            "describe_command export_audio da los seis parámetros (format, name, quality, work_area, loudness, "
            "loudness_target)",
            "faltan: " + faltan.join(", ").toStdString());
        const QString desc = audio.value("description").toString();
        report(desc.contains(QStringLiteral("wav")) && desc.contains(QStringLiteral("mp3")) &&
                   desc.contains(QStringLiteral("export_video")),
            "la descripción de export_audio dice los formatos y que el video va en export_video", desc.toStdString());
        report(props.value(QStringLiteral("format")).toObject().value("type").toString() == QLatin1String("string"),
            "el parámetro format de export_audio es una cadena", head(r.raw.value(34)));
    }
    // export_video NO es la orden del audio: se remite a export_audio.
    {
        const QString desc = toolText(r.obj.value(38)).object().value("description").toString();
        report(desc.contains(QStringLiteral("export_audio")),
            "la descripción de export_video remite a export_audio para el audio", desc.toStdString());
    }
    expectHas(r, 35, "export_audio rechaza un formato que no existe", "no es válido para format");
    expectHas(r, 36, "export_audio exige un objetivo de sonoridad en LUFS negativos", "LUFS negativos");
    expectHas(r, 37, "export_audio rechaza un parámetro inventado", "parámetro desconocido");

    report(r.lines == 38, "una respuesta por petición con id (" + std::to_string(r.lines) + " de 38)");

    if (g_fail > 0) std::cout << "--- stderr del servidor ---\n" << run.err.right(1500).toStdString() << "\n";
    QFile::remove(insideShot);
}

// ── 2. HTTP en vivo y 3. el puente ───────────────────────────────────────
void testBridge(const std::string& appPath, bool liveOnBridgePort) {
    std::cout << "mcp: puente (--mcp --bridge)\n";
    if (!liveOnBridgePort) {
        std::cout << "  (el puerto " << kBridgePort
                  << " lo tiene otra copia de la app: el puente hablaría con ella; "
                     "no se prueba)\n";
        return;
    }
    QByteArray input = rpcLine(initialize(1)) + rpcLine(notification(QStringLiteral("notifications/initialized"))) +
                       rpcLine(request(2, QStringLiteral("tools/list"))) +
                       rpcLine(toolCall(3, QStringLiteral("list_commands"))) +
                       rpcLine(toolCall(4, QStringLiteral("get_project")));
    dcore::test::RunOptions opt;
    opt.input = input;
    opt.captureOutput = true;
    opt.timeoutMs = 60000;
    const auto run = dcore::test::runStudio(appPath, {"--mcp", "--bridge", "--from", "dcore-mcp-tests"}, opt);
    report(run.ok(), "el puente sale limpio al cerrarse la entrada estándar", run.describe());
    const Responses r = parseResponses(run.out);
    expectHas(r, 1, "puente: initialize llega a la ventana", R"("protocolVersion")");
    report(toolNames(r.obj.value(2)).size() == kMetaTools.size(), "puente: tools/list devuelve las herramientas",
        head(r.raw.value(2)));
    const int n = int(toolText(r.obj.value(3)).object().value("commands").toArray().size());
    report(n == listCommandsCount && n > 0,
        "puente: tools/call list_commands da el mismo registro (" + std::to_string(n) + " órdenes)",
        "stdio dio " + std::to_string(listCommandsCount));
    expectHas(r, 4, "puente: get_project devuelve el estado de la ventana", "tracks_top_to_bottom");
}

void testBridgeOffline(const std::string& appPath) {
    // Sin ninguna ventana: initialize, ping y tools/list se responden en el
    // propio puente (sin abrir la app: solo un tools/call la abriría).
    if (portAnswers(kBridgePort)) {
        std::cout << "  (el puerto " << kBridgePort << " sigue ocupado: no se prueba el puente sin ventana)\n";
        return;
    }
    const QByteArray input = rpcLine(initialize(1)) + rpcLine(request(2, QStringLiteral("ping"))) +
                             rpcLine(request(3, QStringLiteral("tools/list")));
    dcore::test::RunOptions opt;
    opt.input = input;
    opt.captureOutput = true;
    opt.timeoutMs = 30000;
    const auto run = dcore::test::runStudio(appPath, {"--mcp", "--bridge"}, opt);
    const Responses r = parseResponses(run.out);
    expectHas(r, 1, "puente sin ventana: initialize responde solo", R"("protocolVersion")");
    report(r.obj.value(2).contains("result"), "puente sin ventana: ping responde", head(r.raw.value(2)));
    report(toolNames(r.obj.value(3)).size() == kMetaTools.size(), "puente sin ventana: tools/list responde",
        head(r.raw.value(3)));
}

void testLive(const std::string& appPath) {
    std::cout << "mcp: HTTP en vivo (ventana normal)\n";
    wipeProfile();
    const QString logPath = QString::fromStdString(dcore::test::studioLogPath(kProfile));
    QFile::remove(logPath);

    QProcess app;
    app.setProcessEnvironment(dcore::test::studioEnvironment({}));
    app.setStandardOutputFile(QProcess::nullDevice());
    app.setStandardErrorFile(QProcess::nullDevice());
    app.start(QString::fromStdString(appPath), {QStringLiteral("--profile"), QString::fromLatin1(kProfile)});
    if (!app.waitForStarted(30000)) {
        report(false, "la ventana arranca", "no se pudo arrancar");
        return;
    }
    const std::optional<quint16> port = waitForLivePort(logPath, app, 60000);
    report(port.has_value(),
        "la ventana abre el servidor HTTP (" + (port ? std::to_string(*port) : std::string("sin puerto")) + ")",
        "el registro no dice en qué puerto escucha: " + logPath.toStdString());
    if (port) {
        const quint16 p = *port;
        const HttpReply health = httpRequest(p, "GET", "/health", {});
        report(health.status == 200 && health.body.contains("deathcore-studio"), "GET /health",
            "estado " + std::to_string(health.status));

        const HttpReply init =
            httpRequest(p, "POST", "/mcp", QJsonDocument(initialize(1)).toJson(QJsonDocument::Compact));
        const QByteArray sid = init.headers.value("mcp-session-id");
        report(init.status == 200 && init.body.contains("\"protocolVersion\"") && !sid.isEmpty(),
            "POST initialize devuelve la versión y la sesión", head(init.body));

        const HttpReply note = httpRequest(p, "POST", "/mcp",
            QJsonDocument(notification(QStringLiteral("notifications/initialized"))).toJson(QJsonDocument::Compact),
            {{"Mcp-Session-Id", sid}});
        report(note.status == 202, "una notificación da 202 Accepted", "estado " + std::to_string(note.status));

        const HttpReply list = httpRequest(p, "POST", "/mcp",
            QJsonDocument(toolCall(2, QStringLiteral("list_commands"))).toJson(QJsonDocument::Compact),
            {{"Mcp-Session-Id", sid}});
        const int n =
            int(toolText(QJsonDocument::fromJson(list.body).object()).object().value("commands").toArray().size());
        report(list.status == 200 && n == listCommandsCount && n > 0,
            "tools/call list_commands por HTTP da el mismo registro (" + std::to_string(n) + " órdenes)",
            "stdio dio " + std::to_string(listCommandsCount));

        const HttpReply step = httpRequest(p, "POST", "/mcp",
            QJsonDocument(exec(3, QStringLiteral("step_frames"), {{"frames", 2}})).toJson(QJsonDocument::Compact),
            {{"Mcp-Session-Id", sid}});
        report(step.status == 200 && step.body.contains(R"(\"ok\":true)"), "execute_command por HTTP edita la ventana",
            head(step.body));

        const HttpReply foreignHost = httpRequest(p, "POST", "/mcp",
            QJsonDocument(initialize(4)).toJson(QJsonDocument::Compact), {{"Host", "ataque.example"}});
        report(foreignHost.status == 403, "un Host que no es loopback se rechaza (403)",
            "estado " + std::to_string(foreignHost.status));
        const HttpReply foreignOrigin = httpRequest(p, "POST", "/mcp",
            QJsonDocument(initialize(5)).toJson(QJsonDocument::Compact), {{"Origin", "https://ataque.example"}});
        report(foreignOrigin.status == 403, "un Origin de otra web se rechaza (403)",
            "estado " + std::to_string(foreignOrigin.status));
        const HttpReply get = httpRequest(p, "GET", "/mcp", {});
        report(get.status == 405, "GET /mcp no se admite (405)", "estado " + std::to_string(get.status));

        testBridge(appPath, p == kBridgePort);
    }
    app.kill();
    app.waitForFinished(10000);
    if (port && *port == kBridgePort) {
        std::cout << "mcp: puente sin ventana\n";
        testBridgeOffline(appPath);
    }
    wipeProfile();
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication qapp(argc, argv);
    if (argc < 2) {
        std::cerr << "Uso: dcore_mcp_tests <ruta_al_binario_dcore_studio>\n";
        return 2;
    }
    // La app levanta el motor de dibujo (y look_at_viewer lo usa): sin Vulkan
    // la prueba se OMITE, nunca se da por buena.
    {
        dcore::VulkanContext gpu;
        if (!gpu.init(true)) return dcore::test::skipWithoutGpu("dcore_mcp_tests");
        gpu.shutdown();
    }
    const std::string appPath = argv[1];
    QTemporaryDir work;
    if (!work.isValid()) {
        std::cerr << "no se pudo crear el directorio temporal\n";
        return 2;
    }

    wipeProfile();
    testStdio(appPath, work);
    testLive(appPath);

    if (g_fail > 0) {
        std::cout << "\nmcp: " << g_fail << " fallo(s) de " << g_checks << " comprobaciones\n";
        return 1;
    }
    std::cout << "mcp: " << g_checks << " comprobaciones, 0 fallos (registro: " << listCommandsCount
              << " órdenes; tools/list: " << kMetaTools.size() << " herramientas)\n";
    return 0;
}
