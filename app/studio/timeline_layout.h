// ESCRITORIO · Estudio: geometría vertical compartida entre el lienzo de la
// línea de tiempo (TimelineCanvas) y las cabeceras de pista (TimelineTrackHeaders).
//
// Fase 2: soporta sub-filas desplegables de propiedades animadas (keyframes)
// debajo de cada pista, manteniendo alineación exacta al píxel entre cabeceras
// y lienzo.
#pragma once
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <vector>

namespace dcore::studio {

struct TimelineRow {
    int modelIndex = 0;       // índice dentro de `rows`
    int trackIndex = 0;       // índice real de pista en StudioController
    bool isAudio = false;
    bool placeholder = false;
    bool locked = false;
    bool muted = false;
    bool ducked = false;
    bool hasKeyframes = false;
    bool expanded = false;
    QString kind;
    QString label;
    QString name;
    double y = 0.0;           // coordenada Y en contenido (bajo la regla)
    double height = 64.0;
    QVariantList clips;
};

struct TimelineSubRow {
    int parentModelIndex = 0;
    int clipId = 0;
    QString propKey;          // "pos_x", "scale_x", "opacity", ...
    QString propLabel;        // etiqueta legible ("Posición X", ...)
    double y = 0.0;
    double height = 24.0;
    QVariantList keys;        // [[t_us, value, interp_mode], ...]
};

class TimelineLayout {
public:
    static constexpr double kRulerHeight = 28.0;
    static constexpr double kGap = 1.0;
    static constexpr double kDivider = 9.0;
    static constexpr double kSubRowHeight = 24.0;
    static constexpr double kMinRowHeight = 36.0;
    static constexpr double kMaxRowHeight = 112.0;
    static constexpr double kDefaultRowHeight = 64.0;
    static constexpr double kLeftPad = 14.0;

    void rebuild(const QVariantList& tracks, double rowHeight, const QSet<int>& expandedRows = {});

    const std::vector<TimelineRow>& rows() const { return rows_; }
    const std::vector<TimelineSubRow>& subRows() const { return subRows_; }
    double dividerY() const { return dividerY_; }
    bool hasDivider() const { return hasDivider_; }
    double contentHeight() const { return contentHeight_; }

    // Devuelve el índice dentro de rows() o -1 si está fuera (o en una sub-fila).
    int rowIndexAtY(double contentY) const;
    // Devuelve el índice dentro de subRows() o -1 si no está en una sub-fila.
    int subRowIndexAtY(double contentY) const;
    const TimelineRow* rowForTrack(int trackIndex, bool isAudio) const;

    static double xOf(double us, double pps, double scrollX) {
        return kLeftPad + (us / 1e6) * pps - scrollX;
    }
    static double usOf(double x, double pps, double scrollX) {
        if (pps <= 0.0) return 0.0;
        return std::max(0.0, ((x + scrollX - kLeftPad) / pps) * 1e6);
    }

private:
    std::vector<TimelineRow> rows_;
    std::vector<TimelineSubRow> subRows_;
    double dividerY_ = -1.0;
    bool hasDivider_ = false;
    double contentHeight_ = 0.0;
};

} // namespace dcore::studio
