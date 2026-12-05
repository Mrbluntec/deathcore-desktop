// ESCRITORIO · Servidor MCP (Model Context Protocol) para Deathcore Studio.
//
// Habla JSON-RPC 2.0 sobre stdio (el transporte de MCP), en un hilo aparte
// para leer, y responde en el hilo principal (donde vive el motor y la
// interfaz): así los comandos pasan por exactamente el mismo camino que la
// persona, con la misma validación y el mismo historial de deshacer.
//
// Patrón tomado de EffectCraft (crates/automation/src/server.rs): un
// servidor JSON-RPC escrito a mano, sin dependencias, con un puñado de
// métodos y un bucle de stdio. Lo que aporta aquí es el REGISTRO DE ÓRDENES
// que ya tenemos (Commands): cada orden del editor es una herramienta, así
// que un agente puede hacer exactamente lo mismo que la persona — ni más ni
// menos (esa invariante se cumple para las dos puertas: la persona y el
// agente).
//
// Uso:  dcore_studio --mcp
//       (desde un cliente MCP: {"mcpServers":{"deathcore":{"command":"..."}}})
#pragma once
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantMap>
#include <atomic>
#include <memory>
#include <thread>

class QQmlApplicationEngine;
class QTcpServer;
class QTcpSocket;

namespace dcore::studio {

class McpServer : public QObject {
    Q_OBJECT
public:
    static constexpr quint16 kDefaultHttpPort = 47930;

    explicit McpServer(QQmlApplicationEngine* engine, QObject* parent = nullptr);
    ~McpServer() override;

    // Transporte stdio (dcore_studio --mcp): arranca el hilo lector de stdin.
    bool start();
    bool running() const { return running_ && running_->load(); }

    // Transporte HTTP local (127.0.0.1:47930/mcp): permite que Claude,
    // Claude Code, ChatGPT/Codex y Antigravity editen la ventana ABIERTA
    // en tiempo real.
    bool startHttp(quint16 port = kDefaultHttpPort);
    void stopHttp();
    bool httpRunning() const;
    quint16 httpPort() const { return httpPort_; }
    QString httpEndpoint() const;
    QString httpError() const { return httpError_; }
    void setAllowLiveImport(bool allow) { allowLiveImport_ = allow; }
    bool allowLiveImport() const { return allowLiveImport_; }

    // Puente stdio -> HTTP (dcore_studio --mcp --bridge [--from <cliente>]):
    // sin ventana ni motor; reenvía cada línea JSON-RPC a la instancia viva y
    // la abre en segundo plano cuando llega el primer tools/call.
    static int runStdioBridge(quint16 port = kDefaultHttpPort, const QString& fromClient = {});

    // Escribe una línea JSON en stdout (respuestas y avisos).
    static void writeLine(const QJsonObject& obj);

signals:
    void httpStateChanged();
    void clientConnected(const QString& sessionId, const QString& agentName);
    void activityEvent(const QString& agentName,
                       const QString& toolName,
                       const QString& commandName,
                       const QString& label,
                       const QString& targetArea,
                       int clipId,
                       bool mutating,
                       bool finished,
                       bool ok);

private slots:
    // Llega en el hilo principal (conexión en cola desde el hilo lector).
    void onLine(const QString& line);
    void onHttpConnection();

private:
    struct PendingHttp {
        QPointer<QTcpSocket> socket;
        QByteArray body;
        QString method;
        QString path;
        QString sessionId;
        QString fromClient;
    };

    QJsonObject handle(const QJsonObject& req, const QString& agentName, bool liveHttp);
    void processLine(const QString& line);
    void processHttp(const PendingHttp& req);
    void drainQueues();
    void maybeQuit();
    QJsonObject toolList();
    QJsonObject toolCall(const QJsonObject& args, const QString& agentName, bool liveHttp);
    QVariantMap callCommand(const QString& name, const QJsonObject& params, QString* error, bool liveHttp);

    QQmlApplicationEngine* engine_ = nullptr;
    // Una orden que espera al motor (mirar, medir, escuchar) abre un bucle de
    // eventos: si el cliente manda otra mientras tanto, se encola en vez de
    // meterse dentro. El servidor atiende de una en una.
    bool handling_ = false;
    QStringList queued_;
    QList<PendingHttp> queuedHttp_;
    std::thread reader_;
    std::shared_ptr<std::atomic<bool>> running_;

    // Servidor HTTP local (loopback)
    QTcpServer* http_ = nullptr;
    quint16 httpPort_ = 0;
    QString httpError_;
    bool allowLiveImport_ = true;
    QHash<QString, QString> sessions_;  // sessionId -> agentName

    // Peticiones leídas y peticiones respondidas (stdio).
    std::atomic<int> read_{0};
    std::atomic<int> answered_{0};
    std::atomic<bool> eof_{false};
};

} // namespace dcore::studio
