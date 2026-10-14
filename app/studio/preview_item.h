// ESCRITORIO · Estudio: elemento QML que muestra el último fotograma del motor,
// ajustado al espacio disponible con su relación de aspecto.
#pragma once
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace dcore::studio {

class PreviewItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QRectF frameRect READ frameRect NOTIFY frameRectChanged)  // zona donde se dibuja la imagen
public:
    explicit PreviewItem(QQuickItem* parent = nullptr);
    QRectF frameRect() const { return frameRect_; }

signals:
    void frameRectChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& n, const QRectF& o) override;

private:
    void updateRect();
    QRectF frameRect_;
    bool newFrame_ = false;
};

} // namespace dcore::studio
