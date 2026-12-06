#pragma once
// ESCRITORIO · Renderizador de modelos 3D (.obj / .glb / primitivas) con
// Z-buffer, texturas PBR, iluminación de estudio de 3 puntos y canal alfa real.
#include "../../core/graphics/mesh3d.h"
#include "../../core/graphics/scene3d.h"
#include "../../core/timeline/clip.h"
#include "../../core/timeline/timeline.h"
#include <QColor>
#include <QImage>
#include <QString>
#include <QVariantMap>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace dcore::studio {

struct Model3DStyle {
    QString source;                         // ruta .obj/.glb o "primitive:cube|sphere|torus|cylinder|cone|pyramid"
    double rotX = 12.0;                     // grados
    double rotY = -25.0;
    double rotZ = 0.0;
    double spinSpeed = 0.0;                 // grados/seg (giro continuo en Y)
    double scale = 1.0;                     // escala del modelo en la cámara 3D
    double fov = 38.0;                      // ángulo de cámara en grados
    double lightAzimuth = 40.0;             // ángulo horizontal de luz clave
    double lightElevation = 42.0;           // altura de luz clave
    double lightIntensity = 1.35;           // intensidad luz clave
    double rimIntensity = 0.45;             // contraluz Fresnel
    double metallic = -1.0;                 // < 0 = usa el del material del archivo; 0..1 = sobreescribe
    double roughness = -1.0;                // < 0 = usa el del material del archivo; 0..1 = sobreescribe
    QColor tint = Qt::white;                // tinte / color base
    bool wireframe = false;                 // modo alambre

    QVariantMap toMap() const;
    static Model3DStyle fromMap(const QVariantMap& m, const Model3DStyle& base);
    static Model3DStyle fromMap(const QVariantMap& m) { return fromMap(m, Model3DStyle{}); }
    std::string toClipString() const;
    static bool fromClip(const dcore::Clip& c, Model3DStyle* out);
};

struct PreparedModel3D {
    dcore::Mesh3D mesh;
    std::vector<QImage> textures;           // RGBA8888 por material (puede ser nulo si sin textura)
    QString displayName;
    std::shared_ptr<const dcore::PreparedMeshAsset> asset;  // activo puro cacheado para GPU / núcleo
};

// Carga y prepara un modelo 3D (desde archivo .obj/.glb o "primitive:<tipo>").
std::shared_ptr<const PreparedModel3D> loadPreparedModel3D(const QString& source, QString* error = nullptr);

// Renderiza el modelo 3D en un búfer RGBA8 premultiplicado (W * H * 4) con canal alfa limpio.
bool renderModel3DFrame(const PreparedModel3D& model, const Model3DStyle& style,
                        double tSec, uint32_t W, uint32_t H, uint8_t* dst);

// Motor 3D Unificado Real (estilo After Effects Advanced 3D):
// Renderiza el modelo 3D del clip `targetClipId` dentro de la escena 3D compartida
// del timeline `tl` en el instante `evalT`, usando:
//  - Cámara 3D activa de After Effects (activeCamera3D: posición, POI, orientación, FOV)
//  - Todas las Luces 3D activas (Multi-Luz RGB: Puntual, Foco/Spot, Direccional, Ambiente)
//  - Transformaciones 3D reales en mundo (worldModelMatrix3D: volumen 3D real, nunca plano)
//  - Z-buffer compartido entre todos los modelos 3D activos (intersección real por píxel)
//  - Mapa de sombras proyectadas (Shadow Map + PCF 3×3) entre objetos 3D
bool renderUnifiedModel3DFrame(
    const dcore::Timeline& tl,
    dcore::ClipId targetClipId,
    dcore::TimeUs evalT,
    uint32_t W, uint32_t H,
    const std::function<std::shared_ptr<const PreparedModel3D>(const QString&)>& modelLoader,
    uint8_t* dst);

} // namespace dcore::studio
