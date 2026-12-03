// ESCRITORIO · Estudio: órdenes de rotoscopia.
//
// La rotoscopia es la máscara que persigue al rasgo que se está siguiendo:
// el camino se mueve con el desplazamiento medido, sin claves clavadas, para
// que el recorte siga al sujeto en vez de quedarse pegado al cuadro.
//
// Lo que hay por debajo (núcleo puro ✓): la Mask lleva el interruptor
// `followsTrack` y las muestras medidas del seguimiento; el desplazamiento
// efectivo de la máscara es el suyo más, si sigue al rasgo, el medido
// (core/timeline/clip.h ✓).
#include "commands.h"
#include "studio_controller.h"

namespace dcore::studio {
namespace {
CommandParam P(const char* name, const char* type, const QString& desc, bool required = false, QStringList choices = {}) {
    return CommandParam{QString::fromLatin1(name), QString::fromLatin1(type), desc, required, std::move(choices), {}};
}
CommandParam clipP() {
    return P("clip", "integer", QStringLiteral("id del clip (ver tracks en el estado del proyecto)"), true);
}
} // namespace

void registerRotoCommands(Commands& R, StudioController& S) {
    using enum CmdTraits;
    R.add({"rotoscope_mask", "Rotoscopia: la máscara sigue al rasgo", "Seguimiento",
           "Enciende o apaga la ROTOSCOPIA de una máscara: encendida, el camino de la máscara se mueve con el "
           "rasgo que se está siguiendo (el desplazamiento medido ✓, sin claves clavadas ✓) y el recorte sigue al "
           "sujeto en vez de quedarse pegado al cuadro ✓; apagada, la máscara se queda quieta ✓. Al encenderla "
           "corre el análisis del seguimiento (el tracker de un punto ✓, en un hilo del motor ✓): la orden vuelve "
           "enseguida y el resultado llega con el mensaje del estado ✓. Al apagarla se limpian las claves del "
           "seguimiento y las muestras medidas ✓ (la máscara no puede quedarse desplazada ✗); al encenderla la "
           "máscara espera al análisis ✓ (no se mueve con una medición vieja ✗). El número de máscara "
           "es 0 para la primera ✓ (las de la pestaña MÁSCARAS ✓).",
           {clipP(), P("index", "integer", "número de máscara (0 = la primera)"),
            P("follow", "boolean", "encender (sí) o apagar (no) el seguimiento de la máscara")},
           Mutating | Agent | NeedsClip,
           [&S](const QVariantMap& a) {
               const int clipId = a.value(QStringLiteral("clip")).toInt();
               const int index = a.value(QStringLiteral("index")).toInt();
               const bool follow = a.value(QStringLiteral("follow")).toBool();
               if (clipId <= 0) return Commands::fail(QStringLiteral("Falta el clip."));
               if (index < 0) return Commands::fail(QStringLiteral("El número de máscara no puede ser negativo."));
               // El número de máscara tiene que existir: el motor avisa y no
               // sigue si no la hay ✓ (nada de clavar la capa sin avisar ✗).
               // Aquí se avisa antes, si el estado ya está publicado ✓.
               const QVariantMap st = Commands::instance()->findClipState(clipId);
               if (!st.isEmpty()) {
                   const QVariantList masks = st.value(QStringLiteral("masks")).toList();
                   if (!masks.isEmpty() && index >= masks.size())
                       return Commands::fail(QStringLiteral("El clip %1 no tiene la máscara %2 (tiene %3).")
                                                 .arg(clipId).arg(index).arg(masks.size()));
               }
               if (follow) {
                   // El interruptor primero: la máscara deja de llevar claves
                   // clavadas y pasa a perseguir al rasgo medido ✓ (el
                   // modelo cambia YA ✓, no cuando llegue el análisis ✓).
                   S.setMask(clipId, index, {{QStringLiteral("followsTrack"), true}});
                   // Y el análisis: el tracker mide el rasgo y deja las
                   // muestras medidas ✓ (corre aparte, en un hilo del motor ✓).
                   S.trackPoint(clipId, index);
               } else {
                   // Apagarla: el interruptor se apaga y las claves clavadas y
                   // las muestras medidas se limpian ✓ (la máscara vuelve a
                   // su sitio ✓). Solo esta máscara ✓: el seguimiento del
                   // resto de la capa no se toca ✗.
                   S.setMask(clipId, index, {{QStringLiteral("followsTrack"), false}});
               }
               return Commands::ok();
           }});
}

} // namespace dcore::studio
