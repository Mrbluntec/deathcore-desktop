#include "mcp_server.h"
#include "app_log.h"
#include "commands.h"
#include "perception.h"
#include "studio_controller.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QWindow>
#include <iostream>

namespace dcore::studio {

namespace {

// Versiones del protocolo que se announcementan. La más nueva primero; el
// cliente elige la que conoce.
const char* kProtocolVersions[] = {"2025-06-18", "2025-03-26", "2024-11-05"};

QJsonObject textContent(const QString& text, bool isError = false) {
    QJsonObject out{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}};
    if (isError) out["isError"] = true;
    return out;
}
QString jsonText(const QJsonObject& o) {
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
// Un bloque de contenido de texto (el que va dentro de "content").
QJsonObject textBlock(const QString& text) {
    return QJsonObject{{"type", "text"}, {"text", text}};
}
// El resultado de una orden puede traer una imagen (la hoja de contactos de
// watch_clip, el fotograma de look_at_viewer). El protocolo MCP la lleva como
// bloque PROPIO —no dentro del texto— para que el cliente la pueda ver sin
// herramientas extra; en el texto queda solo la medida (tamaño, bytes).
QJsonObject toolResult(const QVariantMap& res) {
    QJsonObject o = QJsonObject::fromVariantMap(res);
    const QJsonValue img = o.value(QStringLiteral("image"));
    if (!img.isObject()) return textContent(jsonText(o));
    QJsonObject im = img.toObject();
    const QString data = im.value(QStringLiteral("data")).toString();
    const QString mime = im.value(QStringLiteral("mime")).toString(QStringLiteral("image/png"));
    im.remove(QStringLiteral("data"));
    o[QStringLiteral("image")] = im;
    QJsonArray content;
    content.append(QJsonObject{{"type", "image"}, {"data", data}, {"mimeType", mime}});
    content.append(textBlock(jsonText(o)));
    return QJsonObject{{"content", content}};
}

// Error JSON-RPC con su código (el de «método desconocido» es -32601, como
// manda la especificación; no un -32000 genérico).
struct RpcError : std::runtime_error {
    explicit RpcError(int c, const std::string& m) : std::runtime_error(m), code(c) {}
    int code;
};

QString normalizeAgentName(const QString& raw, const QString& fromHeader = {}) {
    const QString s = (raw.isEmpty() ? fromHeader : raw).trimmed().toLower();
    if (s.contains(QLatin1String("antigravity")) || s.contains(QLatin1String("gemini")) || s.contains(QLatin1String("agy")))
        return QStringLiteral("Antigravity");
    if (s.contains(QLatin1String("claude-code")) || s.contains(QLatin1String("claude code")))
        return QStringLiteral("Claude Code");
    if (s.contains(QLatin1String("claude")))
        return QStringLiteral("Claude");
    if (s.contains(QLatin1String("codex")) || s.contains(QLatin1String("chatgpt")) || s.contains(QLatin1String("openai")))
        return QStringLiteral("Codex");
    if (!raw.trimmed().isEmpty()) return raw.trimmed();
    if (!fromHeader.trimmed().isEmpty()) return fromHeader.trimmed();
    return QStringLiteral("Asistente");
}

struct ActionMeta {
    QString label;
    QString area;   // "timeline" | "viewer" | "inspector" | "library"
    int clipId = 0;
    bool mutating = false;
};

ActionMeta describeToolAction(const QString& toolName, const QJsonObject& toolParams) {
    ActionMeta m;
    if (toolName == QLatin1String("get_project")) {
        m.label = QStringLiteral("Leyendo proyecto");
        m.area = QStringLiteral("timeline");
        return m;
    }
    if (toolName == QLatin1String("get_catalog")) {
        m.label = QStringLiteral("Consultando catálogo");
        m.area = QStringLiteral("library");
        return m;
    }
    if (toolName == QLatin1String("list_commands") || toolName == QLatin1String("describe_command")) {
        m.label = QStringLiteral("Explorando herramientas");
        m.area = QStringLiteral("inspector");
        return m;
    }
    if (toolName == QLatin1String("screenshot")) {
        m.label = QStringLiteral("Observando el visor");
        m.area = QStringLiteral("viewer");
        return m;
    }
    if (toolName == QLatin1String("undo")) {
        m.label = QStringLiteral("Deshaciendo cambio");
        m.area = QStringLiteral("timeline");
        m.mutating = true;
        return m;
    }
    if (toolName == QLatin1String("redo")) {
        m.label = QStringLiteral("Rehaciendo cambio");
        m.area = QStringLiteral("timeline");
        m.mutating = true;
        return m;
    }
    if (toolName == QLatin1String("execute_command")) {
        const QString cmdName = toolParams.value(QStringLiteral("command")).toString();
        const QJsonObject p = toolParams.value(QStringLiteral("params")).toObject();
        m.clipId = p.value(QStringLiteral("clip")).toInt(p.value(QStringLiteral("id")).toInt(0));
        const Command* cmd = Commands::instance()->find(cmdName);
        m.mutating = cmd ? cmd->mutating() : true;
        m.label = (cmd && !cmd->title.isEmpty()) ? cmd->title : cmdName;
        const QString cat = cmd ? cmd->category.toLower() : QString();
        if (cmdName.contains(QLatin1String("effect")) || cmdName.contains(QLatin1String("color")) ||
            cmdName.contains(QLatin1String("grade")) || cmdName.contains(QLatin1String("key")) ||
            cmdName.contains(QLatin1String("transform")) || cmdName.contains(QLatin1String("text")) ||
            cmdName.contains(QLatin1String("mask")) || cmdName.contains(QLatin1String("audio")) ||
            cat.contains(QLatin1String("efecto")) || cat.contains(QLatin1String("color")) ||
            cat.contains(QLatin1String("inspector"))) {
            m.area = QStringLiteral("inspector");
        } else if (cmdName.contains(QLatin1String("look_at")) || cmdName.contains(QLatin1String("canvas")) ||
                   cmdName.contains(QLatin1String("viewer")) || cmdName.contains(QLatin1String("play"))) {
            m.area = QStringLiteral("viewer");
        } else if (cmdName.contains(QLatin1String("import")) || cmdName.contains(QLatin1String("media")) ||
                   cmdName.contains(QLatin1String("watch_clip")) || cmdName.contains(QLatin1String("catalog"))) {
            m.area = QStringLiteral("library");
        } else {
            m.area = QStringLiteral("timeline");
        }
        return m;
    }
    m.label = toolName;
    m.area = QStringLiteral("viewer");
    return m;
}

bool isAllowedMediaFile(const QString& path, QString* why) {
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile()) {
        if (why) *why = QStringLiteral("El archivo no existe: %1").arg(path);
        return false;
    }
    static const QStringList kAllowedExt{
        QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("m4v"), QStringLiteral("mkv"),
        QStringLiteral("webm"), QStringLiteral("avi"), QStringLiteral("mts"), QStringLiteral("mxf"),
        QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("m4a"), QStringLiteral("aac"),
        QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("aif"), QStringLiteral("aiff"),
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("webp"),
        QStringLiteral("heic"), QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("gif"),
        QStringLiteral("exr"), QStringLiteral("svg"), QStringLiteral("json"), QStringLiteral("srt"),
        QStringLiteral("vtt"), QStringLiteral("cube"), QStringLiteral("lut"),
        QStringLiteral("obj"), QStringLiteral("glb"),
    };
    const QString ext = fi.suffix().toLower();
    if (!kAllowedExt.contains(ext)) {
        if (why) *why = QStringLiteral("Tipo de archivo no permitido para importar por MCP: .%1").arg(ext);
        return false;
    }
    return true;
}

bool isLoopbackHost(const QString& hostHeader) {
    const QString h = hostHeader.section(QLatin1Char(':'), 0, 0).trimmed().toLower();
    return h == QLatin1String("127.0.0.1") || h == QLatin1String("localhost") || h == QLatin1String("[::1]");
}

void writeHttpResponse(QTcpSocket* sock, const QByteArray& statusLine, const QByteArray& body,
                       const QList<QPair<QByteArray, QByteArray>>& extraHeaders = {}) {
    if (!sock || sock->state() != QAbstractSocket::ConnectedState) return;
    QByteArray out = "HTTP/1.1 " + statusLine + "\r\n";
    out += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    out += "Connection: close\r\n";
    for (const auto& h : extraHeaders)
        out += h.first + ": " + h.second + "\r\n";
    out += "\r\n";
    out += body;
    sock->write(out);
    sock->flush();
    sock->disconnectFromHost();
}

} // namespace

McpServer::McpServer(QQmlApplicationEngine* engine, QObject* parent) : QObject(parent), engine_(engine) {}

McpServer::~McpServer() {
    stopHttp();
    if (running_) running_->store(false);
    if (reader_.joinable()) reader_.detach();
}

bool McpServer::startHttp(quint16 port) {
    if (http_ && http_->isListening()) return true;
    if (!http_) {
        http_ = new QTcpServer(this);
        connect(http_, &QTcpServer::newConnection, this, &McpServer::onHttpConnection);
    }
    httpError_.clear();
    if (!http_->listen(QHostAddress::LocalHost, port)) {
        // Si el puerto habitual lo tiene otra copia, intentar un puerto libre.
        if (port != 0 && http_->listen(QHostAddress::LocalHost, 0)) {
            httpPort_ = http_->serverPort();
            httpError_ = QStringLiteral("Otra copia de Deathcore Studio usa el puerto %1; esta escucha en %2.")
                             .arg(port).arg(httpPort_);
            AppLog::post(AppLog::Info, QStringLiteral("MCP"), httpError_);
            emit httpStateChanged();
            return true;
        }
        httpPort_ = 0;
        httpError_ = http_->errorString();
        AppLog::post(AppLog::Warning, QStringLiteral("MCP"),
                     QStringLiteral("No se pudo abrir el servidor HTTP MCP en 127.0.0.1:%1: %2")
                         .arg(port).arg(httpError_));
        emit httpStateChanged();
        return false;
    }
    httpPort_ = http_->serverPort();
    AppLog::post(AppLog::Info, QStringLiteral("MCP"),
                 QStringLiteral("Servidor MCP HTTP en vivo escuchando en %1").arg(httpEndpoint()));
    emit httpStateChanged();
    return true;
}

void McpServer::stopHttp() {
    if (!http_) return;
    const bool was = http_->isListening();
    http_->close();
    httpPort_ = 0;
    if (was) {
        AppLog::post(AppLog::Info, QStringLiteral("MCP"), QStringLiteral("Servidor MCP HTTP detenido."));
        emit httpStateChanged();
    }
}

bool McpServer::httpRunning() const {
    return http_ && http_->isListening();
}

QString McpServer::httpEndpoint() const {
    if (httpPort_ == 0) return QStringLiteral("http://127.0.0.1:%1/mcp").arg(kDefaultHttpPort);
    return QStringLiteral("http://127.0.0.1:%1/mcp").arg(httpPort_);
}

void McpServer::onHttpConnection() {
    while (http_ && http_->hasPendingConnections()) {
        QTcpSocket* sock = http_->nextPendingConnection();
        if (!sock) continue;
        auto buf = std::make_shared<QByteArray>();
        auto consumed = std::make_shared<bool>(false);
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        connect(sock, &QTcpSocket::readyRead, this, [this, sock, buf, consumed] {
            if (*consumed) return;
            buf->append(sock->readAll());
            if (buf->size() > 32 * 1024 * 1024) {
                writeHttpResponse(sock, "413 Payload Too Large", {});
                return;
            }
            const int headerEnd = buf->indexOf("\r\n\r\n");
            if (headerEnd < 0) return;

            const QByteArray head = buf->left(headerEnd);
            const QList<QByteArray> lines = head.split('\n');
            if (lines.isEmpty()) {
                writeHttpResponse(sock, "400 Bad Request", {});
                return;
            }
            const QList<QByteArray> reqLine = lines.first().trimmed().split(' ');
            if (reqLine.size() < 2) {
                writeHttpResponse(sock, "400 Bad Request", {});
                return;
            }
            const QString method = QString::fromLatin1(reqLine[0]);
            const QString path = QString::fromLatin1(reqLine[1]);

            QHash<QString, QString> headers;
            for (int i = 1; i < lines.size(); ++i) {
                const QByteArray l = lines[i].trimmed();
                const int colon = l.indexOf(':');
                if (colon > 0)
                    headers.insert(QString::fromLatin1(l.left(colon)).trimmed().toLower(),
                                   QString::fromLatin1(l.mid(colon + 1)).trimmed());
            }
            const int contentLen = headers.value(QStringLiteral("content-length")).toInt();
            const int bodyStart = headerEnd + 4;
            if (buf->size() < bodyStart + contentLen) return;  // esperar resto del cuerpo

            // Seguridad: solo localhost (ninguna página web externa puede entrar).
            if (!isLoopbackHost(headers.value(QStringLiteral("host")))) {
                writeHttpResponse(sock, "403 Forbidden", {});
                return;
            }
            const QString origin = headers.value(QStringLiteral("origin"));
            if (!origin.isEmpty()) {
                const QUrl ou(origin);
                if (!isLoopbackHost(ou.host())) {
                    writeHttpResponse(sock, "403 Forbidden", {});
                    return;
                }
            }

            if (path == QLatin1String("/health")) {
                writeHttpResponse(sock, "200 OK", R"({"ok":true,"app":"deathcore-studio"})",
                                  {{"Content-Type", "application/json"}});
                return;
            }
            if (!path.startsWith(QLatin1String("/mcp"))) {
                writeHttpResponse(sock, "404 Not Found", {});
                return;
            }
            if (method == QLatin1String("DELETE")) {
                const QString sid = headers.value(QStringLiteral("mcp-session-id"));
                if (!sid.isEmpty()) sessions_.remove(sid);
                writeHttpResponse(sock, "200 OK", {});
                return;
            }
            if (method != QLatin1String("POST")) {
                writeHttpResponse(sock, "405 Method Not Allowed", {}, {{"Allow", "POST, DELETE"}});
                return;
            }

            *consumed = true;
            PendingHttp item;
            item.socket = sock;
            item.body = buf->mid(bodyStart, contentLen);
            item.method = method;
            item.path = path;
            item.sessionId = headers.value(QStringLiteral("mcp-session-id"));
            item.fromClient = headers.value(QStringLiteral("x-deathcore-from"));

            if (handling_) {
                queuedHttp_.append(item);
                return;
            }
            handling_ = true;
            processHttp(item);
            handling_ = false;
            drainQueues();
        });
    }
}

void McpServer::processHttp(const PendingHttp& item) {
    if (!item.socket) return;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(item.body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        const QByteArray payload = QJsonDocument(QJsonObject{
            {"jsonrpc", "2.0"}, {"id", QJsonValue::Null},
            {"error", QJsonObject{{"code", -32700}, {"message", "JSON inválido: " + err.errorString()}}}
        }).toJson(QJsonDocument::Compact);
        writeHttpResponse(item.socket, "400 Bad Request", payload, {{"Content-Type", "application/json"}});
        return;
    }

    const QJsonObject req = doc.object();
    const QJsonValue id = req.value(QStringLiteral("id"));
    const QString method = req.value(QStringLiteral("method")).toString();
    const QJsonObject params = req.value(QStringLiteral("params")).toObject();

    QString sid = item.sessionId;
    if (sid.isEmpty()) sid = QUuid::createUuid().toString(QUuid::WithoutBraces);

    if (method == QLatin1String("initialize")) {
        const QString clientName = params.value(QStringLiteral("clientInfo")).toObject()
                                       .value(QStringLiteral("name")).toString();
        const QString normalized = normalizeAgentName(clientName, item.fromClient);
        sessions_.insert(sid, normalized);
        AppLog::post(AppLog::Info, QStringLiteral("MCP"),
                     QStringLiteral("Cliente HTTP conectado: %1 (sesión %2)").arg(normalized, sid.left(8)));
        emit clientConnected(sid, normalized);
    } else if (!sessions_.contains(sid) && !item.fromClient.isEmpty()) {
        const QString normalized = normalizeAgentName(QString(), item.fromClient);
        sessions_.insert(sid, normalized);
        emit clientConnected(sid, normalized);
    }
    const QString agentName = sessions_.value(sid, normalizeAgentName(QString(), item.fromClient));

    // Notificación (sin id) → 202 Accepted
    if (id.isNull() || id.isUndefined()) {
        if (method == QLatin1String("notifications/initialized")) {
            AppLog::post(AppLog::Info, QStringLiteral("MCP"),
                         QStringLiteral("Cliente HTTP listo: %1").arg(agentName));
        }
        writeHttpResponse(item.socket, "202 Accepted", {}, {{"Mcp-Session-Id", sid.toUtf8()}});
        return;
    }

    QJsonObject result;
    QString error;
    int code = 0;
    try {
        result = handle(req, agentName, true);
    } catch (const RpcError& e) {
        code = e.code;
        error = QString::fromUtf8(e.what());
    } catch (const std::exception& e) {
        code = -32000;
        error = QString::fromUtf8(e.what());
    }

    QJsonObject resp;
    if (code == 0) {
        resp = QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
    } else {
        resp = QJsonObject{{"jsonrpc", "2.0"}, {"id", id},
                           {"error", QJsonObject{{"code", code}, {"message", error}}}};
    }
    const QByteArray payload = QJsonDocument(resp).toJson(QJsonDocument::Compact);
    writeHttpResponse(item.socket, "200 OK", payload, {
        {"Content-Type", "application/json"},
        {"Mcp-Session-Id", sid.toUtf8()},
    });
}

void McpServer::drainQueues() {
    if (!queued_.isEmpty()) {
        const QString next = queued_.takeFirst();
        QMetaObject::invokeMethod(this, "onLine", Qt::QueuedConnection, Q_ARG(QString, next));
    } else if (!queuedHttp_.isEmpty()) {
        const PendingHttp next = queuedHttp_.takeFirst();
        QMetaObject::invokeMethod(this, [this, next] {
            if (handling_) {
                queuedHttp_.prepend(next);
                return;
            }
            handling_ = true;
            processHttp(next);
            handling_ = false;
            drainQueues();
        }, Qt::QueuedConnection);
    }
}

bool McpServer::start() {
    running_ = std::make_shared<std::atomic<bool>>(true);
    reader_ = std::thread([this, flag = running_] {
        std::string line;
        const QPointer<McpServer> self(this);
        while (flag->load() && std::getline(std::cin, line)) {
            if (!self) break;
            if (line.empty()) continue;
            const QString q = QString::fromStdString(line);
            // A la cola del hilo principal: los comandos tocan el motor y la
            // interfaz, que viven ahí.
            self->read_.fetch_add(1);
            QMetaObject::invokeMethod(self, "onLine", Qt::QueuedConnection, Q_ARG(QString, q));
        }
        // El cliente cerró la entrada estándar: para un servidor MCP eso
        // significa "se acabó la sesión" → la aplicación sale, PERO solo
        // después de responder todo lo que ya estaba encolado (si se sale
        // antes, el cliente se queda sin respuestas).
        if (self) {
            self->eof_.store(true);
            QMetaObject::invokeMethod(self, [self] {
                if (self) self->maybeQuit();
            }, Qt::QueuedConnection);
        }
    });
    return true;
}

void McpServer::writeLine(const QJsonObject& obj) {
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

void McpServer::onLine(const QString& line) {
    // Una orden que espera al motor abre un bucle de eventos, y dentro de él
    // pueden llegar más líneas del cliente. Se encolan: el servidor atiende
    // de una en una y el orden de las respuestas se mantiene.
    if (handling_) {
        queued_.append(line);
        return;
    }
    handling_ = true;
    processLine(line);
    handling_ = false;
    drainQueues();
    // maybeQuit va AQUÍ, no al final de processLine: si hay una petición en
    // cola, la app no se puede ir antes de responderla.
    maybeQuit();
}
void McpServer::processLine(const QString& line) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        writeLine(QJsonObject{{"jsonrpc", "2.0"}, {"id", QJsonValue::Null},
                              {"error", QJsonObject{{"code", -32700}, {"message", "JSON inválido: " + err.errorString()}}}});
        return;
    }
    const QJsonObject req = doc.object();
    const QJsonValue id = req.value("id");
    const QString method = req.value("method").toString();
    const QJsonObject params = req.value("params").toObject();

    // Una notificación (sin id) no lleva respuesta, pero sí cuenta como
    // petición atendida: si no, el contador de pendientes nunca llega a cero
    // y la app no sale al cerrarse la entrada estándar.
    if (id.isNull() || id.isUndefined()) {
        if (method == QLatin1String("notifications/initialized")) {
            AppLog::post(AppLog::Info, QStringLiteral("MCP"), QStringLiteral("Cliente inicializado."));
        }
        answered_.fetch_add(1);
        return;
    }

    QJsonObject result;
    QString error;
    int code = 0;
    try {
        result = handle(req, QStringLiteral("MCP"), false);
    } catch (const RpcError& e) {
        code = e.code;
        error = QString::fromUtf8(e.what());
    } catch (const std::exception& e) {
        code = -32000;
        error = QString::fromUtf8(e.what());
    }

    if (code == 0) {
        writeLine(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
    } else {
        writeLine(QJsonObject{{"jsonrpc", "2.0"}, {"id", id},
                              {"error", QJsonObject{{"code", code}, {"message", error}}}});
    }
    answered_.fetch_add(1);
}

// Si el cliente ya cerró la entrada y ya se respondió todo lo que se leyó,
// la sesión terminó: la aplicación sale.
void McpServer::maybeQuit() {
    if (eof_.load() && read_.load() <= answered_.load()) QCoreApplication::quit();
}

QJsonObject McpServer::handle(const QJsonObject& req, const QString& agentName, bool liveHttp) {
    const QString method = req.value("method").toString();
    const QJsonObject params = req.value("params").toObject();

    if (method == QLatin1String("initialize")) {
        // Se devuelve la versión más nueva que el cliente declare conocer.
        QString chosen = QLatin1String(kProtocolVersions[0]);
        const QString reqVer = params.value(QStringLiteral("protocolVersion")).toString();
        const QJsonArray want = params.value(QStringLiteral("clientInfo")).toObject()
                                    .value(QStringLiteral("protocolVersions")).toArray();
        if (!reqVer.isEmpty()) {
            for (const char* v : kProtocolVersions)
                if (reqVer == QLatin1String(v)) { chosen = QLatin1String(v); break; }
        } else if (!want.isEmpty()) {
            for (const char* v : kProtocolVersions)
                if (want.contains(QLatin1String(v))) { chosen = QLatin1String(v); break; }
        }
        return QJsonObject{
            {"protocolVersion", chosen},
            {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}}}},
            {"serverInfo", QJsonObject{{"name", "deathcore-studio"}, {"version", QStringLiteral(DCORE_VERSION)}}},
        };
    }
    if (method == QLatin1String("ping")) return QJsonObject{};
    if (method == QLatin1String("tools/list")) return toolList();
    if (method == QLatin1String("tools/call")) return toolCall(params, agentName, liveHttp);
    if (method == QLatin1String("resources/list")) {
        return QJsonObject{{"resources", QJsonArray{
            QJsonObject{{"uri", "deathcore://project"}, {"name", "Estado del proyecto"},
                         {"description", "Línea de tiempo, clips, biblioteca de medios y cabezal."},
                         {"mimeType", "application/json"}},
            QJsonObject{{"uri", "deathcore://commands"}, {"name", "Registro de órdenes"},
                         {"description", "Todas las órdenes del editor con su esquema de parámetros."},
                         {"mimeType", "application/json"}}}}};
    }
    if (method == QLatin1String("resources/read")) {
        const QString uri = params.value("uri").toString();
        if (uri == QLatin1String("deathcore://project"))
            return QJsonObject{{"contents", QJsonArray{QJsonObject{
                {"uri", uri}, {"mimeType", "application/json"},
                {"text", QString::fromUtf8(QJsonDocument(Commands::instance()->projectState()).toJson(QJsonDocument::Compact))}}}}};
        if (uri == QLatin1String("deathcore://commands"))
            return QJsonObject{{"contents", QJsonArray{QJsonObject{
                {"uri", uri}, {"mimeType", "application/json"},
                {"text", QString::fromUtf8(QJsonDocument(Commands::instance()->toolSchemas()).toJson(QJsonDocument::Compact))}}}}};
        return QJsonObject{{"contents", QJsonArray{}}};
    }
    // -32601: método desconocido.
    throw RpcError(-32601, "metodo desconocido: " + method.toStdString());
}

QJsonObject McpServer::toolList() {
    auto tool = [](const QString& name, const QString& desc, QJsonObject props, QJsonArray required, bool readOnly) {
        QJsonObject schema{{"type", "object"}, {"properties", props}};
        if (!required.isEmpty()) schema["required"] = required;
        return QJsonObject{
            {"name", name}, {"description", desc}, {"inputSchema", schema},
            {"annotations", QJsonObject{{"readOnlyHint", readOnly}, {"destructiveHint", !readOnly},
                                        {"idempotentHint", readOnly}, {"openWorldHint", false}}},
        };
    };
    auto strProp = [](const QString& d) { return QJsonObject{{"type", "string"}, {"description", d}}; };
    auto boolProp = [](const QString& d) { return QJsonObject{{"type", "boolean"}, {"description", d}}; };

    QJsonArray tools;
    tools.append(tool("list_commands", "Lista las órdenes del editor (las mismas que están en la paleta de órdenes).",
                      QJsonObject{{"filter", strProp("Solo las órdenes cuyo nombre o título contenga este texto")},
                                  {"schemas", boolProp("Incluye el esquema JSON de parámetros de cada una")}},
                      QJsonArray{}, true));
    tools.append(tool("describe_command", "Detalla una orden: sus parámetros y su esquema.",
                      QJsonObject{{"command", strProp("Nombre de la orden (snake_case)")}},
                      QJsonArray{"command"}, true));
    tools.append(tool("execute_command", "Ejecuta una orden del editor. Es el mismo camino que la persona: mismo historial de deshacer, mismas validaciones.",
                      QJsonObject{{"command", strProp("Nombre de la orden (snake_case)")},
                                  {"params", QJsonObject{{"type", "object"}, {"description", "Parámetros de la orden"}}}},
                      QJsonArray{"command"}, false));
    tools.append(tool("get_project", "Estado del proyecto: pistas, clips, tiempos, biblioteca de medios y cabezal.",
                      QJsonObject{}, QJsonArray{}, true));
    tools.append(tool("get_catalog", "Catálogos: efectos, transiciones, comportamientos, curvas, modos de fusión.",
                      QJsonObject{}, QJsonArray{}, true));
    tools.append(tool("undo", "Deshace el último paso.", QJsonObject{}, QJsonArray{}, false));
    tools.append(tool("redo", "Rehace el último paso deshecho.", QJsonObject{}, QJsonArray{}, false));
    tools.append(tool("screenshot", "Captura la ventana de la aplicación a un PNG y devuelve la ruta. Permite ver el resultado de una edición.",
                      QJsonObject{{"path", strProp("Ruta del PNG (si no, se guarda en la carpeta de capturas)")}},
                      QJsonArray{}, true));

    return QJsonObject{{"tools", tools}};
}

QVariantMap McpServer::callCommand(const QString& name, const QJsonObject& params, QString* error, bool liveHttp) {
    Commands* C = Commands::instance();
    const Command* cmd = C->find(name);
    if (!cmd) {
        *error = QStringLiteral("no existe la orden «%1» (usa list_commands)").arg(name);
        return {};
    }
    // Validación estricta: una clave que la orden no declara es un error, no
    // se ignora en silencio (mismo criterio que el registro de EffectCraft).
    for (auto it = params.begin(); it != params.end(); ++it) {
        bool known = false;
        for (const auto& p : cmd->params) if (p.name == it.key()) { known = true; break; }
        if (!known) {
            QStringList accepted;
            for (const auto& p : cmd->params) accepted << p.name;
            *error = QStringLiteral("parámetro desconocido «%1» en %2 (acepta: %3)")
                         .arg(it.key(), name, accepted.isEmpty() ? QStringLiteral("ninguno") : accepted.join(QStringLiteral(", ")));
            return {};
        }
    }
    for (const auto& p : cmd->params) {
        if (p.required && !params.contains(p.name)) {
            *error = QStringLiteral("falta el parámetro obligatorio «%1» de %2").arg(p.name, name);
            return {};
        }
    }
    // En control en vivo (servidor HTTP de escritorio) con allowLiveImport_ activo,
    // permitimos importar archivos multimedia reales del disco (validando extensión
    // multimedia y existencia), manteniendo la puerta estricta para --mcp stdio y
    // para cualquier escritura fuera de la zona del proyecto.
    const bool isLiveMediaImport = liveHttp && allowLiveImport_ &&
        (name == QLatin1String("import_media") || name == QLatin1String("import_lottie") ||
         name == QLatin1String("import_subtitles") || name == QLatin1String("load_lut"));
    if (isLiveMediaImport) {
        const QString p = params.value(QStringLiteral("path")).toString().trimmed();
        QString why;
        if (!isAllowedMediaFile(p, &why)) {
            *error = why;
            return {};
        }
    } else {
        const PathVerdict gate = checkCommandPath(*cmd, params.toVariantMap());
        if (!gate.allowed) {
            *error = gate.reason;
            return {};
        }
    }
    const QVariantMap res = C->run(name, params.toVariantMap());
    if (!res.value("ok").toBool()) {
        *error = res.value("error").toString();
        return {};
    }
    return res;
}

QJsonObject McpServer::toolCall(const QJsonObject& args, const QString& agentName, bool liveHttp) {
    const QString name = args.value("name").toString();
    const QJsonObject params = args.value("arguments").toObject();
    Commands* C = Commands::instance();
    const ActionMeta meta = describeToolAction(name, params);
    const QString cmdName = name == QLatin1String("execute_command") ? params.value("command").toString() : name;
    emit activityEvent(agentName, name, cmdName, meta.label, meta.area, meta.clipId, meta.mutating, false, true);

    auto finish = [&](const QJsonObject& res, bool ok) {
        emit activityEvent(agentName, name, cmdName, meta.label, meta.area, meta.clipId, meta.mutating, true, ok);
        return res;
    };
    auto okJson = [&](const QJsonObject& o) {
        return finish(textContent(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))), true);
    };
    auto err = [&](const QString& why) { return finish(textContent(why, true), false); };

    if (name == QLatin1String("list_commands")) {
        const QString filter = params.value("filter").toString();
        const bool schemas = params.value("schemas").toBool(false);
        QJsonArray out;
        for (const auto& c : C->all()) {
            if (!filter.isEmpty() && !c.name.contains(filter, Qt::CaseInsensitive) &&
                !c.title.contains(filter, Qt::CaseInsensitive))
                continue;
            QJsonObject o{{"name", c.name}, {"title", c.title}, {"category", c.category},
                          {"description", c.description}, {"mutating", c.mutating()}};
            if (schemas) {
                QJsonObject props;
                QJsonArray req;
                for (const auto& p : c.params) {
                    props[p.name] = p.schema.isEmpty()
                        ? QJsonObject{{"type", p.type}, {"description", p.description}}
                        : p.schema;
                    if (p.required) req.append(p.name);
                }
                QJsonObject schema{{"type", "object"}, {"properties", props}};
                if (!req.isEmpty()) schema["required"] = req;
                o["schema"] = schema;
            }
            out.append(o);
        }
        return okJson(QJsonObject{{"commands", out}});
    }
    if (name == QLatin1String("describe_command")) {
        const QString cmd = params.value("command").toString();
        const Command* c = C->find(cmd);
        if (!c) return err(QStringLiteral("no existe la orden «%1»").arg(cmd));
        // El esquema de los parámetros: sin él, quien pregunta no puede
        // llamar bien a la orden (y la descripción de esta herramienta promete
        // justamente eso).
        QJsonObject props;
        QJsonArray req;
        for (const auto& p : c->params) {
            props[p.name] = p.schema.isEmpty()
                ? QJsonObject{{"type", p.type}, {"description", p.description}}
                : p.schema;
            if (p.required) req.append(p.name);
        }
        QJsonObject schema{{"type", "object"}, {"properties", props}};
        if (!req.isEmpty()) schema["required"] = req;
        return okJson(QJsonObject{{"name", c->name}, {"title", c->title}, {"category", c->category},
                                  {"description", c->description}, {"mutating", c->mutating()},
                                  {"needs_clip", c->needsClip()}, {"schema", schema}});
    }
    if (name == QLatin1String("execute_command")) {
        const QString cmd = params.value("command").toString();
        QString error;
        const QVariantMap res = callCommand(cmd, params.value("params").toObject(), &error, liveHttp);
        // El fallo de una orden viaja en la MISMA forma que el acierto: un
        // JSON {"ok":false,"error":…} dentro del bloque de texto. Así el
        // cliente lo parsea igual que el resultado y sabe POR QUÉ no se hizo
        // (la puerta de las rutas, un parámetro que no existe, un modo que no
        // es válido…). Antes el motivo salía como texto suelto y había que
        // adivinar si era un fallo o un resultado.
        if (!error.isEmpty())
            return err(QString::fromUtf8(QJsonDocument(QJsonObject{{"ok", false}, {"error", error}}).toJson(QJsonDocument::Compact)));
        return finish(toolResult(res), true);
    }
    if (name == QLatin1String("get_project")) return okJson(C->projectState());
    if (name == QLatin1String("get_catalog")) return okJson(C->catalog());
    if (name == QLatin1String("undo")) {
        StudioController::instance()->undo();
        return okJson(QJsonObject{{"ok", true}});
    }
    if (name == QLatin1String("redo")) {
        StudioController::instance()->redo();
        return okJson(QJsonObject{{"ok", true}});
    }
    if (name == QLatin1String("screenshot")) {
        QString path = params.value("path").toString();
        if (!path.isEmpty()) {
            // Una captura escribe un archivo: la ruta tiene que estar en la
            // zona del proyecto (la puerta de escritura).
            const PathVerdict gate = checkWritePath(path);
            if (!gate.allowed) return err(gate.reason);
        }
        if (path.isEmpty()) {
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
            path = QDir(dir.isEmpty() ? QDir::tempPath() : dir).filePath(
                QStringLiteral("deathcore-%1.png").arg(QDateTime::currentMSecsSinceEpoch()));
        }
        QQuickWindow* win = nullptr;
        if (engine_ && !engine_->rootObjects().isEmpty())
            win = qobject_cast<QQuickWindow*>(engine_->rootObjects().first());
        if (!win) return err(QStringLiteral("no hay ventana que capturar"));
        if (!win->grabWindow().save(path)) return err(QStringLiteral("no se pudo guardar la captura en %1").arg(path));
        return okJson(QJsonObject{{"path", path}});
    }
    return err(QStringLiteral("herramienta desconocida: %1").arg(name));
}

int McpServer::runStdioBridge(quint16 port, const QString& fromClient) {
    QString sessionId;
    QByteArray heldHello;
    bool launched = false;

    auto postOnce = [&](const QByteArray& body, int* statusOut) -> QByteArray {
        *statusOut = 0;
        QTcpSocket sock;
        sock.connectToHost(QHostAddress::LocalHost, port);
        if (!sock.waitForConnected(1500)) return {};

        QByteArray req = "POST /mcp HTTP/1.1\r\n";
        req += "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n";
        req += "Content-Type: application/json\r\n";
        req += "Accept: application/json\r\n";
        if (!sessionId.isEmpty()) req += "Mcp-Session-Id: " + sessionId.toUtf8() + "\r\n";
        if (!fromClient.isEmpty()) req += "X-Deathcore-From: " + fromClient.toUtf8() + "\r\n";
        req += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
        req += "Connection: close\r\n\r\n";
        req += body;

        sock.write(req);
        if (!sock.waitForBytesWritten(5000)) return {};

        QByteArray raw;
        while (sock.waitForReadyRead(600000)) {
            raw.append(sock.readAll());
        }
        raw.append(sock.readAll());
        const int sep = raw.indexOf("\r\n\r\n");
        if (sep < 0) return {};
        const QByteArray head = raw.left(sep);
        const QList<QByteArray> lines = head.split('\n');
        if (!lines.isEmpty()) {
            const QList<QByteArray> parts = lines.first().trimmed().split(' ');
            if (parts.size() >= 2) *statusOut = parts[1].toInt();
        }
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray l = lines[i].trimmed();
            if (l.toLower().startsWith("mcp-session-id:"))
                sessionId = QString::fromUtf8(l.mid(15).trimmed());
        }
        return raw.mid(sep + 4);
    };

    auto launchGui = [&] {
        if (launched) return;
        launched = true;
#ifdef Q_OS_MAC
        // Sube hasta el .app si estamos dentro de Contents/MacOS/
        QString bin = QCoreApplication::applicationFilePath();
        const int idx = bin.indexOf(QLatin1String(".app/"));
        if (idx > 0) {
            const QString bundle = bin.left(idx + 4);
            QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-g"), QStringLiteral("-a"), bundle});
            return;
        }
#endif
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
    };

    auto emitLine = [](const QByteArray& json) {
        QByteArray out = json;
        out.replace('\n', ' ');
        std::fwrite(out.constData(), 1, size_t(out.size()), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    };

    std::string line;
    while (std::getline(std::cin, line)) {
        const QByteArray data = QByteArray::fromStdString(line).trimmed();
        if (data.isEmpty()) continue;
        const QJsonObject obj = QJsonDocument::fromJson(data).object();
        const QJsonValue id = obj.value(QStringLiteral("id"));
        const QString method = obj.value(QStringLiteral("method")).toString();
        const bool needsGui = (method == QLatin1String("tools/call") || method == QLatin1String("resources/read"));

        if (!needsGui) {
            int status = 0;
            const QByteArray body = postOnce(data, &status);
            if (status == 200) {
                if (!id.isNull() && !id.isUndefined()) emitLine(body);
                continue;
            }
            if (status == 202) continue;
            if (status == 0) {
                if (method == QLatin1String("initialize")) {
                    heldHello = data;
                    if (!id.isNull() && !id.isUndefined()) {
                        writeLine(QJsonObject{
                            {"jsonrpc", "2.0"}, {"id", id},
                            {"result", QJsonObject{
                                {"protocolVersion", kProtocolVersions[0]},
                                {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}}}},
                                {"serverInfo", QJsonObject{{"name", "deathcore-studio"}, {"version", QStringLiteral(DCORE_VERSION)}}},
                            }}
                        });
                    }
                    continue;
                }
                if (method == QLatin1String("ping") && !id.isNull() && !id.isUndefined()) {
                    writeLine(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", QJsonObject{}}});
                    continue;
                }
                if (method == QLatin1String("tools/list") && !id.isNull() && !id.isUndefined()) {
                    McpServer tmp(nullptr);
                    writeLine(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", tmp.toolList()}});
                    continue;
                }
                if (id.isNull() || id.isUndefined()) continue;
            } else if (!body.isEmpty() && !id.isNull() && !id.isUndefined()) {
                emitLine(body);
                continue;
            }
        }

        // tools/call o resources/read: esperar hasta ~20s a que abra Deathcore Studio.
        QByteArray reply;
        for (int attempt = 0; attempt < 80; ++attempt) {
            if (!heldHello.isEmpty()) {
                int hs = 0;
                postOnce(heldHello, &hs);
                if (hs == 0) {
                    launchGui();
                    QThread::msleep(250);
                    continue;
                }
                heldHello.clear();
            }
            int status = 0;
            const QByteArray body = postOnce(data, &status);
            if (status == 200) { reply = body; launched = false; break; }
            if (status == 202) { launched = false; break; }
            if (status == 0) {
                launchGui();
                QThread::msleep(250);
                continue;
            }
            reply = body;
            break;
        }
        if (reply.isEmpty() && !id.isNull() && !id.isUndefined()) {
            writeLine(QJsonObject{
                {"jsonrpc", "2.0"}, {"id", id},
                {"error", QJsonObject{{"code", -32000},
                                      {"message", "Deathcore Studio no responde en 127.0.0.1:" + QString::number(port) +
                                                  ". Abre Deathcore Studio y activa el servidor MCP en Magic."}}}
            });
        } else if (!reply.isEmpty() && !id.isNull() && !id.isUndefined()) {
            emitLine(reply);
        }
    }
    return 0;
}

} // namespace dcore::studio
