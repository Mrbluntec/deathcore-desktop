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
    // Zoom del visor (1 = el fotograma entero cabe; la lupa lo sube hasta 16).
    // Todo lo que se coloca sobre el fotograma (manijas, guías, tablero) sale de
    // frameRect, así que sigue al zoom sin saber que existe.
    Q_PROPERTY(qreal viewZoom READ viewZoom NOTIFY viewChanged)
public:
    explicit PreviewItem(QQuickItem* parent = nullptr);
    QRectF frameRect() const { return frameRect_; }
    qreal viewZoom() const { return zoom_; }

    // Multiplica el zoom por `factor` dejando FIJO el punto `at` (coordenadas del item).
    Q_INVOKABLE void zoomAt(qreal factor, const QPointF& at);
    // Desplaza el encuadre `delta` píxeles del item (arrastrar con la lupa).
    Q_INVOKABLE void panBy(const QPointF& delta);
    Q_INVOKABLE void resetView();

signals:
    void frameRectChanged();
    void viewChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& n, const QRectF& o) override;

private:
    void updateRect();
    QRectF frameRect_;
    qreal zoom_ = 1.0;
    QPointF center_{0.5, 0.5};   // punto del fotograma (0..1) que cae en el centro del item
    bool newFrame_ = false;
};

} // namespace dcore::studio
