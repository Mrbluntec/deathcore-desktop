#pragma once
// ESCRITORIO · La transcripción de los subtítulos con Vosk (SIN conexión ✓).
//
// Vosk (Apache-2.0 ✓) es un reconocedor de voz que funciona en local: la app
// baja la biblioteca y el modelo del idioma que elija el usuario ✓ (los
// modelos pequeños pesan 40-50 MB ✓) y transcribe el audio de un medio en
// subtítulos con su tiempo ✓. No sale nada a internet: solo se descarga el
// modelo una vez ✓.
//
// La biblioteca se carga con dlopen ✓ (no puede ser una dependencia del
// binario: se baja en el momento ✓). El modelo se extrae del ".zip" con el
// lector de archivos comprimidos de Qt ✓.
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QString>
#include <QTextStream>
#include <QStringList>
#include <QVector>
#include <cstdint>
#include <vector>

namespace dcore::studio {

// Un modelo de idioma ✓: el identificador, el nombre y el archivo que se
// baja (el modelo pequeño de ese idioma ✓).
struct VoskModelInfo {
    QString id;        // "es" ✓
    QString name;      // "Español" ✓
    QString file;      // "vosk-model-small-es-0.42.zip" ✓
};

// Los modelos que se ofrecen ✓ (los pequeños de cada idioma ✓).
QVector<VoskModelInfo> voskModels();

// La biblioteca de Vosk para esta máquina: el ".zip" que hay que bajar ✓.
// Vacío si esta plataforma no la tiene ✗.
QString voskLibraryArchive();

// ¿Está el modelo de ese idioma en la máquina? ✓
bool voskModelReady(const QString& id);

// Un subtítulo transcrito ✓.
struct TranscribedCue {
    double startSec = 0.0;
    double endSec = 0.0;
    QString text;
};

// El motor de transcripción ✓.
class VoskEngine {
public:
    ~VoskEngine();

    // La biblioteca de Vosk, bajada y extraída si no estaba ✓. Si ya está,
    // no hace nada ✓. Devuelve false con el motivo si no se pudo ✓.
    bool ensureLibrary(QString* error);
    bool libraryReady() const { return api_.handle != nullptr; }

    // La carpeta donde vive el modelo ya bajado y extraído ✓ ("" si no está ✓).
    QString modelPath(const QString& id) const;
    // ¿Está el modelo en la máquina? ✓
    bool modelReady(const QString& id) const;

    // Transcribe un PCM de 16 kHz mono ✓. Los subtítulos salen por línea ✓
    // (se corta en la puntuación, en una pausa o al llegar al ancho ✓).
    bool transcribe(const QString& modelId, const std::vector<int16_t>& pcm16k, int maxChars,
                    QVector<TranscribedCue>* cues, QString* error);

private:
    struct Api {
        void* handle = nullptr;
        void* (*model_new)(const char*) = nullptr;
        void (*model_free)(void*) = nullptr;
        void* (*recognizer_new)(void*, float) = nullptr;
        void (*recognizer_free)(void*) = nullptr;
        int (*recognizer_set_words)(void*, int) = nullptr;
        int (*accept_waveform_s)(void*, const short*, int) = nullptr;
        const char* (*result)(void*) = nullptr;
        const char* (*final_result)(void*) = nullptr;
        void (*set_log_level)(int) = nullptr;
    } api_;
};

// Transcribe en un PROCESO APARTE (el motor de voz es una biblioteca
// ajena ✓: si peta, que no tumbe la app ✓). Es lo que llama la app: ella
// escribe el PCM en un archivo y lanza este modo de la propia aplicación ✓.
// Devuelve 0 si todo fue bien ✓; el JSON con los subtítulos sale por la
// salida estándar ✓.
int runVoskTranscribe(const QString& modelId, const QString& pcmPath, int maxChars, QTextStream& out);

// La descarga de la biblioteca y de los modelos ✓ (con su progreso ✓).
class VoskDownloader : public QObject {
    Q_OBJECT
public:
    explicit VoskDownloader(QObject* parent = nullptr);
    // Baja el modelo del idioma (y lo extrae ✓). Si ya está, avisa y listo ✓.
    void fetchModel(const QString& id);
    // Baja la biblioteca de esta máquina (y la extrae ✓).
    void fetchLibrary();

signals:
    void progress(const QString& what, qint64 done, qint64 total);
    void finished(bool ok, const QString& message);

private:
    void download(const QString& url, const QString& destPath, const QString& what);
    void onFinished();
    QString pendingModel_;      // el modelo que se está bajando ✓
    bool pendingIsLibrary_ = false;
    QString pendingZip_;
    QNetworkAccessManager* net_ = nullptr;
    QNetworkReply* reply_ = nullptr;
    QVector<QString> pendingFiles_;   // los archivos a extraer ✓
};

} // namespace dcore::studio
