// ESCRITORIO · Comportamientos (como los "behaviors" de Apple Motion o el
// wiggle()/loopOut() de After Effects, pero sin escribir código): generan
// movimiento al dibujar, sin hornear keyframes. Se apilan sobre el valor de
// la propiedad (con o sin claves) y se ajustan con dos números: Intensidad y
// Velocidad. Son DATOS del clip: deshacer, duplicar y guardar los llevan solos.
//
// Módulo cerrado sobre sí mismo:
//   · Un clip sin comportamientos se dibuja EXACTAMENTE igual que antes (el
//     camino de evaluación ni siquiera entra aquí).
//   · Cada tipo vive en un registro: añadir uno nuevo no toca Clip, ni el
//     guardado, ni el dibujo. Un tipo desconocido (proyecto de una versión
//     más nueva) se conserva al guardar y simplemente no mueve nada.
//   · Todo es determinista (ruido con semilla): la vista previa y la
//     exportación dan el mismo fotograma.
#pragma once
#include "../time/time.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dcore {

struct Behavior {
    std::string type;              // "oscillate", "wiggle", "pulse", "ramp", "drift", "spring", "flicker"…
    std::string target;            // "pos_x", "pos_y", "scale", "rotation", "opacity"
    float amount = 1.f;            // intensidad: 1 = un movimiento claro pero sobrio (ver unidades en behavior.cpp)
    float speed = 1.f;             // veces por segundo (o factor de velocidad, según el tipo)
    uint32_t seed = 1;             // para los aleatorios
    TimeUs from = 0, to = 0;       // ventana relativa al inicio del clip; to <= from = hasta el final
    bool enabled = true;
    std::string expr;              // solo type == "expression": código (lo evalúa el gancho de la plataforma)
};

// Un tipo de comportamiento: cuánto se SUMA al valor en el instante tl
// (segundos desde el inicio de su ventana; span = largo de la ventana en s).
// `unit` ya viene escalado a la propiedad (px de NDC, grados, %, …).
struct BehaviorType {
    const char* id;
    const char* name;              // nombre visible (español)
    const char* hint;              // una línea de ayuda (también la lee la IA)
    const char* defaultTarget;
    float defaultSpeed;
    float (*delta)(const Behavior& b, double tl, double span, float unit);
};

// Registro (los tipos de fábrica se registran solos al primer uso).
const std::vector<BehaviorType>& behaviorTypes();
const BehaviorType* findBehaviorType(std::string_view id);
void registerBehaviorType(const BehaviorType& t);      // para módulos externos
const std::vector<std::string_view>& behaviorTargets();

// Valor de `target` con la pila aplicada. tLocal = t − inicio del clip.
// Para "scale" devuelve el FACTOR a multiplicar (1 = sin cambio).
float applyBehaviors(const std::vector<Behavior>& stack, std::string_view target,
                     float base, TimeUs tLocal, TimeUs clipDuration);
bool hasBehaviorOn(const std::vector<Behavior>& stack, std::string_view target);

// Expresiones: la plataforma instala quién evalúa el código. Recibe el valor
// ya calculado (claves + comportamientos) en unidades internas y devuelve el
// nuevo en *out; false = no tocar. tl/span en segundos (como los demás tipos).
// Debe ser determinista (vista previa = exportación).
using ExpressionHook = bool (*)(const Behavior& b, std::string_view target, double tl, double span, float value, float* out);
void setExpressionHook(ExpressionHook hook);

} // namespace dcore
