#pragma once
// ESCRITORIO · Renderizador de modelos 3D (.obj / .glb / primitivas) con
// Z-buffer, texturas PBR, iluminación de estudio de 3 puntos y canal alfa real.
#include "../../core/graphics/mesh3d.h"
#include "../../core/timeline/clip.h"
#include <QColor>
#include <QImage>
#include <QString>
#include <QVariantMap>
#include <cstdint>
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
};

// Carga y prepara un modelo 3D (desde archivo .obj/.glb o "primitive:<tipo>").
std::shared_ptr<const PreparedModel3D> loadPreparedModel3D(const QString& source, QString* error = nullptr);

// Renderiza el modelo 3D en un búfer RGBA8 premultiplicado (W * H * 4) con canal alfa limpio.
bool renderModel3DFrame(const PreparedModel3D& model, const Model3DStyle& style,
                        double tSec, uint32_t W, uint32_t H, uint8_t* dst);

} // namespace dcore::studio
