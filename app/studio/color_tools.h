// ESCRITORIO · Estudio: herramientas de color.
//
//   · computeScopes(): forma de onda (luma), desfile RGB, vectorscopio e
//     histograma de un fotograma, más cifras que la IA puede leer (puntos de
//     negro y blanco, recorte, saturación, dominante de color).
//   · loadLut(): una LUT .cube (1D no; 3D de cualquier tamaño) o una imagen
//     Hald 512×512 → la tira de identidad 512×512 que espera shaders/lut.frag.
#pragma once
#include <QImage>
#include <QString>
#include <QVariantMap>
#include <cstdint>
#include <vector>

namespace dcore::studio {

struct Scopes {
    QImage waveform, parade, vectorscope, histogram;   // RGBA, listas para pintar
    QVariantMap stats;
};

// frame: el fotograma del visor (RGBA8 premultiplicado). Submuestrea para ir
// en pocos milisegundos.
Scopes computeScopes(const QImage& frame);

// Tira Hald nivel 8 (512×512 RGBA8) desde .cube o imagen. false + *error si falla.
bool loadLut(const QString& path, std::vector<uint8_t>& hald, QString* error);

} // namespace dcore::studio
