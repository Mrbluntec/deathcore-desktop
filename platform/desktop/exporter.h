// ESCRITORIO: exportar la línea de tiempo a un archivo de video (MP4/MOV).
//
// Tubería en paralelo, cada etapa en su hilo:
//   dibujo (GPU, hilo del motor) → [cola] → color + codificador de video → mux
//   mezclador de audio (núcleo, AudioMixer) → codificador AAC          ↗
// y por debajo, los hilos de precarga de la DecodePipeline leyendo video por
// delante. El hilo del motor solo dibuja: pide un búfer libre con acquire(),
// lee la GPU dentro y lo entrega con submit(); si el codificador va atrasado,
// acquire() espera (contrapresión) y la memoria no crece.
//
// Codificador por hardware cuando existe (VideoToolbox en macOS; NVENC, QSV
// o AMF en Windows, con tamaño mínimo y ensayo previo) y, si no, software:
// Media Foundation / OpenH264 en Windows, libx264/libx265 en desarrollo.
#pragma once
#include "../../core/timeline/timeline.h"
#include "../../core/time/frame_rate.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct AVFrame;   // FFmpeg (libavutil/frame.h): solo se usa por puntero

namespace dcore::desktop {

struct ExportSettings {
    std::string path;                     // .mp4 o .mov
    uint32_t width = 1920, height = 1080; // pares
    double fps = 30;
    bool hevc = false;                    // false = H.264 (máxima compatibilidad)
    // "prores" = ProRes 4444 (MOV, con alfa) · "prores422" = ProRes 422 (MOV, 10 bits)
    // "dnxhr" = Avid DNxHR (MOV) · "qtrle" = QuickTime Animation (MOV, sin pérdida con alfa)
    // "gif" = GIF animado · "png" = secuencia PNG · "exr" = secuencia OpenEXR (con alfa)
    // "wav" = solo audio WAV 24-bit · "mp3" = solo audio MP3 (MPEG-1 Layer III).
    // Vacío = H.264/HEVC según `hevc`.
    std::string format;
    // Los fotogramas llegan en 16 bits por canal (RGBA64LE) y salen a 10 bits:
    // es lo que permite que el video conserve la precisión de una fuente de
    // 10 bits (el espacio de trabajo con margen).
    bool wide = false;
    // HDR: el archivo lleva la señal PQ/HLG (BT.2020) tal cual, sin el
    // pasado de display a SDR. Solo con ProRes y espacio flotante.
    bool hdr = false;
    int transfer = 0;                      // 0 sRGB · 1 PQ · 2 HLG
    int quality = 1;                      // 0 normal · 1 alta · 2 máxima
    bool audio = true;
    // Ducking del proyecto: la música baja cuando hay voz. Se aplica al
    // AudioMixer de la exportación (el mismo del visor) para que el archivo
    // suene igual que lo que se oye.
    bool ducking = false;
    float duckingAmount = 0.6f;
    // Normalización de sonoridad (EBU R128): antes de exportar se mide el
    // programa en un pase previo (solo audio, sin codificar) y se ajusta al
    // objetivo para que la entrega tenga el nivel que pide la plataforma:
    // −14 LUFS (TikTok/YouTube/Instagram), −16 (Spotify/Apple Music),
    // −23 (podcast). El techo de pico impide que al subir el nivel el
    // audio se sature: si no se puede llegar al objetivo, se sube menos.
    bool loudnessNormalize = false;
    float loudnessTarget = -14.f;    // LUFS
    float loudnessCeiling = -1.f;    // dBFS (pico máximo tras la ganancia)
    TimeUs startUs = 0, endUs = 0;        // tramo [inicio, fin) de la línea de tiempo
    // Color de fondo (0x00RRGGBB) sobre el que se compone la transparencia.
    // El compositor entrega RGBA PREMULTIPLICADO y el video no tiene canal
    // alfa: sin componer, sws_scale trataría el RGB premultiplicado como si
    // fuera recto y el video saldría más oscuro que la vista previa. Por
    // defecto es el color del lienzo (#0a0b0f), el mismo que ve el usuario.
    uint32_t background = 0x0a0b0f;
};

// Bits por segundo que se pedirán al codificador para esos ajustes.
int64_t exportBitrate(const ExportSettings& s);

// El codificador MP3 que hay en ESTE FFmpeg ("libmp3lame" o "shine"), o ""
// si no hay ninguno. No se puede dar por hecho: el FFmpeg de macOS se compila
// aquí con LAME, pero el de Windows es un binario precompilado que puede o no
// traerlo. Se pregunta en tiempo de ejecución (y el exportador falla con un
// mensaje claro si no hay ninguno).
std::string mp3EncoderName();

// Codificadores por hardware de Windows (NVENC, QSV, AMF). Tienen tamaño
// mínimo y, antes de usarse, pasan un ensayo con plazo (exporter.cpp): si no
// valen, la exportación cae al siguiente de la lista (Media Foundation,
// OpenH264). VideoToolbox (macOS) no entra aquí: su comportamiento no cambia.
inline constexpr uint32_t kHardwareMinWidth = 256;
inline constexpr uint32_t kHardwareMinHeight = 144;
bool isWindowsHardwareEncoder(const std::string& name);
// ¿Puede ese codificador con ese tamaño? Siempre true si no es hardware de Windows.
bool hardwareEncoderFits(const std::string& name, uint32_t width, uint32_t height);

// Lo que observó el ensayo de un codificador (abrir + unos fotogramas + vaciar).
struct EncoderTrialReport {
    std::string error;        // fallo duro (no abrió, rechazó un fotograma…); "" si ninguno
    int64_t packets = 0;      // paquetes entregados en total
    bool drained = false;     // el vaciado llegó a AVERROR_EOF
};
// Veredicto del ensayo: "" = el codificador vale; si no, el motivo.
std::string judgeEncoderTrial(const EncoderTrialReport& r);

// ── punto de sustitución para las PRUEBAS (nadie lo usa en producción) ──
// Sin ganchos (lo normal), el ensayo es el de FFmpeg con el plazo de
// producción y la codificación vigilada (fotogramas + vaciado en un hilo
// aparte) solo se aplica a NVENC/QSV/AMF.
//  · trial: sustituye el cuerpo del ensayo; corre en el hilo del ensayo y
//    puede bloquearse más allá del plazo (así se ejercita el hilo soltado).
//  · beforeEncode: corre en el hilo vigilado antes de entregar el fotograma
//    `frame` (0, 1, 2…) al codificador; puede bloquearse (un controlador que
//    se cuelga a mitad de la exportación).
//  · beforeFlush: corre en el hilo vigilado, antes del vaciado final.
//  Con beforeEncode o beforeFlush, la codificación vigilada se aplica a
//  CUALQUIER codificador.
// Instalar o quitar los ganchos vacía la caché de ensayos del proceso.
struct HardwareEncoderTestHooks {
    std::function<EncoderTrialReport(const std::string& encoder)> trial;
    std::chrono::milliseconds trialDeadline{0};   // 0 = el de producción
    std::function<void(const std::string& encoder, int64_t frame)> beforeEncode;
    std::chrono::milliseconds encodeStall{0};     // 0 = el de producción
    std::function<void(const std::string& encoder)> beforeFlush;
    std::chrono::milliseconds flushStall{0};      // 0 = el de producción
};
void setHardwareEncoderTestHooks(HardwareEncoderTestHooks hooks);
void clearHardwareEncoderTestHooks();

// Contadores del proceso: ensayos, vaciados y codificaciones a mitad de la
// exportación que no volvieron a tiempo (sus hilos se soltaron) y cuántos
// hilos vigilados siguen vivos ahora mismo.
struct EncoderGuardStats {
    int trialsStuck = 0;
    int flushesStuck = 0;
    int threadsAlive = 0;
    int encodesStuck = 0;
};
EncoderGuardStats encoderGuardStats();

class Exporter {
public:
    using PathLookup = std::function<std::string(SourceId)>;

    Exporter() = default;
    ~Exporter();
    Exporter(const Exporter&) = delete;
    Exporter& operator=(const Exporter&) = delete;

    // Abre el archivo y los codificadores, y arranca los hilos de video y audio.
    bool begin(const ExportSettings& s, std::shared_ptr<const Timeline> tl, PathLookup paths, std::string* error);

    int64_t totalFrames() const { return total_; }
    TimeUs frameTime(int64_t i) const;    // instante de la línea de tiempo del fotograma i

    // Búfer RGBA (w*h*4, premultiplicado) para el siguiente fotograma, en orden.
    // Espera si el codificador lleva demasiados por delante. nullptr = cancelado o error.
    std::vector<uint8_t>* acquire();
    void submit(std::vector<uint8_t>* frame);

    // Cierra: espera a video y audio, vacía los codificadores y escribe el índice.
    bool finish(std::string* error);
    // Aborta y borra el archivo a medias.
    void cancel();

    int64_t encodedFrames() const { return encoded_.load(); }
    TimeUs audioDoneUs() const { return audioUs_.load(); }
    bool audioOnly() const { return audioOnly_; }
    bool failed() const { return failed_.load(); }
    const std::string& videoEncoderName() const { return videoEncName_; }
    const std::string& audioEncoderName() const { return audioEncName_; }
    int64_t bytesWritten() const;

private:
    struct Impl;
    void videoLoop();
    // Codificación vigilada (NVENC/QSV/AMF de Windows, o con un gancho de
    // prueba): el contexto y el fotograma pasan a un estado compartido y
    // send/receive corren en un hilo aparte. Si pasa el plazo SIN PROGRESO
    // (ni un paquete ni un fotograma aceptado) mientras hay trabajo pendiente
    // —a mitad de la exportación o en el vaciado final—, el hilo se suelta
    // (libera él el contexto si vuelve) y la exportación falla con aviso.
    void videoLoopGuarded();
    // Color: el RGBA del dibujo al fotograma del codificador. Devuelve el
    // búfer a la cola libre. false = falló (failed_ ya marcado).
    bool convertFrame(std::vector<uint8_t>* buf, AVFrame* frame);
    // Siguiente fotograma dibujado (espera). nullptr = no hay más: `ended`
    // dice si la entrada terminó (true) o se canceló / falló (false).
    std::vector<uint8_t>* nextReady(bool& ended);
    // Secuencia de PNG / OpenEXR (una imagen por fotograma, sin audio).
    bool beginPngSequence(const ExportSettings& s, std::shared_ptr<const Timeline> tl, PathLookup paths, std::string* error);
    void pngLoop();
    bool beginExrSequence(const ExportSettings& s, std::shared_ptr<const Timeline> tl, PathLookup paths, std::string* error);
    void exrLoop();
    // Exportación de solo audio (WAV 24-bit, sin dibujo GPU).
    bool beginWavAudio(const ExportSettings& s, std::shared_ptr<const Timeline> tl, PathLookup paths, std::string* error);
    // Exportación de solo audio en MP3 (MPEG-1 Layer III, sin dibujo GPU).
    // El codificador se elige por capacidad del FFmpeg (libmp3lame → shine).
    bool beginMp3Audio(const ExportSettings& s, std::shared_ptr<const Timeline> tl, PathLookup paths, std::string* error);
    std::string folder_;          // carpeta de la secuencia de imágenes
    bool audioOnly_ = false;
    void audioLoop();
    // Mide la sonoridad del programa en un pase previo (solo mezcla, sin
    // codificar) y deja la ganancia calculada en loudnessGainDb_.
    void measureLoudness();
    void fail(const std::string& why);
    // Libera todo y, si no se descarta, renombra el temporal al destino.
    // false = el renombrado falló (error_ lo explica).
    bool close(bool removeFile);

    ExportSettings s_;
    FrameRate rate_;                       // s_.fps como racional (29.97 → 30000/1001)
    // El archivo se escribe aparte (archivo.tmp) y se renombra al final: si
    // la aplicación se cae o se cancela a mitad, no queda un archivo
    // truncado CON EL NOMBRE DEL PRODUCTO TERMINADO (que es lo que pasaba:
    // se escribía directamente sobre la ruta final).
    std::string tmpPath_;
    std::shared_ptr<const Timeline> tl_;
    PathLookup paths_;
    Impl* d_ = nullptr;
    int64_t total_ = 0;
    std::string videoEncName_, audioEncName_, error_;
    // Sonoridad: la ganancia que hay que aplicar al audio (dB) y la
    // sonoridad medida del programa antes de normalizar (−∞ si no se midió).
    float loudnessGainDb_ = 0.f;
    double measuredLufs_ = 0.0;

    std::mutex qMtx_;
    std::condition_variable qCv_;
    std::deque<std::vector<uint8_t>*> ready_, free_;
    std::vector<std::unique_ptr<std::vector<uint8_t>>> buffers_;
    bool inputDone_ = false;

    std::mutex muxMtx_;
    std::condition_variable progressCv_;   // el audio no se adelanta más de 2 s al video
    std::atomic<int64_t> encoded_{0};
    std::atomic<TimeUs> audioUs_{0};
    std::atomic<bool> cancel_{false}, failed_{false};
    std::thread videoThread_, audioThread_;
};

} // namespace dcore::desktop
