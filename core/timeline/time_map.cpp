#include "time_map.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace dcore {

static TimeUs boundedTime(long double value) {
    if (value >= static_cast<long double>(std::numeric_limits<TimeUs>::max())) return std::numeric_limits<TimeUs>::max();
    if (value <= static_cast<long double>(std::numeric_limits<TimeUs>::min())) return std::numeric_limits<TimeUs>::min();
    return static_cast<TimeUs>(value);
}

void TimeMap::setConstant(double speed) {
    // Invalid numeric input must never reach floating-point to integer conversion.
    // kMaxAbsSpeed (ver time_map.h): tambien rechaza magnitudes finitas pero
    // absurdas que harian UB al castear a int64_t en toSource().
    bool ok = std::isfinite(speed) && std::abs(speed) <= kMaxAbsSpeed;
    segs_ = {{0, 0, ok ? speed : 1.0}};
}

void TimeMap::setKeyframes(const std::vector<std::pair<TimeUs, double>>& keys) {
    if (keys.empty()) { setConstant(1.0); return; }
    // Validate before mutation so failure preserves the previous mapping.
    for (size_t i = 0; i < keys.size(); ++i) {
        if (!std::isfinite(keys[i].second) || std::abs(keys[i].second) > kMaxAbsSpeed ||
            keys[i].first < 0 || (i > 0 && keys[i].first <= keys[i-1].first))
            throw std::invalid_argument("invalid time-map keyframes");
    }
    segs_.clear();
    // Invariante de segAt(): el dominio del TimeMap arranca en tlStart == 0.
    // Con la primera clave en t > 0, el intervalo [0, keys[0].first) necesita
    // un segmento propio — si no, upper_bound devolvía begin() para t <
    // keys[0].first y *(--it) era UB (ver segAt).
    if (keys.front().first > 0) segs_.push_back({0, 0, keys.front().second});
    TimeUs acc = boundedTime(static_cast<long double>(keys.front().first) * keys.front().second);
    for (size_t i = 0; i < keys.size(); ++i) {
        segs_.push_back({keys[i].first, acc, keys[i].second});
        if (i + 1 < keys.size()) {
            TimeUs span = keys[i + 1].first - keys[i].first;
            if (span < 0) throw std::invalid_argument("keys desordenados");
            acc = boundedTime(static_cast<long double>(acc) + static_cast<long double>(span) * keys[i].second);
        }
    }
}

const TimeMap::Seg& TimeMap::segAt(TimeUs t) const {
    // Dominio del TimeMap: t >= 0 (local al clip). trimClip extiende el
    // borde IZQUIERDO con cut < 0 (revelar footage anterior) y llama a
    // toSource(cut) — sin este clamp, upper_bound devolvía begin() y
    // *(--it) desreferenciaba begin()-1: UB (garbage en release, crash
    // posible). Con el clamp, toSource(neg) extrapola hacia atrás desde
    // el primer segmento, que es exactamente la semántica de "revelar
    // footage previo".
    if (t <= 0) return segs_.front();
    // último segmento con tlStart <= t
    auto it = std::upper_bound(segs_.begin(), segs_.end(), t,
        [](TimeUs v, const Seg& s){ return v < s.tlStart; });
    // Red de seguridad: el invariante "segs_[0].tlStart == 0" lo garantizan
    // setConstant/setKeyframes/setSegments, pero un fallo ahí no debe ser
    // UB — extrapolar desde el primer segmento es el mismo comportamiento.
    if (it == segs_.begin()) return segs_.front();
    return *(--it);
}

TimeUs TimeMap::toSource(TimeUs t) const {
    const Seg& s = segAt(t);
    return boundedTime(static_cast<long double>(s.srcStart) +
                       (static_cast<long double>(t) - s.tlStart) * s.speed);
}

double TimeMap::speedAt(TimeUs t) const { return segAt(t).speed; }

std::optional<TimeUs> TimeMap::timelineForSource(TimeUs source) const {
    for (size_t i = 0; i < segs_.size(); ++i) {
        if (segs_[i].speed <= 0 || (i && segs_[i].srcStart < segs_[i - 1].srcStart))
            return std::nullopt;
    }
    for (size_t i = 0; i < segs_.size(); ++i) {
        const auto& s = segs_[i];
        if (i + 1 == segs_.size() || source < segs_[i + 1].srcStart) {
            TimeUs result = boundedTime(static_cast<long double>(s.tlStart) +
                (static_cast<long double>(source) - s.srcStart) / s.speed);
            if (i + 1 < segs_.size()) result = std::min(result, segs_[i + 1].tlStart);
            return result;
        }
    }
    return std::nullopt;
}

TimeMap TimeMap::shifted(TimeUs delta) const {
    TimeMap m = *this;
    for (auto& s : m.segs_) s.tlStart += delta;
    return m;
}

TimeMap TimeMap::trimLeft(TimeUs cut) const {
    if (cut == 0) return *this;
    TimeUs baseSrc = toSource(cut);
    TimeMap m;
    m.segs_.clear();
    // Extending left reveals footage before the old origin. Keep every later
    // speed change at its original source position instead of moving it earlier.
    if (cut < 0) m.segs_.push_back({0, 0, speedAt(cut)});
    for (size_t i = 0; i < segs_.size(); ++i) {
        TimeUs nextTl = (i + 1 < segs_.size()) ? segs_[i + 1].tlStart : std::numeric_limits<TimeUs>::max();
        if (nextTl <= cut) continue;
        TimeUs segStartLocal = std::max<TimeUs>(0, segs_[i].tlStart - cut);
        TimeUs segSrcStart = toSource(std::max(cut, segs_[i].tlStart)) - baseSrc;
        m.segs_.push_back({segStartLocal, segSrcStart, segs_[i].speed});
    }
    if (m.segs_.empty()) m.segs_ = {{0, 0, 1.0}};
    return m;
}

} // namespace dcore
