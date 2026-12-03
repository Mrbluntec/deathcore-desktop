// ESCRITORIO · Auto-edición determinista: editar el material con reglas.
//
// Aquí no hay modelo ninguno. Hay reglas medibles sobre el material y sobre
// la línea de tiempo: quitar los repetidos, recortar cada plano a su mejor
// momento, poner cada corte en el beat de la música y cerrar los huecos.
// Como todo se decide con medidas, el resultado es el mismo cada vez que se
// ejecuta sobre el mismo proyecto, y la persona puede entender POR QUÉ se
// propone cada cambio: cada acción lleva su motivo.
//
// LA MEDIDA Y LA DETERMINACIÓN. El plan es una función pura de (la línea de
// tiempo, los planos medidos y los beats): dos llamadas con lo mismo dan lo
// mismo. Lo que entra en «los planos medidos» son las miniaturas que ya están
// en caché, así que el plan depende de QUÉ FUENTES ESTÁN MEDIDAS ENTERAS — y
// eso lo dice la orden que lo pide, fuente por fuente. Las reglas que no
// dependen del material (repetidos, huecos, beat) no dependen de la caché.
//
// LA MECÁNICA. El recorte del motor propaga: al acortar un clip por la COLA,
// los clips posteriores se desplazan, y al desplazarse una pista, las demás la
// siguen (sincronía — `Timeline::rippleLinkedTracks`, a la que se LLAMA, no a la
// que se copia). Por eso el plan se calcula acción a acción —cada una sobre el
// estado que deja la anterior— y no de una vez: si no, los objetivos de las
// acciones siguientes quedarían anticuados y el plan que se anuncia no sería
// el que sale.
#pragma once
#include "../timeline/timeline.h"
#include "media_analysis.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace dcore::media {

// Lo que el planificador propone. Las acciones se aplican en orden y cada
// una es un gesto: un paso de deshacer.
struct EditAction {
    enum class Kind {
        Trim,       // acortar el clip a un tramo mejor
        Remove,     // quitar el clip (un repetido, un plano débil)
        CloseGap,   // cerrar el hueco que deja lo anterior
        SnapToBeat, // mover el corte al beat más cercano
        KeepOrder,  // no tocar: se usa para explicar que no se cambió
    };
    Kind kind = Kind::KeepOrder;
    uint32_t clipId = 0; // el clip afectado
    double from = 0;     // nuevo inicio, en segundos de la línea de tiempo
    double to = 0;       // nuevo final, en segundos de la línea de tiempo
    double at = 0;       // el instante del beat (para SnapToBeat)
    double score = 0;    // la medida que sostiene la decisión
    std::string reason;  // por qué, en una frase (la ve la persona y el agente)
};

// El resultado de planificar: las acciones y lo que no se pudo hacer.
struct EditPlan {
    std::vector<EditAction> actions;
    std::vector<std::string> warnings;
    double removedSeconds = 0; // cuánto se quita
    bool empty() const { return actions.empty(); }
};

// El alcance de una regla: qué pistas entran y qué clip se deja en paz.
//
// La música es la REFERENCIA: marca el beat, así que no se toca (si se
// moviera, los cortes se quedarían sin beat). El resto de lo que suena (las
// tomas de voz) sí se puede limpiar: quitar una toma mala, cerrar un hueco.
struct RuleScope {
    bool video = true;
    bool audio = false;
    uint32_t skipClipId = 0; // la música: la referencia, no se toca
};

// Los repetidos: el mismo tramo del mismo fichero dos veces en la línea de
// tiempo. Se conserva la primera aparición (la más temprana en la línea de
// tiempo) y se quita la siguiente.
//
// `toleranceUs` es la margen con la que dos entradas al mismo punto de la
// fuente se consideran el mismo tramo (medio segundo por defecto).
std::vector<EditAction> planDedupe(const Timeline& tl, double toleranceUs = 500'000, const RuleScope& scope = {});

// Los planos débiles: los tramos cuya puntuación está por debajo del umbral
// y que se pueden quitar sin perder el sentido.
//
// Los `shots` van en el TIEMPO DE LA LÍNEA DE TIEMPO (la app convierte los
// del fichero). De cada clip se toma el plano que más se solapa con él; si
// ese plano vale menos que `minScore`, el clip es débil. Nunca se deja la
// pista con menos de dos clips: una pista vacía no es un plan, es una
// catástrofe.
std::vector<EditAction> planDropWeakShots(
    const Timeline& tl, const std::vector<Shot>& shots, double minScore = 0.25, const RuleScope& scope = {});

// Recortar cada clip a su mejor momento (dentro del tramo que ya ocupa).
//
// El recorte NUNCA sale del tramo que el clip ya ocupa: si el mejor momento
// cae antes o después, el recorte se recorta a los bordes del clip. `window`
// es la duración máxima del recorte.
std::vector<EditAction> planTrimToBestMoment(
    const Timeline& tl, const std::vector<Shot>& shots, double windowSeconds = 2.0, const RuleScope& scope = {});

// Poner cada corte en el beat: los beats de la música, en segundos.
//
// El corte es la unión entre dos clips pegados: lo mueve el clip ANTERIOR,
// cuya cola se recorta en el beat. El recorte propaga (como en el motor), así
// que el resto de la pista se mueve con el corte. Sólo se mueve si hay un
// beat dentro de la tolerancia; nunca más lejos.
std::vector<EditAction> planSnapToBeat(
    const Timeline& tl, const std::vector<double>& beats, double toleranceSeconds = 0.12);

// Cerrar los huecos que dejan los clips.
//
// El hueco es el espacio entre el final de un clip y el principio del
// siguiente: el clip siguiente se desliza a la izquierda hasta pegarse. El
// primer clip de la pista es el ancla: no se mueve.
std::vector<EditAction> planCloseGaps(const Timeline& tl, const RuleScope& scope = {});

// Los planos de UN clip, en el TIEMPO DE LA FUENTE.
//
// En la fuente y no en la línea de tiempo a propósito: si el clip se mueve,
// sus planos se mueven con él, y un plano que se queda atrás calcularía un
// recorte equivocado. La app los pasa en tiempo de fuente y el planificador
// los lleva a la línea de tiempo en cada paso, con la posición real del clip
// (y con su punto de entrada actual: al recortar la cabeza, el motor adelanta
// también la entrada en la fuente, y el mapeo respeta la velocidad).
struct ClipShots {
    uint32_t clipId = 0;
    double in = 0;           // s, entrada del clip en la fuente en el momento de la medida
    double span = 0;         // s, cuánto material del fichero usa el clip
    std::vector<Shot> shots; // en tiempo de FUENTE
};

// Las reglas y sus umbrales.
struct AutoEditRules {
    bool dedupe = true;
    bool weak = true;
    bool trim = true;
    bool gaps = true;
    bool beat = true;
    bool audioRules = true; // lo que suena (menos la música) también se limpia
    double dedupeToleranceUs = 500'000;
    double minScore = 0.25;
    double windowSeconds = 2.0;
    double beatTolerance = 0.12;
    int maxActions = 4096;    // tope de seguridad: ninguna regla debe endlessly
    uint32_t musicClipId = 0; // la referencia: los beats son sus desfases
};

// El plan COMPLETO: cada acción se calcula sobre el estado ACTUAL (el de
// después de las anteriores) y se aplica a la línea de tiempo. Así lo que se
// anuncia es lo que sale, aunque un recorte mueva a los vecinos.
//
// `tl` queda MODIFICADA: es la simulación del plan, con la misma mecánica
// que el motor (el recorte propaga, el borrado deja el hueco, el motor acota
// al material disponible y las demás pistas siguen el movimiento).
// `sourceDurations` son las duraciones de las fuentes, para que el acotado
// sea el mismo que en el motor.
//
// Los `beats` son DESAJES desde el inicio de la música (la referencia): si la
// música se mueve —porque el recorte arrastra las pistas— los cortes van con
// ella. Sin música (`musicClipId` = 0) son instantes absolutos.
EditPlan planAutoEdit(Timeline& tl, const std::vector<ClipShots>& clipShots, const std::vector<double>& beats,
    const AutoEditRules& rules, const std::map<uint32_t, int64_t>& sourceDurations = {});

// Aplica un plan a una línea de tiempo: la SIMULACIÓN de lo que hará la app
// (el núcleo no dibuja, sólo mueve datos). La app la usa para encadenar las
// reglas —cada una ve el resultado de la anterior— y para que el plan que
// propone sea el plan que de verdad sale.
//
// Reproduce la mecánica del motor: el recorte propaga a los clips
// posteriores y arrastra las demás pistas (las bloqueadas no), el borrado
// deja el hueco (lo cierra la regla de huecos) y el recorte se acota al
// material disponible.
void applyPlan(
    Timeline& tl, const std::vector<EditAction>& actions, const std::map<uint32_t, int64_t>& sourceDurations = {});

// Los BEATS de una música: sólo matemáticas, sin modelo.
//
// `envelope` es la envolvente de amplitud (0..1) con una muestra cada
// `stepSeconds` (10 ms en el visor). El algoritmo es el de siempre: la
// fuerza de los ataques (el salto de la envolvente), el tempo por
// autocorrelación entre 60 y 180 lpm, la fase (el desfase que más ataques
// recoge) y luego los beats, refinados al pico de ataques más cercano.
//
// Devuelve los instantes en el tiempo de la envolvente (no en el del
// fichero): el que llama los lleva al sitio que le toca.
std::vector<double> detectBeats(const std::vector<double>& envelope, double stepSeconds = 0.01);

} // namespace dcore::media
