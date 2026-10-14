#include "preview_item.h"
#include "studio_controller.h"
#include <QElapsedTimer>
#include <QQuickWindow>
#include <QSGImageNode>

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
    const double s = std::min(width() / fw, height() / fh);
    const QRectF r((width() - fw * s) / 2, (height() - fh * s) / 2, fw * s, fh * s);
    if (r != frameRect_) { frameRect_ = r; emit frameRectChanged(); }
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
