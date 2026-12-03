// ESCRITORIO · Estudio: órdenes del historial.
//
// El historial guarda instantáneas, no un nombre de acción. Aquí viven las
// órdenes que dicen QUÉ se va a deshacer: el nombre lo pone la acción que
// hizo el cambio, y la interfaz y el agente lo leen.
#include "commands.h"
#include "studio_controller.h"

namespace dcore::studio {

void registerHistoryCommands(Commands& R, StudioController& S) {
    using enum CmdTraits;

    // Qué se va a deshacer y qué se va a rehacer. El nombre lo escribió la
    // orden que hizo el cambio (el registro se lo avisa al puente y el
    // motor lo guarda con el paso), así que aquí solo se lee.
    // El agente lo pregunta ANTES de deshacer: sin esto sabe que hay algo
    // que deshacer, pero no qué.
    R.add({"history_labels", "Qué se puede deshacer", "Edición",
           "Devuelve el nombre de la acción que se va a deshacer y el de la que se va a rehacer "
           "(«Transformar», «Cámara»…). Vacío si no hay nada que deshacer.",
           {}, Agent | Palette,
           [&R, &S](const QVariantMap&) {
               return Commands::ok({{"undo_label", R.undoLabel()},
                                     {"redo_label", R.redoLabel()},
                                     {"can_undo", S.canUndo()},
                                     {"can_redo", S.canRedo()}});
           }});
}

} // namespace dcore::studio
