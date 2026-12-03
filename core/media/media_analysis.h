// ESCRITORIO · Análisis del material: lo que se MIDE de un fichero de
// video, con matemáticas puras (sin GPU y sin plataforma).
//
// La app mide (decodifica muestras, calcula luma y contraste) y el núcleo
// decide: aquí viven los cortes, la puntuación de los planos y el mejor
// momento de cada uno. Así las reglas de auto-edición son las mismas en
// cualquier plataforma y se pueden probar sin decodificar nada.
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

namespace dcore::media {

// Una medida del material en un instante.
struct Sample {
    double t = 0;         // segundos desde el principio del fichero
    double luma = 0;      // 0..1
    double contrast = 0;  // 0..1
    double motion = 0;    // 0..1: cambio con la muestra anterior
};

// Un tramo continuo de material, con su puntuación.
struct Shot {
    double start = 0;
    double end = 0;
    double score = 0;     // 0..1: cuánto vale este tramo
    double bestFrom = 0;  // el mejor momento dentro del tramo
    double bestTo = 0;
};

// Un corte: el instante y lo fuerte que es.
struct Cut {
    double t = 0;        // segundos
    double strength = 0; // 0..1: cuánto salta la imagen
};

// Media de la luminancia: para saber si el material es oscuro o claro.
double averageLuma(const std::vector<Sample>& s);

// Los cortes: un salto de luma mayor que `threshold` entre muestras
// contiguas abre un plano nuevo.
std::vector<double> detectCuts(const std::vector<Sample>& s, double threshold = 0.18);

// Puntúa cada tramo (nitidez menos plano menos movimiento excesivo) y
// marca dentro de él su mejor momento.
std::vector<Shot> scoreShots(const std::vector<Sample>& s, const std::vector<double>& cuts);

// La ventana de `window` segundos con más contraste y menos saturación.
std::pair<double, double> bestMoment(const std::vector<Sample>& s, double from, double to,
                                     double window = 2.0);

// Cortes por CAMBIO de imagen, no solo por salto de brillo: un cambio entre
// muestras contiguas que pasa de `threshold` abre un plano nuevo. La fuerza
// del corte es ese cambio.
std::vector<Cut> detectMotionCuts(const std::vector<Sample>& s, double threshold = 0.10);

// Los instantes de una lista de cortes (para scoreShots, que los pide así).
std::vector<double> cutTimes(const std::vector<Cut>& cuts);

// El movimiento medio del material (0..1): cuánto se mueve de media.
double meanMotion(const std::vector<Sample>& s);

// Cuánto varía el brillo a lo largo del material (0..1): el contraste global.
double lumaSpread(const std::vector<Sample>& s);

// Los planos usando solo el brillo y el cambio de imagen (lo que la app mide
// de verdad): cada plano vale por su variedad menos el movimiento excesivo,
// y dentro de él se marca el momento más quieto y con más variedad.
std::vector<Shot> scoreShotsByMotion(const std::vector<Sample>& s,
                                     const std::vector<double>& cuts);

} // namespace dcore::media
