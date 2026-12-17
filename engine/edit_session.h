// ESCRITORIO: la mitad de EDICIÓN del Engine de Android, separada de su mitad
// de medios (AMediaCodec, AHardwareBuffer, ANativeWindow, exportador).
//
// Las operaciones son las de engine.cpp, trasladadas con el mismo criterio
// (mismos clamps, mismo reanclaje de subtítulos, mismo ripple de Timeline):
// el núcleo (core/timeline) ya estaba probado y se reutiliza tal cual. Lo que
// cambia respecto a Android:
//   · Las duraciones de las fuentes se piden a una función (DurationFn) en vez
//     de a CodecManager.
//   · Los arrastres (mover, recortar) van dentro de un GESTO: beginGesture()
//     al pulsar, ediciones en vivo, endGesture(true) al soltar. Todo el gesto
//     es UN solo paso de deshacer y deshace al estado de ANTES de arrastrar.
//     (En Android, commit=false/true dejaba el deshacer en el penúltimo
//     estado del arrastre, no en el original.)
//   · El identificador de clip lo asigna la sesión (en Android lo daba Kotlin).
//
// Hilo: todas las llamadas desde UN mismo hilo (el de dibujo). snapshot() y
// canUndo()/canRedo() se pueden leer desde cualquiera.
#pragma once
#include "../core/resilience/snapshot_store.h"
#include "../core/timeline/timeline.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dcore {


// Presupuesto de memoria del historial de deshacer (bytes). Por encima de
// esto se echan los pasos más viejos. 256 MB da de sobra para un proyecto
// grande con muchas ediciones, sin comerse la RAM.
constexpr size_t kHistoryMemoryBudget = 256ull * 1024 * 1024;

class EditSession {
public:
    using DurationFn = std::function<TimeUs(SourceId)>;   // ≤ 0: fuente desconocida

    // ctx puede ser nullptr (pruebas sin GPU): entonces no se pueden añadir efectos.
    EditSession(DurationFn sourceDuration);

    std::shared_ptr<const Timeline> snapshot() const { return store_.snapshot(); }
    uint64_t revision() const { return store_.revision(); }

    // ── construir ────────────────────────────────────────────
    // Video desde `in` durante `dur` (≤ 0: hasta el final de la fuente). Las
    // pistas > 0 se crean como Secondary.
    // `pipScale`: si es true, el clip de una pista superior (Secondary) nace
    // al 18 % (un PIP pequeño). En el ESCRITORIO se apaga: aquí una pista
    // superior es otra capa a tamaño completo, no un PIP.
    // OJO: la variante de ANDROID (engine/engine.cpp) tiene su propia
    // implementación del PIP al 18 % (kDefaultPipScale) y NO pasa por esta
    // función: son dos motores distintos, no una dependencia (por eso este
    // parámetro no puede heredarse «de Android» sin más).
    ClipId addVideoClip(
        SourceId src, TrackId track, TimeUs start, TimeUs in = 0, TimeUs dur = -1, bool pipScale = true);
    // Imagen fija a pantalla completa (scale 1) durante `dur`.
    ClipId addImageClip(SourceId src, TrackId track, TimeUs start, TimeUs dur);
    // Video al final de la pista 0 (importar).
    ClipId appendVideoClip(SourceId src);
    // Audio (música, locución) en una pista de audio, desde `in` durante `dur`
    // (≤ 0: hasta el final de la fuente). Crea la pista si hace falta.
    ClipId addAudioClip(SourceId src, TrackId track, TimeUs start, TimeUs in = 0, TimeUs dur = -1);
    // Edición libre del proyecto como UN paso de deshacer (o dentro del gesto
    // en curso). `fn` devuelve si cambió algo: si no, no queda paso vacío.
    bool edit(const std::function<bool(Timeline&)>& fn);
    // Mutable dentro de edit(): el clip con ese id en `tl` (o nullptr).
    static Clip* findClipMut(Timeline& tl, ClipId id, TrackId* track = nullptr, bool* isAudio = nullptr);
    // Sustituye todo el proyecto y vacía el historial (abrir, escena inicial).
    void reset(std::unique_ptr<Timeline> tl);

    // ── editar (cada llamada = un paso de deshacer, salvo dentro de un gesto) ──
    bool removeClip(ClipId id, bool ripple);
    ClipId splitClipAt(ClipId id, TimeUs t);          // devuelve la mitad derecha (0 si no cae dentro)
    ClipId duplicateClip(ClipId id);                  // la copia queda pegada a continuación
    void trimClip(ClipId id, bool leftEdge, TimeUs newBoundary);
    // Roll y slide (como Premiere): la unión entre dos clips pegados se
    // mueve, o el clip se desliza y sus vecinos se estiran. Un paso de
    // deshacer cada uno.
    void rollClips(ClipId leftId, ClipId rightId, TimeUs boundary);
    void slideClip(ClipId id, TimeUs newStart);
    void moveClip(ClipId id, TimeUs newStart);        // sin solapar: se pega al vecino o se acorta
    int  moveClipToTrack(ClipId id, TrackId target);  // crea pistas si hace falta
    void moveClipsBy(std::vector<ClipId> ids, TimeUs delta);
    bool addEffect(ClipId id, const std::string& name);
    bool removeEffectAt(ClipId id, size_t index);
    void setTransition(ClipId a, ClipId b, int type, TimeUs dur, int align = -1);   // align: 1 centrada, 0 al final de A, -1 conservar
    void setTrackLocked(TrackId track, bool locked, bool isAudio);
    // El posterize temporal de un clip (0 = apagado): la imagen solo cambia
    // N veces por segundo.
    void setPosterizeFps(ClipId clip, float fps);
    // Convierte la capa en 3D (o la deja en 2D): con el 3D, la capa tiene
    // profundidad y se ordena por ella ✓ (fase 3).
    void setLayer3D(ClipId clip, bool is3D);
    void setLayerAcceptLights(ClipId clip, bool accept);
    // Fase B1: la CAPA DE CÁMARA (After Effects). Crea — o reutiliza — la
    // pista de cámara de la composición y añade un clip de cámara que cubre
    // [start, start + dur]; con `withValues` se la da ya configurada (el
    // PreviewWorker traduce los nombres de set_camera a Camera3DData). UN
    // paso de deshacer. Devuelve el id (0 si no hubo forma — dur inválida).
    ClipId addCameraLayer(TimeUs start, TimeUs dur, const Camera3DData* withValues = nullptr);
    // La CÁMARA de la composición: encender/apagar y editar sus propiedades
    // ("pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z", "rot_x", "rot_y",
    // "rot_z", "fov"), con soporte de keyframes y reinicio a fábrica ✓.
    // Edita la CÁMARA ACTIVA (fase B1): la capa de cámara más alta si el
    // proyecto la tiene (preferida si cubre el cabezal `at`), o la cámara de
    // la línea de tiempo en los proyectos anteriores ✓. Con capa de cámara,
    // encender/apagar el interruptor = ocultar/mostrar la capa (lo que ve la
    // persona).
    // La profundidad de campo de la cámara: encenderla y la forma del iris
    // (0 = disco, 3..10 lados). Un paso de deshacer.
    bool setCameraDof(bool enabled, int irisSides, TimeUs at = 0);
    // Devuelve si cambió algo (ocultó/mostró la capa o encendió/apagó ✓).
    bool setCameraEnabled(bool enabled, TimeUs at = 0);
    bool setCameraProperty(const std::string& prop, float value, TimeUs at = 0);
    bool toggleCameraKeyframe(const std::string& prop, TimeUs at);
    bool resetCameraProperty(const std::string& prop);
    // La LUZ 3D de la composición: encender/apagar y editar sus propiedades
    // ("pos_x", "pos_y", "pos_z", "intensity", "ambient", "specular", "shininess").
    void setLightEnabled(bool enabled);
    bool setLightProperty(const std::string& prop, float value, TimeUs at = 0);
    bool toggleLightKeyframe(const std::string& prop, TimeUs at);
    bool resetLightProperty(const std::string& prop);
    // Capas de Luz 3D (After Effects): múltiples luces simultáneas en el timeline
    ClipId addLightLayer(TimeUs start, TimeUs dur, const Light3DData* withValues = nullptr);
    bool setLightLayerProperty(ClipId clipId, const std::string& prop, float value, TimeUs at = 0);
    bool toggleLightLayerKeyframe(ClipId clipId, const std::string& prop, TimeUs at);
    bool resetLightLayerProperty(ClipId clipId, const std::string& prop);
    // Control interactivo de Cámara 3D estilo After Effects (Órbita, Paneo XY, Dolly Z)
    bool orbitCamera(float dYawDeg, float dPitchDeg, TimeUs at = 0);
    bool panCamera(float dxPx, float dyPx, TimeUs at = 0);
    bool dollyCamera(float dzPx, TimeUs at = 0);
    // Marca la pista como "cede": su audio baja cuando hay voz (sidechain).
    void setTrackDucked(TrackId track, bool ducked, bool isAudio);
    // La entrada (in = true) o la salida de la CAPA entera: tipo y duración.
    // Un paso de deshacer; false si no cambia nada o la pista no existe.
    bool setLayerTransition(TrackId track, bool in, LayerTransition type, TimeUs durationUs);
    // Sidechain por clip: rol (0=pista, 1=voz/manda, 2=música/cede) y fuente (0=cualquier voz, >0=clip específico).
    void setClipSidechain(ClipId id, int duckRole, ClipId sourceClipId = 0);
    // El transform de la CAPA (la pista entera): la misma propiedad en todos
    // sus clips, en UN solo paso de deshacer. Es lo que hace falta en la
    // vista de capas, donde la capa es la pista.
    bool setLayerProperty(TrackId track, bool isAudio, const std::string& prop, float value, TimeUs at);
    // El transform de la CAPA, en la pista: se compone con el de cada clip.
    bool setLayerTransform(TrackId track, bool isAudio, const std::string& prop, float value, TimeUs at = 0);
    // Poner o quitar una clave del transform de la CAPA (el ◆ del inspector).
    bool toggleLayerKeyframe(TrackId track, bool isAudio, const std::string& prop, TimeUs at);
    // Poner una clave exacta del transform de la CAPA (como add_keyframe).
    bool setLayerKeyAt(TrackId track, bool isAudio, const std::string& prop, TimeUs at, float value, int mode);
    // El reset del transform de la CAPA (a los valores de fábrica).
    bool resetLayerProperty(TrackId track, bool isAudio, const std::string& prop);
    void clearTransition(ClipId a, ClipId b);
    void setClipSpeed(ClipId id, double speed);
    void setClipHidden(ClipId id, bool hidden);
    void setClipOpacity(ClipId id, float opacity);
    void setTrackMuted(TrackId track, bool muted, bool isAudio);

    // ── propiedades animables (inspector) ────────────────────
    // prop del clip: "opacity", "scale" (x e y a la vez), "scale_x", "scale_y",
    // "pos_x", "pos_y", "rotation" (radianes), más las de audio ("volume",
    // "eq_low", "eq_mid", "eq_high", "pitch", "reverb_room", "reverb_wet",
    // "gate_amount", "fade_in", "fade_out" — mismas que Android). Con
    // fxIndex >= 0, `prop` es el nombre de un parámetro del efecto que ocupa
    // esa posición en la cadena.
    // Si la propiedad está animada, el valor se escribe como keyframe en `at`
    // (auto-clave, como en Premiere/After Effects); si no, cambia el valor fijo.
    bool setProperty(ClipId id, int fxIndex, const std::string& prop, float value, TimeUs at);
    // Mueve el clip en la dirección (dx, dy) (-1..1) un paso de la posición
    // (stepX, stepY, ya en la fracción del lienzo que usa la posición). Como
    // en After Effects, lo hace un gesto de deshacer y, si la propiedad está
    // animada, escribe la clave en el cabezal.
    bool nudgeClip(ClipId id, double dx, double dy, double stepX, double stepY, TimeUs at);
    // Pone o quita un keyframe en `at` con el valor que la propiedad tiene ahí.
    bool toggleKeyframe(ClipId id, int fxIndex, const std::string& prop, TimeUs at);
    // Vuelve al valor de fábrica y borra la animación.
    bool resetProperty(ClipId id, int fxIndex, const std::string& prop);
    // Animada = tiene claves que varían en el tiempo. Un valor fijo se guarda
    // sin claves o con una sola clave en t = 0 (así lo dejaba el móvil).
    static bool isAnimated(const Property<float>& p);
    static constexpr TimeUs kKeyTolerance = 1'000;   // 1 ms: "hay clave en este instante"
    // FUENTE ÚNICA de nombre → Property<float>* del clip. La usan las
    // funciones de arriba Y el estudio (setKeyAt, gráfica de animación,
    // Easy Ease): mantener un switch por llamada es cómo un nombre nuevo
    // queda mudo en unas rutas y vivo en otras. Vacío = nombre desconocido.
    // "scale" devuelve x e y (orden fijo: sx primero).
    static std::vector<Property<float>*> resolveAnimProps(Clip& c, int fxIndex, const std::string& prop);
    // Todas las propiedades animables del clip (visual + audio), para prop
    // "*" (F9 «suavizar todas», curvas «A todas»).
    static std::vector<Property<float>*> allAnimProps(Clip& c);
    // Variante de lectura: el modelo del estudio marca en la línea de tiempo
    // las claves de TODAS las propiedades animables, audio incluido.
    static std::vector<const Property<float>*> allAnimProps(const Clip& c);

    // ── gestos de arrastre ───────────────────────────────────
    bool beginGesture();                 // false si ya había uno abierto
    // El gesto CON NOMBRE: el paso de deshacer que deja se llama así
    // ("Transformar", "Cámara"…). Sin nombre, el paso no lo lleva.
    bool beginGesture(const std::string& label);
    void endGesture(bool commit);        // commit=false restaura el estado de antes

    // ── historial ────────────────────────────────────────────
    bool undo();
    bool redo();
    bool canUndo() const { return store_.canUndo(); }
    // Memoria estimada del historial de deshacer (bytes). La UI puede
    // avisar cuando se está acercando al presupuesto.
    size_t historyMemoryUsed() const { return store_.memoryUsed(); }
    bool canRedo() const { return store_.canRedo(); }
    // El nombre de la acción que se va a deshacer ("" si no hay nada que
    // deshacer) y el de la que se va a rehacer. Lo escribe quien va a
    // ejecutar la acción (la orden del registro) ANTES de editarla: el
    // nombre se queda en el paso que esa acción empuja.
    void setPendingUndoLabel(const std::string& label) { store_.setPendingLabel(label); }
    std::string undoLabel() const { return store_.undoLabel(); }
    std::string redoLabel() const { return store_.redoLabel(); }

    // Libera todos los estados (con sus efectos y texturas) ANTES de destruir
    // el contexto Vulkan. Ver SnapshotStore::destroy().
    void destroy() { store_.destroy(); }

    // utilidades de lectura
    static const Clip* findClip(const Timeline& tl, ClipId id, TrackId* track = nullptr, bool* isAudio = nullptr);

private:
    ClipId nextId(const Timeline& tl) const;
    TimeUs sourceDuration(const Clip& c) const;
    // Fase B1: la resolución nombre→Property de una CAPA DE CÁMARA (los
    // nombres de la cámara: camera3DPropByName). Vacío si el clip no es una
    // capa de cámara o el nombre no es de cámara.
    static std::vector<Property<float>*> resolveAnimPropsC(Clip& c, const std::string& prop);


    DurationFn duration_;
    SnapshotStore<Timeline> store_;
    bool gesture_ = false;
    // El nombre del gesto en curso (el de su paso de deshacer). Vive aparte
    // del nombre pendiente del almacén: uno y otro no se pisan.
    std::string gestureLabel_;
};

} // namespace dcore
