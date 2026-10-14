#pragma once
#include "time.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace dcore {
// Round the absolute frame time once. Multiplying a truncated frame duration
// accumulates drift and samples the preceding source frame at CFR boundaries.
inline TimeUs frameTimeUs(int64_t frame, double fps) {
    if (frame <= 0 || !std::isfinite(fps) || fps <= 0) return 0;
    const long double us = static_cast<long double>(frame) * kSecondUs / fps;
    if (us >= static_cast<long double>(std::numeric_limits<TimeUs>::max()))
        return std::numeric_limits<TimeUs>::max();
    return static_cast<TimeUs>(std::round(us));
}

inline int64_t frameCountForDuration(TimeUs duration, double fps) {
    if (duration <= 0 || !std::isfinite(fps) || fps <= 0) return 0;
    const long double count = std::ceil(static_cast<long double>(duration) * fps / kSecondUs);
    if (count >= static_cast<long double>(std::numeric_limits<int64_t>::max()))
        return std::numeric_limits<int64_t>::max();
    int64_t frames = std::max<int64_t>(1, static_cast<int64_t>(count));
    // Clips use an exclusive end; never request a rounded timestamp at that end.
    if (frames > 1 && frameTimeUs(frames - 1, fps) >= duration) --frames;
    return frames;
}
} // namespace dcore
