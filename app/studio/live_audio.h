// ESCRITORIO · Estudio: el sonido del visor. Un hilo propio con la salida de
// audio del sistema (QAudioSink, CoreAudio en macOS / WASAPI en Windows) que
// pide muestras a demanda; cada bloque lo mezcla el AudioMixer del núcleo, el
// mismo que usa la exportación, sobre la última instantánea del proyecto.
//
// El hilo del motor solo le dice qué proyecto hay (setTimeline) y cuándo
// suena y desde dónde (play/pause). Nunca se bloquean entre sí: el hilo de
// audio (tiempo real) no toma NINGÚN cerrojo ni libera memoria en readData.
//   · Proyecto y rutas: dos buzones atómicos (entrada y salida). El hilo de
//     audio adopta la instantánea nueva y devuelve la vieja para que la
//     libere quien publica (una línea de tiempo entera no se destruye en el
//     hilo de audio).
//   · Medidor de sonoridad y estadísticas: solo los toca el hilo de audio; se
//     reinician cuando él ve un play nuevo.
//   · Reloj maestro: un seqlock (lectura sin bloquear desde el visor).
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

    // ── proyecto y rutas: instantánea inmutable que viaja por buzones ──
    struct Snapshot {
        std::shared_ptr<const Timeline> tl;
        std::map<SourceId, std::string> paths;
    };
    void publish();                                      // quien llama a setTimeline/setPaths
    void adoptSnapshot();                                // hilo de audio
    std::mutex pubMtx_;                                  // SOLO entre publicadores (nunca el hilo de audio)
    std::shared_ptr<const Timeline> pubTl_;
    std::map<SourceId, std::string> pubPaths_;
    std::atomic<Snapshot*> incoming_{nullptr};           // publicador → audio
    std::atomic<Snapshot*> outgoing_{nullptr};           // audio → publicador (para liberarla allí)
    Snapshot* current_ = nullptr;                        // solo el hilo de audio
    Snapshot* deferred_ = nullptr;                       // solo el hilo de audio (ver adoptSnapshot)

    std::atomic<bool> playing_{false}, available_{false};
    std::atomic<uint64_t> playSeq_{0};
    std::atomic<TimeUs> playFrom_{0}, latency_{60'000};
    uint64_t seenSeq_ = 0;
    TimeUs cursor_ = 0;                                  // solo el hilo de audio
    TimeUs base_ = 0;                                    // inicio del play actual
    int64_t framesSince_ = 0;                            // muestras desde base_ (sin redondeos acumulados)

    // ── reloj maestro: seqlock (escribe el audio, lee el visor) ──
    std::atomic<uint32_t> clockVer_{0};                  // impar = escribiendo
    std::atomic<uint64_t> clockSeq_{0};
    std::atomic<TimeUs> clockPos_{0};
    std::atomic<int64_t> clockStampNs_{0};

    int rate_ = 48000, channels_ = 2;
    bool floatOut_ = true;
    QString device_;
    std::vector<float> block_;
    // Lo que sonó desde el último play (para el registro). Escribe solo el
    // hilo de audio; pause() lo lee.
    std::atomic<double> sumSq_{0}, peak_{0};
    std::atomic<int64_t> statFrames_{0};
    // Medidor de sonoridad (EBU R128) del sonido que está sonando: solo el
    // hilo de audio (se crea en openSink con la frecuencia real del sistema).
    std::unique_ptr<dcore::LoudnessMeter> meter_;
    int64_t lastLoudReportNs_ = 0;
};

} // namespace dcore::studio
