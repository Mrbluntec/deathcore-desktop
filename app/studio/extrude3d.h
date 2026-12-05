#pragma once
// ESCRITORIO · Extrusión 2D → 3D para Letras 3D, Formas vectoriales 3D (incluidos
// trazados de Pluma Bézier) y Logos/Gráficos PNG con transparencia.
#include "model3d_render.h"
#include <QPainterPath>
#include <QColor>
#include <QString>
#include <memory>

namespace dcore::studio {

// Extruye un QPainterPath arbitrario (con múltiples islas y huecos, ej. letras O/A/B/R
// o formas complejas) a un PreparedModel3D centrado y normalizado con tapas trianguladas
// y paredes laterales.
std::shared_ptr<PreparedModel3D> extrudePainterPathToModel3D(
    const QPainterPath& path,
    float depth,
    const QColor& frontColor,
    const QColor& sideColor,
    const QString& displayName,
    const QImage& frontTexture = QImage());

// Carga fuentes sintéticas "text3d:{json}", "shape3d:{json}" o "image3d:{json}".
std::shared_ptr<PreparedModel3D> loadExtrudedModel3D(const QString& source, QString* error = nullptr);

} // namespace dcore::studio
