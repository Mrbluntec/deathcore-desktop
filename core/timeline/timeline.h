#pragma once
#include "track.h"
#include "layer3d.h"
#include <vector>
#include <memory>

namespace dcore {

using TrackId = uint32_t;

// Edición no destructiva: todas las ops mutan datos, cero GPU.
class Timeline {
public:
    Timeline() = default;
    Timeline(const Timeline& o) { // deep copy para snapshots COW
        for (auto& t : o.video_) video_.push_back(std::make_unique<Track>(*t));
        for (auto& t : o.audio_) audio_.push_back(std::make_unique<Track>(*t));
        camera = o.camera;
        light  = o.light;
    }
    Timeline& operator=(const Timeline&) = delete;

    // La CÁMARA y la LUZ 3D de la composición (fase 3 · el 3D). Con ellas, las
    // capas 3D se proyectan en perspectiva, se ordenan por su profundidad y
    // reciben sombreado 3D ✓ (ver core/timeline/layer3d.h).
    Camera3DData camera;
    Light3DData  light;

    TrackId addVideoTrack(TrackType type = TrackType::Main); // índice 0 = fondo, N = frente
    TrackId addAudioTrack();

    // Segundo índice paralelo por conveniencia; no reemplaza addVideoTrack.
    TrackId addSecondaryTrack() { return addVideoTrack(TrackType::Secondary); }
    TrackId addEffectsTrack()   { return addVideoTrack(TrackType::Effects); }
    TrackId addColorAdjustTrack() { return addVideoTrack(TrackType::ColorAdjust); }
    TrackId addTextTrack()      { return addVideoTrack(TrackType::Text); }
    TrackId addFreeformTrack()  { return addVideoTrack(TrackType::Freeform); }
    // Fase B1: la pista de las capas de cámara (como en After Effects ✓).
    TrackId addCameraTrack()    { return addVideoTrack(TrackType::Camera); }

    Clip* splitAt(TrackId tr, TimeUs t);   // retorna mitad derecha o nullptr
    // Pedido: cortar la capa SELECCIONADA (ajuste/efecto/audio/video), no
    // toda la pista. Busca el clip por id en video_ y audio_, y si el
    // playhead cae dentro de el lo divide en dos. Usa insertNonDestructive
    // (nunca recorta vecinos — clave para bloques de Effects/ColorAdjust
    // donde el vecino ES otro ajuste del usuario). Retorna la mitad derecha.
    Clip* splitClipAt(ClipId id, TimeUs t);
    bool moveClip(TrackId from, TrackId to, ClipId id, TimeUs newStart);
    // Fase R ("Traer al frente"/"Enviar atrás" de overlays, estilo
    // AuraPlay): reordena la PISTA ENTERA dentro de video_ (no mueve clips
    // individuales entre pistas) — a propósito, porque Track::insert()
    // recorta/borra lo que se solape (resolveOverlaps, ver track.cpp), y un
    // clip de overlay/PiP casi siempre se solapa EN TIEMPO con el contenido
    // de otra pista (esa es la gracia del PiP). Mover solo el CLIP sería
    // destructivo; mover la PISTA completa cambia el orden de pintado
    // (índice = z-order, ver frame_renderer.cpp "painter: fondo → frente")
    // sin tocar el contenido de ninguna pista.
    void moveVideoTrack(TrackId fromIdx, TrackId toIdx);
    // Fase 3b (2026-09-26): intercambia dos pistas de video in situ (las demás no se
    // desplazan). Usado por Engine::moveLayer para reordenar capas paso a paso.
    void swapVideoTracks(TrackId a, TrackId b);
    // isAudioTrack: video_ y audio_ son DOS espacios de TrackId paralelos e
    // independientes (cada uno empieza en 0) — sin este flag, addClip no
    // tenía forma de distinguir "track de video 0" de "track de audio 0",
    // y de hecho SIEMPRE insertaba en video_ (bug real: hasta esta fase no
    // existía ningún camino para agregar un clip a una pista de audio,
    // pese a que AudioMixer ya recorre audioTracks() desde la Fase 1 —
    // simplemente nunca tenía nada adentro). Default false = comportamiento
    // IDÉNTICO al anterior para todo el código existente que no pasa el flag.
    bool removeClip(TrackId tr, ClipId id, bool ripple, bool isAudioTrack = false);
    // Loading restores authored overlaps verbatim; interactive insertion uses overwrite editing.
    Clip* addClip(TrackId tr, std::unique_ptr<Clip> c, bool isAudioTrack = false, bool overwrite = true);
    ClipId nextClipId() const;
    bool setClipSpeed(ClipId id, double speed, TimeUs sourceDuration);
    bool trimClip(ClipId id, bool left, TimeUs boundary, TimeUs sourceDuration);
    // Roll (Premiere): la unión entre dos clips PEGADOS se mueve; el de la
    // izquierda se estira y el de la derecha se recorta, sin que nada más se
    // mueva (el recorte normal propaga, así que no puede expresarlo).
    bool rollClips(ClipId leftId, ClipId rightId, TimeUs boundary);
    // Slide (Premiere): el clip se desliza y sus dos vecinos pegados se
    // estiran para tapar el hueco. La duración de la pista no cambia.
    bool slideClip(ClipId id, TimeUs newStart);

    // La sincronía: cuando una pista se contrae o se expande, lo que empieza
    // en o después de `from` en las OTRAS pistas se desplaza `delta` con ella
    // (las bloqueadas no). Es pública porque el planificador de la
    // auto-edición tiene que SIMULAR esta misma mecánica: si la copiara, el
    // plan anunciaría un recorte y saldría otro en cuanto el motor cambiara.
    void rippleLinkedTracks(const Track* origin, TimeUs from, TimeUs delta);

    TimeUs duration() const;

    // Memoria aproximada del proyecto (clips, claves animables y efectos).
    // El historial de deshacer se acota con esto: 100 copias profundas de un
    // proyecto grande son cientos de megabytes.
    size_t footprintBytes() const {
        size_t n = sizeof(Timeline);
        for (const auto* tracks : {&videoTracks(), &audioTracks()})
            for (const auto& t : *tracks) {
                n += 128;                                  // la pista
                for (const auto& c : t->clips_) if (c) n += c->footprintBytes();
            }
        return n;
    }

    const std::vector<std::unique_ptr<Track>>& videoTracks() const { return video_; }
    const std::vector<std::unique_ptr<Track>>& audioTracks() const { return audio_; }

    // Acceso mutable puntual (ej. Track::muted) sin exponer los vectores
    // completos como no-const — evita que un caller reordene/borre tracks
    // por fuera de las operaciones ya definidas arriba.
    Track* findTrackMut(bool isAudioTrack, TrackId id) {
        return track(isAudioTrack ? audio_ : video_, id);
    }

private:
    Track* track(std::vector<std::unique_ptr<Track>>& v, TrackId id);
    std::vector<std::unique_ptr<Track>> video_, audio_;
};

} // namespace dcore
