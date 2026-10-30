#pragma once
#include <QObject>
#include <QString>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace dcore::studio {

// Política del sistema de proxies: qué se genera, cuándo, y dónde se guarda.
// El GENERADOR (platform/desktop/proxy_generator.h) es puro y no depende de
// Qt; aquí solo se decide el cuándo y se avisa a la interfaz.
//
// Reglas (y por qué):
//  · Un trabajo a la vez: las sesiones de decodificación por hardware son un
//    recurso escaso (VideoToolbox en Mac, D3D11VA en Windows) y competir con
//    la vista previa por ellas se paga caro en fotogramas lentos.
//  · Clave de caché = ruta + tamaño + fecha de modificación del ORIGINAL
//    (convención de Final Cut y Resolve: nunca se hashea el archivo entero,
//    que para un 4K de 77 s serían miles de megabytes de lectura).
//  · El proxy NO lleva audio: la mezcla del proyecto lee siempre el original
//    (calidad intacta y menos trabajo de codificación).
class ProxyManager : public QObject {
    Q_OBJECT
public:
    // 0 nunca · 1 automático (según el tamaño del original) · 2 siempre
    enum class Mode { Off = 0, Auto = 1, Always = 2 };

    static ProxyManager* instance();

    void setMode(int mode);
    int mode() const { return mode_; }

    // Carpeta de caché (la app la pone en su carpeta de datos).
    void setCacheDir(const QString& dir);
    QString cacheDir() const { return cacheDir_; }

    // ¿Merece la pena un proxy? A partir de 1280 px de lado mayor: por debajo
    // de eso, decodificar el original ya es más rápido que generarlo.
    static bool deservesProxy(int width, int height);

    // Pide el proxy de un original. `sourceId` permite avisar al motor de
    // cuál es (vuelve en la señal proxyReady).
    void request(int sourceId, const QString& originalPath);
    // Olvida lo pendiente de una fuente (el medio se cerró o se borró).
    void forget(int sourceId);

    // Ruta del proxy si ya está listo (vacío si no).
    QString readyPath(const QString& originalPath) const;
    bool hasProxy(const QString& originalPath) const;

    // Para la interfaz: «2 proxies · 1 generándose».
    QString statusText() const;
    int readyCount() const { return readyCount_; }

    // Vacía la caché que pase del tope (primero lo más antiguo).
    void enforceBudget(qint64 maxBytes);

Q_SIGNALS:
    void proxyReady(int sourceId, const QString& proxyPath, const QString& originalPath);
    void proxyFailed(int sourceId, const QString& originalPath, const QString& error);
    void statusChanged();

private:
    struct Job {
        int sourceId = 0;
        QString original;
        QString target;
    };

    explicit ProxyManager(QObject* parent = nullptr);
    ~ProxyManager() override;

    void workerLoop();
    static QString keyFor(const QString& originalPath);
    static QString targetFor(const QString& originalPath, const QString& cacheDir);

    mutable std::mutex mtx_;
    std::condition_variable work_;
    std::deque<Job> queue_;
    std::map<QString, QString> ready_;   // original → proxy
    std::map<int, QString> bySource_;    // id de fuente → original
    std::map<QString, QString> pending_; // original → destino (en cola o haciéndose)
    QString cacheDir_;
    int mode_ = int(Mode::Auto);
    int readyCount_ = 0;
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

} // namespace dcore::studio
