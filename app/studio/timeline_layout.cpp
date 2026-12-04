// ESCRITORIO · Estudio: cálculo de bandas verticales del timeline.
#include "timeline_layout.h"
#include <algorithm>

namespace dcore::studio {

void TimelineLayout::rebuild(const QVariantList& tracks, double rowHeight) {
    rows_.clear();
    rows_.reserve(static_cast<size_t>(tracks.size()));
    const double h = std::clamp(rowHeight, kMinRowHeight, kMaxRowHeight);

    double y = 0.0;
    bool seenVideo = false;
    hasDivider_ = false;
    dividerY_ = -1.0;

    for (int i = 0; i < tracks.size(); ++i) {
        const QVariantMap m = tracks[i].toMap();
        const bool isAudio = m.value(QStringLiteral("isAudio")).toBool();
        if (!isAudio) {
            seenVideo = true;
        } else if (seenVideo && !hasDivider_) {
            dividerY_ = y;
            hasDivider_ = true;
            y += kDivider;
        }

        TimelineRow row;
        row.modelIndex = i;
        row.trackIndex = m.value(QStringLiteral("index")).toInt();
        row.isAudio = isAudio;
        row.placeholder = m.value(QStringLiteral("placeholder")).toBool();
        row.locked = m.value(QStringLiteral("locked")).toBool();
        row.muted = m.value(QStringLiteral("muted")).toBool();
        row.ducked = m.value(QStringLiteral("ducked")).toBool();
        row.kind = m.value(QStringLiteral("kind")).toString();
        row.label = m.value(QStringLiteral("label")).toString();
        row.name = m.value(QStringLiteral("name")).toString();
        row.y = y;
        row.height = h;
        row.clips = m.value(QStringLiteral("clips")).toList();
        rows_.push_back(std::move(row));
        y += h + kGap;
    }

    contentHeight_ = y + 12.0;
}

int TimelineLayout::rowIndexAtY(double contentY) const {
    if (contentY < 0.0) return -1;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const auto& r = rows_[static_cast<size_t>(i)];
        if (contentY >= r.y && contentY <= r.y + r.height + kGap) return i;
    }
    return -1;
}

const TimelineRow* TimelineLayout::rowForTrack(int trackIndex, bool isAudio) const {
    for (const auto& r : rows_) {
        if (!r.placeholder && r.trackIndex == trackIndex && r.isAudio == isAudio) return &r;
    }
    return nullptr;
}

} // namespace dcore::studio
