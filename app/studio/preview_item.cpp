#include "preview_item.h"
#include "studio_controller.h"
#include <QElapsedTimer>
#include <QQuickWindow>
#include <QSGImageNode>
#include <algorithm>

namespace dcore::studio {

PreviewItem::PreviewItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    if (auto* c = StudioController::instance())
        connect(c, &StudioController::frameChanged, this, [this] { newFrame_ = true; update(); });
    if (auto* c = StudioController::instance())   // otra proporción del lienzo: otro rectángulo
        connect(c, &StudioController::canvasChanged, this, [this] { updateRect(); update(); });
}

void PreviewItem::geometryChange(const QRectF& n, const QRectF& o) {
    QQuickItem::geometryChange(n, o);
    updateRect();
    update();
}

void PreviewItem::updateRect() {
    auto* c = StudioController::instance();
    const double fw = c ? c->frameWidth() : 16, fh = c ? c->frameHeight() : 9;
    const double s = std::min(width() / fw, height() / fh) * zoom_;
    const QRectF r(width() / 2 - center_.x() * fw * s, height() / 2 - center_.y() * fh * s, fw * s, fh * s);
    if (r != frameRect_) { frameRect_ = r; emit frameRectChanged(); }
}

namespace {
constexpr qreal kMaxZoom = 16.0;
}

void PreviewItem::zoomAt(qreal factor, const QPointF& at) {
    if (frameRect_.width() <= 0 || frameRect_.height() <= 0 || factor <= 0) return;
    const qreal next = std::clamp(zoom_ * factor, 1.0, kMaxZoom);
    if (qFuzzyCompare(next, zoom_)) return;
    // el punto del fotograma bajo `at` tiene que seguir bajo `at`
    const qreal u = (at.x() - frameRect_.x()) / frameRect_.width();
    const qreal v = (at.y() - frameRect_.y()) / frameRect_.height();
    const qreal k = next / zoom_;
    const qreal w = frameRect_.width() * k, h = frameRect_.height() * k;
    const qreal x0 = at.x() - u * w, y0 = at.y() - v * h;
    zoom_ = next;
    center_ = next <= 1.0 + 1e-9 ? QPointF(0.5, 0.5)
                                 : QPointF(std::clamp((width() / 2 - x0) / w, 0.0, 1.0), std::clamp((height() / 2 - y0) / h, 0.0, 1.0));
    updateRect();
    update();
    emit viewChanged();
}

void PreviewItem::panBy(const QPointF& delta) {
    if (zoom_ <= 1.0 || frameRect_.width() <= 0 || frameRect_.height() <= 0) return;
    center_ = QPointF(std::clamp(center_.x() - delta.x() / frameRect_.width(), 0.0, 1.0),
                      std::clamp(center_.y() - delta.y() / frameRect_.height(), 0.0, 1.0));
    updateRect();
    update();
}

void PreviewItem::resetView() {
    if (zoom_ == 1.0 && center_ == QPointF(0.5, 0.5)) return;
    zoom_ = 1.0;
    center_ = {0.5, 0.5};
    updateRect();
    update();
    emit viewChanged();
}

QSGNode* PreviewItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
    auto* c = StudioController::instance();
    auto* node = static_cast<QSGImageNode*>(old);
    if (!c) return node;
    if (!node || newFrame_) {
        const QImage img = c->latestFrame();
        if (img.isNull()) { delete node; return nullptr; }
        if (!node) {
            node = window()->createImageNode();
            node->setOwnsTexture(true);
            node->setFiltering(QSGTexture::Linear);
        }
        QElapsedTimer up; up.start();
        node->setTexture(window()->createTextureFromImage(img));
        if (newFrame_) c->noteShown(up.nsecsElapsed());
        newFrame_ = false;
    }
    node->setRect(frameRect_);
    return node;
}

} // namespace dcore::studio
