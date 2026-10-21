#pragma once
// ESCRITORIO · Curvas compartidas entre el motor y la interfaz.
//
// La interfaz (QML) necesita evaluar las mismas curvas que el motor para que
// las miniaturas y las gráficas digan exactamente lo que va a salir. Antes
// esas fórmulas estaban COPIADAS en QML (Project.qml, CurvesEditor.qml,
// AnimationPanel.qml, LettersPanel.qml): si el motor cambiaba una curva, la
// vista previa seguía mostrando la antigua, en silencio.
//
// Aquí vive la versión única: el motor la usa y la interfaz la pide por QML.
#include "../timeline/property.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace dcore {

// Curva de color de After Effects sobre una lista de puntos (x, y) con x en
// 0..1: interpolación Catmull-Rom. Es la que usa el efecto «curvas» para
// hornear su LUT, y la que dibuja el editor de curvas.
inline float evalCurve(const std::vector<std::pair<float, float>>& pts, float x) {
    const int count = int(pts.size());
    x = std::clamp(x, 0.f, 1.f);
    if (count < 2) return x;
    for (int i = 0; i < count - 1; i++) {
        const float xi = pts[i].first, xi1 = pts[i + 1].first;
        if (x <= xi1 || i == count - 2) {
            const float span = xi1 - xi;
            const float t = span > 1e-5f ? (x - xi) / span : 0.f;
            const float p0 = pts[std::max(i - 1, 0)].second;
            const float p1 = pts[i].second;
            const float p2 = pts[i + 1].second;
            const float p3 = pts[std::min(i + 2, count - 1)].second;
            const float t2 = t * t, t3 = t2 * t;
            return 0.5f * ((2.f * p1) + (-p0 + p2) * t +
                   (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * t2 +
                   (-p0 + 3.f * p1 - 3.f * p2 + p3) * t3);
        }
    }
    return x;
}

} // namespace dcore
