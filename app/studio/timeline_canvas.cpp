// ESCRITORIO · Estudio: implementación del lienzo nativo de línea de tiempo (Fase 1 + Fase 2).
#include "timeline_canvas.h"
#include "media_strips.h"
#include "studio_controller.h"
#include <QCursor>
#include <QFont>
#include <QFontMetricsF>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

namespace dcore::studio {

namespace {

// Tokens de Theme.qml (Deathcore Studio)
const QColor kInk(0x06, 0x09, 0x0f);
const QColor kSubBg(0x09, 0x0c, 0x14);
const QColor kSurface0(0x0b, 0x0e, 0x17);
const QColor kSurface1(0x10, 0x15, 0x20);
const QColor kSurface2(0x16, 0x1d, 0x2b);
const QColor kLine(148, 180, 235, 22);
const QColor kLineStrong(148, 180, 235, 44);
const QColor kText1(0xf3, 0xf4, 0xf8);
const QColor kText3(0x8b, 0x91, 0xa3);
const QColor kInteractive(0x06, 0xd6, 0xa0);
const QColor kAccent(0x8b, 0x5c, 0xf6);
const QColor kDanger(0xff, 0x5a, 0x6e);
const QColor kSnap(0xff, 0xb5, 0x47);
const QColor kCyan(0x38, 0xbd, 0xf8);

QColor clipFillColor(const QString& clipKind, const QString& trackKind) {
    if (clipKind == QLatin1String("text") || trackKind == QLatin1String("text")) return QColor(0x43, 0x24, 0x7a);
    if (clipKind == QLatin1String("audio") || trackKind == QLatin1String("audio")) return QColor(0x0b, 0x2c, 0x25);
    if (clipKind == QLatin1String("comp")) return QColor(0x3a, 0x21, 0x6b);
    if (clipKind == QLatin1String("shape")) return QColor(0x4a, 0x1d, 0x6a);
    if (trackKind == QLatin1String("layer")) return QColor(0x3a, 0x21, 0x6b);
    return QColor(0x0e, 0x22, 0x36);
}

QColor clipAccentColor(const QString& clipKind, const QString& trackKind) {
    if (clipKind == QLatin1String("text") || trackKind == QLatin1String("text")) return QColor(0xa8, 0x55, 0xf7);
    if (clipKind == QLatin1String("audio") || trackKind == QLatin1String("audio")) return kInteractive;
    if (clipKind == QLatin1String("comp") || trackKind == QLatin1String("layer")) return kAccent;
    if (clipKind == QLatin1String("shape")) return QColor(0xc0, 0x84, 0xfc);
    return kCyan;
}

QColor keyframeColor(int interpMode) {
    if (interpMode == 0) return kCyan;        // lineal
    if (interpMode == 1) return kText3;       // mantener (hold)
    if (interpMode >= 5) return kAccent;      // pasarse / muelle / rebote
    return kSnap;                             // suave / acelerar / frenar
}

double niceRulerStep(double pps) {
    static constexpr double kSteps[] = {0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0};
    for (double s : kSteps) {
        if (s * pps >= 72.0) return s;
    }
    return 600.0;
}

QString formatRulerTime(double sec) {
    const int total = std::max(0, static_cast<int>(std::floor(sec + 1e-6)));
    const int m = total / 60;
    const int s = total % 60;
    const double frac = sec - std::floor(sec);
    if (frac > 0.05) {
        return QStringLiteral("%1:%2.%3")
            .arg(m)
            .arg(s, 2, 10, QLatin1Char('0'))
            .arg(static_cast<int>(std::round(frac * 10.0)) % 10);
    }
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

constexpr double kEdgeHitPx = 7.0;
constexpr double kKeyHitPx = 7.0;
constexpr double kSnapThresholdPx = 8.0;
// La franja que se puede agarrar alrededor de cada borde del área de
// trabajo: en la regla es más ancha (la bandera es pequeña) y en las pistas
// más estrecha (allí hay clips debajo).
constexpr double kWorkRulerHitPx = 8.0;
constexpr double kWorkTrackHitPx = 6.0;

} // namespace

TimelineCanvas::TimelineCanvas(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    setClip(true);

    autoscrollTimer_.setInterval(16);
    connect(&autoscrollTimer_, &QTimer::timeout, this, &TimelineCanvas::tickAutoscroll);

    if (auto* strips = MediaStrips::instance()) {
        connect(strips, &MediaStrips::updated, this, [this](quint32) { update(); });
    }
}

void TimelineCanvas::setRows(const QVariantList& r) {
    rows_ = r;
    rebuildLayout();
    emit dataChanged();
    update();
}

void TimelineCanvas::setSelectedClipId(int id) {
    if (selectedClipId_ == id) return;
    selectedClipId_ = id;
    emit selectionChanged();
    update();
}

void TimelineCanvas::setSelection(const QVariantList& sel) {
    selection_ = sel;
    emit selectionChanged();
    update();
}

void TimelineCanvas::setTool(const QString& t) {
    if (tool_ == t) return;
    tool_ = t;
    emit viewChanged();
    update();
}

void TimelineCanvas::setZoomTool(bool on) {
    if (zoomTool_ == on) return;
    zoomTool_ = on;
    if (on) setCursor(Qt::PointingHandCursor); else unsetCursor();
    emit viewChanged();
    update();
}

void TimelineCanvas::setSnapping(bool on) {
    if (snapping_ == on) return;
    snapping_ = on;
    emit viewChanged();
}

void TimelineCanvas::setPps(double v) {
    const double clamped = std::max(1.0, v);
    if (std::abs(pps_ - clamped) < 1e-6) return;
    pps_ = clamped;
    emit viewChanged();
    update();
}

void TimelineCanvas::setScrollX(double v) {
    const double clamped = std::max(0.0, v);
    if (std::abs(scrollX_ - clamped) < 1e-4) return;
    scrollX_ = clamped;
    emit scrollChanged();
    update();
}

void TimelineCanvas::setScrollY(double v) {
    const double clamped = std::max(0.0, v);
    if (std::abs(scrollY_ - clamped) < 1e-4) return;
    scrollY_ = clamped;
    emit scrollChanged();
    update();
}

void TimelineCanvas::setRowHeight(double v) {
    const double clamped = std::clamp(v, TimelineLayout::kMinRowHeight, TimelineLayout::kMaxRowHeight);
    if (std::abs(rowHeight_ - clamped) < 0.25) return;
    rowHeight_ = clamped;
    rebuildLayout();
    update();
}

void TimelineCanvas::setDurationUs(double v) {
    const double clamped = std::max(1e5, v);
    if (std::abs(durationUs_ - clamped) < 1.0) return;
    durationUs_ = clamped;
    emit viewChanged();
    update();
}

void TimelineCanvas::setPlayheadUs(double v) {
    const double clamped = std::max(0.0, v);
    if (std::abs(playheadUs_ - clamped) < 1.0) return;
    playheadUs_ = clamped;
    emit playheadChanged();
    update();
}

void TimelineCanvas::setWorkStartUs(double v) {
    if (std::abs(workStartUs_ - v) < 1.0) return;
    workStartUs_ = v;
    emit viewChanged();
    update();
}

void TimelineCanvas::setWorkEndUs(double v) {
    if (std::abs(workEndUs_ - v) < 1.0) return;
    workEndUs_ = v;
    emit viewChanged();
    update();
}

void TimelineCanvas::setFps(double v) {
    const double clamped = std::max(1.0, v);
    if (std::abs(fps_ - clamped) < 1e-4) return;
    fps_ = clamped;
    emit viewChanged();
    update();
}

void TimelineCanvas::setMarkers(const QVariantList& m) {
    markers_ = m;
    emit viewChanged();
    update();
}

double TimelineCanvas::rowY(int modelIndex) const {
    if (modelIndex < 0 || modelIndex >= static_cast<int>(layout_.rows().size())) return 0.0;
    return layout_.rows()[static_cast<size_t>(modelIndex)].y;
}

bool TimelineCanvas::rowHasKeyframes(int modelIndex) const {
    if (modelIndex < 0 || modelIndex >= static_cast<int>(layout_.rows().size())) return false;
    return layout_.rows()[static_cast<size_t>(modelIndex)].hasKeyframes;
}

bool TimelineCanvas::rowExpanded(int modelIndex) const {
    if (modelIndex < 0 || modelIndex >= static_cast<int>(layout_.rows().size())) return false;
    return layout_.rows()[static_cast<size_t>(modelIndex)].expanded;
}

void TimelineCanvas::toggleRowExpanded(int modelIndex) {
    if (expandedRows_.contains(modelIndex)) expandedRows_.remove(modelIndex);
    else expandedRows_.insert(modelIndex);
    rebuildLayout();
    update();
}

QVariantList TimelineCanvas::subRowsModel() const {
    QVariantList out;
    out.reserve(static_cast<qsizetype>(layout_.subRows().size()));
    for (const auto& sub : layout_.subRows()) {
        out.push_back(QVariantMap{
            {QStringLiteral("parentModelIndex"), sub.parentModelIndex},
            {QStringLiteral("clipId"), sub.clipId},
            {QStringLiteral("propKey"), sub.propKey},
            {QStringLiteral("propLabel"), sub.propLabel},
            {QStringLiteral("y"), sub.y},
            {QStringLiteral("height"), sub.height},
            {QStringLiteral("keyCount"), int(sub.keys.size())},
        });
    }
    return out;
}

void TimelineCanvas::rebuildLayout() {
    layout_.rebuild(rows_, rowHeight_, expandedRows_);
    emit layoutChanged();
}

TimelineCanvas::Hit TimelineCanvas::hitTest(const QPointF& pos) const {
    Hit h;
    // 0. Los tiradores del área de trabajo (In/Out). Van por delante de todo:
    //    son una franja estrecha alrededor de cada borde (en la regla, donde
    //    está la bandera; y en las pistas, para poder agarrarlos sin subir a
    //    la regla). Sin área de trabajo no hay tiradores: el rango es toda la
    //    composición.
    if (hasWorkArea()) {
        const double wx0 = TimelineLayout::xOf(workStartNow(), pps_, scrollX_);
        const double wx1 = TimelineLayout::xOf(workEndNow(), pps_, scrollX_);
        const double margen = (pos.y() <= TimelineLayout::kRulerHeight) ? kWorkRulerHitPx : kWorkTrackHitPx;
        if (std::abs(pos.x() - wx0) <= margen) {
            h.kind = HitKind::WorkIn;
            return h;
        }
        if (std::abs(pos.x() - wx1) <= margen) {
            h.kind = HitKind::WorkOut;
            return h;
        }
    }

    // 1. Regla y marcadores
    if (pos.y() <= TimelineLayout::kRulerHeight) {
        if (pos.y() <= 15.0) {
            for (int mi = 0; mi < markers_.size(); ++mi) {
                const double mx = TimelineLayout::xOf(markers_[mi].toMap().value(QStringLiteral("t")).toDouble(), pps_, scrollX_);
                if (std::abs(pos.x() - mx) <= 7.0) {
                    h.kind = HitKind::Marker;
                    h.markerIndex = mi;
                    return h;
                }
            }
        }
        h.kind = HitKind::Ruler;
        return h;
    }

    const double contentY = pos.y() - TimelineLayout::kRulerHeight + scrollY_;

    // 2. Sub-filas de propiedades (keyframes individuales)
    const int subIdx = layout_.subRowIndexAtY(contentY);
    if (subIdx >= 0) {
        const auto& sub = layout_.subRows()[static_cast<size_t>(subIdx)];
        for (const QVariant& kv : sub.keys) {
            const QVariantList tuple = kv.toList();
            if (tuple.isEmpty()) continue;
            const double kt = tuple[0].toDouble();
            const double kx = TimelineLayout::xOf(kt, pps_, scrollX_);
            if (std::abs(pos.x() - kx) <= kKeyHitPx) {
                h.kind = HitKind::PropKeyframe;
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
    const int rowIdx = layout_.rowIndexAtY(contentY);
    if (rowIdx < 0) return h;
    h.rowIndex = rowIdx;

    const auto& row = layout_.rows()[static_cast<size_t>(rowIdx)];
    if (row.placeholder) return h;

    for (int i = 0; i < row.clips.size(); ++i) {
        const QVariantMap c = row.clips[i].toMap();
        const double startUs = c.value(QStringLiteral("start")).toDouble();
        const double durUs = c.value(QStringLiteral("duration")).toDouble();
        const double x0 = TimelineLayout::xOf(startUs, pps_, scrollX_);
        const double x1 = std::max(x0 + 4.0, TimelineLayout::xOf(startUs + durUs, pps_, scrollX_));
        if (pos.x() < x0 - 2.0 || pos.x() > x1 + 2.0) continue;

        h.clipId = c.value(QStringLiteral("id")).toInt();
        h.clip = c;

        // Comprobar diamantes de keyframes resumen en el borde inferior del clip
        const double clipBottomContentY = row.y + row.height - 4.0;
        if (std::abs(contentY - (clipBottomContentY - 6.0)) <= 7.0) {
            for (const QVariant& kv : c.value(QStringLiteral("keyframes")).toList()) {
                const double kt = kv.toDouble();
                const double kx = TimelineLayout::xOf(kt, pps_, scrollX_);
                if (std::abs(pos.x() - kx) <= kKeyHitPx) {
                    h.kind = HitKind::ClipKeyframe;
                    h.keyTimeUs = kt;
                    return h;
                }
            }
        }

        // Comprobar zona de transición al final del clip
        const double transDur = c.value(QStringLiteral("transitionDur")).toDouble();
        if (c.value(QStringLiteral("transitionOut")).toInt() > 0 && transDur > 0.0 && i + 1 < row.clips.size()) {
            const double tw = std::min(x1 - x0, (transDur / 1e6) * pps_);
            const bool centered = c.value(QStringLiteral("transitionAlign")).toInt() != 0;
            const double tx0 = centered ? (x1 - tw * 0.5) : (x1 - tw);
            const double tx1 = tx0 + tw;
            if (pos.x() >= tx0 && pos.x() <= tx1 && contentY >= row.y + 18.0) {
                h.kind = HitKind::Transition;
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
                        h.kind = HitKind::RollEdge;
                        h.neighborId = h.clipId;
                        h.clipId = prev.value(QStringLiteral("id")).toInt();
                        h.clip = prev;
                        return h;
                    }
                }
                h.kind = HitKind::TrimLeft;
                return h;
            }
            if (x1 - pos.x() <= kEdgeHitPx) {
                if (i + 1 < row.clips.size()) {
                    const QVariantMap next = row.clips[i + 1].toMap();
                    const double nextStart = next.value(QStringLiteral("start")).toDouble();
                    if (std::abs((startUs + durUs) - nextStart) < 40000.0) {
                        h.kind = HitKind::RollEdge;
                        h.neighborId = next.value(QStringLiteral("id")).toInt();
                        return h;
                    }
                }
                h.kind = HitKind::TrimRight;
                return h;
            }
        }
        h.kind = HitKind::ClipBody;
        return h;
    }
    return h;
}

double TimelineCanvas::snapTime(double candidateUs, int ignoreClipId, bool* snapped, double* guideUs) const {
    if (snapped) *snapped = false;
    if (!snapping_ || pps_ <= 0.0) return std::max(0.0, candidateUs);

    const double tolUs = (kSnapThresholdPx / pps_) * 1e6;
    double bestUs = candidateUs;
    double bestDist = tolUs;
    bool hit = false;

    auto consider = [&](double targetUs) {
        const double d = std::abs(candidateUs - targetUs);
        if (d < bestDist) {
            bestDist = d;
            bestUs = targetUs;
            hit = true;
        }
    };

    consider(0.0);
    consider(playheadUs_);
    if (workEndUs_ > 0.0) {
        // El tirador que se arrastra no se engancha a sí mismo (si no, no
        // se despegaría de su sitio); el otro extremo sí es un imán.
        if (drag_.mode != DragMode::WorkIn) consider(workStartUs_);
        if (drag_.mode != DragMode::WorkOut) consider(workEndUs_);
    }
    for (const QVariant& mv : markers_) {
        consider(mv.toMap().value(QStringLiteral("t")).toDouble());
    }
    for (const auto& row : layout_.rows()) {
        for (const QVariant& cv : row.clips) {
            const QVariantMap c = cv.toMap();
            if (c.value(QStringLiteral("id")).toInt() == ignoreClipId) continue;
            const double st = c.value(QStringLiteral("start")).toDouble();
            const double en = st + c.value(QStringLiteral("duration")).toDouble();
            consider(st);
            consider(en);
        }
    }

    if (snapped) *snapped = hit;
    if (guideUs && hit) *guideUs = bestUs;
    return std::max(0.0, bestUs);
}

double TimelineCanvas::workStartNow() const {
    if (drag_.mode == DragMode::WorkIn || drag_.mode == DragMode::WorkOut) return drag_.workStartUs;
    return workStartUs_;
}

double TimelineCanvas::workEndNow() const {
    if (drag_.mode == DragMode::WorkIn || drag_.mode == DragMode::WorkOut) return drag_.workEndUs;
    return workEndUs_;
}

void TimelineCanvas::hoverMoveEvent(QHoverEvent* e) {
    if (drag_.mode != DragMode::None) return;
    const Hit h = hitTest(e->position());
    const bool hoverChanged = (h.kind != hover_.kind || h.clipId != hover_.clipId ||
                               h.subRowIndex != hover_.subRowIndex ||
                               std::abs(h.keyTimeUs - hover_.keyTimeUs) > 1.0);
    hover_ = h;

    if (h.kind == HitKind::Marker) {
        setCursor(Qt::PointingHandCursor);
    } else if (h.kind == HitKind::Ruler) {
        setCursor(Qt::IBeamCursor);
    } else if (tool_ == QLatin1String("cut")) {
        setCursor(Qt::CrossCursor);
    } else if (h.kind == HitKind::ClipKeyframe || h.kind == HitKind::PropKeyframe) {
        setCursor(Qt::SizeHorCursor);
    } else if (h.kind == HitKind::WorkIn || h.kind == HitKind::WorkOut) {
        setCursor(Qt::SizeHorCursor);
    } else if (h.kind == HitKind::TrimLeft || h.kind == HitKind::TrimRight || h.kind == HitKind::RollEdge) {
        setCursor(Qt::SplitHCursor);
    } else if (h.kind == HitKind::ClipBody || h.kind == HitKind::Transition) {
        setCursor(Qt::PointingHandCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }

    if (hoverChanged) update();
}

void TimelineCanvas::hoverLeaveEvent(QHoverEvent*) {
    if (drag_.mode == DragMode::None) {
        setCursor(Qt::ArrowCursor);
        if (hover_.kind != HitKind::None) {
            hover_ = Hit{};
            update();
        }
    }
}

void TimelineCanvas::mousePressEvent(QMouseEvent* e) {
    auto* S = StudioController::instance();
    if (!S) return;
    const QPointF pos = e->position();
    const Hit h = hitTest(pos);

    if (e->button() == Qt::RightButton) {
        if (h.kind == HitKind::Marker && h.markerIndex >= 0) {
            emit markerClicked(h.markerIndex, pos.x(), pos.y());
            return;
        }
        if (h.clipId > 0) {
            if (selectedClipId_ != h.clipId) emit clipSelected(h.clipId);
            emit clipContextMenuRequested(h.clipId, pos.x(), pos.y());
        }
        return;
    }

    if (e->button() != Qt::LeftButton) return;

    // La lupa: el clic acerca (⌥clic aleja) alrededor del punto; no selecciona ni mueve nada.
    if (zoomTool_) {
        emit zoomRequested((e->modifiers() & Qt::AltModifier) ? 0.5 : 2.0, pos.x());
        e->accept();
        return;
    }

    // Clic en marcador de la regla
    if (h.kind == HitKind::Marker && h.markerIndex >= 0) {
        emit markerClicked(h.markerIndex, pos.x(), pos.y());
        return;
    }

    // Tirador del área de trabajo (In/Out). NO es un gesto de edición: el
    // área de trabajo vive fuera del historial de deshacer (se guarda en el
    // .dcproj), así que aquí no hay beginGesture/endGesture.
    if (h.kind == HitKind::WorkIn || h.kind == HitKind::WorkOut) {
        drag_ = DragState{};
        drag_.mode = (h.kind == HitKind::WorkIn) ? DragMode::WorkIn : DragMode::WorkOut;
        drag_.workStartUs = workStartUs_;
        drag_.workEndUs = workEndUs_;
        drag_.startX = pos.x();
        drag_.startY = pos.y();
        drag_.lastX = pos.x();
        drag_.lastY = pos.y();
        drag_.pressUs = TimelineLayout::usOf(pos.x(), pps_, scrollX_);
        autoscrollTimer_.start();
        emit dragChanged();
        return;
    }

    // Clic en regla: mover cabezal (scrub)
    if (h.kind == HitKind::Ruler) {
        drag_ = DragState{};
        drag_.mode = DragMode::Scrub;
        drag_.lastX = pos.x();
        drag_.lastY = pos.y();
        S->seek(TimelineLayout::usOf(pos.x(), pps_, scrollX_));
        emit dragChanged();
        return;
    }

    // Arrastrar keyframe de propiedad (sub-fila) o resumen del clip
    if (h.kind == HitKind::PropKeyframe || h.kind == HitKind::ClipKeyframe) {
        emit clipSelected(h.clipId);
        drag_ = DragState{};
        drag_.mode = (h.kind == HitKind::PropKeyframe) ? DragMode::PropKeyframe : DragMode::ClipKeyframe;
        drag_.clipId = h.clipId;
        drag_.propKey = h.propKey;
        drag_.currentKeyUs = h.keyTimeUs;
        drag_.startX = pos.x();
        drag_.startY = pos.y();
        drag_.lastX = pos.x();
        drag_.lastY = pos.y();
        drag_.pressUs = TimelineLayout::usOf(pos.x(), pps_, scrollX_);
        autoscrollTimer_.start();
        emit dragChanged();
        return;
    }

    // Herramienta cuchilla
    if (tool_ == QLatin1String("cut") && h.clipId > 0) {
        bool sn = false;
        double guide = 0.0;
        const double tUs = snapTime(TimelineLayout::usOf(pos.x(), pps_, scrollX_), -1, &sn, &guide);
        S->seek(tUs);
        S->split(h.clipId);
        return;
    }

    // Espacio vacío: selección por lazo (marquee)
    if (h.clipId <= 0) {
        drag_ = DragState{};
        drag_.mode = DragMode::Marquee;
        drag_.startX = pos.x();
        drag_.startY = pos.y();
        drag_.lastX = pos.x();
        drag_.lastY = pos.y();
        marqueeRect_ = QRectF(pos, pos);
        emit dragChanged();
        update();
        return;
    }

    // Selección múltiple (Shift+clic)
    if (e->modifiers() & Qt::ShiftModifier) {
        QVariantList next = selection_;
        if (next.isEmpty() && selectedClipId_ > 0) next.push_back(selectedClipId_);
        const int idx = next.indexOf(h.clipId);
        if (idx >= 0) {
            next.removeAt(idx);
        } else {
            next.push_back(h.clipId);
        }
        emit selectionUpdated(next);
        emit clipSelected(h.clipId);
        return;
    }

    emit selectionUpdated({});
    emit clipSelected(h.clipId);

    // Iniciar arrastre de clip (Move, TrimLeft, TrimRight, Roll o Slide con Alt)
    drag_ = DragState{};
    drag_.clipId = h.clipId;
    drag_.neighborId = h.neighborId;
    drag_.fromRow = h.rowIndex;
    drag_.currentRow = h.rowIndex;
    drag_.isAudio = (h.rowIndex >= 0 && layout_.rows()[static_cast<size_t>(h.rowIndex)].isAudio);
    drag_.startX = pos.x();
    drag_.startY = pos.y();
    drag_.lastX = pos.x();
    drag_.lastY = pos.y();
    drag_.origStartUs = h.clip.value(QStringLiteral("start")).toDouble();
    drag_.origDurationUs = h.clip.value(QStringLiteral("duration")).toDouble();
    drag_.pressUs = TimelineLayout::usOf(pos.x(), pps_, scrollX_);

    if (h.kind == HitKind::TrimLeft) drag_.mode = DragMode::TrimLeft;
    else if (h.kind == HitKind::TrimRight) drag_.mode = DragMode::TrimRight;
    else if (h.kind == HitKind::RollEdge) drag_.mode = DragMode::Roll;
    else if (e->modifiers() & Qt::AltModifier) drag_.mode = DragMode::Slide;
    else drag_.mode = DragMode::Move;

    autoscrollTimer_.start();
    emit dragChanged();
}

void TimelineCanvas::mouseMoveEvent(QMouseEvent* e) {
    if (drag_.mode == DragMode::None) return;
    drag_.lastX = e->position().x();
    drag_.lastY = e->position().y();
    updateDrag(e->position());
}

void TimelineCanvas::updateDrag(const QPointF& pos) {
    auto* S = StudioController::instance();
    if (!S) return;

    if (drag_.mode == DragMode::Scrub) {
        S->seek(TimelineLayout::usOf(pos.x(), pps_, scrollX_));
        return;
    }

    if (drag_.mode == DragMode::Marquee) {
        if (std::hypot(pos.x() - drag_.startX, pos.y() - drag_.startY) > 4.0) drag_.moved = true;
        marqueeRect_ = QRectF(QPointF(drag_.startX, drag_.startY), pos).normalized();
        update();
        return;
    }

    // El área de trabajo NO es una edición: se arrastra fuera del historial de
    // deshacer, así que aquí no se abre ningún gesto.
    if (drag_.mode == DragMode::WorkIn || drag_.mode == DragMode::WorkOut) {
        updateWorkDrag(pos);
        return;
    }

    if (!drag_.moved) {
        if (std::hypot(pos.x() - drag_.startX, pos.y() - drag_.startY) < 3.0) return;
        drag_.moved = true;
        S->beginGesture();
        drag_.gestureOpen = true;
    }

    const double curUs = TimelineLayout::usOf(pos.x(), pps_, scrollX_);
    const double deltaUs = curUs - drag_.pressUs;
    bool snapped = false;
    double guide = 0.0;

    if (drag_.mode == DragMode::PropKeyframe) {
        const double targetUs = snapTime(std::max(0.0, curUs), -1, &snapped, &guide);
        if (std::abs(targetUs - drag_.currentKeyUs) >= 1000.0) {
            S->editKey(drag_.clipId, drag_.propKey, drag_.currentKeyUs, targetUs,
                       std::numeric_limits<double>::quiet_NaN(), false);
            drag_.currentKeyUs = targetUs;
        }
    } else if (drag_.mode == DragMode::ClipKeyframe) {
        const double targetUs = snapTime(std::max(0.0, curUs), -1, &snapped, &guide);
        if (std::abs(targetUs - drag_.currentKeyUs) >= 1000.0) {
            S->moveKeyframes(drag_.clipId, drag_.currentKeyUs, targetUs);
            drag_.currentKeyUs = targetUs;
        }
    } else if (drag_.mode == DragMode::Move) {
        double targetStart = std::max(0.0, drag_.origStartUs + deltaUs);
        bool snStart = false, snEnd = false;
        double gStart = 0.0, gEnd = 0.0;
        const double candStart = snapTime(targetStart, drag_.clipId, &snStart, &gStart);
        const double candEnd = snapTime(targetStart + drag_.origDurationUs, drag_.clipId, &snEnd, &gEnd);
        if (snStart && (!snEnd || std::abs(candStart - targetStart) <= std::abs(candEnd - (targetStart + drag_.origDurationUs)))) {
            targetStart = candStart;
            snapped = true;
            guide = gStart;
        } else if (snEnd) {
            targetStart = std::max(0.0, candEnd - drag_.origDurationUs);
            snapped = true;
            guide = gEnd;
        }
        S->moveClip(drag_.clipId, targetStart);

        const double contentY = pos.y() - TimelineLayout::kRulerHeight + scrollY_;
        const int targetRow = layout_.rowIndexAtY(contentY);
        int nextDrop = -1;
        if (targetRow >= 0 && targetRow != drag_.currentRow) {
            const auto& r = layout_.rows()[static_cast<size_t>(targetRow)];
            if (!r.placeholder && r.isAudio == drag_.isAudio && !r.locked) {
                S->moveClipToTrack(drag_.clipId, r.trackIndex);
                drag_.currentRow = targetRow;
                nextDrop = targetRow;
            }
        } else if (targetRow >= 0 && targetRow != drag_.fromRow) {
            nextDrop = targetRow;
        }
        if (dropTargetRow_ != nextDrop) {
            dropTargetRow_ = nextDrop;
            emit dragChanged();
        }
    } else if (drag_.mode == DragMode::TrimLeft) {
        const double bound = snapTime(std::max(0.0, drag_.origStartUs + deltaUs), drag_.clipId, &snapped, &guide);
        S->trimClip(drag_.clipId, true, bound);
    } else if (drag_.mode == DragMode::TrimRight) {
        const double bound = snapTime(std::max(drag_.origStartUs + 40000.0, drag_.origStartUs + drag_.origDurationUs + deltaUs),
                                      drag_.clipId, &snapped, &guide);
        S->trimClip(drag_.clipId, false, bound);
    } else if (drag_.mode == DragMode::Roll && drag_.neighborId > 0) {
        const double bound = snapTime(std::max(0.0, curUs), drag_.clipId, &snapped, &guide);
        S->rollClips(drag_.clipId, drag_.neighborId, bound);
    } else if (drag_.mode == DragMode::Slide) {
        const double targetStart = snapTime(std::max(0.0, drag_.origStartUs + deltaUs), drag_.clipId, &snapped, &guide);
        S->slideClip(drag_.clipId, targetStart);
    }

    hasSnapGuide_ = snapped;
    snapGuideUs_ = guide;
    update();
}

// ── el área de trabajo (In/Out) ────────────────────────────────────────────
// El tirador que se arrastra marca el borde; el otro extremo se empuja si el
// primero lo rebasa (los dos nunca se cruzan) y el rango mínimo es un
// fotograma. El tiempo pasa por el imán (que ya engancha los bordes del área
// de trabajo) y se ajusta al fotograma.
void TimelineCanvas::updateWorkDrag(const QPointF& pos) {
    const double cu = TimelineLayout::usOf(pos.x(), pps_, scrollX_);
    bool snapped = false;
    double guide = 0.0;
    double t = snapTime(cu, -1, &snapped, &guide);
    const double f = frameUs();
    t = std::round(t / f) * f; // al fotograma
    t = std::clamp(t, 0.0, durationUs_);

    double s = drag_.workStartUs;
    double e = drag_.workEndUs;
    if (drag_.mode == DragMode::WorkIn) {
        if (t >= e) e = std::min(durationUs_, t + f); // el In empuja el Out
        s = std::min(t, e - f);
    } else {
        if (t <= s) s = std::max(0.0, t - f); // el Out empuja el In
        e = std::max(t, s + f);
    }
    if (e - s < f) return; // rango mínimo: un fotograma

    drag_.workStartUs = s;
    drag_.workEndUs = e;
    hasSnapGuide_ = snapped;
    snapGuideUs_ = guide;
    update();
}

void TimelineCanvas::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || drag_.mode == DragMode::None) return;
    finishDrag(true);
}

void TimelineCanvas::finishDrag(bool commit) {
    autoscrollTimer_.stop();
    auto* S = StudioController::instance();

    if (drag_.mode == DragMode::Marquee) {
        if (!drag_.moved) {
            if (S) S->seek(TimelineLayout::usOf(drag_.startX, pps_, scrollX_));
            emit selectionUpdated({});
        } else {
            QVariantList picked;
            for (const auto& row : layout_.rows()) {
                if (row.placeholder) continue;
                const double y0 = TimelineLayout::kRulerHeight + row.y - scrollY_ + 4.0;
                const double y1 = y0 + row.height - 8.0;
                for (const QVariant& cv : row.clips) {
                    const QVariantMap c = cv.toMap();
                    const double st = c.value(QStringLiteral("start")).toDouble();
                    const double dur = c.value(QStringLiteral("duration")).toDouble();
                    const QRectF cr(TimelineLayout::xOf(st, pps_, scrollX_), y0,
                                    std::max(4.0, (dur / 1e6) * pps_), y1 - y0);
                    if (marqueeRect_.intersects(cr)) picked.push_back(c.value(QStringLiteral("id")).toInt());
                }
            }
            emit selectionUpdated(picked);
            if (!picked.isEmpty()) emit clipSelected(picked.first().toInt());
        }
        marqueeRect_ = QRectF();
    } else if (drag_.mode == DragMode::WorkIn || drag_.mode == DragMode::WorkOut) {
        // UNA señal al soltar. Si el rango cubre toda la composición, el área
        // de trabajo se vacía (0, 0 = toda la composición), igual que en la
        // vista de capas.
        double s = drag_.workStartUs;
        double e = drag_.workEndUs;
        if (s <= 0.5 && e >= durationUs_ - 1.0) {
            s = 0.0;
            e = 0.0;
        }
        emit workAreaChanged(s, e);
    } else if (drag_.gestureOpen && S) {
        S->endGesture(commit);
    }

    drag_ = DragState{};
    hasSnapGuide_ = false;
    dropTargetRow_ = -1;
    emit dragChanged();
    update();
}

void TimelineCanvas::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const Hit h = hitTest(e->position());
    if (h.kind == HitKind::PropKeyframe && h.clipId > 0) {
        // Doble clic en un keyframe de propiedad: borrarlo
        if (auto* S = StudioController::instance()) {
            S->editKey(h.clipId, h.propKey, h.keyTimeUs, h.keyTimeUs,
                       std::numeric_limits<double>::quiet_NaN(), true);
        }
        return;
    }
    if (h.kind == HitKind::Marker && h.markerIndex >= 0) {
        emit markerClicked(h.markerIndex, e->position().x(), e->position().y());
        return;
    }
    if (h.kind == HitKind::Transition && h.clipId > 0 && h.neighborId > 0) {
        emit transitionRequested(h.clipId, h.neighborId);
        return;
    }
    if (h.clipId <= 0) return;
    const QString kind = h.clip.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("text")) {
        emit editTextRequested(h.clipId);
    } else if (kind == QLatin1String("comp")) {
        if (auto* S = StudioController::instance()) S->openComp(h.clip.value(QStringLiteral("source")).toInt());
    }
}

void TimelineCanvas::wheelEvent(QWheelEvent* e) {
    const QPointF pd = e->pixelDelta();
    const QPointF ad = e->angleDelta();
    const double dx = !pd.isNull() ? -pd.x() : (-ad.x() * 0.5);
    const double dy = !pd.isNull() ? -pd.y() : (-ad.y() * 0.5);

    if (e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) {
        const double step = (ad.y() != 0 ? ad.y() : pd.y());
        const double factor = step > 0 ? 1.15 : (1.0 / 1.15);
        emit zoomRequested(factor, e->position().x());
        e->accept();
        return;
    }

    if (e->modifiers() & Qt::ShiftModifier) {
        emit scrollDeltaRequested(dy != 0.0 ? dy : dx, 0.0);
    } else {
        emit scrollDeltaRequested(dx, dy);
    }
    e->accept();
}

void TimelineCanvas::tickAutoscroll() {
    if (drag_.mode == DragMode::None || drag_.mode == DragMode::Scrub) return;
    constexpr double kMargin = 32.0;
    double dx = 0.0, dy = 0.0;
    if (drag_.lastX < kMargin) dx = -std::clamp((kMargin - drag_.lastX) * 0.45, 2.0, 18.0);
    else if (drag_.lastX > width() - kMargin) dx = std::clamp((drag_.lastX - (width() - kMargin)) * 0.45, 2.0, 18.0);

    if (drag_.lastY < TimelineLayout::kRulerHeight + kMargin) dy = -4.0;
    else if (drag_.lastY > height() - kMargin) dy = 4.0;

    if (dx != 0.0 || dy != 0.0) {
        emit scrollDeltaRequested(dx, dy);
        updateDrag(QPointF(drag_.lastX, drag_.lastY));
    }
}

void TimelineCanvas::paint(QPainter* p) {
    const double w = width();
    const double h = height();
    if (w <= 1.0 || h <= 1.0) return;

    p->fillRect(QRectF(0, 0, w, h), kInk);

    p->save();
    p->setClipRect(QRectF(0, TimelineLayout::kRulerHeight, w, std::max(0.0, h - TimelineLayout::kRulerHeight)));
    paintTracks(p, w, h);
    paintSubRows(p, w, h);
    paintWorkArea(p, w, h);

    if (drag_.mode == DragMode::Marquee && drag_.moved && !marqueeRect_.isNull()) {
        p->fillRect(marqueeRect_, QColor(kInteractive.red(), kInteractive.green(), kInteractive.blue(), 34));
        p->setPen(QPen(kInteractive, 1.0));
        p->drawRect(marqueeRect_);
    }
    p->restore();

    paintRuler(p, w);

    if (hasSnapGuide_) {
        const double gx = TimelineLayout::xOf(snapGuideUs_, pps_, scrollX_);
        if (gx >= 0.0 && gx <= w) {
            p->setPen(QPen(kSnap, 1.0, Qt::DashLine));
            p->drawLine(QPointF(gx, 0.0), QPointF(gx, h));
        }
    }

    paintPlayhead(p, h);
}

void TimelineCanvas::paintRuler(QPainter* p, double w) const {
    const double rh = TimelineLayout::kRulerHeight;
    p->fillRect(QRectF(0, 0, w, rh), kSurface0);

    // El área de trabajo: la barra del rango y sus dos banderas (los
    // tiradores). Estilo Premiere: la barra marca el rango y en cada
    // extremo hay una bandera que se agarra y se arrastra.
    if (workEndUs_ > workStartUs_) {
        const double wx0 = TimelineLayout::xOf(workStartUs_, pps_, scrollX_);
        const double wx1 = TimelineLayout::xOf(workEndUs_, pps_, scrollX_);
        if (wx1 > wx0) {
            p->fillRect(QRectF(wx0, rh - 6.0, wx1 - wx0, 6.0),
                QColor(kInteractive.red(), kInteractive.green(), kInteractive.blue(), 90));
            p->fillRect(QRectF(wx0, rh - 2.0, wx1 - wx0, 2.0), kInteractive);

            const bool arrastrando = (drag_.mode == DragMode::WorkIn || drag_.mode == DragMode::WorkOut);
            const bool hotIn = arrastrando ? (drag_.mode == DragMode::WorkIn) : (hover_.kind == HitKind::WorkIn);
            const bool hotOut = arrastrando ? (drag_.mode == DragMode::WorkOut) : (hover_.kind == HitKind::WorkOut);
            auto bandera = [&](double x, bool hot) {
                if (x < -10.0 || x > w + 10.0) return;
                QPainterPath flag;
                flag.moveTo(x - 5.0, rh - 14.0);
                flag.lineTo(x + 5.0, rh - 14.0);
                flag.lineTo(x, rh - 5.0);
                flag.closeSubpath();
                p->fillPath(flag, hot ? kText1 : kInteractive);
                if (hot) {
                    p->setPen(QPen(kInteractive, 1.2));
                    p->drawPath(flag);
                }
            };
            bandera(wx0, hotIn);
            bandera(wx1, hotOut);
        }
    }

    const double stepSec = niceRulerStep(pps_);
    const double startSec = std::max(0.0, std::floor(TimelineLayout::usOf(0.0, pps_, scrollX_) / 1e6 / stepSec) * stepSec);
    const double endSec = TimelineLayout::usOf(w, pps_, scrollX_) / 1e6 + stepSec;

    QFont f(QStringLiteral("IBM Plex Mono"));
    f.setPixelSize(10);
    p->setFont(f);

    for (double t = startSec; t <= endSec; t += stepSec) {
        const double x = TimelineLayout::xOf(t * 1e6, pps_, scrollX_);
        if (x < -40.0 || x > w + 40.0) continue;
        p->setPen(kLineStrong);
        p->drawLine(QPointF(x, rh - 9.0), QPointF(x, rh));
        p->setPen(kText3);
        p->drawText(QPointF(x + 4.0, rh - 12.0), formatRulerTime(t));

        const int sub = 4;
        p->setPen(kLine);
        for (int k = 1; k < sub; ++k) {
            const double sx = TimelineLayout::xOf((t + stepSec * k / sub) * 1e6, pps_, scrollX_);
            if (sx >= 0.0 && sx <= w) p->drawLine(QPointF(sx, rh - 4.0), QPointF(sx, rh));
        }
    }

    for (int mi = 0; mi < markers_.size(); ++mi) {
        const QVariantMap m = markers_[mi].toMap();
        const double mx = TimelineLayout::xOf(m.value(QStringLiteral("t")).toDouble(), pps_, scrollX_);
        if (mx < -20.0 || mx > w + 20.0) continue;
        const bool hot = (hover_.kind == HitKind::Marker && hover_.markerIndex == mi);
        QPainterPath pin;
        pin.moveTo(mx - 4.5, 2.0);
        pin.lineTo(mx + 4.5, 2.0);
        pin.lineTo(mx + 4.5, 8.5);
        pin.lineTo(mx, 13.0);
        pin.lineTo(mx - 4.5, 8.5);
        pin.closeSubpath();
        p->fillPath(pin, hot ? kText1 : kSnap);
        const QString name = m.value(QStringLiteral("name")).toString();
        if (!name.isEmpty()) {
            const QString tag = name.left(18);
            const QFontMetricsF fm(f);
            const double tw = fm.horizontalAdvance(tag) + 8.0;
            const QRectF pill(mx + 6.0, 1.5, tw, 12.5);
            p->fillRect(pill, QColor(kSurface0.red(), kSurface0.green(), kSurface0.blue(), 235));
            p->setPen(QPen(hot ? kText1 : QColor(kSnap.red(), kSnap.green(), kSnap.blue(), 140), 0.8));
            p->drawRoundedRect(pill, 3.0, 3.0);
            p->setPen(hot ? kText1 : kSnap);
            p->drawText(pill.adjusted(4.0, 0.0, -2.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft, tag);
        }
    }

    p->setPen(kLine);
    p->drawLine(QPointF(0, rh - 0.5), QPointF(w, rh - 0.5));
}

void TimelineCanvas::paintTracks(QPainter* p, double w, double h) const {
    const double visStartUs = TimelineLayout::usOf(-20.0, pps_, scrollX_);
    const double visEndUs = TimelineLayout::usOf(w + 20.0, pps_, scrollX_);

    if (layout_.hasDivider()) {
        const double dy = TimelineLayout::kRulerHeight + layout_.dividerY() - scrollY_;
        p->fillRect(QRectF(0, dy, w, TimelineLayout::kDivider), kSurface0);
        p->setPen(kLineStrong);
        p->drawLine(QPointF(0, dy + TimelineLayout::kDivider * 0.5),
                    QPointF(w, dy + TimelineLayout::kDivider * 0.5));
    }

    for (const auto& row : layout_.rows()) {
        const double ry = TimelineLayout::kRulerHeight + row.y - scrollY_;
        if (ry + row.height < TimelineLayout::kRulerHeight || ry > h) continue;

        const bool isDrop = (dropTargetRow_ == row.modelIndex && !row.placeholder);
        const QColor laneBg = isDrop ? kSurface2 : ((row.modelIndex % 2 == 0) ? kSurface0 : kSurface1);
        p->fillRect(QRectF(0, ry, w, row.height), laneBg);

        if (isDrop) {
            p->setPen(QPen(kInteractive, 1.0));
            p->drawRect(QRectF(0.5, ry + 0.5, w - 1.0, row.height - 1.0));
        }

        p->setPen(kLine);
        p->drawLine(QPointF(0, ry + row.height), QPointF(w, ry + row.height));

        for (const QVariant& cv : row.clips) {
            paintClip(p, row, cv.toMap(), visStartUs, visEndUs);
        }
    }
}

void TimelineCanvas::paintSubRows(QPainter* p, double w, double h) const {
    for (int si = 0; si < static_cast<int>(layout_.subRows().size()); ++si) {
        const auto& sub = layout_.subRows()[static_cast<size_t>(si)];
        const double sy = TimelineLayout::kRulerHeight + sub.y - scrollY_;
        if (sy + sub.height < TimelineLayout::kRulerHeight || sy > h) continue;

        p->fillRect(QRectF(0, sy, w, sub.height), kSubBg);
        const double midY = sy + sub.height * 0.5;
        p->setPen(kLine);
        p->drawLine(QPointF(0, sy + sub.height), QPointF(w, sy + sub.height));

        // Conectar claves consecutivas con una línea tenue
        double prevX = -1e9;
        for (const QVariant& kv : sub.keys) {
            const QVariantList tuple = kv.toList();
            if (tuple.isEmpty()) continue;
            const double kt = tuple[0].toDouble();
            const double kx = TimelineLayout::xOf(kt, pps_, scrollX_);
            if (prevX > -1e8 && kx >= 0.0 && prevX <= w) {
                p->setPen(QPen(QColor(kSnap.red(), kSnap.green(), kSnap.blue(), 80), 1.0));
                p->drawLine(QPointF(prevX, midY), QPointF(kx, midY));
            }
            prevX = kx;
        }

        // Diamantes de keyframes coloreados por curva de interpolación
        for (const QVariant& kv : sub.keys) {
            const QVariantList tuple = kv.toList();
            if (tuple.isEmpty()) continue;
            const double kt = tuple[0].toDouble();
            const int interp = tuple.size() >= 3 ? tuple[2].toInt() : 2;
            const double kx = TimelineLayout::xOf(kt, pps_, scrollX_);
            if (kx < -10.0 || kx > w + 10.0) continue;

            const bool hot = (hover_.kind == HitKind::PropKeyframe && hover_.subRowIndex == si &&
                              std::abs(hover_.keyTimeUs - kt) < 1500.0);
            const bool activeDrag = (drag_.mode == DragMode::PropKeyframe && drag_.clipId == sub.clipId &&
                                     drag_.propKey == sub.propKey && std::abs(drag_.currentKeyUs - kt) < 1500.0);
            const double r = (hot || activeDrag) ? 5.2 : 4.2;

            QPainterPath d;
            d.moveTo(kx, midY - r);
            d.lineTo(kx + r, midY);
            d.lineTo(kx, midY + r);
            d.lineTo(kx - r, midY);
            d.closeSubpath();
            p->fillPath(d, activeDrag ? kInteractive : keyframeColor(interp));
            if (hot || activeDrag) {
                p->setPen(QPen(kText1, 1.2));
                p->drawPath(d);
            }
        }
    }
}

void TimelineCanvas::paintClip(QPainter* p, const TimelineRow& row, const QVariantMap& clip,
                               double visStartUs, double visEndUs) const {
    const double startUs = clip.value(QStringLiteral("start")).toDouble();
    const double durUs = clip.value(QStringLiteral("duration")).toDouble();
    if (startUs + durUs < visStartUs || startUs > visEndUs) return;

    const int id = clip.value(QStringLiteral("id")).toInt();
    const double x0 = TimelineLayout::xOf(startUs, pps_, scrollX_);
    const double cw = std::max(4.0, (durUs / 1e6) * pps_);
    const double ry = TimelineLayout::kRulerHeight + row.y - scrollY_;
    const QRectF rect(x0, ry + 4.0, cw, std::max(14.0, row.height - 8.0));

    const QString kind = clip.value(QStringLiteral("kind")).toString();
    const bool hidden = clip.value(QStringLiteral("hidden")).toBool() || clip.value(QStringLiteral("muted")).toBool() || row.muted;
    const bool selected = (selectedClipId_ == id);
    const bool inSel = selection_.contains(id);

    p->save();
    if (hidden) p->setOpacity(0.42);

    QPainterPath clipPath;
    clipPath.addRoundedRect(rect, 5.0, 5.0);
    p->fillPath(clipPath, clipFillColor(kind, row.kind));
    p->setClipPath(clipPath);

    const QColor accent = clipAccentColor(kind, row.kind);
    p->fillRect(QRectF(rect.left(), rect.top(), rect.width(), 2.0), accent);

    const double headerH = rect.height() >= 34.0 ? 18.0 : rect.height();
    const QRectF bodyRect(rect.left() + 1.0, rect.top() + headerH, rect.width() - 2.0, std::max(0.0, rect.height() - headerH - 1.0));
    const quint32 srcId = static_cast<quint32>(std::max(0, clip.value(QStringLiteral("source")).toInt()));
    const double speed = std::max(0.01, clip.value(QStringLiteral("speed"), 1.0).toDouble());
    const double inUs = clip.value(QStringLiteral("in")).toDouble();
    const double spanUs = durUs * speed;

    if (srcId > 0 && bodyRect.height() >= 10.0 && cw >= 10.0) {
        if (auto* strips = MediaStrips::instance()) {
            const bool isAudioClip = (kind == QLatin1String("audio") || row.isAudio);
            if (!isAudioClip && kind == QLatin1String("video")) {
                const double tileW = std::clamp(bodyRect.height() * 1.6, 26.0, 96.0);
                const double visLeft = std::max(bodyRect.left(), 0.0);
                const double visRight = std::min(bodyRect.right(), width());
                const int firstTile = std::max(0, static_cast<int>(std::floor((visLeft - bodyRect.left()) / tileW)));
                const int lastTile = static_cast<int>(std::ceil((visRight - bodyRect.left()) / tileW));
                for (int ti = firstTile; ti < lastTile; ++ti) {
                    const double tx = bodyRect.left() + ti * tileW;
                    const double frac = std::clamp((tx - bodyRect.left()) / std::max(1.0, bodyRect.width()), 0.0, 1.0);
                    const QImage img = strips->thumbAt(srcId, static_cast<TimeUs>(inUs + frac * spanUs));
                    if (!img.isNull()) {
                        p->drawImage(QRectF(tx, bodyRect.top(), tileW, bodyRect.height()), img);
                    }
                }
            }

            if (isAudioClip || strips->hasAudio(srcId)) {
                const double waveH = isAudioClip ? bodyRect.height() : std::min(16.0, bodyRect.height() * 0.4);
                const double visLeft = std::max(bodyRect.left(), 0.0);
                const double visRight = std::min(bodyRect.right(), width());
                p->setPen(QPen(QColor(kInteractive.red(), kInteractive.green(), kInteractive.blue(), isAudioClip ? 200 : 140), 1.0));
                for (double px = visLeft; px < visRight; px += 2.0) {
                    const double f0 = (px - bodyRect.left()) / std::max(1.0, bodyRect.width());
                    const double f1 = (px + 2.0 - bodyRect.left()) / std::max(1.0, bodyRect.width());
                    const float pk = strips->peak(srcId, static_cast<TimeUs>(inUs + f0 * spanUs),
                                                  static_cast<TimeUs>(inUs + f1 * spanUs));
                    if (pk > 0.01f) {
                        const double bh = std::max(1.5, pk * (waveH - 2.0));
                        p->drawLine(QPointF(px, bodyRect.bottom() - 1.0), QPointF(px, bodyRect.bottom() - 1.0 - bh));
                    }
                }
            }
        }
    }

    // Banda superior de título
    p->fillRect(QRectF(rect.left(), rect.top() + 2.0, rect.width(), headerH - 2.0), QColor(6, 9, 15, 145));
    if (cw >= 24.0) {
        QFont f(QStringLiteral("Manrope"));
        f.setPixelSize(11);
        f.setWeight(QFont::DemiBold);
        p->setFont(f);
        p->setPen(kText1);

        QString label = clip.value(QStringLiteral("name")).toString();
        if (kind == QLatin1String("text")) {
            const QString txt = clip.value(QStringLiteral("text")).toMap().value(QStringLiteral("text")).toString();
            if (!txt.isEmpty()) label = QStringLiteral("“%1”").arg(txt.section(QLatin1Char('\n'), 0, 0));
        }
        if (std::abs(speed - 1.0) > 0.01) {
            label += QStringLiteral(" · %1×").arg(speed, 0, 'f', 2);
        }
        const QVariantList fxs = clip.value(QStringLiteral("effects")).toList();
        if (!fxs.isEmpty()) {
            label += QStringLiteral(" · %1 fx").arg(fxs.size());
        }
        const QFontMetricsF fm(f);
        const QString elided = fm.elidedText(label, Qt::ElideRight, std::max(0.0, rect.width() - 12.0));
        p->drawText(QRectF(rect.left() + 6.0, rect.top() + 2.0, rect.width() - 10.0, headerH - 2.0),
                    Qt::AlignVCenter | Qt::AlignLeft, elided);
    }

    // Transición al final del clip
    const double transDur = clip.value(QStringLiteral("transitionDur")).toDouble();
    if (clip.value(QStringLiteral("transitionOut")).toInt() > 0 && transDur > 0.0) {
        const double tw = std::min(rect.width(), (transDur / 1e6) * pps_);
        const QRectF tr(rect.right() - tw, rect.top() + headerH, tw, rect.height() - headerH);
        p->fillRect(tr, QColor(255, 255, 255, 36));
        p->setPen(QColor(255, 255, 255, 95));
        p->drawRect(tr);
    }

    // Diamantes de keyframes resumen del clip (arrastrables con moveKeyframes)
    const QVariantList keys = clip.value(QStringLiteral("keyframes")).toList();
    if (!keys.isEmpty()) {
        const double ky = rect.bottom() - 6.0;
        for (const QVariant& kv : keys) {
            const double kt = kv.toDouble();
            const double kx = TimelineLayout::xOf(kt, pps_, scrollX_);
            if (kx < rect.left() || kx > rect.right()) continue;
            const bool hot = (hover_.kind == HitKind::ClipKeyframe && hover_.clipId == id &&
                              std::abs(hover_.keyTimeUs - kt) < 1500.0);
            const double r = hot ? 4.8 : 3.8;
            QPainterPath d;
            d.moveTo(kx, ky - r);
            d.lineTo(kx + r, ky);
            d.lineTo(kx, ky + r);
            d.lineTo(kx - r, ky);
            d.closeSubpath();
            p->fillPath(d, hot ? kInteractive : kSnap);
            if (hot) {
                p->setPen(QPen(kText1, 1.0));
                p->drawPath(d);
            }
        }
    }

    p->restore();

    const QPen borderPen(selected ? kText1 : (inSel ? kInteractive : QColor(255, 255, 255, 34)),
                         (selected || inSel) ? 1.8 : 1.0);
    p->setPen(borderPen);
    p->drawRoundedRect(rect, 5.0, 5.0);
}

// El área de trabajo sobre las pistas: el tramo FUERA del rango se apaga y
// los dos bordes se marcan (son los tiradores). Sin área de trabajo no hay
// nada que apagar: el rango es toda la composición.
void TimelineCanvas::paintWorkArea(QPainter* p, double w, double h) const {
    if (!hasWorkArea()) return;
    const double s = workStartNow();
    const double e = workEndNow();
    if (e <= s) return;
    const double x0 = TimelineLayout::xOf(s, pps_, scrollX_);
    const double x1 = TimelineLayout::xOf(e, pps_, scrollX_);
    const double top = TimelineLayout::kRulerHeight;
    const double alto = std::max(0.0, h - top);

    const QColor apagado(6, 9, 15, 120);
    const double izquierda = std::clamp(x0, 0.0, w);
    if (x0 < 0.0) {
        // El In está fuera de la vista: se apaga todo.
        p->fillRect(QRectF(0.0, top, w, alto), apagado);
    } else if (x0 < w) {
        p->fillRect(QRectF(0.0, top, izquierda, alto), apagado);
    }
    if (x1 < w) {
        const double desde = std::clamp(x1, 0.0, w);
        p->fillRect(QRectF(desde, top, w - desde, alto), apagado);
    }

    p->setPen(QPen(kInteractive, 1.0));
    if (x0 >= 0.0 && x0 <= w) p->drawLine(QPointF(x0, top), QPointF(x0, h));
    if (x1 >= 0.0 && x1 <= w) p->drawLine(QPointF(x1, top), QPointF(x1, h));
}

void TimelineCanvas::paintPlayhead(QPainter* p, double h) const {
    const double px = TimelineLayout::xOf(playheadUs_, pps_, scrollX_);
    if (px < -10.0 || px > width() + 10.0) return;

    QPainterPath cap;
    cap.moveTo(px - 6.0, 2.0);
    cap.lineTo(px + 6.0, 2.0);
    cap.lineTo(px + 6.0, 10.0);
    cap.lineTo(px, 16.0);
    cap.lineTo(px - 6.0, 10.0);
    cap.closeSubpath();
    p->fillPath(cap, kDanger);

    p->setPen(QPen(kDanger, 1.5));
    p->drawLine(QPointF(px, 15.0), QPointF(px, h));
}

} // namespace dcore::studio
