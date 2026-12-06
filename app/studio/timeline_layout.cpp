// ESCRITORIO · Estudio: cálculo de bandas verticales del timeline (pistas + sub-filas de keyframes).
#include "timeline_layout.h"
#include <algorithm>

namespace dcore::studio {

namespace {

struct PropSpec {
    const char* key;
    const char* label;
};

constexpr PropSpec kOrderedProps[] = {
    {"pos_x", "Posición X"},
    {"pos_y", "Posición Y"},
    {"pos_z", "Posición Z"},
    {"scale_x", "Escala X"},
    {"scale_y", "Escala Y"},
    {"rotation", "Giro"},
    {"rot_x", "Giro X"},
    {"rot_y", "Giro Y"},
    {"rot_z", "Giro Z"},
    {"opacity", "Opacidad"},
    {"anchor_x", "Ancla X"},
    {"anchor_y", "Ancla Y"},
    {"anchor_z", "Ancla Z"},
    {"trim_start", "Recorte inicio"},
    {"trim_end", "Recorte fin"},
    {"trim_offset", "Recorte giro"},
    {"volume", "Volumen"},
    {"eq_low", "EQ Graves"},
    {"eq_mid", "EQ Medios"},
    {"eq_high", "EQ Agudos"},
    {"pitch", "Tono"},
};

} // namespace

void TimelineLayout::rebuild(const QVariantList& tracks, double rowHeight, const QSet<int>& expandedRows) {
    rows_.clear();
    subRows_.clear();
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

        // Detectar si algún clip de la pista tiene propiedades animadas
        for (const QVariant& cv : row.clips) {
            const QVariantMap cm = cv.toMap();
            if (!cm.value(QStringLiteral("keyframes")).toList().isEmpty()) {
                row.hasKeyframes = true;
                break;
            }
            const QVariantMap props = cm.value(QStringLiteral("props")).toMap();
            for (const auto& ps : kOrderedProps) {
                const QVariantList ks = props.value(QString::fromLatin1(ps.key)).toMap().value(QStringLiteral("keys")).toList();
                if (!ks.isEmpty()) {
                    row.hasKeyframes = true;
                    break;
                }
            }
            if (row.hasKeyframes) break;
        }

        row.expanded = row.hasKeyframes && expandedRows.contains(i);
        rows_.push_back(row);
        y += h + kGap;

        // Si la pista está desplegada, añadir sub-filas de propiedades con claves
        if (row.expanded) {
            for (const QVariant& cv : row.clips) {
                const QVariantMap cm = cv.toMap();
                const int cid = cm.value(QStringLiteral("id")).toInt();
                const QVariantMap props = cm.value(QStringLiteral("props")).toMap();
                for (const auto& ps : kOrderedProps) {
                    const QString key = QString::fromLatin1(ps.key);
                    const QVariantList ks = props.value(key).toMap().value(QStringLiteral("keys")).toList();
                    if (ks.isEmpty()) continue;
                    TimelineSubRow sub;
                    sub.parentModelIndex = i;
                    sub.clipId = cid;
                    sub.propKey = key;
                    sub.propLabel = QString::fromUtf8(ps.label);
                    sub.y = y;
                    sub.height = kSubRowHeight;
                    sub.keys = ks;
                    subRows_.push_back(std::move(sub));
                    y += kSubRowHeight + kGap;
                }
            }
        }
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

int TimelineLayout::subRowIndexAtY(double contentY) const {
    if (contentY < 0.0) return -1;
    for (int i = 0; i < static_cast<int>(subRows_.size()); ++i) {
        const auto& s = subRows_[static_cast<size_t>(i)];
        if (contentY >= s.y && contentY <= s.y + s.height + kGap) return i;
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
