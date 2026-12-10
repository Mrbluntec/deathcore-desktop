// NÚCLEO · Igualar el color de un plano al de otro (Color Match).
//
// Función pura sobre estadísticas del fotograma: sin GPU, sin plataforma, sin
// Qt. Entran los niveles por canal de DOS planos (el que se corrige y el de
// referencia) y salen los valores de las ruedas de color (lift / gamma / gain
// + saturación) que llevan el primero al segundo.
//
// La matemática es la INVERSA exacta de `shaders/color_wheels.frag`:
//     out = (gain · (c + lift · (1 − c)))^gam,   con
//     lift = (rueda.rgb + rueda.y) · 0.25
//     gain = 1 + (rueda.rgb + rueda.y) · 0.5
//     gam  = 2^(−(rueda.rgb + rueda.y) · 0.8)
// Cualquier cambio en ese shader exige cambiar `wheelsTransfer` aquí (la
// prueba `dcore_color_match_tests` recorre el camino de ida y vuelta).
//
// Se igualan tres puntos por canal —sombras (p5), medios (p50) y luces (p95)—:
// los percentiles sobreviven a cualquier curva monótona, así que son la
// huella estable del color de un plano (la media no lo es: un cielo recortado
// la arrastra).
#pragma once

namespace dcore::media {

// Niveles de un canal, 0..1 (display, sin premultiplicar).
struct ChannelLevels {
    double low = 0.0;    // percentil 5
    double mid = 0.5;    // percentil 50
    double high = 1.0;   // percentil 95
};

struct ColorStats {
    ChannelLevels ch[3];        // R, G, B
    double saturation = 0.0;    // saturación media (la de `read_scopes`)
    bool valid = false;         // false si no se pudo medir
};

// Una rueda tal como la guarda el efecto `color_wheels`.
struct WheelValues {
    double r = 0.0, g = 0.0, b = 0.0, y = 0.0;
};

struct ColorMatch {
    WheelValues lift, gamma, gain;
    double saturation = 1.0;    // 1 = neutra
    bool valid = false;         // false si faltan estadísticas
    // true si algún canal del plano a corregir era demasiado plano para
    // corregirlo con garantías (se deja intacto en lugar de inventar).
    bool flatChannel = false;
};

// Los valores de las ruedas que llevan `target` hacia `reference`.
// strength 0..1: 0 = no toca nada, 1 = iguala los tres puntos.
ColorMatch matchColor(const ColorStats& target, const ColorStats& reference, double strength);

// Lo que hace el shader con un canal (0 = R, 1 = G, 2 = B) de valor `c` (0..1),
// SIN la saturación. Es la prueba de que la inversión es correcta.
double wheelsTransfer(const ColorMatch& m, int channel, double c);

// Segunda pasada, ya con las ruedas aplicadas: la saturación que falta para
// llegar a la meta. `original` = saturación del plano antes de corregir,
// `afterWheels` = la medida con las ruedas puestas, `reference` = la del plano
// de referencia. Devuelve el valor del efecto (0..2).
double saturationAfterWheels(double original, double afterWheels, double reference, double strength);

} // namespace dcore::media
