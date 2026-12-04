// ESCRITORIO · Estudio: geometría vertical compartida entre el lienzo de la
// línea de tiempo (TimelineCanvas) y las cabeceras de pista (TimelineTrackHeaders).
//
// Inspirado en TimelineLayout.swift de Moga Video Edit: una única fuente de
// verdad para que las pistas del lienzo y sus cabeceras nunca puedan quedar
// desalineadas.
#pragma once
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
    QString kind;
    QString label;
    QString name;
    double y = 0.0;           // coordenada Y en contenido (bajo la regla)
    double height = 64.0;
    QVariantList clips;
};

class TimelineLayout {
public:
    static constexpr double kRulerHeight = 28.0;
    static constexpr double kGap = 1.0;
    static constexpr double kDivider = 9.0;
    static constexpr double kMinRowHeight = 36.0;
    static constexpr double kMaxRowHeight = 112.0;
    static constexpr double kDefaultRowHeight = 64.0;
    static constexpr double kLeftPad = 14.0;

    void rebuild(const QVariantList& tracks, double rowHeight);

    const std::vector<TimelineRow>& rows() const { return rows_; }
    double dividerY() const { return dividerY_; }
    bool hasDivider() const { return hasDivider_; }
    double contentHeight() const { return contentHeight_; }

    // Devuelve el índice dentro de rows() o -1 si está fuera.
    int rowIndexAtY(double contentY) const;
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
    double dividerY_ = -1.0;
    bool hasDivider_ = false;
    double contentHeight_ = 0.0;
};

} // namespace dcore::studio
