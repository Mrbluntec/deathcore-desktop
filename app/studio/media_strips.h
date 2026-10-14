// ESCRITORIO · Estudio: lo que se ve DENTRO de cada clip en la línea de
// tiempo: tira de miniaturas del video y forma de onda de su audio.
//
// MediaStrips analiza cada fuente una vez, en segundo plano (hilos del
// QThreadPool, con su propio lector: no toca la caché del visor), y guarda el
// resultado por fuente. ClipStrip lo pinta para el tramo de fuente que usa el
// clip (entrada, duración y velocidad), así que recortar o dividir no obliga
// a recalcular nada.
#pragma once
#include "../../core/time/time.h"
#include <QColor>
#include <QImage>
#include <QObject>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace dcore::studio {

class MediaStrips : public QObject {
    Q_OBJECT
public:
    static MediaStrips* instance();
    // Encola el análisis de una fuente de video (miniaturas + onda). Idempotente.
    void analyze(quint32 sourceId, const QString& path, qint64 durationUs);
    void shutdown();                                     // corta los análisis en curso

    QImage thumbAt(quint32 sourceId, TimeUs t) const;    // la más cercana; nula si aún no hay
    float peak(quint32 sourceId, TimeUs a, TimeUs b) const;   // 0..1 en el tramo; -1 = sin datos
    bool hasAudio(quint32 sourceId) const;

signals:
    void updated(quint32 sourceId);

private:
    struct Entry {
        TimeUs thumbStep = 0;
        std::vector<QImage> thumbs;
        std::vector<uint8_t> peaks;                      // máximo |muestra| cada 10 ms, 0..255
        bool audio = false, audioDone = false;
    };
    void runThumbs(quint32 id, QString path, qint64 dur);
    void runWave(quint32 id, QString path, qint64 dur);

    mutable std::mutex mtx_;
    std::map<quint32, std::shared_ptr<Entry>> entries_;
    std::atomic<bool> stop_{false};
};

// Pinta la tira de un clip. Propiedades en µs de la FUENTE.
class ClipStrip : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(int sourceId READ sourceId WRITE setSourceId NOTIFY changed)
    Q_PROPERTY(double inUs READ inUs WRITE setInUs NOTIFY changed)
    Q_PROPERTY(double spanUs READ spanUs WRITE setSpanUs NOTIFY changed)
    Q_PROPERTY(bool thumbs READ thumbs WRITE setThumbs NOTIFY changed)
    Q_PROPERTY(bool wave READ wave WRITE setWave NOTIFY changed)
    Q_PROPERTY(QColor waveColor READ waveColor WRITE setWaveColor NOTIFY changed)
    Q_PROPERTY(bool hasAudio READ hasAudio NOTIFY dataChanged)
public:
    explicit ClipStrip(QQuickItem* parent = nullptr);
    void paint(QPainter* p) override;

    int sourceId() const { return src_; }
    void setSourceId(int v) { if (v != src_) { src_ = v; emit changed(); emit dataChanged(); update(); } }
    double inUs() const { return in_; }
    void setInUs(double v) { if (v != in_) { in_ = v; emit changed(); update(); } }
    double spanUs() const { return span_; }
    void setSpanUs(double v) { if (v != span_) { span_ = v; emit changed(); update(); } }
    bool thumbs() const { return thumbs_; }
    void setThumbs(bool v) { if (v != thumbs_) { thumbs_ = v; emit changed(); update(); } }
    bool wave() const { return wave_; }
    void setWave(bool v) { if (v != wave_) { wave_ = v; emit changed(); update(); } }
    QColor waveColor() const { return waveColor_; }
    void setWaveColor(const QColor& c) { if (c != waveColor_) { waveColor_ = c; emit changed(); update(); } }
    bool hasAudio() const;

signals:
    void changed();
    void dataChanged();

private:
    int src_ = 0;
    double in_ = 0, span_ = 0;
    bool thumbs_ = true, wave_ = true;
    QColor waveColor_ = QColor(52, 229, 160);
};

} // namespace dcore::studio
