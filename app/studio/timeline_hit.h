// ESCRITORIO · Estudio: la prueba de impacto del lienzo de la línea de tiempo,
// como FUNCIÓN LIBRE (sin QML, sin motor, sin GPU).
//
// Antes vivía dentro de TimelineCanvas y no se podía probar: una captura
// estática no enseña qué pasa CUANDO se hace clic, y por eso un defecto se
// coló (la franja del tirador tapaba los clics de los clips). Aquí la escena
// es un struct plano y la función es pura: la prueba la llama directamente.
#pragma once
#include "timeline_layout.h"
#include <QPointF>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace dcore::studio {

enum class TimelineHitKind {
    None,
    Ruler,
    Marker,
    ClipBody,
    TrimLeft,
    TrimRight,
    RollEdge,
    Transition,
    ClipKeyframe,
    PropKeyframe,
    WorkIn,
    WorkOut,
};

struct TimelineHit {
    TimelineHitKind kind = TimelineHitKind::None;
    int rowIndex = -1;
    int subRowIndex = -1;
    int clipId = 0;
    int neighborId = 0;     // para RollEdge / Transition
    int markerIndex = -1;   // para Marker
    double keyTimeUs = 0.0; // para ClipKeyframe / PropKeyframe
    QString propKey;        // para PropKeyframe
    QVariantMap clip;
};

// Lo que la prueba de impacto necesita saber de la escena.
struct TimelineHitScene {
    const TimelineLayout* layout = nullptr;
    double pps = 60.0;
    double scrollX = 0.0;
    double scrollY = 0.0;
    // El rango que se está VIENDO ahora (durante el arrastre, el del tirador
    // en movimiento: una sola fuente de verdad para la regla, las pistas y el
    // hit-test).
    double workStartUs = 0.0;
    double workEndUs = 0.0;
    QVariantList markers;
};

// El tirador (In/Out) vive SÓLO en la regla (como en Premiere): en las
// pistas el área de trabajo es sólo el apagado, sin tirador. Si no, la franja
// del tirador (12 px de banda muerta) se come los clics de los clips, de sus
// claves y de los marcadores.
constexpr double kWorkRulerHitPx = 8.0;
constexpr double kEdgeHitPx = 7.0;
constexpr double kKeyHitPx = 7.0;
constexpr double kMarkerHitPx = 7.0;
constexpr double kMarkerBandPx = 15.0;

TimelineHit timelineHitTest(const TimelineHitScene& scene, const QPointF& pos);

} // namespace dcore::studio
