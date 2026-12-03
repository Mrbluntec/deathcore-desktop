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
#include <QJsonArray>
#include <QJsonDocument>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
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

} // namespace

McpServer::McpServer(QQmlApplicationEngine* engine, QObject* parent) : QObject(parent), engine_(engine) {}

McpServer::~McpServer() {
    if (running_) running_->store(false);
    // El hilo lector puede estar bloqueado en getline() esperando más
    // entrada: no se puede joinsar sin cerrar stdin. Se suelta (detach) y el
    // hilo solo comparte el flag y un QPointer, de modo que no toca este
    // objeto si ya está destruido.
    if (reader_.joinable()) reader_.detach();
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
    if (!queued_.isEmpty()) {
        const QString next = queued_.takeFirst();
        QMetaObject::invokeMethod(this, "onLine", Qt::QueuedConnection, Q_ARG(QString, next));
    }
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
        result = handle(req);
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

QJsonObject McpServer::handle(const QJsonObject& req) {
    const QString method = req.value("method").toString();
    const QJsonObject params = req.value("params").toObject();

    if (method == QLatin1String("initialize")) {
        // Se devuelve la versión más nueva que el cliente declare conocer.
        QString chosen = QLatin1String(kProtocolVersions[0]);
        const QJsonArray want = req.value("clientInfo").toObject().value("protocolVersions").toArray();
        if (!want.isEmpty()) {
            for (const char* v : kProtocolVersions)
                if (want.contains(QLatin1String(v))) { chosen = QLatin1String(v); break; }
        }
        return QJsonObject{
            {"protocolVersion", chosen},
            {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}}}},
            {"serverInfo", QJsonObject{{"name", "deathcore-studio"}, {"version", "0.1.0"}}},
        };
    }
    if (method == QLatin1String("ping")) return QJsonObject{};
    if (method == QLatin1String("tools/list")) return toolList();
    if (method == QLatin1String("tools/call")) return toolCall(params);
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

QVariantMap McpServer::callCommand(const QString& name, const QJsonObject& params, QString* error) {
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
    // La puerta de las rutas. Aquí no hay una persona que confirme: un
    // cliente puede pedir cualquier ruta. Las órdenes con el rasgo FileAccess
    // solo pueden tocar un archivo que la persona ya importó al proyecto, y
    // las que escriben, solo dentro de la zona del proyecto. Es la MISMA
    // comprobación que hacen las dos puertas (por eso vive en perception.*).
    const PathVerdict gate = checkCommandPath(*cmd, params.toVariantMap());
    if (!gate.allowed) {
        *error = gate.reason;
        return {};
    }
    const QVariantMap res = C->run(name, params.toVariantMap());
    if (!res.value("ok").toBool()) {
        *error = res.value("error").toString();
        return {};
    }
    return res;
}

QJsonObject McpServer::toolCall(const QJsonObject& args) {
    const QString name = args.value("name").toString();
    const QJsonObject params = args.value("arguments").toObject();
    Commands* C = Commands::instance();

    auto okJson = [](const QJsonObject& o) {
        return textContent(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    };
    auto err = [](const QString& why) { return textContent(why, true); };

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
        return okJson(QJsonObject{{"name", c->name}, {"title", c->title}, {"category", c->category},
                                  {"description", c->description}, {"mutating", c->mutating()},
                                  {"needs_clip", c->needsClip()}});
    }
    if (name == QLatin1String("execute_command")) {
        const QString cmd = params.value("command").toString();
        QString error;
        const QVariantMap res = callCommand(cmd, params.value("params").toObject(), &error);
        // El fallo de una orden viaja en la MISMA forma que el acierto: un
        // JSON {"ok":false,"error":…} dentro del bloque de texto. Así el
        // cliente lo parsea igual que el resultado y sabe POR QUÉ no se hizo
        // (la puerta de las rutas, un parámetro que no existe, un modo que no
        // es válido…). Antes el motivo salía como texto suelto y había que
        // adivinar si era un fallo o un resultado.
        if (!error.isEmpty())
            return err(QString::fromUtf8(QJsonDocument(QJsonObject{{"ok", false}, {"error", error}}).toJson(QJsonDocument::Compact)));
        return toolResult(res);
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

} // namespace dcore::studio
