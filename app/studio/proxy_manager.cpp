// ESCRITORIO · Política del sistema de proxies (ver proxy_manager.h). El
// generador puro vive en platform/desktop/proxy_generator.h.
#include "proxy_manager.h"
#include "../../platform/desktop/proxy_generator.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace dcore::studio {

ProxyManager::ProxyManager(QObject* parent) : QObject(parent) {
    thread_ = std::thread([this] { workerLoop(); });
}

ProxyManager::~ProxyManager() {
    {
        std::lock_guard lk(mtx_);
        stopping_ = true;
        queue_.clear();
    }
    work_.notify_all();
    if (thread_.joinable()) thread_.join();
}

ProxyManager* ProxyManager::instance() {
    static ProxyManager* m = new ProxyManager;   // vive hasta que acaba el proceso
    return m;
}

void ProxyManager::setMode(int mode) {
    {
        std::lock_guard lk(mtx_);
        if (mode_ == mode) return;
        mode_ = mode;
    }
    Q_EMIT statusChanged();
}

void ProxyManager::setCacheDir(const QString& dir) {
    {
        std::lock_guard lk(mtx_);
        cacheDir_ = dir;
    }
    if (!dir.isEmpty()) QDir().mkpath(dir);
}

bool ProxyManager::deservesProxy(int width, int height) {
    const int major = std::max(width, height);
    // 720p y 1080p se decodifican por hardware en < 1 ms y mantener el original
    // evita perder nitidez al reencuadrar (p. ej. 16:9 dentro de 9:16).
    // Solo se crea proxy automático para clips mayores a 1080p (2.7K / 4K / 6K).
    return major > 1920;
}

QString ProxyManager::keyFor(const QString& originalPath) {
    const QFileInfo fi(originalPath);
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData("v2_hd_proxy");   // invalida proxies viejos de 1/4 (320x180)
    h.addData(fi.absoluteFilePath().toUtf8());
    h.addData(QByteArray::number(fi.size()));
    h.addData(QByteArray::number(fi.lastModified().toSecsSinceEpoch()));
    return QString::fromLatin1(h.result().toHex().left(16));
}

QString ProxyManager::targetFor(const QString& originalPath, const QString& cacheDir) {
    return cacheDir + QStringLiteral("/proxy_%1.mp4").arg(keyFor(originalPath));
}

void ProxyManager::request(int sourceId, const QString& originalPath) {
    if (originalPath.isEmpty()) return;
    QString target;
    {
        // unique_lock y no lock_guard: la señal se emite SIN el cerrojo (el
        // que la escucha puede volver a llamar ✗ y se quedaría esperando ✗).
        std::unique_lock lk(mtx_);
        if (mode_ == int(Mode::Off) || cacheDir_.isEmpty()) return;
        bySource_[sourceId] = originalPath;
        if (ready_.count(originalPath)) return;          // ya está
        if (pending_.count(originalPath)) return;        // ya está en cola
        target = targetFor(originalPath, cacheDir_);
        // Ya en disco de otra sesión: se adopta sin regenerar.
        if (QFileInfo::exists(target)) {
            ready_[originalPath] = target;
            ++readyCount_;
            lk.unlock();
            Q_EMIT proxyReady(sourceId, target, originalPath);
            Q_EMIT statusChanged();
            return;
        }
        pending_[originalPath] = target;
        queue_.push_back(Job{sourceId, originalPath, target});
    }
    work_.notify_one();
    Q_EMIT statusChanged();
}

void ProxyManager::forget(int sourceId) {
    std::lock_guard lk(mtx_);
    bySource_.erase(sourceId);
}

QString ProxyManager::readyPath(const QString& originalPath) const {
    std::lock_guard lk(mtx_);
    auto it = ready_.find(originalPath);
    return it == ready_.end() ? QString() : it->second;
}

bool ProxyManager::hasProxy(const QString& originalPath) const {
    std::lock_guard lk(mtx_);
    return ready_.count(originalPath) > 0;
}

QString ProxyManager::statusText() const {
    std::lock_guard lk(mtx_);
    if (mode_ == int(Mode::Off)) return QString();
    const int pending = int(pending_.size());
    if (!readyCount_ && !pending) return QString();
    if (pending && readyCount_) return tr("%1 proxies · %2 generándose").arg(readyCount_).arg(pending);
    if (pending) return tr("%1 generándose").arg(pending);
    return tr("%1 proxies").arg(readyCount_);
}

void ProxyManager::enforceBudget(qint64 maxBytes) {
    if (cacheDir_.isEmpty()) return;
    QDir dir(cacheDir_);
    const QFileInfoList files = dir.entryInfoList(QDir::Files, QDir::Time);
    qint64 total = 0;
    for (const QFileInfo& f : files) total += f.size();
    for (const QFileInfo& f : files) {
        if (total <= maxBytes) break;
        if (!QFile::remove(f.absoluteFilePath())) continue;
        total -= f.size();
        std::lock_guard lk(mtx_);
        for (auto it = ready_.begin(); it != ready_.end();) {
            if (it->second == f.absoluteFilePath()) {
                if (readyCount_ > 0) --readyCount_;
                it = ready_.erase(it);
            } else ++it;
        }
    }
}

void ProxyManager::workerLoop() {
    for (;;) {
        Job job;
        {
            std::unique_lock lk(mtx_);
            work_.wait(lk, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty()) return;
            if (queue_.empty()) continue;
            job = queue_.front();
            queue_.pop_front();
        }
        std::string err;
        const bool ok = desktop::generateVideoProxy(job.original.toStdString(), job.target.toStdString(),
                                                    &stopping_, &err);
        {
            std::lock_guard lk(mtx_);
            pending_.erase(job.original);
            if (ok) {
                ready_[job.original] = job.target;
                ++readyCount_;
            }
        }
        if (ok) Q_EMIT proxyReady(job.sourceId, job.target, job.original);
        else Q_EMIT proxyFailed(job.sourceId, job.original, QString::fromStdString(err));
        Q_EMIT statusChanged();
    }
}

} // namespace dcore::studio
