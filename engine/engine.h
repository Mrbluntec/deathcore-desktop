#pragma once
#include "../render/vk/vulkan_context.h"
#include "../render/vk/preview_surface.h"
#include "../render/vk/descriptor_pool.h"
#include "../render/vk/timeline_sync.h"
#include "../render/frame_renderer.h"
#include "../media/android/codec_manager.h"
#include "../media/android/decode_worker.h"
#include "../media/android/ahwb_image.h"
#include "../core/resilience/timeline_store.h"
#include "../core/timeline/clip.h"
#include "../core/presets/preset_loader.h"
#include "../core/audio/audio_mixer.h"
#include "../render/export/exporter.h"
#include "../render/export/audio_exporter.h"
#include <utility> // std::pair (effectWindow)
// ── MogaFilm hybrid integration (from MogaPlay V1 Final — read-only source) ──
// Brings in: AI pipeline, adaptive bitrate, AudioMixer DSP, MediaPipeline state machine
#ifdef DEATHCORE_WITH_MOGAFILM
#include "../mogafilm/mogafilm.h"
#endif
#include <android/asset_manager.h>
#include <queue>
#include <functional>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <array>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <memory>

namespace dcore {

// Dueño único del estado del motor. TODA mutación entra por post().
// enable_shared_from_this: loadProject() captura shared_from_this() en el
// hilo de load (y en el post interno) para que un load en vuelo no deje un
// `this` crudo colgando si nativeDestroy compite con él (UAF).
class Engine : public std::enable_shared_from_this<Engine> {
public:
    // Escala del render interno del preview (ver previewScrub): las pasadas
    // de la cadena de efectos operan a esta resolución y el present()
    // Escala interna ADAPTATIVA de preview por nivel de efectos activos.
    // Fase 2: antes era binaria (noFx=0.66, hasFx=0.5) — un solo efecto
    // simple bajaba la resolución igual que 8 efectos complejos, desperdiciando
    // calidad en proyectos con 1-2 efectos. Ahora es gradual por fxPasses:
    //   0 passes  → 0.75 (máxima calidad, sin FX)
    //   1-2 passes → 0.66 (equivalente al kPreviewInternalScale anterior)
    //   3-5 passes → 0.55 (punto medio nuevo)
    //   6+ passes  → 0.50 (equivalente al kPreviewInternalScaleFx anterior)
    // La escala se evalúa al inicializar el renderer (primera previewScrub)
    // y permanece fija hasta recreatePreview(). Se eligió esta granularidad
    // porque cada paso de escala representa ~20% menos píxeles por pasada,
    // que es el margen mínimo percibido como ganancia real de rendimiento.
    static constexpr float kPreviewInternalScale    = 0.66f; // 1-2 passes (compat)
    static constexpr float kPreviewInternalScaleFx  = 0.5f;  // 6+ passes (compat)
    static constexpr float kPreviewInternalScaleMax = 0.75f; // 0 passes
    static constexpr float kPreviewInternalScaleMid = 0.55f; // 3-5 passes

    // Ventana de adelanto (µs) del prewarm de cruce de clip durante
    // playback: decoders de clips que arrancan dentro de esta ventana se
    // abren en el hilo de fondo ANTES de que el playhead los alcance —
    // el cruce deja de pagar el open() síncrono de 30-100ms dentro del tick.
    static constexpr TimeUs kPrewarmLeadUs = 2'000'000;
    // cacheDir: filesDir del proceso (opcional) — se usa para persistir el
    // pipeline cache de Vulkan entre launches (ver VulkanContext::init).
    bool init(AAssetManager* assets, const char* cacheDir = nullptr);
    void shutdown();
    ~Engine() { shutdown(); }

    template<typename Fn>
    void post(Fn&& fn) {
        // Si el engine ya está en shutdown (stop_ puesto), descartar el comando:
        // el engine thread sale en stop_ sin drenar la cola, así que un comando
        // encolado aquí jamás se ejecutaría y su lambda (que captura un
        // shared_ptr<Engine>) mantendría vivo al Engine para siempre (ciclo
        // Engine → cmdQ_ → lambda → Engine). El check bajo cmdMtx_ + el clear
        // de shutdown() (también bajo cmdMtx_, tras poner stop_) cierran la
        // carrera: o el comando entra antes del clear (y se limpia), o se
        // descarta aquí.
        // FIX (auditoría 2026-09-06): post() es la puerta de entrada de ~100
        // exportaciones JNI — una std::bad_alloc al construir/push el
        // std::function cruzaba la frontera extern "C" → std::terminate →
        // ANE. Ahora el fallo se traga: el future del llamador JNI expira por
        // timeout y se reporta como fallo, que es el comportamiento correcto
        // con memoria agotada.
        try {
            { std::lock_guard lk(cmdMtx_); if (stop_.load()) return; cmdQ_.push(std::forward<Fn>(fn)); }
            cmdCv_.notify_one();
        } catch (...) {
            // bad_alloc / bad_function_call: descartar el comando, no propagar.
        }
    }

    TimelineStore& store() { return store_; }

    // llamados via post desde JNI
    void recreatePreview(ANativeWindow* win);
    void addSource(SourceId id, const std::string& path);
    // Proxy de edición (ver ProxyGenerator.kt + CodecManager::setSourceProxy):
    // redirige el decode de [id] al proxy de baja resolución para edición en
    // vivo. El export (startExport) conmuta a los originales automáticamente.
    void setSourceProxy(SourceId id, const std::string& proxyPath);
    void setProxyMode(bool useOriginals);
    void setDeviceProfile(const std::string& profileCsv);

    // Fase Z (auto-configuración por GPU, pedido del usuario "que se
    // configure de acuerdo al GPU del procesador"): identidad real del GPU
    // que VulkanContext::pickDevice() eligió en init(), para que Kotlin
    // clasifique el dispositivo (gama baja/media/alta) y ajuste límites que
    // hoy son una constante fija para todos (MAX_OVERLAY_TRACKS, etc.).
    // Solo lee ctx_ (ya inicializado) — no toca el hilo del motor, no
    // necesita post().
    struct GpuInfo {
        std::string name;
        uint32_t vendorId = 0;
        uint32_t deviceId = 0;
        bool isDiscrete = false;
    };
    GpuInfo getGpuInfo() const;
    // Estabilidad (auditoria): true una vez que ctx_ detecto
    // VK_ERROR_DEVICE_LOST en un submit critico (ver VulkanContext::
    // checkResult). El engine deja de emitir nuevo trabajo GPU (ver
    // guard en tickPlayback/previewScrub) para no seguir llamando a un
    // VkDevice invalido (UB). Expuesto a Java via nativeIsDeviceLost:
    // la UI puede ofrecer reiniciar la app limpiamente en vez de que
    // el proceso crashee sin diagnostico.
    bool isDeviceLost() const { return ctx_.deviceLost(); }
    void addClipToTimeline(ClipId clipId, SourceId src, TrackId track, TimeUs startUs, TimeUs inUs = 0, TimeUs durationUs = -1);
    // Fase H (paridad de herramientas de clip estilo AuraPlay — "Duplicar").
    // Clona el clip (deepCopy: datos + fxChain re-clonada) y lo inserta
    // pegado al final del original, en la MISMA pista. Track::insert() ya
    // recorta solapes con lo que venga después (invariante existente, no es
    // riesgo nuevo) — si el usuario quiere otra posición, lo mueve él mismo.
    void duplicateClip(ClipId newClipId, ClipId srcClipId);
    // "Fotograma"/"Congelar": lee de vuelta renderer_.target() (el último
    // frame compuesto de PREVIEW, no de export) vía staging buffer — mismo
    // camino GPU->CPU que ya usa VideoExporter::feedVideoFrame, pero
    // bloqueante/síncrono porque es un solo tap de UI, no un loop de export.
    // Devuelve false si falla o si el renderer de preview no está inicializado
    // (ej. tocaste el botón antes de que cargara el primer frame).
    bool captureFrameRgba(std::vector<uint8_t>& outRgba, uint32_t& outW, uint32_t& outH);
    // "Congelar": captura el frame actual y lo deja fijo cubriendo TODO el
    // resto de la duración del clip seleccionado (mismo mecanismo de
    // textura estática que Fase E usa para subtítulos — ver
    // Engine::provideFrame, ahora también atiende SourceType::Image).
    void freezeClipAtCurrentFrame(ClipId clipId);
    // "Reemplazar": mantiene posición/duración en el timeline, cambia solo
    // la fuente. Clampea duration/in contra la duración real de la fuente
    // nueva — si es más corta, se recorta; NO extiende el clip si es más larga.
    void replaceClipSource(ClipId clipId, SourceId newSrc);
    // "Ordenar clips" (grilla de reordenar, mantener presionado estilo
    // AuraPlay): recibe el orden final de IDs para UNA pista y reescribe
    // start = suma acumulada de duraciones en ese orden — deliberadamente
    // los deja PEGADOS sin gaps (mismo criterio que la referencia: reordenar
    // no deja huecos). Clips de orderedIds que no existan en la pista se
    // ignoran; clips de la pista que falten en orderedIds se agregan al
    // final preservando su posición relativa entre ellos.
    void reorderClips(TrackId trackIdx, std::vector<ClipId> orderedIds);
    // Fase G: "Importar Audio". inUs/durationUs = segmento ya recortado por
    // el usuario en el diálogo "Select Audio Segment" (Kotlin), no la fuente
    // completa. Ver Timeline::addClip(isAudioTrack=true) — antes de esta
    // fase no existía ningún camino real para poblar audioTracks().
    void addAudioClipToTimeline(ClipId clipId, SourceId src, TrackId track,
                                TimeUs startUs, TimeUs inUs, TimeUs durationUs);
    void removeClipFromTimeline(ClipId id, bool ripple);
    // Fase R: "Traer al frente"/"Enviar atrás" de AuraPlay (OverlayOptionsBar)
    // — mueve la PISTA del clip (no el clip) al extremo del painter's order
    // entre pistas de tipo Main/Secondary (contenido "de video" real; deja
    // afuera Effects/Text/Freeform, que tienen semántica de compositing
    // propia). Ver Timeline::moveVideoTrack.
    void setClipZOrder(ClipId clipId, bool toFront);
    // Fase 3b (2026-09-26): reordena la capa del clip |steps| posiciones (+ = al frente)
    // intercambiando su pista con la pista Secondary OCUPADA adyacente. Un solo paso de
    // deshacer. Nunca recorta ni desplaza clips; Main/Text/Effects/Freeform no se mueven.
    void moveLayer(ClipId clipId, int steps);
    void addEffectToClip(ClipId clipId, const std::string& effectName);
    bool applyCatalogEffect(ClipId id, const std::string& name, float intensity, bool replaceLook);
    void setEffectParam(ClipId clipId, const std::string& effectName, const std::string& paramName, float value);
    // Verifica si la fxChain de un clip ya tiene un efecto con ese typeName.
    bool hasEffect(ClipId clipId, const std::string& effectName) const;
    // Añade el efecto SOLO si no existe ya — evita duplicar color_grade/
    // curves/hsl/... cuando se reabre un sheet de ajuste (ver
    // AdjustmentLayerFeature.kt, showSingleAdjustSheet y compañía).
    void ensureEffectOnClip(ClipId clipId, const std::string& effectName);
    // Lectura síncrona (snapshot, cualquier hilo) del valor actual de un
    // param. Devuelve NaN si no existe el clip/efecto/parámetro — el caller
    // (sheets de ajuste) usa el default cuando ve NaN, ya que en ese caso el
    // efecto es nuevo y el slider debe arrancar en su valor inicial.
    float getEffectParam(ClipId clipId, const std::string& effectName, const std::string& paramName) const;
    // Contraparte de setClipCurve: devuelve los puntos ACTUALES de un canal
    // de curva para re-poblar el editor al reabrir (antes se perdían y el
    // sheet arrancaba con la curva identidad). false si no hay efecto.
    bool getClipCurve(ClipId clipId, int channel, std::vector<std::pair<float, float>>& outPoints) const;
    // Lectura síncrona (snapshot, cualquier hilo) de TODOS los parámetros de
    // audio del clip en UNA llamada JNI — el panel de audio (portado de
    // MogaFilmora) abre sus sliders con el estado real del motor en vez de
    // adivinarlos. CSV ":" separado:
    //   volume:muted:eqLowDb:eqMidDb:eqHighDb:gateOn:gateAmount:
    //   reverbOn:roomSize:wetDry:pitchSemitones:fadeInMs:fadeOutMs
    // (13 campos; bools como 1/0). Clip no encontrado → string vacío.
    std::string clipAudioParams(ClipId clipId) const;
    void clearEffectsFromClip(ClipId clipId);
    // Absorbe la fxChain completa de sourceId en targetId (clones, params
    // incluidos) y elimina el clip source — usado para colapsar clips de
    // ajuste de color duplicados en un único bloque general.
    void mergeAdjustmentClips(ClipId targetId, ClipId sourceId);
    // Quita UN efecto puntual de la fxChain por nombre, sin tocar el resto
    // (a diferencia de clearEffectsFromClip, que borra todo). Ver comentario
    // completo junto a la implementación en engine.cpp.
    void removeEffectFromClip(ClipId clipId, const std::string& effectName);
    // ── Keyframes / animación de propiedades del clip ─────────────────────
    // Habilita el botón "Animate" del chrome (Keyframe del clip + Split del
    // ControlsBar): el motor YA tiene la infraestructura — todas las
    // propiedades animables del clip son `Property<float>` (clip.h,
    // property.h) con setKey/removeKey/keys — solo faltaba exponerlas a JNI.
    // propName es el nombre lógico de la propiedad (ver kClipKeyframeProps
    // en engine.cpp: opacity, scale_x/y, pos_x/y, rotation, volume, eq_low,
    // eq_mid, eq_high, reverb_room, reverb_wetdry, gate_amount, pitch).
    // mode: 0=Linear, 1=Hold, 2=EaseInOut (ver Interp en property.h).
    // t es ABSOLUTO en el timeline (no relativo al inicio del clip).
    void setClipKeyframe(ClipId clipId, const std::string& propName,
                         TimeUs t, float value, int mode);
    // Quita el keyframe en el instante exacto `t` de la propiedad (0,0).
    void removeClipKeyframe(ClipId clipId, const std::string& propName, TimeUs t);
    // Borra TODOS los keyframes de la propiedad (vuelve a su default).
    void clearClipKeyframes(ClipId clipId, const std::string& propName);
    // Serializa los keyframes actuales como "t:value:mode;t:value:mode;..."
    // (CSV propio, sin pagar JSON). Cadena vacía = no hay keyframes.
    std::string getClipKeyframes(ClipId clipId, const std::string& propName) const;
    // Reemplaza TODOS los keyframes de una propiedad en UNA sola edición
    // trackeada (un solo paso de undo/redo), a diferencia de llamar
    // setClipKeyframe() N veces (N pasos de undo por lo que el usuario
    // percibe como una sola acción — p.ej. aplicar un preset de
    // animación de entrada que toca 2-4 propiedades). csv: MISMO formato
    // que produce getClipKeyframes ("t:value:mode;t:value:mode;...").
    // Cadena vacía → equivalente a clearClipKeyframes. Entradas
    // malformadas se ignoran (skip), no abortan el batch completo.
    bool setClipKeyframesBatch(ClipId clipId, const std::string& propName, const std::string& csv);
    void setClipSpeed(ClipId clipId, double speed);
    // Reencuadre manual del clip (pinch/pan) o modo Rellenar/Ajustar calculado
    // por la UI. commit=false para deltas de gesto en curso (no entra al
    // historial de undo, mismo criterio que setEffectParam); commit=true para
    // el estado final (ACTION_UP o botón Ajustar/Rellenar).
    void setClipTransform(ClipId clipId, float sx, float sy, float px, float py, float rot, bool commit);
    // Dimensiones reales (post-rotación aplicada por el caller) de la fuente
    // de un clip, para que la UI calcule el factor de "Rellenar" (cover) sin
    // journey de ida y vuelta por cada frame de gesto. false si no se pudo
    // determinar (fuente removida a mitad de camino, etc.).
    bool getClipSourceDims(ClipId clipId, uint32_t& outW, uint32_t& outH, int32_t& outRotDeg);

    // Recorte manual de un extremo del clip. leftEdge=true mueve start (y
    // re-ancla in_/timeMap, misma matemática que Clip::splitAt); leftEdge=false
    // solo cambia duration. newBoundaryUs es la posición ABSOLUTA deseada en
    // timeline para ese borde — el motor clampa contra el vecino en el track
    // (no perfora el invariante "sin solape" de Track) y contra la duración
    // real de la fuente (no deja recortar más allá de lo que el archivo tiene).
    // commit=false para el arrastre en curso (no ensucia undo); commit=true
    // en ACTION_UP.
    void trimClip(ClipId clipId, bool leftEdge, TimeUs newBoundaryUs, bool commit);

    // Reposicionar un clip SIN cambiar su duración (drag horizontal libre),
    // pensado en primer lugar para los bloques del track Effects (ver
    // AdjustmentLayerFeature.kt/OverlayActions.kt, Fase O) — los clips de
    // video normales todavía no exponen este gesto en la UI. A diferencia de
    // trimClip (que hace RIPPLE del vecino para nunca dejar hueco/solape),
    // acá NO se empuja a nadie: newStartUs se clampa duro contra el borde
    // más cercano de los clips vecinos INMEDIATOS del mismo track (y contra
    // 0 al principio), así que el resultado nunca se superpone con otro
    // clip — "se pega" al vecino en vez de rechazar el gesto completo.
    // commit=false para el arrastre en curso (no ensucia undo, mismo
    // criterio que trimClip/setClipTransform); commit=true en ACTION_UP.
    void moveClip(ClipId clipId, TimeUs newStartUs, bool commit);
    // FASE 6: mueve un GRUPO de clips el mismo delta, en un solo paso de undo.
    // Nunca recorta ni solapa: el delta se limita al primer obstáculo.
    void moveClipsBy(std::vector<ClipId> ids, TimeUs delta);

    // Crea una pista NUEVA del mismo tipo que la del clip (video→video,
    // audio→audio, conserva el TrackType) y mueve el clip ahí con su start
    // preservado, clampeado contra vecinos del destino (no-solape).
    // Devuelve el índice de la pista creada (== tracks.size() antes del push),
    // o -1 si el clip no existe o no se pudo reinsertar. Commit tracked
    // (entra a undo).
    int promoteClipToNewTrack(ClipId clipId);

    // Drag vertical entre tracks de video (pedido "timeline multifacético"):
    // mueve un clip de video a un track EXISTENTE de capa de video (Main/
    // Secondary/Freeform), preservando su start clampeado contra los vecinos
    // del destino (no-solape, no destructivo — mismo clampeo que
    // promoteClipToNewTrack). NO mueve clips hacia/desde tracks de semántica
    // especial (Effects/ColorAdjust/Text): el drag solo opera entre capas de
    // video, dejando intactos los adjustment layers. Devuelve el índice del
    // track destino si se movió, o -1 si el clip no existe, el destino es
    // inválido, o el clip no es movible (texto/imagen/ajuste). Commit tracked.
    int moveClipToTrack(ClipId clipId, TrackId targetTrack);

    // Transición real entre dos clips ADYACENTES del mismo track (aId
    // termina justo donde bId empieza; si no están pegados, no-op). type:
    // 1=Fade (cross-dissolve real, ponderación de opacity de ambos clips,
    // sin shader especial); 102..111 = Slide/Wipe/Zoom/Glitch/Iris/Burn/
    // PixelDissolve/CrossZoom/DiagonalWipe/ColorPush (ver shaders/copy.frag
    // y Compositor::Push). Se resuelve en FrameRenderer::render() dibujando
    // AMBOS clips como layers durante la ventana [a->end()-dur, a->end())
    // — ver Clip::transitionOutType para el detalle completo. durUs se
    // clampa a la duración del clip más corto.
    void setTransition(ClipId aId, ClipId bId, int type, TimeUs durUs);
    void clearTransition(ClipId aId, ClipId bId);

    // Importación de presets .xyt (MogaPlay), ver core/presets/preset_loader.h.
    // listXytPresets: IO puro (leer+parsear index.json), síncrono — no necesita
    // el engine thread, se puede llamar directo desde el hilo que arma la UI.
    // applyXytPreset SÍ muta la timeline (agrega EffectNode reales al clip),
    // así que entra por post()/editTracked() como cualquier otra edición.
    std::vector<PresetSummary> listXytPresets(const std::string& presetDir) const;
    void applyXytPreset(ClipId clipId, const std::string& presetDir, const std::string& presetId);

    // --- Audio: mute/volumen + mezcla (ver core/audio/audio_mixer.h) ---
    // commit=false para el arrastre en curso de un slider de volumen (mismo
    // criterio que setClipTransform/trimClip: no ensucia el historial de undo
    // en cada tick); commit=true en ACTION_UP. Mute SIEMPRE es tracked — es
    // una decisión discreta, no un gesto continuo, tiene sentido que un solo
    // toque sea un solo paso de undo.
    void setClipMuted(ClipId clipId, bool muted);
    // Fase A (capas/PiP estilo AuraCore): opacidad ya existía como Property<float>
    // pero no tenía setter expuesto; hidden es un corte duro (eye-toggle,
    // no borra la opacidad configurada); blend mode ver BlendMode en clip.h.
    void setClipOpacity(ClipId clipId, float opacity, bool commit);
    void setClipHidden(ClipId clipId, bool hidden);
    void setClipBlendMode(ClipId clipId, uint32_t mode);
    // Fase C (grafo de composición acotado): 0 = quitar máscara. Ver
    // Clip::maskClipId y MaskCompositeEffect en catalog.cpp.
    void setClipMask(ClipId clipId, ClipId maskClipId);
    void setClipVolume(ClipId clipId, float volume, bool commit);
    // Fase W ("EQ Audio" de AuraPlay). low/mid/high en dB (±15 típico).
    void setClipEq(ClipId clipId, float lowDb, float midDb, float highDb, bool commit);
    // roomSize/wetDry en 0..1. Ver audio_fx.h para el algoritmo (delay simple
    // con feedback, deliberadamente conservador).
    void setClipReverb(ClipId clipId, bool enabled, float roomSize, float wetDry, bool commit);
    // amount en 0..1 (velocidad de atenuación del gate, no el umbral).
    void setClipNoiseGate(ClipId clipId, bool enabled, float amount, bool commit);
    // semitones ±12. Guarda el valor (se serializa) pero el DSP real todavía
    // no está implementado — ver comentario largo en audio_fx.h.
    void setClipPitch(ClipId clipId, float semitones, bool commit);
    // Fades lineales de audio del clip, en ms desde cada borde (port de
    // MogaFilmora: Clip::audioFadeInMs/OutMs → AudioMixer::mixTrack). 0 =
    // sin fade. Se clampean a >= 0 en el engine; el mixer los multiplica
    // sobre `volume` antes del chequeo de silencio. commit=false durante el
    // drag del slider (mismo patrón que setClipVolume).
    void setClipAudioFade(ClipId clipId, float fadeInMs, float fadeOutMs, bool commit);
    // Ducking automático (voz→música) a nivel de PROYECTO, no por-clip — ver
    // AudioMixer::setDucking.
    void setDucking(bool enabled, float amount);
    void setTrackMuted(TrackId track, bool muted, bool isAudioTrack);
    // Silencia/activa TODAS las pistas de audio en un único paso de undo.
    void setAudioTracksMuted(bool muted);
    // Mezcla `numFrames` de audio del instante `atUs` a `outSampleRate` en
    // `out` (float estéreo intercalado, -1..1). Pensado para ser llamado
    // desde un callback de AAudio en tiempo real en cuanto ese hilo se
    // conecte (ver ROADMAP.md: la decisión de reloj maestro/sync A-V queda
    // pendiente aparte) — hoy no hay nada que lo invoque todavía salvo
    // pruebas manuales, pero la pieza de mezcla en sí está completa y
    // operable de punta a punta.
    void renderAudioBlock(std::vector<float>& out, size_t numFrames,
                          TimeUs atUs, int32_t outSampleRate);

    // Curvas de tono (ver render/effects/catalog.cpp::CurvesEffect). channel:
    // 0=Master, 1=R, 2=G, 3=B. points: pares (x,y) en 0..1, se ordenan y
    // clampan a kMaxPoints=8 dentro del efecto. Crea el EffectNode "curves"
    // en el clip si todavía no lo tiene (mismo criterio que addEffectToClip).
    // FIX (2026-09-07): commit=false para el arrastre EN VIVO del punto (port de
    // MogaFilmora CurveSheet con deslizador de tonos que reescribe la curva cada
    // tick) — un paso de undo por tick de slider ensuciaba la pila completa.
    // La UI llama con commit=false durante el gesto y commit=true al soltar.
    void setClipCurve(ClipId clipId, int channel, std::vector<std::pair<float, float>> points, bool commit = true);
    // Fase U: sube (o reemplaza) la imagen LUT del efecto "lut" en este clip
    // — lo crea si todavía no existe en la fxChain, mismo patrón que
    // setClipCurve arriba con "curves". rgba: bytes RGBA8888, tamaño
    // w*h*4 (típicamente el "identity strip" 512x512 que el usuario importó,
    // ver shaders/lut.frag para el formato exacto esperado).
    void setClipLutImage(ClipId clipId, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h);

    // --- Fase E: subtítulos (rasterización estilo AuraPlay, ver ROADMAP.md) ---
    // rgba: bytes RGBA8 tight-packed (w*h*4), rasterizados en Kotlin con
    // android.graphics.Canvas/StaticLayout — NO se hace tipografía/shaping
    // en C++, evita reinventar font rendering para un primer pase. Reemplaza
    // la textura anterior del clip si ya existía una.
    void setClipTextBitmap(ClipId clipId, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h);
    // Crea un track Text si no hay ninguno, agrega un Clip SourceType::Text
    // en el playhead con la duración dada. El texto/estilo real llega
    // después vía setClipTextBitmap (Kotlin rasteriza y sube en el mismo
    // gesto de "confirmar" del editor de subtítulos).
    void addTextClip(ClipId clipId, TimeUs startUs, TimeUs durationUs);

    // Capa de ajuste (adjustment layer, misma lógica que AuraPlay): crea un
    // track Effects si no hay ninguno, agrega un Clip contenedor vacío
    // (sourceId=0, sin fxChain todavía) en [startUs, startUs+durationUs).
    // frame_renderer.cpp aplica su fxChain sobre TODO el composite acumulado
    // (ver comentario en FrameRenderer::render, sección "Canales de efecto").
    // El caller usa el clipId devuelto (pasado por parámetro, igual que
    // addTextClip) con addEffectToClip/setEffectParam normales para llenar
    // la fxChain — esas funciones ya son genéricas por clipId, no necesitan
    // saber que el clip vive en un track Effects.
    // isColorAdjust: true → track ColorAdjust (canal de ajuste de color del
    // timeline, separado del canal Effects de VFX/Filtros); false → Effects.
    void addAdjustmentClip(ClipId clipId, TimeUs startUs, TimeUs durationUs, bool isColorAdjust = false);

    // --- Fase B: efectos "pintados a mano" (mantener presionado durante
    // reproducción, estilo AuraCore begin/extend/finalizeEffectRegion) ---
    // regionId lo genera Kotlin (contador simple del lado UI, ver Engine.kt)
    // porque begin() corre posteado async en el engine thread y no hay forma
    // barata de devolver un id nuevo sin bloquear. begin/extend usan
    // store_.edit() (no ensucian undo, mismo criterio que un drag de
    // slider); finalize usa editTracked() para colapsar TODA la pincelada
    // (begin + N extends) en un solo paso de undo.
    void beginEffectRegion(ClipId clipId, const std::string& effectName, uint32_t regionId, TimeUs atUs);
    void extendEffectRegion(ClipId clipId, uint32_t regionId, TimeUs atUs);
    void finalizeEffectRegion(ClipId clipId, uint32_t regionId);

    // --- Ventana temporal de los efectos de un clip (UI: bloques proxy de
    // las pistas Efectos/Filtros del timeline) ---
    // Las regiones de EffectNode viven en TIEMPO ABSOLUTO DE TIMELINE
    // (activeAt(evalT) se evalúa con evalClipT, ver frame_renderer.cpp).
    // El bloque proxy de un clip en la pista Efectos/Filtros representa esa
    // ventana: trim por bordes y long-press la mueven. Lectura síncrona
    // (snapshot, cualquier hilo): unión [min start, max end] de todos los
    // nodos de fxChain, clampeada a [clip.start, clip.end]. Sin fxChain
    // devuelve el tramo completo del clip.
    std::pair<TimeUs, TimeUs> effectWindow(ClipId clipId);
    // Escritura tracked (un paso de undo): fija la MISMA ventana en TODOS
    // los nodos de fxChain — el bloque proxy es uno solo por clip, así que
    // una ventana por clip es el contrato que la UI puede mostrar sin
    // ambigüedad. Clamps: dentro de [clip.start, clip.end] y ancho
    // >= kMinClipDurUs (mismo invariante que trimClip).
    void setEffectWindow(ClipId clipId, TimeUs startUs, TimeUs endUs);

    // FIX (2026-09-06): granularidad por EFECTO — cada nodo de fxChain es su
    // propio "clip" en las pistas de focus (Efectos/Filtros), con ventana
    // temporal independiente y apilado en pistas inferiores cuando solapan.
    // El match es por typeName() == fxName (mismo identificador que el CSV
    // de efectos que consume la UI). Lectura síncrona sobre snapshot;
    // devuelve {0,0} si el clip o el efecto no existen (la UI lo ignora).
    std::pair<TimeUs, TimeUs> effectWindow(ClipId clipId, const std::string& fxName);
    // Escritura tracked (un paso de undo) de la ventana de UN efecto: clamps
    // idénticos a setEffectWindow (dentro de [clip.start, clip.end], ancho
    // >= kMinClipDurUs). No toca las ventanas de los demás nodos.
    void setEffectWindow(ClipId clipId, const std::string& fxName, TimeUs startUs, TimeUs endUs);
    // Inventario síncrono de ventanas por nodo para un refresco atómico de
    // la UI: "name,start,end" separado por ';' (typeName nunca contiene
    // ',' ni ';'). "" si el clip no existe o no tiene fxChain.
    std::string effectWindowsCsv(ClipId clipId);

    // --- Exportación (ver render/export/exporter.h) ---
    // Corre en el ENGINE THREAD (posteada via post(), no un hilo aparte):
    // comparte ctx_/gfxQueue_/timeline_ con preview y no hay todavía una
    // historia de queue/EGLContext separado para exportar en paralelo (ver
    // nota de diseño en exporter.h) — mientras exporta, el motor no atiende
    // otros comandos (scrub/edición quedan bloqueados hasta que termine).
    // exportProgress()/isExporting()/cancelExport() son seguros de leer
    // desde la UI sin postear (atomics).
    void startExport(const ExportSettings& settings);           // Legacy
    void startExport(const dcore::ExportConfig& config);        // Nueva API completa
    // "Exportar música" (pedido aparte del export de video): mezcla todas
    // las pistas de audio activas a un .m4a AAC, sin video. Comparte
    // isExporting()/cancelExport()/exportProgress() con el export de video.
    void startExportAudio(const AudioExportSettings& settings);
    void cancelExport() { exportCancel_.store(true); }
    // 0 idle, 1 running, 2 success, 3 failed, 4 cancelled.
    std::unordered_map<ClipId, std::string> captionTexturePaths_;
    std::atomic<int> exportResult{0};
    // 0 idle, 1 loading, 2 loaded, 3 failed.
    std::atomic<int> loadResult{0};
    float exportProgress() const { return exportProgress_.load(); }
    bool isExporting() const { return exporting_.load(); }
    void splitAtTime(TrackId track, TimeUs t);
    // Pedido: "el botón de corte debe cortar la capa seleccionada, sea
    // ajuste, efecto o audio" — a diferencia de splitAtTime (que divide
    // el clip que toca el playhead en UNA pista), este divide SOLO el
    // clip con el id dado, buscándolo en cualquier pista (video,
    // Effects, ColorAdjust, audio). Devuelve la mitad derecha o nullptr
    // si el id no existe o el playhead cae fuera del clip.
    Clip* splitClipAt(ClipId id, TimeUs t);
    TrackId addTrack(TrackType type); // canal explícito: Main/Secondary/Effects/Text/Freeform
    void previewScrub(TimeUs t, uint64_t generation = 0);
    // Coalescido: un scrub por drag puede llegar a decenas/seg desde la UI.
    // previewScrub() puede esperar al decoder (seek+decode+submit); si cada
    // evento se encolara como comando normal, un arrastre rápido hacia atrás
    // (el peor caso: seek + rescan) satura cmdQ_ y el motor sigue drenando
    // PTS ya obsoletos después de soltar el dedo — efecto "rebote" visible.
    void requestScrub(TimeUs t);
    // Legacy JNI entry point: exact decoding is now used throughout a gesture.
    // The final nativeScrub call re-arms retries and commits the final position.
    void resetScrubVelocity() {}

    // M5: historial de edición + persistencia de proyecto.
    void undo();
    void redo();
    bool canUndo() const { return store_.canUndo(); }
    bool canRedo() const { return store_.canRedo(); }
    // El NOMBRE de la acción que se va a deshacer ("" si no hay nada) y el de
    // la que se va a rehacer: el historial guarda el nombre de cada paso, no
    // solo su instantánea (paridad con el escritorio, EditSession).
    // setPendingUndoLabel lo pone quien va a ejecutar la acción, antes de
    // editarla: el nombre se queda en el paso que esa acción empuja.
    void setPendingUndoLabel(const std::string& label) { store_.setPendingLabel(label); }
    std::string undoLabel() const { return store_.undoLabel(); }
    std::string redoLabel() const { return store_.redoLabel(); }
    // true si guardó/cargó ok. load reemplaza el timeline entero y limpia historial.
    bool saveProject(const std::string& path);
    bool loadProject(const std::string& path);
    // Motor singleton (EngineProvider.kt): el Engine vive todo el proceso,
    // así que "proyecto nuevo" ya no significa "Engine nuevo" — se resetea
    // el timeline a vacío (mismo estado que un Engine recién creado) y se
    // limpia el historial. Posteado: FIFO con las ediciones posteriores del
    // mismo hilo de UI (addClip/loadVideos), orden determinístico.
    void resetTimeline();
    // Precompila TODOS los pipelines del catálogo de efectos (un nodo por
    // tipo, creado y descartado al instante — el pipeline queda en el cache
    // compartido de programCache()). Elimina el hitch de compilación de
    // shaders en el primer uso de cada efecto. Corre posteado en el engine
    // thread (único autorizado a tocar Vulkan). Ver EngineProvider/splash.
    void warmupEffects();
    // Observabilidad para el splash: true cuando warmupEffects() terminó de
    // compilar todos los pipelines. Atómico — seguro de leer desde cualquier
    // hilo sin postear (mismo patrón que playheadUs_).
    bool isWarmupDone() const { return warmupDone_.load(); }

    // M4: playback. El reloj vive en el engine thread (wall-clock anclado a
    // playOrigin*). playheadUs_ es observable por la UI sin postear.
    void setPlayback(bool playing);
    TimeUs playheadUs() const { return playheadUs_.load(); }
    // Estado real de reproducción del engine thread. El engine corta
    // playing_ por su cuenta al detectar el fin de timeline ("playback: fin
    // de timeline"): la UI (pollPlayhead) necesita observar ese corte con
    // exactitud para volver el botón a Play y hacer rewind — sin depender de
    // una duración calculada en Kotlin que puede quedar desactualizada.
    bool isPlaying() const { return playing_.load(); }

    // ── MogaFilm AI Pipeline access ─────────────────────────────────────
    // FIX (race de lazy-init): a diferencia de casi todos los demás
    // accesos mutables de Engine (que corren en el engine thread vía
    // post(), o pasan por un mutex explícito como pathsMtx_ en
    // CodecManager), este getter no tenía ninguna sincronización. Si dos
    // hilos JNI llaman ai() concurrentemente antes de la primera
    // inicialización, ambos pueden ver !mogaAi_ == true, construir DOS
    // AiManager, y la segunda asignación pisa el unique_ptr del primero
    // (el primero queda huérfano — leak — y su initialize() corrió para
    // nada, además de la UB inherente a escribir el mismo unique_ptr desde
    // dos hilos sin sincronizar). No se confirmaron call sites concurrentes
    // reales (el puente JNI/mogafilm.h no estaba disponible para auditar),
    // pero el candado es barato y elimina la clase de bug sin cambiar el
    // comportamiento del camino no concurrente.
#ifdef DEATHCORE_WITH_MOGAFILM
    dcore::mogafilm::AiManager* ai() {
        std::lock_guard lk(aiMtx_);
        if (!mogaAi_) {
            mogaAi_ = std::make_unique<dcore::mogafilm::AiManager>();
            (void)mogaAi_->initialize();
        }
        return mogaAi_.get();
    }
#endif

private:
    void threadMain();
    void tickPlayback(); // avanzar playhead un frame y scrubeer
    SourceFrame provideFrame(const FrameRequest& req, const HwDecoder::Cancelled& cancelled = {});
    // Camino de PREVIEW de provideFrame (exporting_==false): decode
    // desacoplado vía DecodeWorker -- ver decode_worker.h. El camino de
    // export sigue viviendo, sin cambios, dentro de provideFrame() mismo.
    SourceFrame providePreviewFrame(const FrameRequest& req, bool allowDownscale);
    void releasePendingImages(); // AImages confirmadas por GPU
    // CodecManager perdió el decoder/reader de src (evict o hardReset): purgar
    // todo lo que Engine haya cacheado de esa fuente (diferido a GPU-idle).
    void onSourceInvalidated(SourceId src);
    // Para (stop()+join()) y destruye los DecodeWorker cuya fuente no fue
    // pedida por provideFrame() en los últimos kDecodeWorkerIdleTicks ticks
    // -- reemplaza el hook explícito de 'salió de la timeline visible' por
    // un barrido perezoso equivalente, sin enganchar addClipToTimeline/
    // removeClip (superficie de cambio mucho mayor para el mismo resultado:
    // una fuente que ya no se renderiza simplemente deja de ser pedida).
    void sweepStaleDecodeWorkers();

    VulkanContext ctx_;
    PreviewSurface preview_;
    FrameRenderer renderer_;
    DescriptorPool descPool_;
    TimelineSync timeline_;
    TimelineStore store_;
    CodecManager codecs_;
    // ── Hilos de decode dedicados (Parte 2 del refactor de threading) ──────
    // Un DecodeWorker por SourceId de VIDEO efectivamente visible en la
    // timeline ahora mismo -- NO uno por cada decoder residente en
    // CodecManager (kMaxDecoders=8 incluye fuentes 'tibias' fuera de
    // pantalla). Se crea perezosamente en provideFrame() la primera vez que
    // una fuente de video se pide, y se destruye (stop()+join() en el dtor
    // de DecodeWorker) cuando lleva sweepStaleDecodeWorkers() sin pedirse --
    // ver esa función para el criterio exacto. Bypassa CodecManager::map_
    // a propósito: map_ es de acceso exclusivo del engine thread (ver los
    // comentarios de pathsMtx_ en codec_manager.h) y su LRU puede evict()ar
    // un Channel en cualquier momento -- introducir un segundo hilo que
    // llame acquireAt() sobre ESE MISMO HwDecoder correría contra un
    // objeto que el engine thread puede destruir bajo los pies. Cada
    // DecodeWorker abre y posee su propio HwDecoder exclusivo, así que
    // nunca hay dos hilos tocando el mismo HwDecoder.
    std::unordered_map<SourceId, std::unique_ptr<DecodeWorker>> decodeWorkers_;
    // Último 'tick' (timeline_.current()) en el que provideFrame() pidió
    // esta fuente -- usado por sweepStaleDecodeWorkers() para saber qué
    // workers ya no corresponden a nada visible y pueden pararse.
    std::unordered_map<SourceId, uint64_t> decodeWorkerLastSeenTick_;
    // Último AHardwareBuffer + rotación entregados con éxito por fuente --
    // fallback del render thread cuando tryPop() no tiene nada fresco (el
    // 'mHeld' de HwDecoder, replicado acá porque ahora el render thread ya
    // no es quien maneja HwDecoder directamente).
    std::unordered_map<SourceId, std::pair<AHardwareBuffer*, int32_t>> lastGoodFrameBySource_;
    // Throttle de sweepStaleDecodeWorkers(): no tiene sentido barrer el mapa
    // en cada tick de 60fps -- se llama desde previewScrub() a lo sumo cada
    // kDecodeWorkerSweepIntervalUs de wall-clock.
    std::chrono::steady_clock::time_point lastDecodeWorkerSweepAt_{};
    AudioMixer audioMixer_;
    VideoExporter exporter_;
    AudioExporter audioExporter_;
    std::atomic<bool> exporting_{false};
    std::atomic<bool> exportCancel_{false};
    std::atomic<float> exportProgress_{0.f};
    // Fase E: subtítulos. Una GpuImage por clip de texto, subida por Kotlin
    // (ver setClipTextBitmap) — NO se re-rasteriza cada frame, solo cuando
    // el usuario edita el texto/estilo. textSampler_ se toma del regular
    // sampler del compositor (misma vida que ctx_, no necesita destroy propio).
    std::unordered_map<ClipId, GpuImage> textTextures_;
    VkSampler textSampler_ = VK_NULL_HANDLE;
    AAssetManager* assets_ = nullptr;
    uint32_t framesShown_ = 0;
    // Retry incomplete decoding promptly; stop as soon as every visible source
    // resolves. The window also allows the decoder watchdog to recover a stall.
    static constexpr int kScrubSettleRetries = 240;
    static constexpr int kScrubSettleDelayInitMs = 16;
    static constexpr int kScrubSettleDelayMaxMs = 50;

    // Cooldown entre recover() consecutivos sobre el MISMO source. Sin esto,
    // un stall persistente (HW de decodificación saturado, ver kMaxDecoders
    // en CodecManager) dispara un hardReset+seek en CADA frame que provideFrame
    // procesa mientras el stall sigue activo — cada hardReset es I/O+configure
    // de MediaCodec bloqueante y además encola un lote más de AHB huérfanos en
    // pendingAhbDestroy_ (ver onSourceInvalidated) antes de que el lote
    // anterior siquiera haya sido confirmado por GPU. Visto en logcat como
    // "stall en src=N pts=X → recover" repitiéndose en ráfaga: cada intento
    // reconstruye el decoder mientras el anterior sigue drenando, agravando
    // la saturación en vez de darle margen para recuperarse. Con cooldown,
    // si el stall persiste dentro de la ventana, provideFrame devuelve {}
    // (mismo comportamiento que un stall no recuperable) sin tocar el decoder
    // de nuevo hasta que kRecoverCooldownUs haya pasado.
    static constexpr int64_t kRecoverCooldownUs = 250'000; // 250ms
    std::unordered_map<SourceId, int64_t> lastRecoverAtUs_;

    // Backoff exponencial por source cuando recover() reabre el codec
    // "con éxito" (hardReset()==true) pero el segundo acquireAt() vuelve a
    // fallar de inmediato — el caso documentado arriba de "recover que
    // nunca se recupera" (HW saturado por decoders residentes, o el propio
    // sistema reclamó el recurso de HW y lo sigue reclamando). Con el
    // cooldown fijo de 250ms, ese ciclo hardReset+seek (I/O+configure
    // bloqueante) se repite 4 veces por segundo indefinidamente, cada vez
    // compitiendo por el mismo HW ya saturado y sin darle margen real para
    // liberarse — la causa de que el preview quede negro/congelado para
    // siempre en vez de recuperarse tras un rato. Al fallar dos veces
    // seguidas se duplica el cooldown (tope kRecoverBackoffCapUs); al
    // recuperar un frame con éxito se resetea a kRecoverCooldownUs.
    static constexpr int64_t kRecoverBackoffCapUs = 4'000'000; // 4s
    std::unordered_map<SourceId, int64_t> recoverBackoffUs_;

    // cache de importaciones AHB→VkImage (válidas hasta seek/flush)
    std::unordered_map<AHardwareBuffer*, std::unique_ptr<AhwbImage>> ahbCache_;
    // índice inverso: qué AHB pertenecen a qué fuente, para poder purgar por
    // SourceId cuando CodecManager invalida (evict/hardReset).
    std::unordered_map<SourceId, std::vector<AHardwareBuffer*>> ahbsBySource_;
    // AhwbImage retirados de ahbCache_ pero cuyo sampler/imagen pueden seguir
    // en uso por comandos GPU ya enviados; se destruyen recién cuando
    // timeline_.completed() alcanza el valor con el que fueron encolados.
    std::vector<std::pair<std::unique_ptr<AhwbImage>, uint64_t>> pendingAhbDestroy_;
    // AImages esperando confirmación de GPU para liberar
    std::queue<std::pair<AImage*, uint64_t>> pendingRelease_;
    std::queue<std::pair<std::shared_ptr<AImage>, uint64_t>> pendingFrameLeases_;
    std::queue<std::pair<VkCommandBuffer, uint64_t>> pendingCmds_;
    // Auditoria 2026-09-08: cada tick de previewScrub() pedia un command
    // buffer NUEVO via ctx_.beginOneShot() (vkAllocateCommandBuffers) y lo
    // destruia (vkFreeCommandBuffers) al confirmarse su fence en
    // releasePendingImages() -- alloc/free de verdad contra el driver hasta
    // 60 veces/seg. cmdPool_ ya se crea con
    // VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT (ver
    // VulkanContext::resetOneShot, ya usado por PreviewSurface para su
    // propio cmd_ persistente); freeCmdPool_ extiende ese mismo patron de
    // reciclaje al command buffer de renderer_.render(). Solo se destruyen
    // de verdad en los 3 puntos de hard-reset (loadProject, resetTimeline,
    // shutdown) donde ya se espera vkDeviceWaitIdle antes de vaciarlo.
    std::vector<VkCommandBuffer> freeCmdPool_;
    // M14 (auditoría): leído desde el hilo JNI (captureFrameRgba) mientras
    // se escribe desde el engine thread — plain bool era UB cross-thread.
    std::atomic<bool> rendererReady_{false};
    // último scrub solicitado: se re-ejecuta al crear la surface (el scrub que
    // llega antes de surfaceCreated se descarta por preview_.valid()==false)
    TimeUs lastScrubUs_ = -1;
    // Prewarm del clip siguiente durante playback: ventana de adelanto en
    // la que se abre el decoder de clips que arrancan pronto (ver
    // previewScrub). -1 = aún sin ancla; se re-arma en cada arranque/cruce.
    TimeUs prewarmAtUs_ = -1;
    // Fase 4: contador de frame-in-flight para descPool_.beginFrame().
    // Antes era una variable local static en previewScrub() — estado global
    // mutable. Como miembro del objeto, se resetea correctamente con el engine.
    uint32_t fif_ = 0;
    // Fase 4 (Watchdog): timestamp del último tick renderizado exitosamente,
    // en milisegundos de steady_clock. Usado por el watchdog del engine thread
    // para detectar congelados (>5s sin render) y loguear una advertencia.
    std::atomic<int64_t> lastTickWallMs_{0};
    // Operación actual del engine thread — diagnóstico del watchdog.
    // Solo se ESCRIBE en el engine thread (threadMain, previewScrub, provideFrame);
    // el watchdog lo LEE fuera del lock (log-only) → atómico, igual que
    // hasPendingScrub_. Apunta siempre a literales string estáticos (sin free).
    std::atomic<const char*> currentOp_{"idle"};

    // Diagnóstico de tick de engine (reemplaza variables estáticas locales)
    int tickDiagCount_ = 0;
    long long tickDiagSum_ = 0;
    long long tickDiagWorst_ = 0;

    // Mutex para sincronizar acceso seguro a recursos compartidos de media (ahbCache_,
    // pendingRelease_, etc.) permitiendo que el hardware decode corra concurrentemente
    std::mutex engineMediaMtx_;


    // --- playback (solo engine thread muta; UI lee playheadUs_) ---
    std::atomic<bool> playing_{false};
    std::atomic<TimeUs> playheadUs_{-1};
    std::chrono::steady_clock::time_point playOriginWall_{};
    TimeUs playOriginUs_ = 0;
    // Último PTS de timeline ya compuesto por tickPlayback (engine thread
    // exclusivo; -1 = aún no hay frame). Sirve de ancla al rate-limit
    // anti-skip: el playhead nunca se adelanta más de un período de la
    // cadencia activa (ver tickPlayback en engine.cpp). Los scrubs MANUALES
    // (arrastre de barra/scroll) NO lo tocan: siguen saltando libre a
    // donde pida el dedo.
    TimeUs lastRequestUs_ = -1;
    // Cadencia de presentación del playback, FIJA a 60fps (16667us). El
    // display refresh es ~60Hz y la presentación Vulkan usa FIFO (vsync).
    //
    // REGRESIÓN CORREGIDA (vs el "elongó adaptativo" anterior): el tick
    // variaba con el frame rate de la fuente (33.3ms para 30fps), pero ese
    // wait_for() en el engine thread NO está anclado a la fase del vsync —
    // el despertar cae en fase ARBITRARIA respecto al próximo flip. Un clip
    // de 30fps entonces presentaba veces a 2 vsyncs y veces a 3 (33.3 vs
    // 49.9ms) → judder 2:3 percibido como "video que no fluye". La fuente de
    // 30 es divisor exacto del refresh de 60Hz: presentar SIEMPRE a 60fps
    // muestra el frame corriente 2 vsyncs idénticos (división 2:1), con el
    // FIFO del swapchain alineando el presente real al vsync. AuraPlay logra
    // exactamente esto con GLSurfaceView.RENDERMODE_CONTINUOUSLY (render a
    // 60fps constante) + eglSwapBuffers — el propio motor que el usuario
    // reporta fluido en 30fps. clampPlaybackTick se ELIMINA: el tick es
    // constante; un clip de menor cadencia solo hace que acquireAt devuelva
    // el mismo AHB (frame duplicado en pantalla), nunca cambia el tick.
    static constexpr TimeUs kPlaybackTickUs = 16'667; // 60fps, inmutable
    std::atomic<TimeUs> playbackTickUs_{kPlaybackTickUs}; // solo para reset

    std::queue<std::function<void()>> cmdQ_;
    std::mutex cmdMtx_;
    std::condition_variable cmdCv_;
    // scrub coalescido: la escritura sigue protegida por cmdMtx_ (igual que
    // cmdQ_), pero el watchdog de threadMain lo LEE fuera del lock (log-only,
    // ver M14 auditoría) — atómico para que esa lectura cross-scope no sea UB.
    std::atomic<bool> hasPendingScrub_{false};
    TimeUs pendingScrubUs_ = 0;
    // Request publication is protected by cmdMtx_. Decode workers only read
    // the generation atomically to abandon a superseded request promptly.
    std::atomic<uint64_t> scrubGeneration_{0};
    uint64_t pendingScrubGeneration_ = 0;
    uint64_t lastScrubGeneration_ = 0; // engine thread only
    std::atomic<int> scrubSettleLeft_{0};
    std::atomic<int> scrubSettleDelayMs_{kScrubSettleDelayInitMs};
    // Serialize a source's seek/decode/import as a unit across parallel layers.
    std::array<std::mutex, 64> sourceFrameMutexes_;
    std::mutex recoverMtx_;
    // A trim changes the source mapping. Consume its forced seek once per
    // source; HwDecoder handles ordinary time changes and exact cache hits.
    std::mutex needsReseekMtx_;
    std::unordered_set<SourceId> needsReseek_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    // Idempotencia de shutdown(): nativeDestroy lo llama explícitamente ANTES
    // de soltar el último shared_ptr (para unir el engine thread en el hilo
    // JNI, no en sí mismo), y ~Engine() lo vuelve a llamar. La segunda llamada
    // no debe re-ejecutar la limpieza (vkDeviceWaitIdle sobre un device ya
    // destruido → SIGSEGV).
    std::atomic<bool> shutdownDone_{false};

    // loadProject: lee+parsea el JSON (CPU/IO puro) aquí, fuera del engine
    // thread; solo un load en vuelo a la vez (join del anterior antes de
    // lanzar uno nuevo). Se une explícitamente en shutdown().
    std::thread loadThread_;
    // warmupEffects() (ver arriba): completitud del warmup para el splash.
    std::atomic<bool> warmupDone_{false};

    // ── MogaFilm hybrid module instances ────────────────────────────────
    // AI pipeline: AutoReframe, FaceDetect, HumanSegment, STT, TTS
    // Initialized lazily on first use via initAi() (engine thread).
#ifdef DEATHCORE_WITH_MOGAFILM
    std::unique_ptr<dcore::mogafilm::AiManager>     mogaAi_;
#endif
    std::mutex aiMtx_; // protege la lazy-init de mogaAi_ en ai() (ver comentario ahí)
};


} // namespace dcore
