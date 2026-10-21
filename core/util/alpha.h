// Manejo del canal alfa de un búfer RGBA de 8 bits.
//
// El compositor trabaja con color PREMULTIPLICADO (así la composición
// ponderada por alfa es correcta sin divisiones), pero los formatos de
// entrega con transparencia (ProRes 4444, PNG, QuickTime) esperan alfa
// RECTA. Estas funciones hacen la conversión en ambos sentidos.
#pragma once

#include <cstdint>
#include <cstddef>

namespace dcore::core {

// Pasa de premultiplicado a recto. `rgba` son `pixels` píxeles RGBA de 8
// bits seguidos. Con alfa 0 el color se conserva (no hay nada que
// deshacer); con alfa 255 el píxel no cambia.
inline void unpremultiplyRGBA(uint8_t* rgba, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i) {
        uint8_t* p = rgba + i * 4;
        const unsigned a = p[3];
        if (a == 255 || a == 0) continue;
        for (int c = 0; c < 3; ++c) {
            const unsigned v = (unsigned(p[c]) * 255u + a / 2) / a;
            p[c] = uint8_t(v > 255 ? 255 : v);
        }
    }
}

// Igual, pero en 16 bits por canal (RGBA64LE): el exportador lo usa cuando
// el lienzo de trabajo es flotante y el video sale a 10 bits.
inline void unpremultiplyRGBA16(uint16_t* rgba, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i) {
        uint16_t* p = rgba + i * 4;
        const unsigned a = p[3];
        if (a == 65535 || a == 0) continue;
        for (int c = 0; c < 3; ++c) {
            const unsigned v = (unsigned(p[c]) * 65535u + a / 2) / a;
            p[c] = uint16_t(v > 65535 ? 65535 : v);
        }
    }
}

// Pasa de recto a premultiplicado (el inverso). Con alfa 0 el color se
// pone a 0 (queda invisible); con alfa 255 no cambia.
inline void premultiplyRGBA(uint8_t* rgba, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i) {
        uint8_t* p = rgba + i * 4;
        const unsigned a = p[3];
        if (a == 255 || a == 0) {
            if (a == 0) p[0] = p[1] = p[2] = 0;
            continue;
        }
        for (int c = 0; c < 3; ++c)
            p[c] = uint8_t((unsigned(p[c]) * a + 127) / 255);
    }
}

} // namespace dcore::core
