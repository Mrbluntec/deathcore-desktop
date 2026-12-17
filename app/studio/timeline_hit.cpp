// ESCRITORIO · Estudio: la prueba de impacto del lienzo de la línea de tiempo.
#include "timeline_hit.h"
#include <algorithm>
#include <cmath>

namespace dcore::studio {

TimelineHit timelineHitTest(const TimelineHitScene& scene, const QPointF& pos) {
    TimelineHit h;
    const TimelineLayout* layout = scene.layout;
    if (!layout) return h;

    // 0. Los tiradores del área de trabajo (In/Out): SÓLO en la regla.
    //    La bandera se dibuja arriba y es lo que se agarra (como en Premiere).
    //    En las pistas NO hay tirador: el área de trabajo es sólo el apagado.
    //    (Con tirador en toda la altura, sus 12 px se comían los clics de los
    //    clips, de sus claves y de los marcadores: un clip cuyo borde caía
    //    bajo el In no se podía ni seleccionar ni recortar.)
    if (scene.workEndUs > 0.0 && pos.y() <= TimelineLayout::kRulerHeight) {
        const double wx0 = TimelineLayout::xOf(scene.workStartUs, scene.pps, scene.scrollX);
        const double wx1 = TimelineLayout::xOf(scene.workEndUs, scene.pps, scene.scrollX);
        if (std::abs(pos.x() - wx0) <= kWorkRulerHitPx) {
            h.kind = TimelineHitKind::WorkIn;
            return h;
        }
        if (std::abs(pos.x() - wx1) <= kWorkRulerHitPx) {
            h.kind = TimelineHitKind::WorkOut;
            return h;
        }
    }

    // 1. Regla y marcadores
    if (pos.y() <= TimelineLayout::kRulerHeight) {
        if (pos.y() <= kMarkerBandPx) {
            for (int mi = 0; mi < scene.markers.size(); ++mi) {
                const double mx = TimelineLayout::xOf(
                    scene.markers[mi].toMap().value(QStringLiteral("t")).toDouble(), scene.pps, scene.scrollX);
                if (std::abs(pos.x() - mx) <= kMarkerHitPx) {
                    h.kind = TimelineHitKind::Marker;
                    h.markerIndex = mi;
                    return h;
                }
            }
        }
        h.kind = TimelineHitKind::Ruler;
        return h;
    }

    const double contentY = pos.y() - TimelineLayout::kRulerHeight + scene.scrollY;

    // 2. Sub-filas de propiedades (keyframes individuales)
    const int subIdx = layout->subRowIndexAtY(contentY);
    if (subIdx >= 0) {
        const auto& sub = layout->subRows()[static_cast<size_t>(subIdx)];
        for (const QVariant& kv : sub.keys) {
            const QVariantList tuple = kv.toList();
            if (tuple.isEmpty()) continue;
            const double kt = tuple[0].toDouble();
            const double kx = TimelineLayout::xOf(kt, scene.pps, scene.scrollX);
            if (std::abs(pos.x() - kx) <= kKeyHitPx) {
                h.kind = TimelineHitKind::PropKeyframe;
                h.subRowIndex = subIdx;
                h.clipId = sub.clipId;
                h.propKey = sub.propKey;
                h.keyTimeUs = kt;
                return h;
            }
        }
        return h;
    }

    // 3. Pistas y clips
    const int rowIdx = layout->rowIndexAtY(contentY);
    if (rowIdx < 0) return h;
    h.rowIndex = rowIdx;

    const auto& row = layout->rows()[static_cast<size_t>(rowIdx)];
    if (row.placeholder) return h;

    for (int i = 0; i < row.clips.size(); ++i) {
        const QVariantMap c = row.clips[i].toMap();
        const double startUs = c.value(QStringLiteral("start")).toDouble();
        const double durUs = c.value(QStringLiteral("duration")).toDouble();
        const double x0 = TimelineLayout::xOf(startUs, scene.pps, scene.scrollX);
        const double x1 = std::max(x0 + 4.0, TimelineLayout::xOf(startUs + durUs, scene.pps, scene.scrollX));
        if (pos.x() < x0 - 2.0 || pos.x() > x1 + 2.0) continue;

        h.clipId = c.value(QStringLiteral("id")).toInt();
        h.clip = c;

        // Comprobar diamantes de keyframes resumen en el borde inferior del clip
        const double clipBottomContentY = row.y + row.height - 4.0;
        if (std::abs(contentY - (clipBottomContentY - 6.0)) <= 7.0) {
            for (const QVariant& kv : c.value(QStringLiteral("keyframes")).toList()) {
                const double kt = kv.toDouble();
                const double kx = TimelineLayout::xOf(kt, scene.pps, scene.scrollX);
                if (std::abs(pos.x() - kx) <= kKeyHitPx) {
                    h.kind = TimelineHitKind::ClipKeyframe;
                    h.keyTimeUs = kt;
                    return h;
                }
            }
        }

        // Comprobar zona de transición al final del clip
        const double transDur = c.value(QStringLiteral("transitionDur")).toDouble();
        if (c.value(QStringLiteral("transitionOut")).toInt() > 0 && transDur > 0.0 && i + 1 < row.clips.size()) {
            const double tw = std::min(x1 - x0, (transDur / 1e6) * scene.pps);
            const bool centered = c.value(QStringLiteral("transitionAlign")).toInt() != 0;
            const double tx0 = centered ? (x1 - tw * 0.5) : (x1 - tw);
            const double tx1 = tx0 + tw;
            if (pos.x() >= tx0 && pos.x() <= tx1 && contentY >= row.y + 18.0) {
                h.kind = TimelineHitKind::Transition;
                h.neighborId = row.clips[i + 1].toMap().value(QStringLiteral("id")).toInt();
                return h;
            }
        }

        const double clipW = x1 - x0;
        if (clipW >= 18.0) {
            if (pos.x() - x0 <= kEdgeHitPx) {
                if (i > 0) {
                    const QVariantMap prev = row.clips[i - 1].toMap();
                    const double prevEnd = prev.value(QStringLiteral("start")).toDouble() +
                                           prev.value(QStringLiteral("duration")).toDouble();
                    if (std::abs(prevEnd - startUs) < 40000.0) {
                        h.kind = TimelineHitKind::RollEdge;
                        h.neighborId = h.clipId;
                        h.clipId = prev.value(QStringLiteral("id")).toInt();
                        h.clip = prev;
                        return h;
                    }
                }
                h.kind = TimelineHitKind::TrimLeft;
                return h;
            }
            if (x1 - pos.x() <= kEdgeHitPx) {
                if (i + 1 < row.clips.size()) {
                    const QVariantMap next = row.clips[i + 1].toMap();
                    const double nextStart = next.value(QStringLiteral("start")).toDouble();
                    if (std::abs((startUs + durUs) - nextStart) < 40000.0) {
                        h.kind = TimelineHitKind::RollEdge;
                        h.neighborId = next.value(QStringLiteral("id")).toInt();
                        return h;
                    }
                }
                h.kind = TimelineHitKind::TrimRight;
                return h;
            }
        }
        h.kind = TimelineHitKind::ClipBody;
        return h;
    }
    return h;
}

} // namespace dcore::studio
