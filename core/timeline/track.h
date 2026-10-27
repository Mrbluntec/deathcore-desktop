#pragma once
#include "clip.h"
#include <vector>
#include <cmath>

namespace dcore {

// Rol semántico del canal. No cambia el invariante de Track (sigue siendo
// clips ordenados sin solape) ni cómo Timeline lo almacena (sigue siendo un
// vector plano por delante/detrás); es una etiqueta que el renderer y la UI
// usan para decidir CÓMO tratar los clips de ese canal:
//   Main/Secondary/Freeform → capa compuesta normal (orden = pintor).
//     Secondary es semánticamente "el canal para PiP/overlays", pero la
//     mecánica (transform de Clip + orden de tracks) es la misma que Main.
//   Effects  → NO se compone como fuente independiente: FrameRenderer aplica
//     la fxChain del clip activo como ajuste sobre el composite acumulado
//     hasta ese punto (adjustment layer). sourceId/sourceType se ignoran.
//   Text     → clips de texto/subtítulo (ver Clip::text). Rasterización real
//     de glifos aún no implementada (ver ROADMAP.md); por ahora es solo dato.
//   Audio    → no aplica a canales de video; Timeline::audioTracks() usa
//     Track igual mecánicamente pero conceptualmente siempre es este tipo.
enum class TrackType : uint8_t {
    Main,
    Secondary,
    Effects,     // bloques VFX/Filtros pintados o de tap (applyEffectToSelected)
    Text,
    Audio,
    Freeform,
    ColorAdjust  // canal de ajuste de color general (curva/hsl/brillo/etc.)
};

// Invariante: clips_ ordenados por start, sin solapes.
class Track {
public:
    Track() = default;
    explicit Track(TrackType type) : type_(type) {}
    // El transform de la CAPA se copia también: sin esto, cada copia del
    // historial (COW) perdía el transform de la pista y la segunda edición
    // partía de una pista sin transform.
    Track(const Track& o) : muted(o.muted), locked(o.locked), ducked(o.ducked),
                            tpx(o.tpx), tpy(o.tpy), tsx(o.tsx), tsy(o.tsy), trot(o.trot),
                            topacity(o.topacity), tax(o.tax), tay(o.tay),
                            type_(o.type_), nextId_(o.nextId_) { // deep copy para COW
        clips_.reserve(o.clips_.size());
        for (auto& c : o.clips_) clips_.push_back(c->deepCopy());
    }
    Track& operator=(const Track&) = delete;

    TrackType type() const { return type_; }
    void setType(TrackType t) { type_ = t; }

    // Silenciar el canal completo. Solo tiene efecto sonoro real en tracks
    // que contribuyen audio (Audio, y Main/Secondary si su fuente trae
    // pista de audio embebida — ver AudioMixer). En tracks de video puro no
    // hace nada visualmente, es deliberadamente independiente de
    // Track::setType/visibilidad.
    bool muted = false;
    // Pista bloqueada: el cierre de hueco sincronizado (borrar, velocidad) no la mueve.
    bool locked = false;
    // Pista que CEDE: su audio baja cuando hay voz (sidechain). Es el
    // opposite-track del ducking: la música se marca así y el resto (el
    // audio de los videos, la voz de otra pista) es lo que la hace bajar.
    bool ducked = false;
    // El TRANSFORM de la CAPA: se compone con el de cada clip (la pista es
    // su padre). Son propiedades animables (como las del clip), así que la
    // capa se puede animar: se le pone una clave en el cabezal y se mueve
    // sola. Sin animación, es la identidad.
    //   tpx/tpy: desplazamiento (fracciones del lienzo, como Clip::px/py)
    //   tsx/tsy: escala (1 = sin cambio) · trot: giro (radianes)
    Property<float> tpx{0.f}, tpy{0.f}, tsx{1.f}, tsy{1.f}, trot{0.f};
    // La opacidad de la CAPA: se multiplica con la de cada clip.
    Property<float> topacity{1.f};
    // El ANCLAJE de la capa: el pivote del giro y la escala (como el del
    // clip, pero de toda la pista).
    Property<float> tax{0.f}, tay{0.f};
    bool hasLayerTransform() const {
        return !tpx.keys().empty() || !tpy.keys().empty() || !tsx.keys().empty() ||
               !tsy.keys().empty() || !trot.keys().empty() || !topacity.keys().empty() ||
               !tax.keys().empty() || !tay.keys().empty();
    }
    // La matriz de la pista (el padre de sus clips) en el instante t. Misma
    // fórmula que Clip::buildTransform (con aspect para girar en píxeles reales).
    Mat3 buildTransform(TimeUs t, float aspect = 1.f) const {
        const float rot = trot.evaluate(t);
        const float c = std::cos(rot), s = std::sin(rot);
        const float k = aspect > 0.f ? aspect : 1.f;
        const float scx = tsx.evaluate(t), scy = tsy.evaluate(t);
        const float m0 = scx * c, m1 = scx * s / k, m3 = -scy * s * k, m4 = scy * c;
        float tx = tpx.evaluate(t), ty = tpy.evaluate(t);
        // El pivote: t + a − L·a (igual que en el clip).
        const float ax = tax.evaluate(t), ay = tay.evaluate(t);
        if (ax != 0.f || ay != 0.f) {
            tx += ax - (m0 * ax + m3 * ay);
            ty += ay - (m1 * ax + m4 * ay);
        }
        return {{ m0, m1, 0.f, m3, m4, 0.f, tx, ty, 1.f }};
    }

    Clip* clipAt(TimeUs t) const;
    Clip* find(ClipId id) const;

    // inserta manteniendo orden; recorta solapes (overwrite editing)
    Clip* insert(std::unique_ptr<Clip> c);
    // Inserta SIN tocar los clips vecinos existentes (nunca los recorta):
    // si el punto de inserción cae dentro de un hueco más chico que
    // c->duration, es el clip ENTRANTE el que se achica para caber en el
    // hueco libre, no el vecino. Usado por los bloques del track Effects
    // (ver Engine::addEffectClip) — a diferencia de insert()/resolveOverlaps
    // (pensado para overwrite editing de video), acá NO queremos que crear
    // un bloque de efecto dañe al vecino. Bug real que esto arregla: antes,
    // al crear un efecto sobre/junto a otro clip (p.ej. la capa de "Ajustes
    // generales" que cubre todo el timeline), resolveOverlaps recortaba ese
    // vecino EXACTO a los bordes del nuevo clip, dejando lo=hi=start propio
    // en Engine::moveClip — el bloque recién creado quedaba sin ningún
    // margen para moverse ("pegado" a su punto de creación). Retorna
    // nullptr si no hay hueco (duration resultante <= 0).
    Clip* insertNonDestructive(std::unique_ptr<Clip> c);
    std::unique_ptr<Clip> remove(ClipId id);
    bool moveClip(ClipId id, TimeUs newStart);

    TimeUs duration() const;
    void refreshTransitions();

    // Reserve against every track before an overwrite creates implicit fragments.
    void reserveClipIds(ClipId firstFree) { nextId_ = std::max<uint64_t>(nextId_, firstFree); }

    std::vector<std::unique_ptr<Clip>> clips_;

private:
    void resolveOverlaps(Clip& incoming);
    ClipId allocateClipId();
    TrackType type_ = TrackType::Main;
    uint64_t nextId_ = 1;
};

} // namespace dcore
