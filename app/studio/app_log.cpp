#include "app_log.h"
#include "../../platform/shim/android/log.h"
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <cstring>
#include <string>

extern "C" {
#include <libavutil/log.h>
}

namespace dcore::studio {

static AppLog* g_log = nullptr;
static QtMessageHandler g_prevQt = nullptr;

AppLog* AppLog::instance() { return g_log; }
AppLog::AppLog(QObject* parent) : QAbstractListModel(parent) {}

// ── fuentes ───────────────────────────────────────────────────────────
// Qt y QML. Se encadena al manejador anterior para que la terminal siga
// mostrando lo mismo que antes.
static void qtHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
    AppLog::Level lv = AppLog::Info;
    switch (type) {
    case QtDebugMsg: lv = AppLog::Debug; break;
    case QtInfoMsg: lv = AppLog::Info; break;
    case QtWarningMsg: lv = AppLog::Warning; break;
    case QtCriticalMsg: case QtFatalMsg: lv = AppLog::Error; break;
    }
    QString cat = QStringLiteral("Qt");
    if (ctx.category && std::strcmp(ctx.category, "default") != 0) {
        cat = QString::fromLatin1(ctx.category);
        if (cat == QLatin1String("qml") || cat == QLatin1String("js")) cat = QStringLiteral("QML");
    }
    AppLog::post(lv, cat, msg.trimmed());
    if (g_prevQt) g_prevQt(type, ctx, msg);
}

// Motor: el sustituto de <android/log.h> llama aquí además de escribir en stderr.
static void engineHook(int prio, const char* tag, const char* msg) {
    const AppLog::Level lv = prio >= ANDROID_LOG_ERROR ? AppLog::Error
                           : prio == ANDROID_LOG_WARN ? AppLog::Warning
                           : prio == ANDROID_LOG_INFO ? AppLog::Info : AppLog::Debug;
    const QString t = QString::fromUtf8(tag);
    AppLog::post(lv, t == QLatin1String("DeathCore") || t.isEmpty() ? QStringLiteral("Motor") : t, QString::fromUtf8(msg));
}

// FFmpeg: solo avisos y errores. Sus mensajes pueden llegar en trozos; se
// juntan por hilo hasta el salto de línea.
static void ffmpegHook(void* avcl, int level, const char* fmt, va_list vl) {
    if (level > AV_LOG_WARNING) return;
    thread_local std::string line;
    thread_local int prefix = 1;
    char buf[1024];
    av_log_format_line2(avcl, level, fmt, vl, buf, sizeof buf, &prefix);
    line += buf;
    if (line.empty() || line.back() != '\n') return;
    line.pop_back();
    const QString text = QString::fromUtf8(line.data(), int(line.size())).trimmed();
    // Avisos inofensivos de metadatos (etiquetas de usuario de cámaras y
    // editores): van como depuración, no ensucian el registro.
    static const char* benign[] = {"UDTA parsing failed", "Ignoring attempt to set invalid timebase", "st: 0 edit list", "Unknown cover type"};
    bool quiet = false;
    for (const char* b : benign) if (text.contains(QLatin1String(b))) quiet = true;
    AppLog::post(quiet ? AppLog::Debug : (level <= AV_LOG_ERROR ? AppLog::Error : AppLog::Warning), QStringLiteral("FFmpeg"), text);
    line.clear();
}

void AppLog::install() {
    if (g_log) return;
    // Sin padre a propósito: vive hasta el final del proceso, porque Qt aún
    // registra mensajes mientras destruye la aplicación.
    g_log = new AppLog;
    g_log->openFile();
    g_prevQt = qInstallMessageHandler(qtHandler);
    dcoreLogHook() = engineHook;
    av_log_set_level(AV_LOG_WARNING);
    av_log_set_callback(ffmpegHook);
}

// Un archivo por sesión; el de la sesión anterior se conserva al lado.
// macOS: ~/Library/Logs/Deathcore Studio (lo abre Consola.app).
void AppLog::openFile() {
#if defined(Q_OS_MACOS)
    const QString dir = QDir::homePath() + QStringLiteral("/Library/Logs/") + QCoreApplication::applicationName();
#else
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/logs");
#endif
    QDir().mkpath(dir);
    filePath_ = dir + QStringLiteral("/studio.log");
    const QString prev = dir + QStringLiteral("/studio.anterior.log");
    QFile::remove(prev);
    QFile::rename(filePath_, prev);
    file_.setFileName(filePath_);
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) filePath_.clear();
}

void AppLog::post(Level level, const QString& category, const QString& text) {
    AppLog* self = g_log;
    if (!self) return;
    bool schedule = false;
    {
        QMutexLocker lock(&self->mtx_);
        Entry e{self->nextSeq_++, QDateTime::currentMSecsSinceEpoch(), level, category, text};
        if (self->file_.isOpen()) {
            self->file_.write(format(e, true).toUtf8());
            self->file_.write("\n");
            self->file_.flush();           // si la app se cae, el archivo ya lo tiene
        }
        schedule = self->pending_.empty();
        self->pending_.push_back(std::move(e));
    }
    if (schedule) QMetaObject::invokeMethod(self, [self] { self->flush(); }, Qt::QueuedConnection);
}

QString AppLog::format(const Entry& e, bool withDate) {
    static const char* const kTag[] = {"DEBUG", "INFO ", "AVISO", "ERROR"};
    const QDateTime t = QDateTime::fromMSecsSinceEpoch(e.ms);
    return QStringLiteral("%1 %2 %3: %4")
        .arg(t.toString(withDate ? QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz") : QStringLiteral("HH:mm:ss.zzz")),
             QLatin1String(kTag[int(e.level)]), e.category, e.text);
}

// ── modelo ────────────────────────────────────────────────────────────
void AppLog::flush() {
    std::vector<Entry> batch;
    { QMutexLocker lock(&mtx_); batch.swap(pending_); }
    if (batch.empty()) return;
    for (Entry& e : batch) {
        if (e.level == Warning) { ++warnings_; ++unseen_; }
        else if (e.level == Error) { ++errors_; ++unseen_; }
        if (all_.empty()) firstSeq_ = e.seq;
        const bool show = passes(e);
        all_.push_back(std::move(e));
        if (show) {
            const int row = int(visible_.size());
            beginInsertRows({}, row, row);
            visible_.push_back(all_.back().seq);
            endInsertRows();
        }
    }
    // Tope de memoria: se descartan las más antiguas (el archivo las conserva).
    while (all_.size() > kMaxEntries) {
        const qint64 seq = all_.front().seq;
        if (!visible_.empty() && visible_.front() == seq) {
            beginRemoveRows({}, 0, 0);
            visible_.pop_front();
            endRemoveRows();
        }
        all_.pop_front();
        ++firstSeq_;
    }
    emit countsChanged();
}

bool AppLog::passes(const Entry& e) const {
    if (int(e.level) < minLevel_) return false;
    if (filter_.isEmpty()) return true;
    return e.text.contains(filter_, Qt::CaseInsensitive) || e.category.contains(filter_, Qt::CaseInsensitive);
}

void AppLog::rebuild() {
    beginResetModel();
    visible_.clear();
    for (const Entry& e : all_) if (passes(e)) visible_.push_back(e.seq);
    endResetModel();
    emit countsChanged();
}

void AppLog::setMinLevel(int level) {
    level = std::clamp(level, int(Debug), int(Error));
    if (level == minLevel_) return;
    minLevel_ = level;
    rebuild();
    emit filterChanged();
}

void AppLog::setFilter(const QString& f) {
    if (f == filter_) return;
    filter_ = f;
    rebuild();
    emit filterChanged();
}

int AppLog::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(visible_.size()); }

QVariant AppLog::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= int(visible_.size())) return {};
    const Entry& e = entry(visible_[size_t(index.row())]);
    switch (role) {
    case TimeRole: return QDateTime::fromMSecsSinceEpoch(e.ms).toString(QStringLiteral("HH:mm:ss.zzz"));
    case LevelRole: return int(e.level);
    case CategoryRole: return e.category;
    case MessageRole: case Qt::DisplayRole: return e.text;
    case SeqRole: return e.seq;
    default: return {};
    }
}

QHash<int, QByteArray> AppLog::roleNames() const {
    return {{TimeRole, "time"}, {LevelRole, "level"}, {CategoryRole, "category"}, {MessageRole, "message"}, {SeqRole, "seq"}};
}

void AppLog::clear() {
    beginResetModel();
    all_.clear();
    visible_.clear();
    endResetModel();
    warnings_ = errors_ = unseen_ = 0;
    emit countsChanged();
}

void AppLog::markSeen() { if (unseen_) { unseen_ = 0; emit countsChanged(); } }

QString AppLog::lineAt(int row) const {
    if (row < 0 || row >= int(visible_.size())) return {};
    return format(entry(visible_[size_t(row)]), false);
}

void AppLog::copyRow(int row) const {
    if (auto* cb = QGuiApplication::clipboard(); cb && row >= 0) cb->setText(lineAt(row));
}

void AppLog::copyVisible() const {
    QStringList lines;
    lines.reserve(int(visible_.size()));
    for (qint64 s : visible_) lines << format(entry(s), true);
    if (auto* cb = QGuiApplication::clipboard()) cb->setText(lines.join(QLatin1Char('\n')));
}

void AppLog::revealFile() const {
    if (filePath_.isEmpty()) return;
#if defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), filePath_});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(filePath_).absolutePath()));
#endif
}

} // namespace dcore::studio
