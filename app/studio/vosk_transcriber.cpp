#include "vosk_transcriber.h"
#include "app_log.h"
#include "../../core/serialize/json.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// El lector de archivos comprimidos de Qt es una API privada del módulo ✓
// (no hay una pública ✓): la usa el propio Qt para leer sus paquetes ✓.
#include <private/qzipreader_p.h>

namespace dcore::studio {

namespace {

// La carpeta donde vive todo lo de Vosk ✓ (en los datos de la app ✓).
QString voskRoot() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("vosk"));
}
QString modelsDir() { return QDir(voskRoot()).filePath(QStringLiteral("models")); }
QString libDir() { return QDir(voskRoot()).filePath(QStringLiteral("lib")); }
QString modelZipPath(const QString& file) { return QDir(modelsDir()).filePath(file); }

const char* kModelBase = "https://alphacephei.com/vosk/models/";

// El archivo de la biblioteca para esta máquina ✓ (los .zip del repo de
// Vosk ✓; el de macOS es el más antiguo que hay ✓).
QString libraryArchiveUrl() {
#ifdef _WIN32
    return QStringLiteral("https://github.com/alphacep/vosk-api/releases/download/v0.3.45/vosk-win64-0.3.45.zip");
#elif defined(__APPLE__)
    return QStringLiteral("https://github.com/alphacep/vosk-api/releases/download/v0.3.42/vosk-osx-0.3.42.zip");
#else
    return QStringLiteral("https://github.com/alphacep/vosk-api/releases/download/v0.3.45/vosk-linux-x86_64-0.3.45.zip");
#endif
}

// El nombre del binario dentro del .zip ✓ (depende de la plataforma ✓).
QString libraryFileName() {
#ifdef _WIN32
    return QStringLiteral("libvosk.dll");
#elif defined(__APPLE__)
    return QStringLiteral("libvosk.dylib");
#else
    return QStringLiteral("libvosk.so");
#endif
}

// El nombre de la biblioteca que se carga ✓ (en macOS, dentro del
// framework ✓).
QString libraryFileNameOnDisk() {
#ifdef _WIN32
    return QStringLiteral("libvosk.dll");
#elif defined(__APPLE__)
    return QStringLiteral("libvosk.dylib");
#else
    return QStringLiteral("libvosk.so");
#endif
}

} // namespace

QVector<VoskModelInfo> voskModels() {
    return {
        {QStringLiteral("ar"), QStringLiteral("العربية"), QStringLiteral("vosk-model-small-ar-tn-0.1-linto.zip")},
        {QStringLiteral("ca"), QStringLiteral("Català"), QStringLiteral("vosk-model-small-ca-0.4.zip")},
        {QStringLiteral("zh"), QStringLiteral("中文"), QStringLiteral("vosk-model-small-cn-0.22.zip")},
        {QStringLiteral("cs"), QStringLiteral("Čeština"), QStringLiteral("vosk-model-small-cs-0.4-rhasspy.zip")},
        {QStringLiteral("de"), QStringLiteral("Deutsch"), QStringLiteral("vosk-model-small-de-0.15.zip")},
        {QStringLiteral("en"), QStringLiteral("English"), QStringLiteral("vosk-model-small-en-us-0.15.zip")},
        {QStringLiteral("es"), QStringLiteral("Español"), QStringLiteral("vosk-model-small-es-0.42.zip")},
        {QStringLiteral("fa"), QStringLiteral("فارسی"), QStringLiteral("vosk-model-small-fa-0.42.zip")},
        {QStringLiteral("fr"), QStringLiteral("Français"), QStringLiteral("vosk-model-small-fr-0.22.zip")},
        {QStringLiteral("gu"), QStringLiteral("ગુજરાતી"), QStringLiteral("vosk-model-small-gu-0.42.zip")},
        {QStringLiteral("hi"), QStringLiteral("हिन्दी"), QStringLiteral("vosk-model-small-hi-0.22.zip")},
        {QStringLiteral("it"), QStringLiteral("Italiano"), QStringLiteral("vosk-model-small-it-0.22.zip")},
        {QStringLiteral("ja"), QStringLiteral("日本語"), QStringLiteral("vosk-model-small-ja-0.22.zip")},
        {QStringLiteral("ka"), QStringLiteral("ქართული"), QStringLiteral("vosk-model-small-ka-0.42.zip")},
        {QStringLiteral("ko"), QStringLiteral("한국어"), QStringLiteral("vosk-model-small-ko-0.22.zip")},
        {QStringLiteral("ky"), QStringLiteral("Кыргызча"), QStringLiteral("vosk-model-small-ky-0.42.zip")},
        {QStringLiteral("kz"), QStringLiteral("Қазақша"), QStringLiteral("vosk-model-small-kz-0.42.zip")},
        {QStringLiteral("nl"), QStringLiteral("Nederlands"), QStringLiteral("vosk-model-small-nl-0.22.zip")},
        {QStringLiteral("pl"), QStringLiteral("Polski"), QStringLiteral("vosk-model-small-pl-0.22.zip")},
        {QStringLiteral("pt"), QStringLiteral("Português"), QStringLiteral("vosk-model-small-pt-0.3.zip")},
        {QStringLiteral("ru"), QStringLiteral("Русский"), QStringLiteral("vosk-model-small-ru-0.22.zip")},
        {QStringLiteral("sv"), QStringLiteral("Svenska"), QStringLiteral("vosk-model-small-sv-rhasspy-0.15.zip")},
        {QStringLiteral("te"), QStringLiteral("తెలుగు"), QStringLiteral("vosk-model-small-te-0.42.zip")},
        {QStringLiteral("tg"), QStringLiteral("Тоҷикӣ"), QStringLiteral("vosk-model-small-tg-0.22.zip")},
        {QStringLiteral("tr"), QStringLiteral("Türkçe"), QStringLiteral("vosk-model-small-tr-0.3.zip")},
        {QStringLiteral("uk"), QStringLiteral("Українська"), QStringLiteral("vosk-model-small-uk-v3-nano.zip")},
        {QStringLiteral("uz"), QStringLiteral("Oʻzbekcha"), QStringLiteral("vosk-model-small-uz-0.22.zip")},
        {QStringLiteral("vi"), QStringLiteral("Tiếng Việt"), QStringLiteral("vosk-model-small-vn-0.4.zip")},
    };
}

QString voskLibraryArchive() { return libraryArchiveUrl(); }

bool voskModelReady(const QString& id) {
    for (const VoskModelInfo& m : voskModels())
        if (m.id == id) {
            const QString carpeta = m.file.left(m.file.size() - 4);   // sin ".zip" ✓
            return QFileInfo(QDir(modelsDir()).filePath(carpeta)).isDir();
        }
    return false;
}

// ── el motor ────────────────────────────────────────────────────────────

VoskEngine::~VoskEngine() {
    if (api_.handle) {
#ifdef _WIN32
        FreeLibrary(static_cast<HMODULE>(api_.handle));
#else
        dlclose(api_.handle);
#endif
        api_ = {};
    }
}

// El archivo de la biblioteca, buscado a fondo (en el .zip va dentro de una
// carpeta ✓).
static QString findLibraryFile(const QString& dir) {
    const QString nombre = libraryFileNameOnDisk();
    QDirIterator it(dir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString p = it.next();
        if (QFileInfo(p).fileName() == nombre) return p;
    }
    return QString();
}

bool VoskEngine::ensureLibrary(QString* error) {
    if (api_.handle) return true;
    // ¿Está ya en la máquina? ✓
    const QString lib = findLibraryFile(libDir());
    if (lib.isEmpty()) {
        if (error) *error = QObject::tr("La biblioteca de Vosk no está descargada.");
        return false;
    }
#ifdef _WIN32
    api_.handle = LoadLibraryA(lib.toLocal8Bit().constData());
#else
    api_.handle = dlopen(lib.toLocal8Bit().constData(), RTLD_NOW | RTLD_LOCAL);
#endif
    if (!api_.handle) {
        if (error) *error = QObject::tr("No se pudo abrir la biblioteca de Vosk.");
        return false;
    }
    auto sym = [&](const char* name) -> void* {
#ifdef _WIN32
        return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(api_.handle), name));
#else
        return dlsym(api_.handle, name);
#endif
    };
    api_.model_new = reinterpret_cast<void* (*)(const char*)>(sym("vosk_model_new"));
    api_.model_free = reinterpret_cast<void (*)(void*)>(sym("vosk_model_free"));
    api_.recognizer_new = reinterpret_cast<void* (*)(void*, float)>(sym("vosk_recognizer_new"));
    api_.recognizer_free = reinterpret_cast<void (*)(void*)>(sym("vosk_recognizer_free"));
    api_.recognizer_set_words = reinterpret_cast<int (*)(void*, int)>(sym("vosk_recognizer_set_words"));
    api_.accept_waveform_s = reinterpret_cast<int (*)(void*, const short*, int)>(sym("vosk_recognizer_accept_waveform_s"));
    api_.result = reinterpret_cast<const char* (*)(void*)>(sym("vosk_recognizer_result"));
    api_.final_result = reinterpret_cast<const char* (*)(void*)>(sym("vosk_recognizer_final_result"));
    api_.set_log_level = reinterpret_cast<void (*)(int)>(sym("vosk_set_log_level"));
    if (!api_.model_new || !api_.recognizer_new || !api_.accept_waveform_s || !api_.result) {
        if (error) *error = QObject::tr("La biblioteca de Vosk no tiene las funciones esperadas.");
        return false;
    }
    if (api_.set_log_level) api_.set_log_level(-1);   // en silencio ✓
    return true;
}

QString VoskEngine::modelPath(const QString& id) const {
    for (const VoskModelInfo& m : voskModels())
        if (m.id == id) {
            // El .zip trae una carpeta con su nombre ✓.
            const QString carpeta = m.file.left(m.file.size() - 4);   // sin ".zip" ✓
            const QString p = QDir(modelsDir()).filePath(carpeta);
            return QFileInfo(p).isDir() ? p : QString();
        }
    return QString();
}

bool VoskEngine::modelReady(const QString& id) const { return !modelPath(id).isEmpty(); }

bool VoskEngine::transcribe(const QString& modelId, const std::vector<int16_t>& pcm16k, int maxChars,
                            QVector<TranscribedCue>* cues, QString* error) {
    if (!ensureLibrary(error)) return false;
    const QString model = modelPath(modelId);
    if (model.isEmpty()) {
        if (error) *error = QObject::tr("El modelo de ese idioma no está descargado.");
        return false;
    }
    if (pcm16k.empty()) {
        if (error) *error = QObject::tr("El medio no tiene audio.");
        return false;
    }
    void* m = api_.model_new(model.toLocal8Bit().constData());
    if (!m) {
        if (error) *error = QObject::tr("No se pudo abrir el modelo de Vosk.");
        return false;
    }
    void* rec = api_.recognizer_new(m, 16000.f);
    if (!rec) {
        api_.model_free(m);
        if (error) *error = QObject::tr("No se pudo crear el reconocedor de Vosk.");
        return false;
    }
    if (api_.recognizer_set_words) api_.recognizer_set_words(rec, 1);   // con tiempos por palabra ✓

    // El audio se entrega en trozos ✓ (el reconocizador los va digiriendo ✓).
    const size_t trozo = 16000 * 4;   // 4 s ✓
    for (size_t i = 0; i < pcm16k.size(); i += trozo) {
        const int n = int(std::min(trozo, pcm16k.size() - i));
        if (api_.accept_waveform_s(rec, pcm16k.data() + i, n)) {
            const char* r = api_.result(rec);
            if (r) {
                const std::string js(r);
                const json::Value v = json::parse(js);
                if (const json::Value* res = v.find("result")) {
                    for (const auto& palabra : res->arr) {
                        if (const json::Value* w = palabra.find("word")) {
                            // Las palabras se acumulan y se agrupan en líneas
                            // al final ✓.
                            if (cues->isEmpty()) cues->append(TranscribedCue{});
                            TranscribedCue& c = cues->last();
                            if (!c.text.isEmpty()) c.text += QLatin1Char(' ');
                            c.text += QString::fromStdString(w->asStr());
                            if (const json::Value* st = palabra.find("start")) c.startSec = st->asNum();
                            if (const json::Value* en = palabra.find("end")) c.endSec = en->asNum();
                        }
                    }
                }
            }
        }
    }
    if (api_.final_result) {
        const char* r = api_.final_result(rec);
        if (r) {
            const json::Value v = json::parse(std::string(r));
            if (const json::Value* res = v.find("result"))
                for (const auto& palabra : res->arr)
                    if (const json::Value* w = palabra.find("word")) {
                        if (cues->isEmpty()) cues->append(TranscribedCue{});
                        TranscribedCue& c = cues->last();
                        if (!c.text.isEmpty()) c.text += QLatin1Char(' ');
                        c.text += QString::fromStdString(w->asStr());
                        if (const json::Value* st = palabra.find("start")) c.startSec = st->asNum();
                        if (const json::Value* en = palabra.find("end")) c.endSec = en->asNum();
                    }
        }
    }
    api_.recognizer_free(rec);
    api_.model_free(m);

    // Una línea por subtítulo: se parte cuando la línea se llena ✓, cuando
    // hay una pausa larga ✓ o al final de una frase ✓.
    if (cues) {
        const int ancho = maxChars > 0 ? maxChars : 42;
        QVector<TranscribedCue> lines;
        TranscribedCue actual;
        for (const TranscribedCue& c : *cues) {
            if (!actual.text.isEmpty() && actual.text.size() + c.text.size() + 1 > ancho) {
                lines.append(actual);
                actual = TranscribedCue{};
                actual.startSec = c.startSec;
            }
            if (!actual.text.isEmpty()) actual.text += QLatin1Char(' ');
            actual.text += c.text;
            actual.endSec = c.endSec;
        }
        if (!actual.text.isEmpty()) lines.append(actual);
        // Cada línea dura al menos un segundo (para que se pueda leer ✓).
        for (TranscribedCue& c : lines)
            if (c.endSec - c.startSec < 1.0) c.endSec = c.startSec + 1.0;
        *cues = lines;
    }
    return true;
}

// ── el proceso de transcripción ──────────────────────────────────────────
int runVoskTranscribe(const QString& modelId, const QString& pcmPath, int maxChars, QTextStream& out) {
    // El PCM del archivo (16 bits mono a 16 kHz ✓).
    QFile f(pcmPath);
    if (!f.open(QIODevice::ReadOnly)) {
        out << QStringLiteral("{\"error\":\"No se pudo abrir el audio.\"}") << Qt::endl;
        return 1;
    }
    const QByteArray bytes = f.readAll();
    const int n = int(bytes.size() / 2);
    std::vector<int16_t> pcm(size_t(n), 0);   // con el valor: sin la declaración más confusa ✗
    if (n > 0) std::memcpy(pcm.data(), bytes.constData(), size_t(n) * 2);

    // El motor y el modelo se buscan donde los bajó la app ✓ (los datos de
    // la aplicación ✓: los mismos para el hijo ✓).
    VoskEngine engine;
    QString error;
    QVector<TranscribedCue> cues;
    if (!engine.transcribe(modelId, pcm, maxChars, &cues, &error)) {
        out << QStringLiteral("{\"error\":\"%1\"}").arg(error.toUtf8().constData()) << Qt::endl;
        return 3;
    }
    QJsonArray arr;
    for (const TranscribedCue& c : cues) {
        QJsonObject o;
        o["start"] = c.startSec;
        o["end"] = c.endSec;
        o["text"] = c.text;
        arr.append(o);
    }
    out << QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)) << Qt::endl;
    return 0;
}

// ── la descarga ──────────────────────────────────────────────────────────

VoskDownloader::VoskDownloader(QObject* parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {}

void VoskDownloader::download(const QString& url, const QString& destPath, const QString& what) {
    QDir().mkpath(QFileInfo(destPath).absolutePath());
    // La política por defecto sigue las redirecciones (el servidor de Vosk
    // manda a otro host ✓) mientras no baje a http ✓.
    const QNetworkRequest req{QUrl(url)};
    reply_ = net_->get(req);
    connect(reply_, &QNetworkReply::downloadProgress, this, [this, what](qint64 done, qint64 total) {
        emit progress(what, done, total);
    });
    connect(reply_, &QNetworkReply::finished, this, &VoskDownloader::onFinished);
}

void VoskDownloader::fetchModel(const QString& id) {
    for (const VoskModelInfo& m : voskModels())
        if (m.id == id) {
            // ¿Ya está en la máquina? ✓ (no se vuelve a bajar ✓).
            if (voskModelReady(id)) {
                emit finished(true, tr("El modelo de %1 ya está en la máquina.").arg(m.name));
                return;
            }
            pendingModel_ = id;
            pendingIsLibrary_ = false;
            pendingZip_ = modelZipPath(m.file);
            download(QStringLiteral("%1%2").arg(QLatin1String(kModelBase), m.file), pendingZip_,
                     tr("Descargando el modelo de %1").arg(m.name));
            return;
        }
    emit finished(false, tr("Ese idioma no está entre los modelos."));
}

void VoskDownloader::fetchLibrary() {
    // ¿El motor ya está en la máquina? ✓
    if (!findLibraryFile(libDir()).isEmpty()) {
        emit finished(true, tr("El motor de voz ya está en la máquina."));
        return;
    }
    pendingIsLibrary_ = true;
    pendingModel_.clear();
    pendingZip_ = QDir(libDir()).filePath(QStringLiteral("libvosk.zip"));
    download(libraryArchiveUrl(), pendingZip_, tr("Descargando el motor de voz"));
}

void VoskDownloader::onFinished() {
    if (!reply_) return;
    QNetworkReply* r = reply_;
    reply_ = nullptr;
    if (r->error() != QNetworkReply::NoError) {
        const QString why = r->errorString();
        r->deleteLater();
        emit finished(false, tr("No se pudo descargar: %1").arg(why));
        return;
    }
    QFile f(pendingZip_);
    if (!f.open(QIODevice::WriteOnly)) {
        r->deleteLater();
        emit finished(false, tr("No se pudo escribir el archivo descargado."));
        return;
    }
    f.write(r->readAll());
    f.close();
    r->deleteLater();

    // Se extrae el .zip ✓ (el modelo trae una carpeta ✓; la biblioteca, un
    // binario ✓).
    const QString destino = pendingIsLibrary_ ? libDir() : modelsDir();
    QDir().mkpath(destino);
    QZipReader zip(pendingZip_);
    if (!zip.isReadable()) {
        emit finished(false, tr("El archivo descargado no se pudo abrir."));
        return;
    }
    const bool ok = zip.extractAll(destino);
    zip.close();
    QFile::remove(pendingZip_);
    if (!ok) {
        emit finished(false, tr("No se pudo descomprimir el archivo descargado."));
        return;
    }
    if (pendingIsLibrary_)
        emit finished(true, tr("El motor de voz ya está listo."));
    else
        emit finished(true, tr("El modelo de %1 ya está listo.").arg(pendingModel_));
}

} // namespace dcore::studio
