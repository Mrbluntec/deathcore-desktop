#pragma once
#include "clip.h"

namespace dcore {

// Caption restyling replaces the raster texture, but motion remains a clip edit.
// Keep its keys and move them with edited cue times; vertical motion follows
// the new style anchor instead of jumping to the centre of the video.
inline void preserveCaptionMotion(Clip& replacement, const Clip& previous) {
    if (!replacement.text.isCaption || !previous.text.isCaption || previous.duration <= 0) return;
    const float oldAnchor = previous.text.captionAnchorY.value_or(
        previous.py.evaluate(previous.start + previous.duration / 2));
    const float newAnchor = replacement.py.evaluate(replacement.start);
    auto copy = [&](Property<float>& to, const Property<float>& from, float offset = 0.f) {
        auto keys = from.keys();
        for (auto& key : keys) {
            const long double local = static_cast<long double>(key.t - previous.start);
            key.t = replacement.start + static_cast<TimeUs>(std::llround(
                local * replacement.duration / previous.duration));
            key.value += offset;
        }
        to.setKeys(std::move(keys));
    };
    copy(replacement.opacity, previous.opacity);
    copy(replacement.px, previous.px);
    copy(replacement.rot, previous.rot);
    copy(replacement.sx, previous.sx);
    copy(replacement.sy, previous.sy);
    if (previous.py.keys().size() > 1) copy(replacement.py, previous.py, newAnchor - oldAnchor);
    replacement.text.captionAnchorY = newAnchor;
}

} // namespace dcore
