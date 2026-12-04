// ESCRITORIO · Elementos de Shader procedurales (generadores animados en tiempo real).
// Cada preset se evalúa como una capa independiente (compatible con modos de fusión,
// transformación 2D/3D, máscaras y efectos GPU como Deep Glow o Saber) y se guarda
// en el proyecto mediante c->text.bitmapPath = "shader:<id>".
#pragma once
#include <QString>
#include <cstdint>

namespace dcore::studio {

QString shaderElementName(const QString& id);
bool isShaderClipString(const std::string& bitmapPath, QString* outId = nullptr);

// Rellena un fotograma RGBA8 premultiplicado (W * H * 4 bytes) para el preset
// en el instante `tSec` (segundos desde el inicio del clip).
bool renderShaderElement(const QString& id, double tSec, uint32_t W, uint32_t H, uint8_t* dst);

} // namespace dcore::studio
