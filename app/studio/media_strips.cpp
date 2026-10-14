#include "media_strips.h"
#include "app_log.h"
#include "../../platform/desktop/audio_decoder.h"
#include "../../platform/desktop/video_source.h"
#include <QElapsedTimer>
#include <QPainter>
#include <QThreadPool>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

using desktop::VideoFrame;
using desktop::VideoSource;

static constexpr TimeUs kPeakStepUs = 10'000;   // una barra de onda cada 10 ms
static constexpr int kThumbHeight = 64;

MediaStrips* MediaStrips::instance() {
    static MediaStrips* s = new MediaStrips;    // vive todo el proceso
    return s;
}

void MediaStrips::shutdown() { stop_ = true; }

void MediaStrips::analyze(quint32 id, const QString& path, qint64 dur) {
    {
        std::lock_guard lk(mtx_);
        if (entries_.count(id)) return;
        entries_[id] = std::make_shared<Entry>();
    }
    QThreadPool::globalInstance()->start([this, id, path, dur] { runThumbs(id, path, dur); });
    QThreadPool::globalInstance()->start([this, id, path, dur] { runWave(id, path, dur); });
}

// Miniaturas: un lector propio recorre la fuente de corrido (sin saltos: en
// videos con pocos fotogramas clave saltar sería lentísimo).
void MediaStrips::runThumbs(quint32 id, QString path, qint64 dur) {
    QElapsedTimer clock; clock.start();
    VideoSource vs;
    if (!vs.open(path.toStdString(), true, nullptr)) return;
    vs.setYuvOutput(false);                              // RGBA ya convertido
    const auto& info = vs.info();
    const TimeUs step = std::clamp<TimeUs>(dur / 120, 100'000, 2'000'000);
    { std::lock_guard lk(mtx_); if (auto& e = entries_[id]) e->thumbStep = step; }
    int made = 0;
    for (TimeUs t = step / 2; t < std::max<qint64>(dur, 1) && !stop_; t += step) {
        VideoFrame f;
        if (vs.frameAt(t, &f) == VideoSource::Result::Error || f.layout != VideoFrame::Layout::Rgba) break;
        const QImage full(f.plane0, int(info.width), int(info.height), f.stride0, QImage::Format_RGBA8888);
        QImage small = full.scaledToHeight(kThumbHeight, Qt::SmoothTransformation);
        if (info.rotationDeg) small = small.transformed(QTransform().rotate(info.rotationDeg));
        {
            std::lock_guard lk(mtx_);
            if (auto it = entries_.find(id); it != entries_.end()) it->second->thumbs.push_back(std::move(small));
        }
        if (++made % 8 == 1) emit updated(id);           // se ven aparecer mientras se calculan
    }
    emit updated(id);
    AppLog::post(AppLog::Debug, QStringLiteral("Medios"), QStringLiteral("%1 miniaturas de %2 en %3 ms")
                 .arg(made).arg(path.section('/', -1)).arg(clock.elapsed()));
}

// Onda: el audio entero, en bloques de 1 s, reducido a picos cada 10 ms.
void MediaStrips::runWave(quint32 id, QString path, qint64 dur) {
    AudioDecoder dec;
    if (!dec.open(path.toUtf8().constData())) {         // video mudo
        { std::lock_guard lk(mtx_); if (auto it = entries_.find(id); it != entries_.end()) it->second->audioDone = true; }
        emit updated(id);
        return;
    }
    const int ch = std::max(1, dec.channelCount()), rate = std::max(1, dec.sampleRate());
    const size_t samplesPerPeak = size_t(int64_t(rate) * kPeakStepUs / 1'000'000);
    std::vector<uint8_t> peaks;
    peaks.reserve(size_t(dur / kPeakStepUs + 8));
    std::vector<int16_t> pcm;
    size_t inBucket = 0; int bucketMax = 0;
    for (TimeUs target = 1'000'000; !stop_; target += 1'000'000) {
        pcm.clear();
        const bool more = dec.decodeUpTo(target, pcm);
        for (size_t i = 0; i + size_t(ch) <= pcm.size(); i += size_t(ch)) {
            int m = 0;
            for (int c = 0; c < ch; ++c) m = std::max(m, std::abs(int(pcm[i + size_t(c)])));
            bucketMax = std::max(bucketMax, m);
            if (++inBucket >= samplesPerPeak) {
                peaks.push_back(uint8_t(std::min(255, bucketMax >> 7)));
                inBucket = 0; bucketMax = 0;
            }
        }
        {
            std::lock_guard lk(mtx_);
            if (auto it = entries_.find(id); it != entries_.end()) { it->second->peaks = peaks; it->second->audio = true; }
        }
        emit updated(id);
        if (!more) break;
    }
    std::lock_guard lk(mtx_);
    if (auto it = entries_.find(id); it != entries_.end()) it->second->audioDone = true;
}

QImage MediaStrips::thumbAt(quint32 id, TimeUs t) const {
    std::lock_guard lk(mtx_);
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second->thumbs.empty() || it->second->thumbStep <= 0) return {};
    const auto& e = *it->second;
    const size_t i = size_t(std::clamp<int64_t>(t / e.thumbStep, 0, int64_t(e.thumbs.size()) - 1));
    return e.thumbs[i];
}

float MediaStrips::peak(quint32 id, TimeUs a, TimeUs b) const {
    std::lock_guard lk(mtx_);
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second->peaks.empty()) return -1;
    const auto& p = it->second->peaks;
    const int64_t i0 = std::max<int64_t>(0, a / kPeakStepUs), i1 = std::max(i0 + 1, b / kPeakStepUs);
    if (i0 >= int64_t(p.size())) return -1;
    uint8_t m = 0;
    for (int64_t i = i0; i < std::min<int64_t>(i1, int64_t(p.size())); ++i) m = std::max(m, p[size_t(i)]);
    return float(m) / 255.f;
}

bool MediaStrips::hasAudio(quint32 id) const {
    std::lock_guard lk(mtx_);
    auto it = entries_.find(id);
    return it != entries_.end() && it->second->audio;
}

// ── ClipStrip ─────────────────────────────────────────────────────────
ClipStrip::ClipStrip(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(false);
    connect(MediaStrips::instance(), &MediaStrips::updated, this, [this](quint32 id) {
        if (int(id) == src_) { update(); emit dataChanged(); }
    }, Qt::QueuedConnection);
}

bool ClipStrip::hasAudio() const { return src_ > 0 && MediaStrips::instance()->hasAudio(quint32(src_)); }

void ClipStrip::paint(QPainter* p) {
    if (src_ <= 0 || span_ <= 0 || width() < 2) return;
    auto* ms = MediaStrips::instance();
    const double w = width(), h = height();
    const bool audio = wave_ && ms->hasAudio(quint32(src_));
    const double waveH = audio ? (thumbs_ ? std::min(18.0, std::floor(h * 0.4)) : h - 2) : 0;   // clip de solo audio: onda a todo lo alto
    const double thumbH = h - waveH;
    if (thumbs_ && thumbH >= 8) {
        // Miniaturas de ancho fijo según su proporción; la de cada casilla es
        // la del instante de fuente que cae en su centro.
        const QImage first = ms->thumbAt(quint32(src_), TimeUs(in_));
        const double aspect = first.isNull() ? 16.0 / 9.0 : double(first.width()) / std::max(1, first.height());
        const double tw = std::max(12.0, thumbH * aspect);
        p->setRenderHint(QPainter::SmoothPixmapTransform, true);
        for (double x = 0; x < w; x += tw) {
            const double centre = std::min(w, x + tw / 2);
            const TimeUs t = TimeUs(in_ + span_ * centre / w);
            const QImage img = ms->thumbAt(quint32(src_), t);
            if (img.isNull()) continue;
            p->drawImage(QRectF(x, 0, tw, thumbH), img);
        }
        p->fillRect(QRectF(0, 0, w, thumbH), QColor(10, 11, 15, 70));   // que el nombre se siga leyendo
    }
    if (audio && waveH >= 3) {
        const double y0 = h - waveH;
        p->fillRect(QRectF(0, y0, w, waveH), QColor(10, 11, 15, 150));
        p->setPen(Qt::NoPen);
        p->setBrush(waveColor_);
        const double usPerPx = span_ / w;
        for (int x = 0; x < int(w); ++x) {
            const TimeUs a = TimeUs(in_ + usPerPx * x), b = TimeUs(in_ + usPerPx * (x + 1));
            const float pk = ms->peak(quint32(src_), a, b);
            if (pk <= 0) continue;
            const double bh = std::max(1.0, (waveH - 2) * pk);   // lineal, como Premiere: lo fuerte se ve fuerte
            p->drawRect(QRectF(x, y0 + (waveH - bh) / 2, 1, bh));
        }
    }
}

} // namespace dcore::studio
