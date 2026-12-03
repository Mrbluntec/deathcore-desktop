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
// menos (esa invariante ya se cumplía para el asistente de IA; ahora también
// se cumple para MCP).
//
// Uso:  dcore_studio --mcp
//       (desde un cliente MCP: {"mcpServers":{"deathcore":{"command":"..."}}})
#pragma once
#include <QObject>
#include <QPointer>
#include <QJsonObject>
#include <QVariantMap>
#include <QStringList>
#include <atomic>
#include <memory>
#include <thread>

class QQmlApplicationEngine;

namespace dcore::studio {

class McpServer : public QObject {
    Q_OBJECT
public:
    explicit McpServer(QQmlApplicationEngine* engine, QObject* parent = nullptr);
    ~McpServer() override;

    // Arranca el hilo lector de stdin. Devuelve false si no se pudo.
    bool start();
    bool running() const { return running_ && running_->load(); }
    // Escribe una línea JSON en stdout (respuestas y avisos).
    static void writeLine(const QJsonObject& obj);

private slots:
    // Llega en el hilo principal (conexión en cola desde el hilo lector).
    void onLine(const QString& line);

private:
    QJsonObject handle(const QJsonObject& req);
    void processLine(const QString& line);
    void maybeQuit();
    QJsonObject toolList();
    QJsonObject toolCall(const QJsonObject& args);
    QVariantMap callCommand(const QString& name, const QJsonObject& params, QString* error);

    QQmlApplicationEngine* engine_ = nullptr;
    // Una orden que espera al motor (mirar, medir, escuchar) abre un bucle de
    // eventos: si el cliente manda otra mientras tanto, se encola en vez de
    // meterse dentro. El servidor atiende de una en una.
    bool handling_ = false;
    QStringList queued_;
    std::thread reader_;
    std::shared_ptr<std::atomic<bool>> running_;
    // Peticiones leídas y peticiones respondidas. Cuando el cliente cierra la
    // entrada estándar hay que TERMINAR de responderlas antes de salir: si no,
    // la app se va con las respuestas en el aire y el cliente no ve nada.
    //
    // Se cuentan por separado (y no "pendientes = leídas - respondidas")
    // porque el lector y el hilo principal avanzan a la vez: con un único
    // contador, este podía llegar a 0 a mitad de lectura y la app se iba
    // solapando las peticiones siguientes.
    std::atomic<int> read_{0};
    std::atomic<int> answered_{0};
    std::atomic<bool> eof_{false};
};

} // namespace dcore::studio
