// ESCRITORIO · Estudio: expresiones al estilo After Effects.
//
// Una expresión es un comportamiento más (Behavior type "expression") con su
// código JavaScript. El núcleo llama al gancho que instala installExpressions()
// y aquí se evalúa con QJSEngine (uno por hilo: el motor dibuja en su hilo).
//
// En el código:
//   value  → el valor actual de la propiedad (claves + comportamientos), en
//            unidades de la interfaz: posición en px desde el centro, giro en
//            grados, escala y opacidad en % (escala: 100 = la que ya tiene).
//   time   → segundos desde el inicio del clip; dur → duración (s).
//   wiggle(frec, amp) · linear(t, t0, t1, v0, v1) · ease(…) · easeIn · easeOut
//   clamp(v, a, b) · random(a, b) (fijo por clip) · noise(x) · Math.*
//   loopOut() se acepta y devuelve value (las claves ya se repiten con «bucle»).
// La última línea es el resultado (como en After Effects).
#pragma once
#include <QString>

namespace dcore::studio {

void installExpressions();                 // registra el tipo y el gancho (una vez)
void setExpressionCanvas(int w, int h);    // para convertir px ↔ unidades del lienzo
// Vacío si el código compila; si no, el error en español.
QString checkExpression(const QString& code);

} // namespace dcore::studio
