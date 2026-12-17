// ESCRITORIO · Estudio: lienzo único nativo de la línea de tiempo en C++/Qt 6.
//
// Fase 1: dibujo directo QPainter, hit-test, snapping, autoscroll, trim/roll/slide/marquee.
// Fase 2: sub-filas desplegables de propiedades, arrastre y borrado directo de
// keyframes (clip y propiedad), y selección de marcadores en la regla.
#pragma once
#include "timeline_layout.h"
#include <QPointF>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>
#include <algorithm>

namespace dcore::studio {

class TimelineCanvas : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList rows READ rows WRITE setRows NOTIFY dataChanged)
    Q_PROPERTY(int selectedClipId READ selectedClipId WRITE setSelectedClipId NOTIFY selectionChanged)
    Q_PROPERTY(QVariantList selection READ selection WRITE setSelection NOTIFY selectionChanged)
    Q_PROPERTY(QString tool READ tool WRITE setTool NOTIFY viewChanged)
    Q_PROPERTY(bool zoomTool READ zoomTool WRITE setZoomTool NOTIFY viewChanged)   // la lupa (tecla Z)
    Q_PROPERTY(bool snapping READ snapping WRITE setSnapping NOTIFY viewChanged)
    Q_PROPERTY(double pps READ pps WRITE setPps NOTIFY viewChanged)
    Q_PROPERTY(double scrollX READ scrollX WRITE setScrollX NOTIFY scrollChanged)
    Q_PROPERTY(double scrollY READ scrollY WRITE setScrollY NOTIFY scrollChanged)
    Q_PROPERTY(double rowHeight READ rowHeight WRITE setRowHeight NOTIFY layoutChanged)
    Q_PROPERTY(double durationUs READ durationUs WRITE setDurationUs NOTIFY viewChanged)
    Q_PROPERTY(double playheadUs READ playheadUs WRITE setPlayheadUs NOTIFY playheadChanged)
    Q_PROPERTY(double workStartUs READ workStartUs WRITE setWorkStartUs NOTIFY viewChanged)
    Q_PROPERTY(double workEndUs READ workEndUs WRITE setWorkEndUs NOTIFY viewChanged)
    Q_PROPERTY(double fps READ fps WRITE setFps NOTIFY viewChanged)
    Q_PROPERTY(QVariantList markers READ markers WRITE setMarkers NOTIFY viewChanged)
    // Salidas de geometría compartida (para TimelineTrackHeaders.qml)
    Q_PROPERTY(double rulerHeight READ rulerHeight CONSTANT)
    Q_PROPERTY(double contentHeight READ contentHeight NOTIFY layoutChanged)
    Q_PROPERTY(double dividerY READ dividerY NOTIFY layoutChanged)
    Q_PROPERTY(bool hasDivider READ hasDivider NOTIFY layoutChanged)
    Q_PROPERTY(int dropTargetRow READ dropTargetRow NOTIFY dragChanged)
    Q_PROPERTY(bool dragging READ dragging NOTIFY dragChanged)
    Q_PROPERTY(QVariantList subRowsModel READ subRowsModel NOTIFY layoutChanged)

public:
    explicit TimelineCanvas(QQuickItem* parent = nullptr);
    void paint(QPainter* p) override;

    QVariantList rows() const { return rows_; }
    void setRows(const QVariantList& r);
    int selectedClipId() const { return selectedClipId_; }
    void setSelectedClipId(int id);
    QVariantList selection() const { return selection_; }
    void setSelection(const QVariantList& sel);
    QString tool() const { return tool_; }
    void setTool(const QString& t);
    bool zoomTool() const { return zoomTool_; }
    void setZoomTool(bool on);
    bool snapping() const { return snapping_; }
    void setSnapping(bool on);
    double pps() const { return pps_; }
    void setPps(double v);
    double scrollX() const { return scrollX_; }
    void setScrollX(double v);
    double scrollY() const { return scrollY_; }
    void setScrollY(double v);
    double rowHeight() const { return rowHeight_; }
    void setRowHeight(double v);
    double durationUs() const { return durationUs_; }
    void setDurationUs(double v);
    double playheadUs() const { return playheadUs_; }
    void setPlayheadUs(double v);
    double workStartUs() const { return workStartUs_; }
    void setWorkStartUs(double v);
    double workEndUs() const { return workEndUs_; }
    void setWorkEndUs(double v);
    double fps() const { return fps_; }
    void setFps(double v);
    QVariantList markers() const { return markers_; }
    void setMarkers(const QVariantList& m);

    double rulerHeight() const { return TimelineLayout::kRulerHeight; }
    double contentHeight() const { return layout_.contentHeight(); }
    double dividerY() const { return layout_.dividerY(); }
    bool hasDivider() const { return layout_.hasDivider(); }
    int dropTargetRow() const { return dropTargetRow_; }
    bool dragging() const { return drag_.mode != DragMode::None; }
    QVariantList subRowsModel() const;

    Q_INVOKABLE double rowY(int modelIndex) const;
    Q_INVOKABLE bool rowHasKeyframes(int modelIndex) const;
    Q_INVOKABLE bool rowExpanded(int modelIndex) const;
    Q_INVOKABLE void toggleRowExpanded(int modelIndex);

signals:
    void dataChanged();
    void selectionChanged();
    void viewChanged();
    void scrollChanged();
    void layoutChanged();
    void playheadChanged();
    void dragChanged();

    void clipSelected(int clipId);
    void selectionUpdated(const QVariantList& ids);
    void clipContextMenuRequested(int clipId, double x, double y);
    void editTextRequested(int clipId);
    void transitionRequested(int aId, int bId);
    void markerClicked(int markerIndex, double x, double y);
    void zoomRequested(double factor, double anchorX);
    void scrollDeltaRequested(double dx, double dy);
    // El área de trabajo cambió (In/Out). UNA señal, al soltar el tirador:
    // el área de trabajo NO entra en el historial de deshacer (se guarda
    // aparte, en el .dcproj), así que no hay gesto ni paso de deshacer.
    void workAreaChanged(double startUs, double endUs);

protected:
    void hoverMoveEvent(QHoverEvent* e) override;
    void hoverLeaveEvent(QHoverEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    enum class HitKind { None, Ruler, Marker, ClipBody, TrimLeft, TrimRight, RollEdge, Transition, ClipKeyframe, PropKeyframe, WorkIn, WorkOut };
    struct Hit {
        HitKind kind = HitKind::None;
        int rowIndex = -1;
        int subRowIndex = -1;
        int clipId = 0;
        int neighborId = 0;       // para RollEdge / Transition
        int markerIndex = -1;     // para Marker
        double keyTimeUs = 0.0;   // para ClipKeyframe / PropKeyframe
        QString propKey;          // para PropKeyframe
        QVariantMap clip;
    };

    enum class DragMode { None, Scrub, Move, TrimLeft, TrimRight, Roll, Slide, Marquee, ClipKeyframe, PropKeyframe, WorkIn, WorkOut };
    struct DragState {
        DragMode mode = DragMode::None;
        int clipId = 0;
        int neighborId = 0;
        int fromRow = -1;
        int currentRow = -1;
        bool isAudio = false;
        double startX = 0.0;
        double startY = 0.0;
        double origStartUs = 0.0;
        double origDurationUs = 0.0;
        double currentKeyUs = 0.0;
        QString propKey;
        double pressUs = 0.0;
        double lastX = 0.0;
        double lastY = 0.0;
        bool moved = false;
        bool gestureOpen = false;
        // El área de trabajo mientras se arrastra un tirador: el valor que se
        // está moviendo y el que se mueve por efecto (el otro extremo).
        double workStartUs = 0.0;
        double workEndUs = 0.0;
    };

    void rebuildLayout();
    Hit hitTest(const QPointF& pos) const;
    double snapTime(double candidateUs, int ignoreClipId, bool* snapped, double* guideUs) const;
    void updateDrag(const QPointF& pos);
    void updateWorkDrag(const QPointF& pos);
    void finishDrag(bool commit);
    void tickAutoscroll();

    void paintRuler(QPainter* p, double w) const;
    void paintTracks(QPainter* p, double w, double h) const;
    void paintSubRows(QPainter* p, double w, double h) const;
    void paintClip(QPainter* p, const TimelineRow& row, const QVariantMap& clip,
                   double visStartUs, double visEndUs) const;
    void paintPlayhead(QPainter* p, double h) const;
    // El área de trabajo: el tramo fuera del rango, apagado, y sus bordes.
    void paintWorkArea(QPainter* p, double w, double h) const;

    // ¿Hay área de trabajo? (sin ella no hay tiradores: el rango es toda la
    // composición).
    bool hasWorkArea() const { return workEndUs_ > 0.0; }
    // El In y el Out que se están viendo: durante el arrastre son los del
    // tirador en movimiento, si no los del proyecto.
    double workStartNow() const;
    double workEndNow() const;
    double frameUs() const { return 1e6 / std::max(1.0, fps_); }

    TimelineLayout layout_;
    QVariantList rows_;
    QSet<int> expandedRows_;
    int selectedClipId_ = 0;
    QVariantList selection_;
    QString tool_ = QStringLiteral("select");
    bool zoomTool_ = false;
    bool snapping_ = true;
    double pps_ = 60.0;
    double scrollX_ = 0.0;
    double scrollY_ = 0.0;
    double rowHeight_ = TimelineLayout::kDefaultRowHeight;
    double durationUs_ = 10e6;
    double playheadUs_ = 0.0;
    double workStartUs_ = 0.0;
    double workEndUs_ = 0.0;
    double fps_ = 30.0;
    QVariantList markers_;

    DragState drag_;
    Hit hover_;
    int dropTargetRow_ = -1;
    bool hasSnapGuide_ = false;
    double snapGuideUs_ = 0.0;
    QRectF marqueeRect_;
    QTimer autoscrollTimer_;
};

} // namespace dcore::studio
