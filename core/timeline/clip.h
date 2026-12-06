#pragma once
#include "../graphics/path.h"
#include "time_map.h"
#include "property.h"
#include "layer3d.h"
#include "behavior.h"
#include "effect_node.h"
#include <memory>
#include <vector>
#include <map>
#include <cmath>
#include <string>
#include <optional>

namespace dcore {

using SourceId = uint32_t;
using ClipId   = uint32_t;

// Darken/Lighten se resuelven con VK_BLEND_OP_MIN/MAX (fixed-function, gratis).
// Overlay/SoftLight/Difference/HardLight/ColorDodge/ColorBurn NO entran acá:
// requieren leer el destino ya compuesto en el shader (input attachment /
// subpass self-read), que es infraestructura que el Compositor no tiene hoy
// (un solo color attachment sin VK_ATTACHMENT_LOAD_OP_LOAD + input binding).
// Ver ROADMAP.md — pendiente, no inventado como si ya funcionara.
// Fase T: 6 modos originales (fixed-function, cualquier GPU) + 7 nuevos que
// necesitan VK_EXT_blend_operation_advanced (Overlay/HardLight/SoftLight/
// ColorDodge/ColorBurn/Difference/Exclusion son "no separables" — dependen
// del valor de dst por canal, imposibles de expresar con los factores
// src/dst fijos de blending clásico). Si el hardware no soporta la
// extensión (o no soporta el bit advancedBlendCoherentOperations, ver
// VulkanContext::advancedBlendSupported()), estos 7 modos caen a Normal en
// vez de fallar — ver Compositor::programFor().
// Modos de fusión. Los 32 de After Effects.
//
// LOS NÚMEROS SON EL FORMATO: se guardan en el proyecto y los usa el shader,
// así que NO se pueden renumerar sin migrar los proyectos. Los 13 primeros
// conservan los valores que ya tenían; los nuevos se añaden a partir del 13.
// La ORDEN del menú (que sí es la de After Effects) la define la lista
// `blendModeOrder()` en el núcleo, no este enum.
enum class BlendMode : uint32_t {
    Normal = 0, Add, Multiply, Screen, Darken, Lighten,
    Overlay, HardLight, SoftLight, ColorDodge, ColorBurn, Difference, Exclusion,
    // ── los que faltaban (After Effects) ──────────────────────────────
    DarkerColor,       // 13 Color más oscuro
    LighterColor,      // 14 Color más claro
    LinearBurn,        // 15 Subexponer color
    ClassicColorBurn,  // 16 Subexponer color (clásico)
    ClassicColorDodge, // 17 Sobreexponer color (clásico)
    LinearDodge,       // 18 Sumar (lineal)
    LinearLight,       // 19 Luz lineal
    VividLight,        // 20 Luz intensa
    PinLight,          // 21 Luz fija
    HardMix,           // 22 Mezcla fuerte
    ClassicDifference, // 23 Diferencia (clásica)
    Subtract,          // 24 Restar
    Divide,            // 25 Dividir
    Dissolve,          // 26 Disolver
    DancingDissolve,   // 27 Disolver bailando
    Hue,               // 28 Tono
    Saturation,        // 29 Saturación
    Color,             // 30 Color
    Luminosity,        // 31 Luminancia
    COUNT
};

// Orden del menú, como en After Effects: índice → BlendMode. Es una lista
// aparte del enum porque los números del enum son el formato del proyecto y
// no se pueden reordenar.
inline const BlendMode* blendModeOrder();   // 32 entradas, en el orden de After Effects
// Modos que la GPU resuelve con la mezcla nativa de Vulkan (sin shader).
inline bool blendModeIsNative(uint32_t mode);
// Modos que necesitan el shader (los no separables y los que no tienen
// operación de mezcla nativa): el compositor los compone por separado.
inline bool blendModeNeedsShader(uint32_t mode);

// Text: clip sin decoder/source real — vive en un track TrackType::Text.
// frameAt() no produce un FrameRequest útil para él (sourceId=0 siempre);
// el renderer debe consultar Clip::text directamente, no provider(). La
// rasterización real (atlas de glifos / SDF) es trabajo pendiente — ver
// ROADMAP.md. Por ahora esto es solo el dato: permite autorar/serializar
// subtítulos aunque todavía no se vean en pantalla.
enum class SourceType : uint8_t { Video, Image, Text };

struct Mat3 { // affine 2D, column-major para GLSL
    float m[9];
    static Mat3 identity() { return {{1,0,0, 0,1,0, 0,0,1}}; }
};

// Producto 3×3 en orden de columnas (GLSL). Para dos matrices afines 2D (fila
// inferior = 0,0,1) da exactamente el mismo resultado que antes; para capas 3D
// compone también la tercera fila (homografía proyectiva w_clip).
inline Mat3 mat3Mul(const Mat3& x, const Mat3& y) {
    Mat3 r{};
    for (int c = 0; c < 3; ++c)
        for (int row = 0; row < 3; ++row)
            r.m[c * 3 + row] = x.m[0 * 3 + row] * y.m[c * 3 + 0]
                             + x.m[1 * 3 + row] * y.m[c * 3 + 1]
                             + x.m[2 * 3 + row] * y.m[c * 3 + 2];
    return r;
}

struct FrameRequest {
    ClipId clipId; // Fase E: subtítulos — el provider lo usa para buscar la textura rasterizada del clip de texto (ver Engine::textTextures_)
    SourceId src;
    SourceType type;
    TimeUs sourcePts;
    // In-point del clip en la fuente (Clip::in). El decoder compartido por
    // SourceId no conoce los límites del clip: tras un trim magnético, el
    // CLOSEST_SYNC del fast-scrub puede aterrizar en un keyframe ANTERIOR al
    // in-point (contenido recortado). minPts le dice al decoder que nunca
    // entregue un frame con PTS < minPts. Para Image/Text es 0 (sin decoder).
    TimeUs minPts = 0;
    const std::vector<std::unique_ptr<EffectNode>>* fx;
    float opacity;
    Mat3 transform;
    BlendMode blend;
};

// La muestra del seguimiento de un punto (la rotoscopia ✓): el desplazamiento
// MEDIDO del rasgo en un instante, en píxeles de la COMPOSICIÓN (el mismo
// espacio que el camino de la máscara ✓ y que sus claves px/py ✓).
//
// No es una clave: es el dato MEDIDO, que el renderizador evalúa en cada
// cabezal ✓ (a diferencia de las claves clavadas, que son una copia del
// resultado y hay que volver a grabar cuando el seguimiento cambia ✓).
struct TrackSample {
    TimeUs t = 0;
    float x = 0.f, y = 0.f;
};

// La conversión de unidades del seguimiento: el tracker mide en NDC del
// LIENZO (donde 1 es la mitad del ancho ✓) y el desplazamiento de una
// máscara vive en PÍXELES DE COMPOSICIÓN ✓. La conversión va AQUÍ, para que
// el que mide y el que dibujan hablen el mismo idioma ✓ (un solo idioma ✓).
inline float trackNdcToCompPx(float ndc, int compSize) {
    return ndc * float(compSize) * 0.5f;
}


// Unidad de edición: todo es dato; nada toca GPU hasta que FrameRenderer jala.
// Una máscara vectorial de una capa (After Effects ✓).
struct Mask {
    enum class Mode { Add, Subtract, Intersect, Difference };
    Path path;                   // el camino (en el espacio de la capa ✓)
    Mode mode = Mode::Add;       // cómo se combina con las anteriores ✓
    float feather = 0.f;         // difuminado del borde, en px ✓
    float expansion = 0.f;       // engorde (positivo) o adelgazamiento ✓
    float opacity = 1.f;         // 0..1 ✓
    bool inverted = false;       // invertir la máscara ✓
    // El desplazamiento ANIMABLE de la máscara, en píxeles de la
    // COMPOSICIÓN ✓ (el mismo espacio que el camino ✓). Es lo que escribe
    // «Seguir rasgo» cuando apunta a una máscara: la máscara persigue al
    // rasgo en el lienzo SIN mover el contenido ✓. Sin claves, 0 = estática ✓;
    // las claves van en tiempo de la LÍNEA (la convención de la pos ✓).
    Property<float> px, py;

    // La ROTOSCOPIA: ¿esta máscara PERSIGUE al rasgo que se está siguiendo?
    // Encendida, su camino se mueve con el desplazamiento MEDIDO (las
    // muestras de `track` ✓), sin claves clavadas ✓; apagada, la máscara se
    // queda donde está ✓ (lo de siempre ✓).
    //
    // Sin muestras, el interruptor no hace nada ✓ (el seguimiento va vacío ✓):
    // así una máscara común no se mueve ni un píxel ✓.
    bool followsTrack = false;
    // Las muestras medidas del rasgo (la trayectoria del seguimiento ✓), en
    // píxeles de la composición ✓. Vacío = sin datos ✓.
    std::vector<TrackSample> track;

    // El PLANO PROPIO de la máscara (fase 4 · máscaras 3D): una máscara no
    // tiene por qué estar en el plano de su capa ✓ — puede estar delante o
    // detrás (posZ ✓) y girada (rotX, rotY ✓), como una hoja de vidrio
    // recortada que flota en la escena ✓.
    //
    // Es RELATIVO a la capa ✓ (su plano es el de la capa ✓, y esto lo
    // desplaza dentro de él ✓). Sin claves, todo en 0 = el plano de la capa ✓
    // (que es lo de siempre ✓).
    //
    // Solo tiene efecto si la CAPA es 3D ✓ (en una capa 2D no hay plano
    // propio: la cámara no la ve en perspectiva ✓).
    Property<float> posZ, rotX, rotY;
};

// El desplazamiento MEDIDO del rasgo en el instante t (la rotoscopia ✓):
// interpolación lineal entre las muestras ✓; los extremos CUENTAN ✓ (en la
// primera y en la última muestra, su valor ✓); fuera del rango medido, 0 ✓
// (la máscara vuelve a su sitio ✓ en vez de quedarse clavada en el último ✗).
inline void maskTrackOffsetAt(const Mask& m, TimeUs t, float& x, float& y) {
    x = 0.f;
    y = 0.f;
    const std::vector<TrackSample>& s = m.track;
    if (s.empty()) return;
    if (s.size() == 1) {                       // un solo dato: solo en su instante ✓
        if (s[0].t == t) { x = s[0].x; y = s[0].y; }
        return;
    }
    if (t < s.front().t || t > s.back().t) return;
    if (t == s.back().t) {                    // la última muestra: su valor ✓
        x = s.back().x;
        y = s.back().y;
        return;
    }
    auto it = std::upper_bound(s.begin(), s.end(), t,
                               [](TimeUs v, const TrackSample& k) { return v < k.t; });
    const TrackSample& b = *it;
    const TrackSample& a = *(--it);
    if (b.t == a.t) { x = a.x; y = a.y; return; }
    const float f = float(t - a.t) / float(b.t - a.t);
    x = a.x + (b.x - a.x) * f;
    y = a.y + (b.y - a.y) * f;
}

// El desplazamiento EFECTIVO de la máscara en el instante t: el suyo propio
// (las claves px/py ✓) más, si sigue al rasgo ✓, el desplazamiento MEDIDO ✓.
inline void maskOffsetAt(const Mask& m, TimeUs t, float& x, float& y) {
    x = m.px.evaluate(t);
    y = m.py.evaluate(t);
    if (!m.followsTrack) return;
    float tx = 0.f, ty = 0.f;
    maskTrackOffsetAt(m, t, tx, ty);
    x += tx;
    y += ty;
}

// «Seguir el rasgo»: la máscara pasa a perseguir el rasgo (o deja de
// perseguirlo ✓). Al cambiarlo se limpian las claves clavadas del
// seguimiento anterior ✓: si no, la máscara se quedaría desplazada ✗ y el
// desplazamiento se sumaría dos veces ✗. Las muestras medidas se borran
// SIEMPRE ✓: al apagar, el seguimiento ya no aplica ✓; al encender, la
// máscara no debe moverse con una medición vieja mientras el análisis
// corre ✗ (las muestras nuevas las deja el rastreador ✓).
inline void setMaskFollow(Mask& m, bool on) {
    m.followsTrack = on;
    m.px.setKeys({});
    m.py.setKeys({});
    m.track.clear();
}

// «Quitar el seguimiento» de una máscara: se borran las muestras medidas ✓,
// el interruptor se apaga ✓ y las claves clavadas se limpian ✓ (la máscara no
// puede quedarse desplazada ✗).
inline void clearMaskTrack(Mask& m) {
    m.followsTrack = false;
    m.track.clear();
    m.px.setKeys({});
    m.py.setKeys({});
}

// ESCRITORIO · El seguimiento (After Effects · Fase 4): el recuadro que marca
// el rasgo a seguir, en el fotograma de la FUENTE (0..1 del ancho y del alto ✓;
// al ser relativo aguanta la resolución del análisis y los proxies ✓).
// El análisis corre sobre los fotogramas del clip y, con «Aplicar», escribe
// claves en la posición (px/py ✓, en NDC ✓) del eje que corresponda ✓.
struct TrackerRegion {
    double cx = 0.5, cy = 0.5;   // el centro del recuadro (0..1 ✓)
    double w = 0.15, h = 0.15;   // el ancho y el alto del recuadro (0..1 ✓)
    bool operator==(const TrackerRegion&) const = default;
};

class Clip {
public:
    Clip() = default; // copy ctor declarado suprime el default implícito
    virtual ~Clip() = default;

    ClipId id = 0;
    SourceId sourceId = 0;
    SourceType sourceType = SourceType::Video;
    TimeUs start = 0;        // posición en timeline
    TimeUs in = 0;           // entrada en la fuente
    TimeUs duration = 0;     // duración EN TIMELINE
    TimeMap timeMap;
    BlendMode blend = BlendMode::Normal;

    // POSTERIZE TIME (como el de After Effects): la imagen solo cambia N
    // veces por segundo en vez de las que tiene la fuente. 0 = sin cuantizar.
    // No es un efecto de la cadena sino del clip: lo que se cuantiza es el
    // INSTANTE que se le pide a la fuente, así que no hace falta historial
    // de fotogramas (el decodificador salta al frame del múltiplo).
    float posterizeFps = 0.f;

    Property<float> opacity{1.f};
    // Visibilidad on/off (estilo "eye toggle" de capas): corte duro
    // independiente de opacity, mismo patrón que Clip::muted para audio —
    // ocultar no borra el opacity configurado, el renderer simplemente
    // salta la capa completa mientras esté true.
    bool hidden = false;
    // Fase C (grafo de composición acotado): 0 = sin máscara (comportamiento
    // normal). Si apunta a otro ClipId, esta capa se modula por la luminancia
    // del frame de ESE clip (ver MaskCompositeEffect + FrameRenderer). No
    // valida ciclos: si maskClipId apuntara a un clip que a su vez usa este
    // clip como máscara, FrameRenderer simplemente re-renderiza ambos frames
    // independientes (no hay recursión real porque el mask se materializa
    // SIN aplicar su propio mask — ver comentario en frame_renderer.cpp).
    ClipId maskClipId = 0;
    // ESCRITORIO: modo del mate. 0 = el de Android (luminancia, en el espacio de
    // la capa, sin transformar). 1-4 = mate de seguimiento al estilo After
    // Effects, en el lienzo y con la transformación del mate: 1 alfa,
    // 2 alfa invertido, 3 luminancia, 4 luminancia invertida.
    uint8_t matteMode = 0;
    // Las máscaras vectoriales de la capa (como en After Effects ✓): un
    // camino Bézier que recorta el alfa de la capa. El camino está en el
    // espacio de la capa (origen en el centro del lienzo ✓).
    std::vector<Mask> masks;
    // Audio del clip (ver AudioMixer). `muted` es un corte duro independiente
    // de `volume`: silenciar no borra el volumen configurado (se preserva
    // para cuando se des-silencie), simplemente el mixer salta el clip por
    // completo mientras esté true — evita tener que animar volume a 0 y
    // perder el valor anterior del usuario.
    bool muted = false;
    Property<float> volume{1.f};
    // Fase W ("EQ Audio" de AuraPlay — AudioEffectsSheet.kt, distinto de
    // "Audio"/AudioVolumeSheet que ya teníamos vía `volume`/`muted` arriba):
    // DSP real aplicado a la contribución PCM de este clip ANTES de sumarla
    // al buffer de mezcla — ver AudioMixer::mixTrack/applyClipAudioFx. EQ de
    // 3 bandas (±15dB cada una, biquads RBJ estándar), pitch en semitonos
    // (±12, granular overlap-add — NO cambia la duración, a diferencia de
    // simplemente re-samplear más rápido/lento que sí la cambiaría), reverb
    // algorítmico (Schroeder: comb+allpass) y noise gate (atenúa por debajo
    // de un umbral, NO es reducción de ruido espectral real — mismo alcance
    // limitado que admite la propia referencia: "no elimina ruido
    // simultáneo con voz").
    Property<float> eqLowDb{0.f}, eqMidDb{0.f}, eqHighDb{0.f};
    Property<float> pitchSemitones{0.f};
    bool reverbEnabled = false;
    Property<float> reverbRoomSize{0.5f}, reverbWetDry{0.3f};
    bool noiseGateEnabled = false;
    Property<float> noiseGateAmount{0.5f};
    // Fades lineales de audio por clip, en ms medidos desde cada borde del
    // clip (port de MogaFilmora: Clip::audioFadeInMs/OutMs). Se multiplican
    // sobre `volume` en AudioMixer::mixTrack ANTES del chequeo de silencio,
    // para que un clip con fade-in desde 0 no se salte el arranque del
    // decoder cuando aún vale ~0. Granularidad de bloque (~21ms a 48kHz con
    // bloques de 1024 frames): los escalones solo son perceptibles en fades
    // muy cortos (<50ms), rango donde ningún editor suena distinto al fade
    // duro de todas formas. 0 = sin fade.
    Property<float> audioFadeInMs{0.f}, audioFadeOutMs{0.f};
    // ESCRITORIO · Sidechain y ducking por clip (Fase 7):
    //   duckRole: 0 = según la pista (Track::ducked), 1 = voz (manda), 2 = música (cede).
    //   sidechainSourceId: 0 = cualquier voz del proyecto; >0 = solo cede ante ese clip.
    //   duckAttackMs / duckReleaseMs: constantes de tiempo de bajada y subida (ms).
    int duckRole = 0;
    ClipId sidechainSourceId = 0;
    Property<float> duckAttackMs{12.f}, duckReleaseMs{400.f};
    Property<float> px{0.f}, py{0.f};        // offset NDC (-1..1)
    Property<float> sx{1.f}, sy{1.f};        // escala (1 = fullscreen)
    Property<float> rot{0.f};                // radianes
    // ESCRITORIO · punto de anclaje (After Effects): pivote de escala y giro,
    // en el espacio del contenido ya encajado (−1..1). 0,0 = centro: se dibuja
    // exactamente igual que antes. Moverlo no desplaza la capa.
    Property<float> ax{0.f}, ay{0.f};
    // ESCRITORIO · La capa 3D (After Effects): la posición en Z y la
    // orientación en los tres ejes. Con `is3D` en falso, la capa se dibuja
    // como siempre (2D ✓) y estas propiedades no se usan.
    Layer3D layer3d;
    // ESCRITORIO · El seguimiento (After Effects · Fase 4): el recuadro del
    // rasgo a seguir (se guarda ✓, como AE ✓).
    TrackerRegion tracker;
    // ESCRITORIO · Fase B1: el DATO de cámara de una CAPA DE CÁMARA (ver
    // Camera3DData y TrackType::Camera). Nulo en las capas normales (8 bytes
    // de puntero; solo las capas de cámara materializan el dato, mismas
    // propiedades animables con los mismos nombres que la cámara de la
    // composición). isCameraLayer() para distinguirlas.
    std::unique_ptr<Camera3DData> cam;
    bool isCameraLayer() const { return cam != nullptr; }
    // ESCRITORIO · Capas de Luz 3D estilo After Effects (múltiples luces simultáneas en la escena)
    std::unique_ptr<Light3DData> light;
    bool isLightLayer() const { return light != nullptr; }
    // Modelo 3D volumétrico real (model3d:): se renderiza en la escena 3D unificada con Z-buffer y sombras.
    bool isVolumetric3D() const { return text.bitmapPath.rfind("model3d:", 0) == 0; }
    // ESCRITORIO · «Seguir a» (emparentar): hereda el movimiento de parentId.
    // parentInv = inversa del mundo del padre al enlazar (a b c d tx ty, por
    // columnas), para que no salte. Ver transform_world.h.
    ClipId parentId = 0;
    float parentInv[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    // ESCRITORIO · desenfoque de movimiento de la capa (el de su transformación).
    bool motionBlur = false;
    std::vector<std::unique_ptr<EffectNode>> fxChain;
    // ESCRITORIO: comportamientos (behavior.h). Vacío = se dibuja igual que siempre.
    std::vector<Behavior> behaviors;
    // ESCRITORIO: propiedades animables dinámicas (modelos 3D m3d_*, máscaras mask_*, etc.)
    std::map<std::string, Property<float>> customProps;

    // Transición hacia el clip SIGUIENTE en el mismo track, si está pegado
    // (next->start == end(), sin gap). 0 = ninguna. 1 = Fade (cross-dissolve
    // real: FrameRenderer pondera opacity de ambos clips, sin shader
    // especial). >=102 = tipo de shader en shaders/copy.frag (Slide=102,
    // Wipe=103, Zoom=104, Glitch=105, Iris=106, Burn=107, PixelDissolve=108,
    // CrossZoom=109, DiagonalWipe=110, ColorPush=111) — ver Compositor::Push
    // y FrameRenderer::render(). transitionOutDurationUs se clampa siempre a
    // <= duration (ver Engine::setTransition/trimClip): una transición nunca
    // puede ser más larga que el propio clip.
    int transitionOutType = 0;
    TimeUs transitionOutDurationUs = 0;
    // 0 = la transición consume el final de este clip (proyectos antiguos);
    // 1 = centrada en el corte: mitad antes y mitad después (este clip se
    // prolonga dur/2 tras su final y el siguiente empieza dur/2 antes; sin
    // material sobrante, se sostiene el primer/último fotograma).
    uint8_t transitionAlign = 0;
    TimeUs transitionBefore() const { return transitionAlign ? transitionOutDurationUs / 2 : transitionOutDurationUs; }
    TimeUs transitionAfter() const { return transitionOutDurationUs - transitionBefore(); }

    // FIX (doble frame post-transición): cuando ESTE clip es el ENTRANTE de
    // una transición autorada por el clip anterior (ver Engine::setTransition),
    // FrameRenderer lo previsualiza avanzado 'dur' segundos DURANTE la ventana
    // de cruce (empalme fluido, ver comentario en frame_renderer.cpp). Sin este
    // campo, en cuanto la ventana cierra el renderizado normal volvía a mapear
    // local=0 en su propio start —un salto atrás de 'dur' segundos justo en el
    // borde de la transición ("regresa al frame de la transición" reportado).
    // Mantenido en sync con la transición del vecino anterior por
    // Engine::setTransition/clearTransition y el reclamp de trimClip.
    TimeUs transitionInLeadUs = 0;

    // Válido solo si sourceType == Text (ver nota en SourceType). Ignorado
    // para Video/Image. rgba en 0..1, premultiplicado como el resto del motor.
    struct TextStyle {
        std::string text;
        bool isCaption = false;
        std::string bitmapPath;
        float confidence = 1.f;
        int captionStyle = 0;
        bool captionReviewed = false;
        std::optional<float> captionAnchorY;
        std::string fontFamily = "sans-serif";
        Property<float> fontSize{48.f};
        float color[4] = {1.f, 1.f, 1.f, 1.f};
    } text;

    // Memoria aproximada del clip (propiedades animables + efectos). El
    // historial de deshacer lo usa para acotarse por bytes: 100 copias
    // profundas de un proyecto grande son cientos de megabytes.
    size_t footprintBytes() const {
        size_t n = sizeof(Clip);
        n += opacity.footprintBytes() + volume.footprintBytes();
        n += eqLowDb.footprintBytes() + eqMidDb.footprintBytes() + eqHighDb.footprintBytes();
        n += pitchSemitones.footprintBytes() + reverbRoomSize.footprintBytes() + reverbWetDry.footprintBytes();
        n += noiseGateAmount.footprintBytes();
        n += audioFadeInMs.footprintBytes() + audioFadeOutMs.footprintBytes();
        n += duckAttackMs.footprintBytes() + duckReleaseMs.footprintBytes();
        n += px.footprintBytes() + py.footprintBytes();
        n += sx.footprintBytes() + sy.footprintBytes() + rot.footprintBytes();
        n += ax.footprintBytes() + ay.footprintBytes();
        n += layer3d.posZ.footprintBytes() + layer3d.rotX.footprintBytes()
           + layer3d.rotY.footprintBytes() + layer3d.rotZ.footprintBytes()
           + layer3d.anchorZ.footprintBytes();
        if (cam) {
            const Camera3DData& k = *cam;
            n += sizeof(Camera3DData);
            n += k.posX.footprintBytes() + k.posY.footprintBytes() + k.posZ.footprintBytes();
            n += k.rotX.footprintBytes() + k.rotY.footprintBytes() + k.rotZ.footprintBytes();
            n += k.poiX.footprintBytes() + k.poiY.footprintBytes() + k.poiZ.footprintBytes();
            n += k.fov.footprintBytes() + k.dofFocus.footprintBytes();
            n += k.dofAperture.footprintBytes() + k.dofBlur.footprintBytes() + k.irisRotation.footprintBytes();
        }
        n += text.fontSize.footprintBytes();
        for (const auto& fx : fxChain) {
            if (!fx) continue;
            n += 256;                                   // el nodo y sus punteros
            for (const auto& [name, p] : fx->params()) n += p->footprintBytes();
        }
        return n;
    }

    TimeUs end() const { return start + duration; }
    bool covers(TimeUs t) const { return t >= start && t < end(); }

    // Keyframes and effect windows are absolute timeline times: they travel with
    // the clip on a move/ripple, but remain fixed when trimming or splitting it.
    void moveTo(TimeUs newStart) {
        TimeUs delta = newStart - start;
        // Las claves de las propiedades siguen el clip (los tiempos son
        // absolutos de la línea de tiempo ✓); las de la cámara CAPA también ✓.
        if (cam) {
            Camera3DData& k = *cam;
            for (auto* p : {&k.posX, &k.posY, &k.posZ, &k.rotX, &k.rotY, &k.rotZ,
                            &k.poiX, &k.poiY, &k.poiZ, &k.fov, &k.dofFocus,
                            &k.dofAperture, &k.dofBlur, &k.irisRotation}) p->shiftTime(delta);
        }
        if (light) {
            Light3DData& l = *light;
            for (auto* p : {&l.posX, &l.posY, &l.posZ, &l.poiX, &l.poiY, &l.poiZ,
                            &l.intensity, &l.ambient, &l.specular, &l.shininess,
                            &l.lightType, &l.coneAngle, &l.coneFeather, &l.fillIntensity,
                            &l.colorR, &l.colorG, &l.colorB, &l.castsShadows, &l.shadowDarkness}) p->shiftTime(delta);
        }
        for (auto* p : {&opacity, &volume, &eqLowDb, &eqMidDb, &eqHighDb,
                       &pitchSemitones, &reverbRoomSize, &reverbWetDry, &noiseGateAmount,
                       &audioFadeInMs, &audioFadeOutMs, &duckAttackMs, &duckReleaseMs,
                       &px, &py, &sx, &sy, &rot, &ax, &ay,
                       &layer3d.posZ, &layer3d.rotX, &layer3d.rotY, &layer3d.rotZ, &layer3d.anchorZ,
                       &text.fontSize}) p->shiftTime(delta);
        for (auto& [name, p] : customProps) p.shiftTime(delta);
        for (auto& fx : fxChain) {
            for (auto& [name, p] : fx->params()) p->shiftTime(delta);
            if (fx->regionId != 0) {
                fx->regionStartUs += delta;
                fx->regionEndUs += delta;
            }
        }
        start = newStart;
    }

    // parent: la matriz del padre (la pista, si la capa tiene transform). Se
    // compone con el del clip: el padre manda.
    FrameRequest frameAt(TimeUs t, const Mat3* parent = nullptr, float parentOpacity = 1.f) const {
        TimeUs local = (t - start) + transitionInLeadUs;
        TimeUs src = (sourceType == SourceType::Image)
            ? 0 : in + timeMap.toSource(local);
        // Posterize Time: el frame pedido es el del múltiplo de 1/N s más
        // cercano por DEBAJO (así la imagen se mantiene hasta que se cruza
        // el múltiplo: es un "congelado" a N fps, no un salto).
        if (posterizeFps > 0.f && src > 0) {
            const double f = double(posterizeFps);
            const double q = std::floor(double(src) * f / 1e6) * 1e6 / f;
            src = TimeUs(std::max(0.0, q));
        }
        TimeUs minP = (sourceType == SourceType::Image) ? 0 : in;
        float op = opacity.evaluate(t);
        if (!behaviors.empty()) op = applyBehaviors(behaviors, "opacity", op, t - start, duration);
        Mat3 m = buildTransform(t);
        if (parent) m = mat3Mul(*parent, m);
        op *= parentOpacity;   // la opacidad de la capa multiplica la del clip
        return {id, sourceId, sourceType, src, minP, &fxChain,
                op, m, blend};
    }

    // aspect = alto/ancho del lienzo: el giro se hace en píxeles reales.
    // 1 (por defecto) = la fórmula de siempre.
    Mat3 buildTransform(TimeUs t, float aspect = 1.f) const {
        float scx = sx.evaluate(t), scy = sy.evaluate(t);
        float r = rot.evaluate(t);
        float tx = px.evaluate(t), ty = py.evaluate(t);
        if (!behaviors.empty()) {                         // pila de comportamientos (behavior.h)
            const TimeUs l = t - start;
            const float k = applyBehaviors(behaviors, "scale", 1.f, l, duration);
            scx *= k; scy *= k;
            r = applyBehaviors(behaviors, "rotation", r, l, duration);
            tx = applyBehaviors(behaviors, "pos_x", tx, l, duration);
            ty = applyBehaviors(behaviors, "pos_y", ty, l, duration);
        }
        const float c = std::cos(r), s = std::sin(r);
        const float k = aspect > 0.f ? aspect : 1.f;
        const float m0 = scx * c, m1 = scx * s / k, m3 = -scy * s * k, m4 = scy * c;
        const float ancX = ax.evaluate(t), ancY = ay.evaluate(t);
        if (ancX != 0.f || ancY != 0.f) {             // pivote: t + a − L·a
            tx += ancX - (m0 * ancX + m3 * ancY);
            ty += ancY - (m1 * ancX + m4 * ancY);
        }
        return {{ m0, m1, 0.f,
                  m3, m4, 0.f,
                  tx, ty, 1.f }};
    }

    // copia completa para snapshots COW: datos + fx re-clonados via registry
    std::unique_ptr<Clip> deepCopy() const {
        std::unique_ptr<Clip> c(new Clip(*this));
        for (auto& fx : fxChain) {
            // clone() puede devolver nullptr si el tipo de efecto no está en
            // el registro. Guardar el nullptr en la cadena era una
            // desreferencia nula latente en el primer fx->params().
            if (auto copy = fx->clone()) c->fxChain.push_back(std::move(copy));
        }
        return c;
    }

    // split: la mitad derecha es copia re-anclada; el caller ajusta duration del izquierdo
    std::unique_ptr<Clip> splitAt(TimeUs timelineT) const {
        std::unique_ptr<Clip> right(new Clip(*this)); // copy ctor privado: params/timeMap
        for (auto& fx : fxChain) {
            if (auto copy = fx->clone()) right->fxChain.push_back(std::move(copy));
        }
        TimeUs cut = timelineT - start;
        right->start    = timelineT;
        right->in       = in + timeMap.toSource(cut + transitionInLeadUs);
        right->timeMap  = timeMap.trimLeft(cut + transitionInLeadUs);
        right->transitionInLeadUs = 0;
        right->duration = end() - timelineT;
        right->id       = 0; // el caller asigna
        // Properties use absolute timeline time. Keep the original keys unchanged:
        // shifting them after a split breaks ordering and changes the animation.
        // Keeping all keys also preserves nonlinear interpolation across the cut.
        return right;
    }

private:
    // NOTA DE DISEÑO (Bug 10): El copy constructor es PRIVADO y copia todos
    // los campos por valor EXCEPTO `fxChain` (std::vector<std::unique_ptr<EffectNode>>),
    // cuyos nodos requieren clonación polimórfica explícita via EffectNode::clone().
    // Para obtener una copia completa con su cadena de efectos intacta, usar SIEMPRE
    // `Clip::deepCopy()` o `Clip::splitAt()`.
    Clip(const Clip& o)
        : id(o.id), sourceId(o.sourceId), sourceType(o.sourceType),
          start(o.start), in(o.in), duration(o.duration), timeMap(o.timeMap),
          blend(o.blend), posterizeFps(o.posterizeFps), opacity(o.opacity),
          hidden(o.hidden), maskClipId(o.maskClipId), matteMode(o.matteMode),
          masks(o.masks),          // las máscaras vectoriales de la capa ✓
          muted(o.muted), volume(o.volume),
          eqLowDb(o.eqLowDb), eqMidDb(o.eqMidDb), eqHighDb(o.eqHighDb),
          pitchSemitones(o.pitchSemitones),
          reverbEnabled(o.reverbEnabled), reverbRoomSize(o.reverbRoomSize), reverbWetDry(o.reverbWetDry),
          noiseGateEnabled(o.noiseGateEnabled), noiseGateAmount(o.noiseGateAmount),
          audioFadeInMs(o.audioFadeInMs), audioFadeOutMs(o.audioFadeOutMs),
          duckRole(o.duckRole), sidechainSourceId(o.sidechainSourceId),
          duckAttackMs(o.duckAttackMs), duckReleaseMs(o.duckReleaseMs),
          px(o.px), py(o.py),
          sx(o.sx), sy(o.sy), rot(o.rot), ax(o.ax), ay(o.ay),
          layer3d(o.layer3d),
          tracker(o.tracker),
          cam(o.cam ? std::make_unique<Camera3DData>(*o.cam) : nullptr),
          light(o.light ? std::make_unique<Light3DData>(*o.light) : nullptr),
          parentId(o.parentId),
          motionBlur(o.motionBlur),
          behaviors(o.behaviors),
          customProps(o.customProps),
          transitionOutType(o.transitionOutType),
          transitionOutDurationUs(o.transitionOutDurationUs),
          transitionAlign(o.transitionAlign),
          transitionInLeadUs(o.transitionInLeadUs),
          text(o.text) { for (int i = 0; i < 6; ++i) parentInv[i] = o.parentInv[i]; }
};


// ── Modos de fusión: orden del menú y qué necesita la GPU ────────────────
// El enum BlendMode lleva los NÚMEROS (son el formato del proyecto); el
// ORDEN del menú es el de After Effects y vive aquí, aparte.
inline const BlendMode* blendModeOrder() {
    static const BlendMode kOrder[] = {
        BlendMode::Normal,          // Normal
        BlendMode::Dissolve,        // Disolver
        BlendMode::DancingDissolve, // Disolver bailando
        BlendMode::Darken,          // Oscurecer
        BlendMode::Multiply,        // Multiplicar
        BlendMode::ColorBurn,       // Subexponer color
        BlendMode::ClassicColorBurn,// Subexponer color (clásico)
        BlendMode::LinearBurn,      // Subexponer lineal
        BlendMode::DarkerColor,     // Color más oscuro
        BlendMode::Add,             // Sumar
        BlendMode::Lighten,         // Aclarar
        BlendMode::Screen,          // Pantalla
        BlendMode::ColorDodge,      // Sobreexponer color
        BlendMode::ClassicColorDodge,// Sobreexponer color (clásico)
        BlendMode::LinearDodge,     // Sumar (lineal)
        BlendMode::LighterColor,    // Color más claro
        BlendMode::Overlay,         // Superponer
        BlendMode::SoftLight,       // Luz suave
        BlendMode::HardLight,       // Luz fuerte
        BlendMode::LinearLight,     // Luz lineal
        BlendMode::VividLight,      // Luz intensa
        BlendMode::PinLight,        // Luz fija
        BlendMode::HardMix,         // Mezcla fuerte
        BlendMode::Difference,      // Diferencia
        BlendMode::ClassicDifference,// Diferencia (clásica)
        BlendMode::Exclusion,       // Exclusión
        BlendMode::Subtract,        // Restar
        BlendMode::Divide,          // Dividir
        BlendMode::Hue,             // Tono
        BlendMode::Saturation,      // Saturación
        BlendMode::Color,           // Color
        BlendMode::Luminosity,      // Luminancia
    };
    return kOrder;
}

// La mezcla nativa de Vulkan cubre estos sin shader: SRC_OVER (Normal), ADD
// (Sumar), MULTIPLY, SCREEN, MIN y MAX.
inline bool blendModeIsNative(uint32_t mode) {
    switch (BlendMode(mode)) {
        case BlendMode::Normal:
        case BlendMode::Add:
        case BlendMode::Multiply:
        case BlendMode::Screen:
        case BlendMode::Darken:
        case BlendMode::Lighten:
            return true;
        default:
            return false;
    }
}

// Todos los demás pasan por el shader (blend_composite.frag): los no
// separables, los que no tienen operación nativa, y los "Classic".
inline bool blendModeNeedsShader(uint32_t mode) { return !blendModeIsNative(mode); }

} // namespace dcore
