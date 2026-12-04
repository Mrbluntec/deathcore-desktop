// ESCRITORIO · Estudio: implementación del lienzo nativo de línea de tiempo.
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

namespace dcore::studio {

namespace {

// Tokens de Theme.qml (Deathcore Studio)
const QColor kInk(0x06, 0x09, 0x0f);
const QColor kSurface0(0x0b, 0x0e, 0x17);
const QColor kSurface1(0x10, 0x15, 0x20);
const QColor kSurface2(0x16, 0x1d, 0x2b);
const QColor kSurface3(0x1e, 0x27, 0x38);
const QColor kLine(148, 180, 235, 22);
const QColor kLineStrong(148, 180, 235, 44);
const QColor kText1(0xf3, 0xf4, 0xf8);
const QColor kText2(0xb4, 0xb9, 0xc8);
const QColor kText3(0x8b, 0x91, 0xa3);
const QColor kInteractive(0x06, 0xd6, 0xa0);
const QColor kAccent(0x8b, 0x5c, 0xf6);
const QColor kDanger(0xff, 0x5a, 0x6e);
const QColor kSnap(0xff, 0xb5, 0x47);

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
    return QColor(0x38, 0xbd, 0xf8);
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
constexpr double kSnapThresholdPx = 8.0;

} // namespace

TimelineCanvas::TimelineCanvas(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    setClip(true);

    autoscrollTimer_.setInterval(16);
    connect(&autoscrollTimer_, &QTimer::timeout, this, &TimelineCanvas::tickAutoscroll);

    // Repintar automáticamente cuando llegan miniaturas o formas de onda en segundo plano.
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

void TimelineCanvas::rebuildLayout() {
    layout_.rebuild(rows_, rowHeight_);
    emit layoutChanged();
}

TimelineCanvas::Hit TimelineCanvas::hitTest(const QPointF& pos) const {
    Hit h;
    if (pos.y() <= TimelineLayout::kRulerHeight) {
        h.kind = HitKind::Ruler;
        return h;
    }

    const double contentY = pos.y() - TimelineLayout::kRulerHeight + scrollY_;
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
                // ¿Hay un clip adyacente pegado a la izquierda? -> RollEdge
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
        consider(workStartUs_);
        consider(workEndUs_);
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

void TimelineCanvas::hoverMoveEvent(QHoverEvent* e) {
    if (drag_.mode != DragMode::None) return;
    const Hit h = hitTest(e->position());
    if (h.kind == HitKind::Ruler) {
        setCursor(Qt::IBeamCursor);
    } else if (tool_ == QLatin1String("cut")) {
        setCursor(Qt::CrossCursor);
    } else if (h.kind == HitKind::TrimLeft || h.kind == HitKind::TrimRight || h.kind == HitKind::RollEdge) {
        setCursor(Qt::SplitHCursor);
    } else if (h.kind == HitKind::ClipBody || h.kind == HitKind::Transition) {
        setCursor(Qt::PointingHandCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

void TimelineCanvas::hoverLeaveEvent(QHoverEvent*) {
    if (drag_.mode == DragMode::None) setCursor(Qt::ArrowCursor);
}

void TimelineCanvas::mousePressEvent(QMouseEvent* e) {
    auto* S = StudioController::instance();
    if (!S) return;
    const QPointF pos = e->position();
    const Hit h = hitTest(pos);

    if (e->button() == Qt::RightButton) {
        if (h.clipId > 0) {
            if (selectedClipId_ != h.clipId) emit clipSelected(h.clipId);
            emit clipContextMenuRequested(h.clipId, pos.x(), pos.y());
        }
        return;
    }

    if (e->button() != Qt::LeftButton) return;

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

    // Herramienta cuchilla: cortar directamente en el punto del clic
    if (tool_ == QLatin1String("cut") && h.clipId > 0) {
        bool sn = false;
        double guide = 0.0;
        const double tUs = snapTime(TimelineLayout::usOf(pos.x(), pps_, scrollX_), -1, &sn, &guide);
        S->seek(tUs);
        S->split(h.clipId);
        return;
    }

    // Espacio vacío: iniciar selección por lazo (marquee) y mover cabezal si sólo fue clic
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

    // Selección simple o múltiple (Shift+clic)
    if (e->modifiers() & Qt::ShiftModifier) {
        QVariantList next = selection_;
        if (next.isEmpty() && selectedClipId_ > 0) next.push_back(selectedClipId_);
        const int idx = next.indexOf(h.clipId);
        if (idx >= 0) next.removeAt(idx);
        else next.push_back(h.clipId);
        emit selectionUpdated(next);
        emit clipSelected(h.clipId);
        return;
    }

    emit selectionUpdated({});
    emit clipSelected(h.clipId);

    // Iniciar arrastre (Move, TrimLeft, TrimRight, Roll o Slide con Alt)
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

    if (drag_.mode == DragMode::Move) {
        double targetStart = std::max(0.0, drag_.origStartUs + deltaUs);
        // Comprobar snap tanto del inicio como del final del clip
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

        // Cambio de pista vertical si el ratón entra en otra pista compatible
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

    // Pistas y clips (recortados bajo la regla)
    p->save();
    p->setClipRect(QRectF(0, TimelineLayout::kRulerHeight, w, std::max(0.0, h - TimelineLayout::kRulerHeight)));
    paintTracks(p, w, h);

    // Selección por lazo (marquee)
    if (drag_.mode == DragMode::Marquee && drag_.moved && !marqueeRect_.isNull()) {
        p->fillRect(marqueeRect_, QColor(kInteractive.red(), kInteractive.green(), kInteractive.blue(), 34));
        p->setPen(QPen(kInteractive, 1.0));
        p->drawRect(marqueeRect_);
    }
    p->restore();

    // Regla superior (fija, no scrollea en Y)
    paintRuler(p, w);

    // Línea guía magnética de snapping
    if (hasSnapGuide_) {
        const double gx = TimelineLayout::xOf(snapGuideUs_, pps_, scrollX_);
        if (gx >= 0.0 && gx <= w) {
            QPen pen(kSnap, 1.0, Qt::DashLine);
            p->setPen(pen);
            p->drawLine(QPointF(gx, 0.0), QPointF(gx, h));
        }
    }

    // Cabezal de reproducción
    paintPlayhead(p, h);
}

void TimelineCanvas::paintRuler(QPainter* p, double w) const {
    const double rh = TimelineLayout::kRulerHeight;
    p->fillRect(QRectF(0, 0, w, rh), kSurface0);

    // Área de trabajo (In / Out)
    if (workEndUs_ > workStartUs_) {
        const double wx0 = std::max(0.0, TimelineLayout::xOf(workStartUs_, pps_, scrollX_));
        const double wx1 = std::min(w, TimelineLayout::xOf(workEndUs_, pps_, scrollX_));
        if (wx1 > wx0) {
            p->fillRect(QRectF(wx0, rh - 5.0, wx1 - wx0, 5.0),
                        QColor(kInteractive.red(), kInteractive.green(), kInteractive.blue(), 110));
            p->fillRect(QRectF(wx0, rh - 2.0, wx1 - wx0, 2.0), kInteractive);
        }
    }

    // Ticks adaptativos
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

        // Sub-ticks
        const int sub = 4;
        p->setPen(kLine);
        for (int k = 1; k < sub; ++k) {
            const double sx = TimelineLayout::xOf((t + stepSec * k / sub) * 1e6, pps_, scrollX_);
            if (sx >= 0.0 && sx <= w) p->drawLine(QPointF(sx, rh - 4.0), QPointF(sx, rh));
        }
    }

    // Marcadores de composición
    for (const QVariant& mv : markers_) {
        const QVariantMap m = mv.toMap();
        const double mx = TimelineLayout::xOf(m.value(QStringLiteral("t")).toDouble(), pps_, scrollX_);
        if (mx < -20.0 || mx > w + 20.0) continue;
        QPainterPath pin;
        pin.moveTo(mx - 4.0, 2.0);
        pin.lineTo(mx + 4.0, 2.0);
        pin.lineTo(mx + 4.0, 8.0);
        pin.lineTo(mx, 12.0);
        pin.lineTo(mx - 4.0, 8.0);
        pin.closeSubpath();
        p->fillPath(pin, kSnap);
        const QString name = m.value(QStringLiteral("name")).toString();
        if (!name.isEmpty()) {
            p->setPen(kSnap);
            p->drawText(QPointF(mx + 6.0, 10.0), name.left(18));
        }
    }

    p->setPen(kLine);
    p->drawLine(QPointF(0, rh - 0.5), QPointF(w, rh - 0.5));
}

void TimelineCanvas::paintTracks(QPainter* p, double w, double h) const {
    const double visStartUs = TimelineLayout::usOf(-20.0, pps_, scrollX_);
    const double visEndUs = TimelineLayout::usOf(w + 20.0, pps_, scrollX_);

    // Divisor entre pistas de vídeo y de audio (estilo Moga Video Edit)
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

        // Separador inferior de pista
        p->setPen(kLine);
        p->drawLine(QPointF(0, ry + row.height), QPointF(w, ry + row.height));

        // Clips de la pista
        for (const QVariant& cv : row.clips) {
            paintClip(p, row, cv.toMap(), visStartUs, visEndUs);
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

    // Barra superior de acento (2px)
    const QColor accent = clipAccentColor(kind, row.kind);
    p->fillRect(QRectF(rect.left(), rect.top(), rect.width(), 2.0), accent);

    // Contenido visual: tira de miniaturas de vídeo y forma de onda (MediaStrips)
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
                const double waveTop = bodyRect.bottom() - waveH;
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
                (void)waveTop;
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

    // Diamantes de keyframes del clip
    const QVariantList keys = clip.value(QStringLiteral("keys")).toList();
    if (!keys.isEmpty()) {
        const double ky = rect.bottom() - 6.0;
        for (const QVariant& kv : keys) {
            const double kt = kv.toMap().value(QStringLiteral("t")).toDouble();
            const double kx = TimelineLayout::xOf(kt, pps_, scrollX_);
            if (kx < rect.left() || kx > rect.right()) continue;
            QPainterPath d;
            d.moveTo(kx, ky - 3.5);
            d.lineTo(kx + 3.5, ky);
            d.lineTo(kx, ky + 3.5);
            d.lineTo(kx - 3.5, ky);
            d.closeSubpath();
            p->fillPath(d, kSnap);
        }
    }

    p->restore();

    // Borde exterior de selección
    const QPen borderPen(selected ? kText1 : (inSel ? kInteractive : QColor(255, 255, 255, 34)),
                         (selected || inSel) ? 1.8 : 1.0);
    p->setPen(borderPen);
    p->drawRoundedRect(rect, 5.0, 5.0);
}

void TimelineCanvas::paintPlayhead(QPainter* p, double h) const {
    const double px = TimelineLayout::xOf(playheadUs_, pps_, scrollX_);
    if (px < -10.0 || px > width() + 10.0) return;

    // Cabeza del playhead en la regla
    QPainterPath cap;
    cap.moveTo(px - 6.0, 2.0);
    cap.lineTo(px + 6.0, 2.0);
    cap.lineTo(px + 6.0, 10.0);
    cap.lineTo(px, 16.0);
    cap.lineTo(px - 6.0, 10.0);
    cap.closeSubpath();
    p->fillPath(cap, kDanger);

    // Línea vertical nítida
    p->setPen(QPen(kDanger, 1.5));
    p->drawLine(QPointF(px, 15.0), QPointF(px, h));
}

} // namespace dcore::studio
