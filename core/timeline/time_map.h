#pragma once
#include "../time/time.h"
#include <cmath>
#include <vector>
#include <optional>

namespace dcore {

// Velocidad variable/reversa: mapeo timeline-local → source-time.
// Invariante: segs_ ordenado por tlStart; srcStart = ∫speed·dt acumulada.
class TimeMap {
public:
    struct Seg { TimeUs tlStart; TimeUs srcStart; double speed; };

    void setConstant(double speed);
    void setKeyframes(const std::vector<std::pair<TimeUs, double>>& keys);

    TimeUs toSource(TimeUs t) const;
    double speedAt(TimeUs t) const;
    // Inverse for forward playback. Reverse/frozen maps have no unique inverse.
    std::optional<TimeUs> timelineForSource(TimeUs source) const;

    TimeMap shifted(TimeUs delta) const; // re-anclaje tras split
    TimeMap trimLeft(TimeUs cut) const;  // recortar mapeo desde la izquierda (local cutUs)

    // acceso crudo a segmentos: usado por project_io para serializar/restaurar
    // el mapeo exacto (velocidad variable) sin pasar por setKeyframes.
    const std::vector<Seg>& segments() const { return segs_; }
    // Sanitiza contra datos corruptos (archivos de proyecto editados a mano,
    // truncados, o de una versión futura): segAt() exige el invariante
    // "segs_[0].tlStart == 0, tlStart estrictamente creciente" — sin esto,
    // un primer segmento con tlStart > 0 hacía que upper_bound devolviera
    // begin() y *(--it) desreferenciara begin()-1 (UB, ver time_map.cpp).
    // kMaxAbsSpeed: ademas de NaN/Inf, un proyecto corrupto/editado a mano
    // puede traer una speed finita pero enorme (ej. 1e100). toSource()
    // calcula srcStart + TimeUs((t - tlStart) * speed) -- ese cast
    // double->int64_t con un valor fuera de rango de int64_t es UB (crash en
    // algunos ABI, PTS basura alimentado al decoder en otros). El rango de
    // uso real (la UI expone 0.25x-4x) esta muy por debajo de este tope;
    // 1000x es generoso sin arriesgar el cast. Compartido por setConstant/
    // setKeyframes/setSegments -- las tres puertas de entrada de speed.
    static constexpr double kMaxAbsSpeed = 1000.0;

    void setSegments(std::vector<Seg> s) {
        segs_.clear();
        TimeUs lastTl = -1;
        for (auto& seg : s) {
            if (!std::isfinite(seg.speed) || std::abs(seg.speed) > kMaxAbsSpeed ||
                seg.tlStart < 0 || seg.tlStart <= lastTl)
                continue; // descartar NaN/Inf/fuera de rango, tlStart negativo o desordenado
            if (segs_.empty() && seg.tlStart > 0)
                segs_.push_back({0, 0, seg.speed}); // invariante: dominio desde 0
            segs_.push_back(std::move(seg));
            lastTl = seg.tlStart;
        }
        if (segs_.empty()) segs_ = {{0, 0, 1.0}};
    }

private:
    const Seg& segAt(TimeUs t) const;
    std::vector<Seg> segs_{{0, 0, 1.0}};
};

} // namespace dcore
