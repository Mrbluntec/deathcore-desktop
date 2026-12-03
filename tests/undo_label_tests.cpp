// ESCRITORIO · Pruebas del historial con nombre (núcleo puro).
//
// El historial guarda el NOMBRE de la acción que produjo cada paso, no solo su
// instantánea: sin él, la persona y el agente saben que hay algo que deshacer
// pero no QUÉ. Aquí se comprueba que el nombre sobrevive al paso, que vuelve
// cuando se deshace, que un gesto sin nombre no rompe nada y que la etiqueta
// no descuadra el presupuesto de memoria del historial.
#include "../engine/edit_session.h"
#include "../core/resilience/snapshot_store.h"
#include <cstdio>
#include <map>
#include <string>
#include <thread>

using namespace dcore;

static int g_checks = 0, g_failed = 0;
static const char* g_test = "";
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; \
    std::printf("    FALLO %s:%d  [%s]  %s\n", __FILE__, __LINE__, g_test, #cond); } } while (0)
#define CHECK_STR(a, b) do { ++g_checks; std::string _a = (a); std::string _b = (b); if (_a != _b) { ++g_failed; \
    std::printf("    FALLO %s:%d  [%s]  %s == %s  («%s» vs «%s»)\n", __FILE__, __LINE__, g_test, #a, #b, \
                _a.c_str(), _b.c_str()); } } while (0)

static constexpr TimeUs S = 1'000'000;

// ── el almacén, con un estado mínimo ─────────────────────────────────────
struct Tiny {
    int v = 0;
};

static void test_store_keeps_label() {
    g_test = "el paso guarda su nombre";
    SnapshotStore<Tiny> st;
    CHECK_STR(st.undoLabel(), "");
    CHECK_STR(st.redoLabel(), "");

    st.setPendingLabel("Transformar");
    st.editTracked([](Tiny& t) { t.v = 1; });
    CHECK(st.canUndo());
    CHECK_STR(st.undoLabel(), "Transformar");

    // Deshacer devuelve el nombre del paso deshecho: queda en la pila de rehacer.
    CHECK(st.undo());
    CHECK_STR(st.redoLabel(), "Transformar");
    CHECK_STR(st.undoLabel(), "");
    CHECK(st.snapshot()->v == 0);

    // Rehacer devuelve el nombre a su sitio.
    CHECK(st.redo());
    CHECK_STR(st.undoLabel(), "Transformar");
    CHECK_STR(st.redoLabel(), "");
    CHECK(st.snapshot()->v == 1);
}

static void test_store_unnamed() {
    g_test = "un paso sin nombre no rompe nada";
    SnapshotStore<Tiny> st;
    st.editTracked([](Tiny& t) { t.v = 2; });   // sin setPendingLabel: sin nombre
    CHECK(st.canUndo());
    CHECK_STR(st.undoLabel(), "");
    CHECK(st.undo());
    CHECK_STR(st.redoLabel(), "");
    CHECK(st.redo());
    CHECK(st.snapshot()->v == 2);
}

static void test_store_label_is_consumed() {
    g_test = "el nombre lo toma el primer paso";
    SnapshotStore<Tiny> st;
    st.setPendingLabel("Recortar");
    st.editTracked([](Tiny& t) { t.v = 1; });   // este paso se llama «Recortar»
    st.editTracked([](Tiny& t) { t.v = 2; });   // este no: el nombre ya se tomó
    CHECK_STR(st.undoLabel(), "");
    CHECK(st.undo());
    CHECK_STR(st.undoLabel(), "Recortar");
}

// El gesto tiene su propio nombre: el del gesto va a su paso y el pendiente
// de otra acción sigue esperando al suyo.
static void test_store_gesture_label() {
    g_test = "el gesto usa su propio nombre";
    SnapshotStore<Tiny> st;
    st.setPendingLabel("Transformar");
    CHECK(st.beginPreview());
    st.edit([](Tiny& t) { t.v = 1; });              // dentro del gesto: no entra al historial
    CHECK(st.finishPreview(true, "Cámara"));
    CHECK_STR(st.undoLabel(), "Cámara");
    st.editTracked([](Tiny& t) { t.v = 2; });        // el pendiente, a su paso
    CHECK_STR(st.undoLabel(), "Transformar");
}

static void test_store_budget() {
    g_test = "la etiqueta no descuadra el presupuesto";
    SnapshotStore<Tiny> conNombres, sinNombres;
    for (SnapshotStore<Tiny>* s : {&conNombres, &sinNombres}) {
        s->setSizer([](const Tiny&) { return sizeof(Tiny); });
        s->setMemoryBudget(10 * sizeof(Tiny));   // cabe en 10 pasos
    }
    for (int i = 0; i < 50; ++i) {
        conNombres.setPendingLabel("Transformar");
        conNombres.editTracked([](Tiny& t) { t.v++; });
        sinNombres.editTracked([](Tiny& t) { t.v++; });
    }
    // El nombre no pesa: los dos historiales gastan lo mismo.
    CHECK(conNombres.memoryUsed() == sinNombres.memoryUsed());
    CHECK(conNombres.memoryUsed() <= 10 * sizeof(Tiny));
    CHECK(conNombres.memoryUsed() > 0);

    // El presupuesto acota por pasos: al deshacer todo, la memoria usada es 0
    // (el nombre no queda en ninguna parte) y los pasos se cuentan igual.
    int pasos = 0;
    while (conNombres.canUndo()) { conNombres.undo(); ++pasos; }
    CHECK(pasos <= 10);
    CHECK(conNombres.memoryUsed() == 0);
    CHECK_STR(conNombres.redoLabel(), "Transformar");
}

// ── la sesión de edición (el motor de escritorio) ─────────────────────────
static std::map<SourceId, TimeUs> g_sources = {{1, 10 * S}};
static EditSession makeSession() {
    return EditSession([](SourceId s) {
        auto it = g_sources.find(s);
        return it == g_sources.end() ? TimeUs(0) : it->second;
    });
}
static TimeUs clipStart(const EditSession& e, ClipId id) {
    const Clip* c = EditSession::findClip(*e.snapshot(), id);
    return c ? c->start : TimeUs(-1);
}

static void test_session_label() {
    g_test = "la acción nombra el paso";
    EditSession e = makeSession();
    e.setPendingUndoLabel("Transformar");
    e.addVideoClip(1, 0, 0, 0, 2 * S);
    CHECK(e.canUndo());
    CHECK_STR(e.undoLabel(), "Transformar");
    CHECK(e.undo());
    CHECK_STR(e.redoLabel(), "Transformar");
    CHECK_STR(e.undoLabel(), "");
    CHECK(e.redo());
    CHECK_STR(e.undoLabel(), "Transformar");
}

static void test_session_gesture() {
    g_test = "el gesto con nombre y el gesto sin nombre";
    EditSession e = makeSession();
    const ClipId m = e.addVideoClip(1, 0, 0, 0, 2 * S);

    // Gesto CON nombre: el paso que deja se llama así.
    CHECK(e.beginGesture("Cámara"));
    e.moveClip(m, 1 * S);
    e.endGesture(true);
    CHECK_STR(e.undoLabel(), "Cámara");
    CHECK(e.undo());
    CHECK_STR(e.redoLabel(), "Cámara");
    CHECK(e.redo());
    CHECK_STR(e.undoLabel(), "Cámara");

    // Gesto SIN nombre: el paso no lleva nombre, pero todo sigue igual.
    CHECK(e.beginGesture());
    e.moveClip(m, 2 * S);
    e.endGesture(true);
    CHECK_STR(e.undoLabel(), "");
    CHECK(e.undo());
    CHECK_STR(e.redoLabel(), "");
    CHECK(e.redo());

    // Gesto CANCELADO: no deja paso ni nombre colgando.
    CHECK(e.beginGesture("Cancelado"));
    e.moveClip(m, 3 * S);
    e.endGesture(false);
    CHECK_STR(e.undoLabel(), "");
    CHECK(clipStart(e, m) == 2 * S);
}

static void test_session_pending_consumed() {
    g_test = "el nombre lo toma el primer paso";
    EditSession e = makeSession();
    e.setPendingUndoLabel("Recortar");
    e.addVideoClip(1, 0, 0, 0, 2 * S);
    e.addVideoClip(1, 0, 3 * S, 0, 2 * S);
    CHECK_STR(e.undoLabel(), "");
    CHECK(e.undo());
    CHECK_STR(e.undoLabel(), "Recortar");
}

// El gesto lleva SU nombre (el de su propio paso) y no pisa el nombre que
// dejara pendiente otra acción (una orden que va a editar).
static void test_session_gesture_keeps_pending() {
    g_test = "el gesto no pisa el nombre pendiente";
    EditSession e = makeSession();
    const ClipId m = e.addVideoClip(1, 0, 0, 0, 2 * S);
    e.setPendingUndoLabel("Transformar");          // el nombre de una orden
    CHECK(e.beginGesture("Cámara"));                 // el gesto, con su nombre
    e.moveClip(m, 1 * S);
    e.endGesture(true);
    CHECK_STR(e.undoLabel(), "Cámara");              // el del gesto, a su paso
    e.addVideoClip(1, 0, 3 * S, 0, 2 * S);           // el pendiente, a su paso
    CHECK_STR(e.undoLabel(), "Transformar");
}

// Un gesto SIN nombre no deja el nombre de otro gesto colgando, y el nombre
// pendiente sobrevive al gesto (no lo consume).
static void test_session_gesture_unnamed_keeps_pending() {
    g_test = "el gesto sin nombre no borra el pendiente";
    EditSession e = makeSession();
    const ClipId m = e.addVideoClip(1, 0, 0, 0, 2 * S);
    e.setPendingUndoLabel("Transformar");
    CHECK(e.beginGesture());                         // gesto sin nombre
    e.moveClip(m, 1 * S);
    e.endGesture(true);
    CHECK_STR(e.undoLabel(), "");                    // el paso del gesto no lleva nombre
    e.addVideoClip(1, 0, 3 * S, 0, 2 * S);
    CHECK_STR(e.undoLabel(), "Transformar");         // el pendiente sigue esperando
}

// El nombre pendiente lo escribe el hilo que manda la orden y lo toma el
// hilo del motor: tiene que estar protegido.
static void test_pending_label_thread_safe() {
    g_test = "el nombre pendiente se puede tocar desde dos hilos";
    SnapshotStore<Tiny> st;
    std::thread a([&st] {
        for (int i = 0; i < 2000; ++i) st.setPendingLabel("Transformar");
    });
    std::thread b([&st] {
        for (int i = 0; i < 2000; ++i) {
            const std::string l = st.pendingLabel();
            CHECK(l.empty() || l == "Transformar");
        }
    });
    a.join();
    b.join();
    st.setPendingLabel("Cámara");
    CHECK_STR(st.pendingLabel(), "Cámara");
}

int main() {
    std::printf("Pruebas del historial con nombre\n");
    test_store_keeps_label();
    test_store_unnamed();
    test_store_label_is_consumed();
    test_store_gesture_label();
    test_store_budget();
    test_session_label();
    test_session_gesture();
    test_session_pending_consumed();
    test_session_gesture_keeps_pending();
    test_session_gesture_unnamed_keeps_pending();
    test_pending_label_thread_safe();
    std::printf("%d comprobaciones, %d fallidas\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
