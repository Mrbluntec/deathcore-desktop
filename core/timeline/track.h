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
    Track(const Track& o) : muted(o.muted), locked(o.locked), ducked(o.ducked), type_(o.type_), nextId_(o.nextId_) { // deep copy para COW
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
    // su padre). Sin animación a propósito: es el transform de la CAPA, y
    // animarlo exigiría claves a nivel de pista.
    //   tpx/tpy: desplazamiento (fracciones del lienzo, como Clip::px/py)
    //   tsx/tsy: escala (1 = sin cambio) · trot: giro (radianes)
    float tpx = 0.f, tpy = 0.f, tsx = 1.f, tsy = 1.f, trot = 0.f;
    bool hasLayerTransform() const {
        return tpx != 0.f || tpy != 0.f || tsx != 1.f || tsy != 1.f || trot != 0.f;
    }
    // La matriz de la pista (el padre de sus clips). Misma fórmula que
    // Clip::buildTransform, sin animación ni pivote.
    Mat3 buildTransform() const {
        const float c = std::cos(trot), s = std::sin(trot);
        const float m0 = tsx * c, m1 = tsx * s, m3 = -tsy * s, m4 = tsy * c;
        return {{ m0, m1, 0.f, m3, m4, 0.f, tpx, tpy, 1.f }};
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
