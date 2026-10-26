// ESCRITORIO · Estudio: el sonido del visor. Un hilo propio con la salida de
// audio del sistema (QAudioSink, CoreAudio en macOS / WASAPI en Windows) que
// pide muestras a demanda; cada bloque lo mezcla el AudioMixer del núcleo, el
// mismo que usa la exportación, sobre la última instantánea del proyecto.
//
// El hilo del motor solo le dice qué proyecto hay (setTimeline) y cuándo
// suena y desde dónde (play/pause). Nunca se bloquean entre sí.
#pragma once
#include "../../core/timeline/timeline.h"
#include "../../core/audio/loudness.h"
#include <QIODevice>
#include <QObject>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>

class QAudioSink;
class QThread;

namespace dcore { class AudioMixer; }

namespace dcore::studio {

class LiveAudio : public QIODevice {
    Q_OBJECT
public:
    LiveAudio();
    ~LiveAudio() override;

    // Arranca la salida en su hilo. Devuelve enseguida.
    void startOutput();
    void stopOutput();                                   // bloquea hasta cerrar

    void setTimeline(std::shared_ptr<const Timeline> tl);
    void setPaths(std::map<SourceId, std::string> paths);
    // Ducking (compresión de la música por la voz). Es atómico en el mixer,
    // así que se puede llamar desde el hilo de la interfaz sin bloquear.
    void setDucking(bool enabled, float amount);
    void play(TimeUs fromUs);                            // empieza (o salta) a ese instante
    void pause();
    // Retraso entre mezclar una muestra y oírla (búfer del sistema), en µs.
    // El visor retrasa la imagen lo mismo al arrancar para ir sincronizados.
    TimeUs latencyUs() const { return latency_.load(); }
    bool available() const { return available_.load(); }
    // Reloj maestro: instante de la línea de tiempo que suena AHORA por los
    // altavoces (lo último mezclado menos lo que espera en el búfer, más el
    // tiempo transcurrido desde entonces). false si aún no hay sonido de este
    // play. El visor se engancha a él para no derivar en reproducciones largas.
    bool clock(TimeUs* nowUs) const;
    QString deviceName() const;

signals:
    // Sonoridad medida del sonido que está sonando (EBU R128): la
    // momentaria (últimos 400 ms) y la integrada (todo lo Measures). NaN
    // cuando no hay señal medible.
    void loudnessMeasured(double momentaryLufs, double integratedLufs);

protected:
    qint64 readData(char* data, qint64 maxlen) override;
    qint64 writeData(const char*, qint64) override { return -1; }
    qint64 bytesAvailable() const override { return 1 << 16; }
    bool isSequential() const override { return true; }

private:
    void openSink();                                     // en el hilo de audio

    QThread* thread_ = nullptr;
    QAudioSink* sink_ = nullptr;
    std::unique_ptr<AudioMixer> mixer_;
    std::mutex mtx_;                                     // tl_, paths_
    std::shared_ptr<const Timeline> tl_;
    std::map<SourceId, std::string> paths_;
    std::atomic<bool> playing_{false}, available_{false};
    std::atomic<uint64_t> playSeq_{0};
    std::atomic<TimeUs> playFrom_{0}, latency_{60'000};
    uint64_t seenSeq_ = 0;
    TimeUs cursor_ = 0;                                  // solo el hilo de audio
    TimeUs base_ = 0;                                    // inicio del play actual
    int64_t framesSince_ = 0;                            // muestras desde base_ (sin redondeos acumulados)
    mutable std::mutex clockMtx_;
    uint64_t clockSeq_ = 0;
    TimeUs clockPos_ = 0;
    int64_t clockStampNs_ = 0;
    int rate_ = 48000, channels_ = 2;
    bool floatOut_ = true;
    QString device_;
    std::vector<float> block_;
    // medición de lo que sonó desde el último play (para el log)
    std::mutex statMtx_;
    double sumSq_ = 0, peak_ = 0;
    // Medidor de sonoridad (EBU R128) del sonido que está sonando.
    std::mutex loudMtx_;
    std::unique_ptr<dcore::LoudnessMeter> meter_;
    TimeUs lastLoudReport_ = 0;
    int64_t statFrames_ = 0;
};

} // namespace dcore::studio
