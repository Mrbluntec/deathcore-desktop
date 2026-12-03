#pragma once
// NÚCLEO · El sistema de partículas: la SIMULACIÓN, sin GPU.
//
// POR QUÉ ESTA PIEZA EXISTE (fase 6 · partículas, primera rebanada):
//   Un sistema de partículas "de verdad" integra estado fotograma a
//   fotograma, y eso rompe dos invariantes del proyecto: el núcleo no
//   puede llevar estado mutable oculto (deshacer, COW) y el render debe
//   poder pedir CUALQUIER instante (scrub, export, precomposiciones) sin
//   orden. La salida es la misma que la del Timewarp: la simulación es una
//   FUNCIÓN PURA del instante. simulate(t) entrega el estado exacto de las
//   partículas vivas en t — scrub a t=4.2s y el estado es el mismo que si
//   se hubiera reproducido hasta ahí. Sin motor de física: balística
//   cerrada (velocidad, gravedad, rozamiento) + turbulencia como
//   DESPLAZAMIENTO por ruido de octavas (no como fuerza integrada).
//
//   La parte de GPU (sprites instanciados) vive en render/effects/particles.cpp:
//   el núcleo no sabe qué es Vulkan, y esta matemática se prueba en
//   cualquier máquina, con o sin GPU.
//
// DETERMINISMO:
//   · el azar es hash entero (splitmix64): sin RNG con estado, sin libm en
//     la generación de números;
//   · sin/cos/exp solo para la balística y la dirección (libm del build:
//     mismo binario → mismos bits; las pruebas usan tolerancias);
//   · mismo (t, parámetros) → mismo vector, siempre.
//
// UNIDADES: píxeles del lienzo, Y hacia ABAJO (espacio de pantalla). El
// emisor se da en normalizado (0..1) para que los preajustes escalen con el
// lienzo; simulate() lo multiplica por el tamaño pasado en los parámetros.

#include <cstdint>
#include <cstddef>

namespace dcore {
namespace particles {

// Parámetros del emisor. Los grados son horarios desde el ESTE (0 = derecha,
// 90 = abajo: espacio de pantalla, Y hacia abajo — coherente con el resto
// del dibujo). Todo lo que el efecto expone como Property<float> entra aquí
// ya evaluado en t.
struct Params {
    float rate = 60.f;          // partículas por segundo
    float life = 1.5f;          // vida media, segundos
    float lifeVar = 0.4f;       // variación de vida relativa (0 = todas iguales)
    float speed = 220.f;        // velocidad inicial, px/s
    float speedVar = 0.5f;      // variación relativa
    float angle = -90.f;        // dirección media, grados (-90 = hacia ARRIBA)
    float spread = 25.f;        // cono, grados (± la mitad a cada lado)
    float gravity = 120.f;      // px/s² hacia abajo (0 = sin gravedad)
    float drag = 0.8f;          // rozamiento exponencial, 1/s (0 = sin rozamiento)
    float jitter = 4.f;         // dispersión del punto de emisión, px
    float size = 14.f;          // tamaño base del sprite, px
    float sizeVar = 0.5f;       // variación relativa
    float turbulence = 30.f;    // amplitud del desplazamiento, px (0 = off)
    float turbulenceScale = 1.f;// escala espacial del ruido (más = remolinos chicos)
    float width = 1920.f;       // lienzo (solo para pasar el emisor a px)
    float height = 1080.f;
    float emitX = 0.5f;         // emisor, normalizado 0..1
    float emitY = 0.5f;
    uint32_t maxCount = 2000;   // tope de partículas vivas (rendimiento)
    uint32_t seed = 1;          // semilla: dos emisores con la misma semilla
                                // y los mismos parámetros son idénticos
};

// Una partícula viva, lista para el SSBO (12 floats = 48 B, múltiplo de
// 16 B para std140). age01 va de 0 (recién nacida) a 1 (por morir): el
// shader la usa para el fundido y el encogimiento.
struct Particle {
    float x, y;       // posición, px del lienzo
    float vx, vy;     // velocidad AHORA, px/s (con gravedad y drag ya aplicados)
    float age01;      // 0..1 dentro de su vida
    float size;       // tamaño del sprite, px
    float rot;        // giro del sprite, radianes
    float spin;       // giro por edad, radianes (rot = rot0 + spin*age01... no:
                      // rot ya viene integrado en t — el shader no integra)
    float seedF;      // hash de la partícula en [0,1) (tono/brillo por sprite)
    float birthX;     // posición de nacimiento en X, px del lienzo (para herencia de color)
    float birthY;     // posición de nacimiento en Y, px del lienzo
    float pad2;
};

// El estado vivo en el instante t (segundos desde el arranque del clip —
// el efecto decide qué reloj pasar; el núcleo no lo sabe). Escribe hasta
// `cap` partículas en `out` y devuelve cuántas escribió.
//
// NOTA sobre el ritmo animable: la rejilla de nacimientos usa el rate
// evaluado en t para TODA la historia (no se puede reconstruir el rate
// pasado dentro de una función pura). Animar el ritmo re-emuestrea la
// historia entera, no solo el presente — está documentado en el efecto.
size_t simulate(const Params& p, double t, Particle* out, size_t cap);

// Cuántas partículas vivas habría en t (sin escribirlas). Sirve para el
// tope del buffer de GPU antes de simular.
size_t countAlive(const Params& p, double t);

} // namespace particles
} // namespace dcore
