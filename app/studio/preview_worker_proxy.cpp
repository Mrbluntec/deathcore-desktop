// ESCRITORIO · Sistema de proxies en el motor: qué archivo se lee de cada
// fuente (el original o su proxy) y cuándo se cambia.
//
// La EXPORTACIÓN siempre usa el original: su trabajo lleva SU PROPIA tubería
// de decodificación (fase A2 ✓), abierta contra los originales. Así el visor
// puede seguir leyendo su proxy MIENTRAS la exportación lee el original, a la
// vez ✓ (antes compartían tubería y había que cambiar el archivo de la fuente
// en los límites de la exportación, con el visor congelado mientras tanto ✗).
#include "preview_worker.h"
#include "proxy_manager.h"
#include "app_log.h"

#include <QFileInfo>
#include <QStandardPaths>
#include <QSettings>

namespace dcore::studio {

// ── el modo ────────────────────────────────────────────────────────────
// 0 nunca · 1 automático (según el tamaño del original) · 2 siempre
void PreviewWorker::setProxyMode(int mode) {
    if (mode < 0 || mode > 2) return;
    proxyMode_ = mode;
    ProxyManager::instance()->setMode(mode);
    QSettings().setValue(QStringLiteral("proxyMode"), mode);
    applyProxyPolicy(false);
    AppLog::post(AppLog::Info, QStringLiteral("Medios"), mode == 0
             ? QStringLiteral("Proxies desactivados: se edita con el original")
             : (mode == 2 ? QStringLiteral("Proxies siempre: se edita con la copia ligera")
                          : QStringLiteral("Proxies automáticos: la copia ligera se usa sola si el original es grande")));
    emit proxyModeChanged(mode);
    emit proxyStatusChanged(ProxyManager::instance()->statusText());
}

// Pide el proxy de una fuente recién abierta (si el modo lo pide y el
// original es lo bastante grande como para que compense).
void PreviewWorker::maybeRequestProxy(SourceId id) {
    if (proxyMode_ == 0) return;
    auto it = sources_.find(id);
    if (it == sources_.end() || it->second.kind != QLatin1String("video")) return;
    const desktop::VideoInfo* vi = renderer_ ? renderer_->videoInfo(id) : nullptr;
    const int w = vi ? int(vi->width) : 0, h = vi ? int(vi->height) : 0;
    if (proxyMode_ == 1 && !ProxyManager::deservesProxy(w, h)) return;
    if (!ProxyManager::instance()->cacheDir().isEmpty())
        ProxyManager::instance()->request(int(id), it->second.path);
}

// Un proxy terminó de generarse: si el modo lo permite, la fuente pasa a
// leerlo (el original se queda guardado para la exportación).
void PreviewWorker::onProxyReady(int sourceId, const QString& proxyPath, const QString& originalPath) {
    if (proxyMode_ == 0) return;
    applyProxyPolicy(false);
    emit proxyStatusChanged(ProxyManager::instance()->statusText());
    (void)sourceId; (void)originalPath;
}

// Reaplica la política a todas las fuentes de video: con `originals` = true
// vuelven al original (exportación); si no, usan su proxy si lo hay.
void PreviewWorker::applyProxyPolicy(bool originals) {
    if (!renderer_) return;
    for (auto& [id, src] : sources_) {
        if (src.kind != QLatin1String("video")) continue;
        const QString original = src.path;
        if (original.isEmpty()) continue;
        QString target = original;
        if (!originals) {
            const QString proxy = ProxyManager::instance()->readyPath(original);
            if (!proxy.isEmpty()) target = proxy;
        }
        // ¿Está ya en ese archivo?
        auto cur = proxyPath_.find(id);
        const QString current = cur != proxyPath_.end() ? cur->second : original;
        if (current == target) continue;
        std::string err;
        if (!renderer_->rebindVideoSource(id, target.toStdString(), &err)) {
            AppLog::post(AppLog::Warning, QStringLiteral("Medios"),
                        QStringLiteral("No se pudo abrir %1: %2").arg(QFileInfo(target).fileName(), QString::fromStdString(err)));
            continue;
        }
        if (target == original) proxyPath_.erase(id);
        else proxyPath_[id] = target;
        const desktop::VideoInfo* vi = renderer_->videoInfo(id);
        AppLog::post(AppLog::Info, QStringLiteral("Medios"), target == original
                 ? QStringLiteral("%1: vuelve al original").arg(src.name)
                 : QStringLiteral("%1: usa el proxy (%2×%3)").arg(src.name).arg(vi ? vi->width : 0).arg(vi ? vi->height : 0));
    }
}

} // namespace dcore::studio
