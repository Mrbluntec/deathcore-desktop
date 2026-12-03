// ESCRITORIO · Percepción: la implementación (lo que el editor puede mostrar).
#include "perception.h"
#include "studio_controller.h"
#include "speech.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QStandardPaths>
#include <QThreadPool>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>

namespace dcore::studio {

Waiter::Waiter(int timeoutMs) {
    timer_.setSingleShot(true);
    QObject::connect(&timer_, &QTimer::timeout, &loop_, &QEventLoop::quit);
    timer_.start(timeoutMs);
}
Waiter::~Waiter() {
    timer_.stop();
    QObject::disconnect(conn_);
}
bool Waiter::exec() {
    loop_.exec();
    return arrived_;
}
bool Worker::run(int timeoutMs, const std::function<QJsonObject()>& work) {
    auto data = std::make_shared<QJsonObject>();
    auto finished = std::make_shared<std::atomic<bool>>(false);
    QThreadPool::globalInstance()->start([data, finished, work] {
        const QJsonObject r = work();
        *data = r;
        finished->store(true);            // publica el resultado (quien lo lea espera aquí)
    });
    Waiter w(timeoutMs);
    QTimer poll;                          // el trabajo no es una señal: se mira de cerca
    poll.setInterval(20);
    QObject::connect(&poll, &QTimer::timeout, [&] {
        if (finished->load()) w.quit();
    });
    poll.start();
    w.exec();
    poll.stop();
    if (!finished->load()) return false;  // se acabo el tiempo: el trabajo sigue, su resultado se tira
    result_ = *data;
    return true;
}
Perception perceiveRange(StudioController& S, const QVariantList& timesUs, int timeoutMs) {
    Perception p;
    if (timesUs.isEmpty()) {
        p.error = QStringLiteral("No hay instantes que mirar.");
        return p;
    }
    QImage sheet;
    QVariantList info;
    const int seq = S.requestFrames(timesUs);
    Waiter w(timeoutMs);
    w.watch(&S, &StudioController::framesGrabbed, [&](int n, const QImage& sh, const QVariantList& in) {
        if (n != seq) return false;
        sheet = sh;
        info = in;
        return true;
    });
    if (!w.exec()) {
        p.error = QStringLiteral("El motor no entregó los fotogramas a tiempo (%1 s).").arg(timeoutMs / 1000);
        return p;
    }
    for (const QVariant& v : info) {
        const QVariantMap m = v.toMap();
        PerceptFrame f;
        f.t = m.value(QStringLiteral("t")).toDouble();
        f.luma = m.value(QStringLiteral("brightness")).toDouble();
        // la primera muestra no tiene con qué compararse: el preview worker la deja vacía
        if (!m.value(QStringLiteral("change")).isNull()) {
            f.motion = m.value(QStringLiteral("change")).toDouble();
            f.hasMotion = true;
        }
        p.frames.push_back(f);
    }
    p.sheet = sheet;
    p.ok = true;
    return p;
}
bool grabViewerFrame(StudioController& S, QImage& out, int timeoutMs) {
    const int seq = S.requestFrame();
    Waiter w(timeoutMs);
    w.watch(&S, &StudioController::frameGrabbed, [&](int n, const QImage& img) {
        if (n != seq) return false;
        out = img;
        return true;
    });
    if (!w.exec()) return false;
    return !out.isNull();
}
QVariantList measureScopes(StudioController& S, const QList<double>& timesS, int timeoutMs) {
    QVariantList out;
    if (timesS.isEmpty()) return out;
    QElapsedTimer clock;
    clock.start();
    const double back = S.position();
    for (double t : timesS) {
        // el tope es para todo el grupo, no para cada medición
        const int left = timeoutMs - int(clock.elapsed());
        if (left < 250) break;
        S.seek(std::max(0.0, t) * 1e6);
        QVariantMap st;
        const int seq = S.requestScopes();
        Waiter w(left);
        w.watch(&S, &StudioController::scopesStats, [&](int n, const QVariantMap& s) {
            if (n != seq) return false;
            st = s;
            return true;
        });
        if (!w.exec()) break;
        st[QStringLiteral("at")] = std::round(t * 100.0) / 100.0;
        out.append(st);
    }
    S.seek(back);                          // el cabezal vuelve a donde estaba
    return out;
}
ClipSpan clipSpan(StudioController& S, int clipId) {
    ClipSpan r;
    const QVariantMap c = S.findClip(clipId).value(QStringLiteral("clip")).toMap();
    if (c.isEmpty()) return r;
    for (const QVariant& m : S.media())
        if (m.toMap().value(QStringLiteral("id")).toInt() == c.value(QStringLiteral("source")).toInt())
            r.path = m.toMap().value(QStringLiteral("path")).toString();
    r.speed = std::max(0.01, c.value(QStringLiteral("speed"), 1.0).toDouble());
    r.start = qint64(c.value(QStringLiteral("start")).toDouble());
    r.dur = qint64(c.value(QStringLiteral("duration")).toDouble());
    r.in = qint64(c.value(QStringLiteral("in")).toDouble());
    r.ok = true;
    return r;
}
QJsonObject listenSpan(const ClipSpan& c, const QString& lang, bool words, QString* err, int* phrases) {
    auto tl = [&](qint64 srcUs) { return std::round((double(c.start) + double(srcUs - c.in) / c.speed) / 1e4) / 100.0; };
    const qint64 srcEnd = c.in + qint64(double(c.dur) * c.speed);
    QString why;
    if (!whisperReady(&why)) {
        // sin whisper: al menos dónde se habla (los cortes por voz)
        const auto sp = detectSpeech(c.path, c.in, srcEnd, 350'000, 80'000, err);
        QJsonArray arr;
        for (const auto& x : sp) arr.append(QJsonArray{tl(x.a), tl(x.b)});
        if (phrases) *phrases = int(arr.size());
        return QJsonObject{{"speech", arr},
                            {"listen_note", QStringLiteral("Sin transcripción (%1): solo los tramos donde se habla.").arg(why)}};
    }
    const auto w = transcribe(c.path, c.in, srcEnd, lang.isEmpty() ? QStringLiteral("auto") : lang, err);
    if (w.empty()) return {};
    const auto ph = groupPhrases(w);
    QJsonArray pa;
    for (const auto& s : ph) pa.append(QJsonObject{{"start", tl(s.a)}, {"end", tl(s.b)}, {"text", s.text}});
    QJsonObject o{{"segments", pa}};
    if (words) {
        QJsonArray wa;
        for (const auto& s : w) wa.append(QJsonArray{tl(s.a), tl(s.b), s.text});
        o["words"] = wa;
    }
    if (phrases) *phrases = int(pa.size());
    return o;
}

// ── La puerta de las rutas ────────────────────────────────────────────────
namespace {
// La "zona del proyecto": las carpetas donde la app puede leer y escribir sin
// pisar nada de la persona. La de exportacion (la que se usa al exportar),
// la de capturas y la del propio proyecto (el .dcproj y sus cosas).
QStringList projectZones() {
    QStringList out;
    auto* S = StudioController::instance();
    if (!S) return out;
    const QString exp = S->defaultExportFolder();
    if (!exp.isEmpty()) out << exp;
    QString shots = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (shots.isEmpty()) shots = QDir::homePath();
    out << QDir(shots).filePath(QStringLiteral("Deathcore Studio"));
    const QString proj = S->projectPath();
    if (!proj.isEmpty()) out << QFileInfo(proj).absolutePath();
    return out;
}
// ¿La ruta está dentro de esa carpeta?
bool insideDir(const QString& path, const QString& dir) {
    if (path.isEmpty() || dir.isEmpty()) return false;
    const QString d = QFileInfo(dir).absoluteFilePath();
    if (d.isEmpty()) return false;
    const QString p = QFileInfo(path).absoluteFilePath();
    return p == d || p.startsWith(d + QLatin1Char('/'));
}
} // namespace

// ¿La persona ya importó este archivo al proyecto (biblioteca de medios)?
bool pathInMediaLibrary(const QString& path) {
    if (path.isEmpty()) return false;
    auto* S = StudioController::instance();
    if (!S) return false;
    const QString abs = QFileInfo(path).absoluteFilePath();
    for (const QVariant& mv : S->media()) {
        const QString p = mv.toMap().value(QStringLiteral("path")).toString();
        if (!p.isEmpty() && QFileInfo(p).absoluteFilePath() == abs) return true;
    }
    return false;
}

// ¿Se puede escribir aquí? (la zona del proyecto)
bool pathIsWritableArea(const QString& path) {
    if (path.isEmpty()) return false;
    for (const QString& z : projectZones())
        if (insideDir(path, z)) return true;
    return false;
}

// ¿Esta orden lee un archivo de una ruta que da quien llama?
bool commandReadsFile(const Command& cmd) {
    if (cmd.fileAccess()) return true;   // el registro lo declara
    if (!cmd.mutating()) return false;   // exportar o capturar: escribe
    // Una orden que cambia el proyecto con una ruta (importar un subtitulo,
    // un Lottie) lee del disco: su contenido entra en el proyecto.
    for (const auto& p : cmd.params)
        if (p.name == QLatin1String("path")) return true;
    return false;
}

// La puerta de lectura. Un archivo se puede leer si la persona ya lo importó
// al proyecto (biblioteca de medios) o si está en la zona del proyecto. Lo
// demás queda fuera: un cliente podría leer cualquier archivo del disco y
// mandar su contenido a un modelo remoto.
PathVerdict checkReadPath(const QString& path) {
    if (path.isEmpty()) return {};              // la orden usa su valor por defecto
    if (pathInMediaLibrary(path)) return {};
    if (pathIsWritableArea(path)) return {};
    return {false, QStringLiteral("El archivo «%1» no está en la biblioteca del proyecto. "
                                  "Pídele a la persona que lo importe, o usa add_media con el id de un medio ya importado.")
                .arg(QFileInfo(path).fileName())};
}

// La puerta de escritura.
PathVerdict checkWritePath(const QString& path) {
    if (path.isEmpty()) return {};              // la orden usa su valor por defecto
    if (pathIsWritableArea(path)) return {};
    const QStringList zones = projectZones();
    return {false, QStringLiteral("La ruta «%1» está fuera de la zona del proyecto. "
                                  "Solo se puede escribir en la carpeta de exportación (%2) o en la del proyecto.")
                    .arg(path, zones.isEmpty() ? QStringLiteral("la de exportación") : zones.first())};
}

// La puerta completa: qué hace la orden con la ruta que pide, y si puede.
PathVerdict checkCommandPath(const Command& cmd, const QVariantMap& args) {
    QString path;
    bool takesPath = false;
    for (const auto& p : cmd.params) {
        if (p.name != QLatin1String("path")) continue;
        takesPath = true;
        path = args.value(QStringLiteral("path")).toString().trimmed();
        break;
    }
    if (!takesPath || path.isEmpty()) return {};   // sin ruta, o con la suya
    // Una orden que no cambia el proyecto y recibe una ruta escribe (exportar,
    // capturar). Las demás la leen (importar un archivo, cargar una LUT).
    if (!cmd.mutating()) return checkWritePath(path);
    return checkReadPath(path);
}
} // namespace dcore::studio
