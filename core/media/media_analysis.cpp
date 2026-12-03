// ESCRITORIO · Análisis del material (implementación).
#include "media_analysis.h"

#include <algorithm>
#include <cmath>

namespace dcore::media {

double averageLuma(const std::vector<Sample>& s) {
    if (s.empty()) return 0.0;
    double sum = 0.0;
    for (const Sample& x : s) sum += x.luma;
    return sum / double(s.size());
}

std::vector<double> detectCuts(const std::vector<Sample>& s, double threshold) {
    std::vector<double> cuts;
    for (size_t i = 1; i < s.size(); ++i) {
        if (std::fabs(s[i].luma - s[i - 1].luma) >= threshold) cuts.push_back(s[i].t);
    }
    return cuts;
}

std::vector<Shot> scoreShots(const std::vector<Sample>& s, const std::vector<double>& cuts) {
    std::vector<Shot> shots;
    if (s.empty()) return shots;
    double start = s.front().t;
    size_t next = 0;
    for (size_t i = 1; i <= s.size(); ++i) {
        const bool atEnd = (i == s.size());
        const bool isCut = !atEnd && next < cuts.size() && s[i].t >= cuts[next];
        if (!atEnd && !isCut) continue;
        Shot sh;
        sh.start = start;
        sh.end = atEnd ? s.back().t : s[i].t;
        double contrast = 0.0, motion = 0.0, luma = 0.0;
        size_t count = 0;
        for (size_t k = 0; k < i; ++k) {
            if (s[k].t < start) continue;
            contrast += s[k].contrast;
            motion += s[k].motion;
            luma += s[k].luma;
            ++count;
        }
        if (count) {
            contrast /= double(count);
            motion /= double(count);
            luma /= double(count);
        }
        sh.score = std::clamp(contrast - 0.5 * motion, 0.0, 1.0);
        auto best = bestMoment(s, sh.start, sh.end);
        sh.bestFrom = best.first;
        sh.bestTo = best.second;
        shots.push_back(sh);
        if (!atEnd) {
            start = s[i].t;
            ++next;
        }
    }
    return shots;
}

std::pair<double, double> bestMoment(const std::vector<Sample>& s, double from, double to,
                                     double window) {
    if (s.empty() || to <= from) return {from, to};
    double bestScore = -1.0, bestAt = from;
    for (const Sample& x : s) {
        if (x.t < from || x.t > to) continue;
        double end = std::min(to, x.t + window);
        double score = 0.0, count = 0.0;
        for (const Sample& y : s) {
            if (y.t < x.t || y.t > end) continue;
            score += y.contrast - 0.25 * std::fabs(y.motion - 0.2);
            count += 1.0;
        }
        if (count > 0) score /= count;
        if (score > bestScore) {
            bestScore = score;
            bestAt = x.t;
        }
    }
    return {bestAt, std::min(to, bestAt + window)};
}
std::vector<Cut> detectMotionCuts(const std::vector<Sample>& s, double threshold) {
    std::vector<Cut> cuts;
    for (size_t i = 1; i < s.size(); ++i) {
        const double change = std::fabs(s[i].motion);
        if (change >= threshold) cuts.push_back(Cut{s[i].t, std::clamp(change, 0.0, 1.0)});
    }
    return cuts;
}
std::vector<double> cutTimes(const std::vector<Cut>& cuts) {
    std::vector<double> out;
    out.reserve(cuts.size());
    for (const Cut& c : cuts) out.push_back(c.t);
    return out;
}
double meanMotion(const std::vector<Sample>& s) {
    if (s.empty()) return 0.0;
    double sum = 0.0;
    for (const Sample& x : s) sum += x.motion;
    return sum / double(s.size());
}
double lumaSpread(const std::vector<Sample>& s) {
    if (s.empty()) return 0.0;
    double lo = s.front().luma, hi = s.front().luma;
    for (const Sample& x : s) {
        lo = std::min(lo, x.luma);
        hi = std::max(hi, x.luma);
    }
    return std::clamp(hi - lo, 0.0, 1.0);
}
std::vector<Shot> scoreShotsByMotion(const std::vector<Sample>& s, const std::vector<double>& cuts) {
    std::vector<Shot> shots;
    if (s.empty()) return shots;
    size_t start = 0, next = 0;
    for (size_t i = 1; i <= s.size(); ++i) {
        const bool atEnd = (i == s.size());
        const bool isCut = !atEnd && next < cuts.size() && s[i].t >= cuts[next];
        if (!atEnd && !isCut) continue;
        Shot sh;
        sh.start = s[start].t;
        sh.end = atEnd ? s.back().t : s[i].t;
        double lo = s[start].luma, hi = s[start].luma, motion = 0.0;
        double bestLocal = -1.0;
        double bestAt = s[start].t;
        for (size_t k = start; k < i; ++k) {
            lo = std::min(lo, s[k].luma);
            hi = std::max(hi, s[k].luma);
            motion += s[k].motion;
            // el momento con más salto de brillo y sin movimiento excesivo
            const double jump = k > start ? std::fabs(s[k].luma - s[k - 1].luma) : 0.0;
            const double local = jump - 0.25 * s[k].motion;
            if (local > bestLocal) { bestLocal = local; bestAt = s[k].t; }
        }
        const double count = double(i - start);
        if (count > 0) motion /= count;
        sh.score = std::clamp((hi - lo) - 0.5 * motion, 0.0, 1.0);
        sh.bestFrom = bestAt;
        sh.bestTo = std::min(sh.end, bestAt + 2.0);
        shots.push_back(sh);
        if (!atEnd) {
            start = i;
            ++next;
        }
    }
    return shots;
}

} // namespace dcore::media
