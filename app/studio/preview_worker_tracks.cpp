#include "preview_worker.h"
#include "app_log.h"

#include "core/tracking/image_pyramid.h"
#include "core/tracking/point_tracker.h"
#include "core/tracking/planar_tracker.h"
#include "platform/desktop/video_source.h"

#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <thread>

namespace dcore::studio {

using desktop::VideoSource;
using desktop::VideoFrame;
using desktop::VideoInfo;

// ── El seguimiento (After Effects · Fase 4) ─────────────────────────────────
//
// El núcleo trae las piezas puras: el tracker de un punto (`PointTracker`),
// el estabilizador de cámara con suavizado de ventana centrada y retraso fijo
// (`CameraStabilizer`) y el tracker planar. Este módulo une el cableado:
// decodifica los fotogramas del clip (`VideoSource`, software, en Nv12: el
// primer plano ES la luminancia), los lleva a `GrayImage`, sigue el rasgo del
// recuadro fotograma a fotograma y escribe las claves de la posición (px/py)
// del clip. El trabajo pesado corre en su propio hilo (`trackThread_`); los
// toques al proyecto (las claves) se hacen SIEMPRE en el hilo del worker,
// adonde la muestra llega en cola (`trackApply`) ✓.
//
// LA REGLA DEL SIGNO (derivada de W = T + M·c, la posición del rasgo en el
// lienzo: T es el offset de la capa en NDC y M su escala+giro):
//   · Un desplazamiento de `dx` px de la fuente es, en el contenido de la
//     capa (que siempre ocupa NDC −1..1 ✓), 2·dx/srcW: independiente del
//     tamaño del lienzo ✓.
//   · «Seguir rasgo» (clavar el punto): el rasgo queda QUIETO en el lienzo,
//     así que ΔT = −M·Δc ⟹ la clave vale −sx·2·acc/srcW (acc = movimiento
//     acumulado del rasgo en la fuente ✓). Como AE «Stabilize» de un punto ✓.
//   · «Estabilizar cámara»: el warp de corrección C del estabilizador
//     traslada el contenido +C.tx (ver planar_tracker.cpp ✓); reproducir el
//     warp con el offset de la capa es ΔT = +M·C.t ⟹ sx·2·C.tx/srcW ✓.
//   · En ambos casos el valor de la clave lleva multiplicado por sx/sy de la
//     capa EN el tiempo de la clave (`buildTransform` de clip.h ✓: la
//     traslación se aplica DESPUÉS de la escala, y el pivote no altera los
//     incrementos ✓).
//   · La rotación de la fuente (los vídeos del móvil la llevan) se traduce:
//     el análisis corre en el fotograma CODIFICADO y el recuadro y los
//     desplazamientos se convier_ten al mostrado ✓.

namespace {

// La luminancia del Nv12 → `GrayImage` (0..1 ✓): rango de vídeo 16-235 o
// completo, y a la mitad con promedio de bloque 2×2 cuando el fotograma es
// grande (1920+): el análisis no necesita 4K y la pirámide lo agradece.
// El factor efectivo sale por `factor` para usar la misma escala en el
// recuadro y en las muestras ✓.
GrayImage toGray(const VideoFrame& f, int srcW, int srcH, int& factor) {
    factor = srcW > 1600 ? 2 : 1;
    const int w = std::max(1, srcW / factor), h = std::max(1, srcH / factor);
    GrayImage g(w, h);
    const uint8_t* p = f.plane0;
    const int stride = f.stride0;
    const float lo = f.fullRange ? 0.f : 16.f;
    const float span = f.fullRange ? 255.f : 219.f;
    if (factor == 1) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                g.pixels[size_t(y) * w + x] = std::clamp((float(p[y * stride + x]) - lo) / span, 0.f, 1.f);
    } else {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int sx = x * 2, sy = y * 2;
                float s = float(p[sy * stride + sx]) + float(p[sy * stride + sx + 1]);
                int n = 2;
                if (sy + 1 < srcH) {
                    s += float(p[(sy + 1) * stride + sx]) + float(p[(sy + 1) * stride + sx + 1]);
                    n = 4;
                }
                g.pixels[size_t(y) * w + x] = std::clamp((s / float(n) - lo) / span, 0.f, 1.f);
            }
    }
    return g;
}

// El giro horario que hay que aplicar AL MOSTRAR (VideoInfo::rotationDeg).
// El recuadro vive en el fotograma MOSTRADO (0..1); el análisis trabaja en el
// codificado: aquí están las dos traducciones ✓.
struct RotMap {
    int deg;      // 0, 90, 180, 270
    int rawW, rawH, dispW, dispH;   // píxeles

    static RotMap make(const VideoInfo& info) {
        const int w = int(info.width), h = int(info.height);
        const int d = ((info.rotationDeg % 360) + 360) % 360;
        return {d, w, h, d == 90 || d == 270 ? h : w, d == 90 || d == 270 ? w : h};
    }

    // El recuadro (0..1 del mostrado) a píxeles codificados (x desde la
    // izquierda, y desde arriba ✓). 90°: el eje x del mostrado viene del y
    // del codificado al revés (ver la nota de arriba ✓).
    void regionRaw(const TrackerRegion& r, double& x, double& y, double& w, double& h) const {
        if (deg == 90) {
            w = r.h * rawW; h = r.w * rawH;
            x = r.cy * rawW - w / 2;
            y = (1.0 - r.cx) * rawH - h / 2;
        } else if (deg == 270) {
            w = r.h * rawW; h = r.w * rawH;
            x = (1.0 - r.cy) * rawW - w / 2;
            y = r.cx * rawH - h / 2;
        } else {
            w = r.w * rawW; h = r.h * rawH;
            x = r.cx * rawW - w / 2;
            y = r.cy * rawH - h / 2;
        }
    }

    // El desplazamiento medido en codificados, al mostrado ✓ (90° = giro
    // horario: el vector derecho del codificado baja en el mostrado ✓).
    void deltaDisplay(double dx, double dy, double& ddx, double& ddy) const {
        switch (deg) {
        case 90:  ddx = -dy; ddy = dx;  break;
        case 270: ddx = dy;  ddy = -dx; break;
        case 180: ddx = -dx; ddy = -dy; break;
        default:  ddx = dx;  ddy = dy;  break;
        }
    }
};

} // namespace

// ── el recuadro del rasgo a seguir ──────────────────────────────────────────
void PreviewWorker::setTrackerRegion(quint32 clipId, const QVariantMap& region) {
    if (!session_ || clipId == 0) return;
    bool changed = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        // El recuadro vive en 0..1 del fotograma mostrado ✓; una anchura nula
        // no puede seguir nada ✓.
        if (region.contains("cx")) c->tracker.cx = std::clamp(region.value("cx").toDouble(), 0.0, 1.0);
        if (region.contains("cy")) c->tracker.cy = std::clamp(region.value("cy").toDouble(), 0.0, 1.0);
        if (region.contains("w"))  c->tracker.w  = std::clamp(region.value("w").toDouble(), 0.02, 1.0);
        if (region.contains("h"))  c->tracker.h  = std::clamp(region.value("h").toDouble(), 0.02, 1.0);
        changed = true;
        return true;
    });
    if (changed) {
        logEdit(QStringLiteral("%1 · recuadro de seguimiento").arg(clipLabel(clipId)));
        publish();
    }
}

// ── arrancar el análisis (sigue el rasgo «0» o estabiliza la cámara «1») ────
void PreviewWorker::trackMotion(quint32 clipId, int kind, bool apply, int maskIndex) {
    if (!session_ || trackRunning_) return;
    auto snap = session_->snapshot();
    if (!snap) return;
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) { emit notice(tr("No hay ningún clip que seguir."), true); return; }
    if (c->sourceType != SourceType::Video) {
        emit notice(tr("Solo se puede seguir la imagen de un vídeo."), true);
        return;
    }
    // El destino máscara: índice válido y solo con «seguir rasgo» (el
    // estabilizador mueve el CONTENTIDO entero; una máscara que persigue un
    // rasgo dentro de un contenido estabilizado no tiene respuesta sólida ✓).
    if (maskIndex >= 0 && (size_t(maskIndex) >= c->masks.size() || kind != 0)) maskIndex = -1;
    const auto it = sources_.find(c->sourceId);
    if (it == sources_.end() || it->second.path.isEmpty()) {
        emit notice(tr("Este clip no viene de un archivo: no se puede seguir."), true);
        return;
    }
    if (c->duration <= 0) {
        emit notice(tr("El clip es demasiado corto para el análisis."), true);
        return;
    }

    TrackJob job;
    job.clipId = clipId;
    job.kind = kind == 1 ? 1 : 0;
    job.maskIndex = maskIndex;
    job.apply = apply;
    job.path = it->second.path;          // el ORIGINAL (el proxy es para la vista ✓)
    job.timelineStart = c->start;        // las claves van en tiempo de línea ✓
    job.clipIn = c->in;
    job.clipDur = c->duration;
    job.timeMap = c->timeMap;            // las claves van al tiempo de la LÍNEA ✓
    job.compW = compW_;                  // el lienzo: NDC → px del camino ✓
    job.compH = compH_;
    job.region = c->tracker;

    trackRunning_ = true;
    trackCancel_ = false;
    emit trackStarted(clipId, job.kind);
    if (trackThread_.joinable()) trackThread_.join();
    trackThread_ = std::thread([this, job]() { trackJob(job); });
}

void PreviewWorker::cancelTracking() {
    trackCancel_ = true;
}

// ── el trabajo pesado (hilo aparte: nada de la sesión ni del motor aquí) ────
void PreviewWorker::trackJob(const TrackJob& job) {
    VideoSource source;
    std::string err;
    source.setYuvOutput(true);           // Nv12: la luminancia en el plano 0 ✓
    auto fail = [this, &job](const QString& why) {
        TrackNote note;
        note.message = why;
        wrapTrack(job, false, note);
    };
    if (!source.open(job.path.toStdString(), /*allowHardware=*/false, &err)) {
        fail(QString::fromStdString(err));
        return;
    }
    const VideoInfo info = source.info();
    if (info.width == 0 || info.height == 0) {
        fail(tr("El vídeo no trae imagen."));
        return;
    }
    const RotMap rot = RotMap::make(info);
    const int rawW = rot.rawW, rawH = rot.rawH;

    // El paso: un fotograma por paso de fps ✓; en clips muy largos se
    // muestrea (como AE, que reparte claves a lo largo del clip ✓).
    const double fps = info.fps > 1.0 && info.fps < 1000.0 ? info.fps : 30.0;
    TimeUs step = TimeUs(std::max(1000.0, 1e6 / fps));
    const double nativeFrames = double(job.clipDur) / double(step);
    if (nativeFrames > 2400.0) step = TimeUs(std::max<qint64>(1000, qint64(double(job.clipDur) / 2400.0)));
    const TimeUs last = job.clipIn + job.clipDur;

    TrackerSettings settings;            // los defectos del núcleo ✓
    PointTracker tracker;
    tracker.setSettings(settings);
    CameraStabilizer stabilizer;
    CameraStabilizer::Settings stab;     // ventana 15 · suavizado 0,85 ✓

    // Las muestras: `pts` son los instantes de la FUENTE de cada fotograma
    // analizado; el fotograma 0 es el origen (offset 0 ✓). Para «estabilizar»,
    // `corr[j]` es la corrección del fotograma j+1 (el índice interno j del
    // estabilizador ↔ el fotograma j+1 de las muestras ✓; la entrega es en
    // orden estricto, ver planar_tracker.cpp ✓).
    std::vector<TimeUs> pts;
    std::vector<double> accX, accY;      // «seguir»: el rasgo acumulado (px crudos ✓)
    std::vector<Homography> corr;        // «estabilizar»: correcciones en orden ✓
    GrayImage prev;
    double dxAcc = 0.0, dyAcc = 0.0;
    int factor = 1, lost = 0;
    TimeUs progressAt = 0;
    bool ok = true;
    QString why;

    for (TimeUs t = job.clipIn; t < last; t += step) {
        if (trackCancel_) { ok = false; why = tr("Análisis cancelado."); break; }
        VideoFrame f;
        const auto r = source.frameAt(t, &f);
        if (r == VideoSource::Result::Same) continue;
        // Un fotograma ilegible: si aún no hay plantilla se ignora (el
        // decodificador arranca tan pronto puede ✓); si la hay, es el final
        // de lo decodificable: se corta con lo que queda ✓.
        if (r == VideoSource::Result::Error || !f.plane0 || f.layout != VideoFrame::Layout::Nv12) {
            if (pts.empty()) continue;
            break;
        }
        int f1 = 1;
        GrayImage g = toGray(f, rawW, rawH, f1);
        factor = f1;

        if (!tracker.hasTemplate()) {
            double rx, ry, rw, rh;
            rot.regionRaw(job.region, rx, ry, rw, rh);
            // Se trabaja en píxeles ANALIZADOS (con la reducción ✓); el
            // mínimo deja hueco para la pirámide (una plantilla mínima ✓).
            int x = int(std::clamp(rx, 0.0, std::max(0.0, double(rawW - 12)))) / factor;
            int y = int(std::clamp(ry, 0.0, std::max(0.0, double(rawH - 12)))) / factor;
            const int w = std::clamp(int(rw) / factor, 12, g.width);
            const int h = std::clamp(int(rh) / factor, 12, g.height);
            x = std::clamp(x, 0, g.width - w);
            y = std::clamp(y, 0, g.height - h);
            tracker.setTemplate(g, x, y, w, h);
            pts.push_back(t);
            accX.push_back(0.0);
            accY.push_back(0.0);
        } else {
            const TrackResult trk = tracker.follow(prev, g);
            if (!trk.tracked) ++lost;
            const double mdx = trk.tracked ? trk.dx : 0.0;
            const double mdy = trk.tracked ? trk.dy : 0.0;
            dxAcc += mdx;
            dyAcc += mdy;
            pts.push_back(t);
            accX.push_back(dxAcc);
            accY.push_back(dyAcc);
            if (job.kind == 1) {
                // El movimiento de la CÁMERA es el del contenido entero ✓; la
                // corrección de un fotograma se entrega con retraso (la
                // ventana centrada ✓) en orden estricto ✓.
                Homography correction;
                const int delivered = stabilizer.addAndCorrect(Homography::similarity(1.0, 0.0, mdx, mdy), correction, stab);
                if (delivered >= 0) corr.push_back(correction);
            }
        }
        prev = std::move(g);

        if (t - progressAt >= std::max<TimeUs>(TimeUs(200000), job.clipDur / 25)) {
            progressAt = t;
            const int pct = int(100.0 * (double(t - job.clipIn) / double(job.clipDur)));
            emit trackProgress(job.clipId, std::min(99, std::max(1, pct)));
        }
    }

    // La cola del estabilizador: los fotogramas del final, cuya ventana nunca
    // se llena, se corrigen con la ventana recortada ✓.
    if (ok && job.kind == 1) stabilizer.flush(corr, stab);

    if (!ok) {
        fail(why);
        return;
    }
    if (int(pts.size()) < 3) {
        fail(tr("No hay fotogramas suficientes para el análisis."));
        return;
    }
    if (job.kind == 0 && lost * 2 > int(pts.size()) - 1) {
        fail(tr("El rasgo se perdió en más de la mitad del clip."));
        return;
    }

    // Las muestras al formato del resultado: la corrección del fotograma k
    // (k≥1) es corr[k−1] ✓; los tiempos van al tiempo de la LÍNEA (el
    // timeMap ✓) y el desplazamiento al NDC del contenido (la regla del
    // signo, arriba ✓); la capa multiplica por su escala al aplicar ✓.
    TrackNote note;
    note.clipId = job.clipId;
    note.kind = job.kind;
    note.apply = job.apply;
    note.samples.reserve(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        double ddx = 0.0, ddy = 0.0;
        if (note.kind == 0) {
            rot.deltaDisplay(accX[i], accY[i], ddx, ddy);
            ddx = -ddx;                       // clavar el rasgo: mover CONTRA él ✓
            ddy = -ddy;
        } else if (i == 0) {
            // el fotograma 0 va con offset 0 ✓
        } else if (i - 1 < corr.size()) {
            rot.deltaDisplay(factor * corr[i - 1].h[2], factor * corr[i - 1].h[5], ddx, ddy);
        } else {
            continue;                         // sin corrección: no debería pasar ✓
        }
        const auto tlT = job.timeMap.timelineForSource(pts[i] - job.clipIn);
        if (!tlT) continue;                   // velocidad inversa/congelada: sin clave ✓
        // El timeMap trabaja en coordenadas de CLIP (local ✓, ver clip.h:
        // sourceAt = in + toSource(t − start) ✓): la clave va en tiempo
        // ABSOLUTO de la línea ✓.
        note.samples.push_back({job.timelineStart + *tlT, 2.0 * ddx / double(rot.dispW), 2.0 * ddy / double(rot.dispH)});
    }
    wrapTrack(job, true, note);
}

// La entrega del análisis (hilo aparte → el worker, en cola ✓).
void PreviewWorker::wrapTrack(const TrackJob& job, bool ok, TrackNote note) {
    AppLog::post(AppLog::Info, QStringLiteral("Seguimiento"),
                 ok ? tr("%n muestras del seguimiento", "", int(note.samples.size()))
                    : (note.message.isEmpty() ? QStringLiteral("sin muestras") : note.message));
    QMetaObject::invokeMethod(this, [this, job, ok, note]() {
        trackFinished(job, ok, note);
    }, Qt::QueuedConnection);
}

// En el hilo del worker: si el usuario pidió aplicar, escribe las claves
// (primero fuera las del rango del clip ✓; un gesto = un paso de deshacer ✓).
void PreviewWorker::trackFinished(const TrackJob& job, bool ok, TrackNote note) {
    trackRunning_ = false;
    emit trackProgress(job.clipId, 0);
    if (!ok) {
        emit trackDone(false, note.message);
        return;
    }
    if (job.apply && session_ && !note.samples.empty()) {
        bool changed = false;
        session_->edit([&](Timeline& tl) {
            Clip* c = EditSession::findClipMut(tl, job.clipId);
            if (!c) return false;
            // ── Aplicar a una MÁSCARA ──────────────────────────────────
            // La máscara se desplaza CON el rasgo (+Δ, en píxeles de la
            // COMPOSICIÓN ✓): el contenido NO se mueve ✓. El camino es
            // relativo a su posición dibujada (la primera clave vale 0 ✓):
            // se dibuja la máscara en el rasgo como esté AL PRINCIPIO del
            // clip y persigue desde ahí ✓. Sin la escala de la capa (el
            // camino vive en el lienzo, no en el espacio de la capa ✓).
            if (job.maskIndex >= 0) {
                if (size_t(job.maskIndex) >= c->masks.size()) return false;
                Mask& m = c->masks[size_t(job.maskIndex)];
                m.px.removeKeysBetween(c->start, c->end());
                m.py.removeKeysBetween(c->start, c->end());
                int added = 0;
                for (const auto& s : note.samples) {
                    if (s.t < c->start || s.t >= c->end()) continue;   // dentro del clip ✓
                    // La muestra trae el valor DE CLAVAR (−Δ en NDC ✓); el
                    // desplazamiento del rasgo es el NEGATIVO ✓, en px del
                    // lienzo (NDC = mitad del ancho ✓).
                    m.px.setKey(s.t, float(-s.vx * double(job.compW) * 0.5), Interp::Linear);
                    m.py.setKey(s.t, float(-s.vy * double(job.compH) * 0.5), Interp::Linear);
                    ++added;
                }
                changed = added > 0;
                return changed;
            }
            // ── Aplicar a la POSICIÓN de la capa (clavar el rasgo ✓) ───
            // El arraigo (la posición base del clip, en el arranque ✓): las
            // claves de seguimiento son DELTAS; si el usuario tenía offset se
            // conserva ✓ (una clave constante en t=0 sobrevive al borrado por
            // rango ✓).
            const float baseX = c->px.evaluate(c->start), baseY = c->py.evaluate(c->start);
            c->px.removeKeysBetween(c->start, c->end());
            c->py.removeKeysBetween(c->start, c->end());
            int added = 0;
            for (const auto& s : note.samples) {
                if (s.t < c->start || s.t >= c->end()) continue;   // dentro del clip ✓
                // El valor lleva multiplicado por la escala de la capa EN el
                // tiempo de la clave (la regla del signo, arriba ✓).
                c->px.setKey(s.t, baseX + float(c->sx.evaluate(s.t) * s.vx), Interp::Linear);
                c->py.setKey(s.t, baseY + float(c->sy.evaluate(s.t) * s.vy), Interp::Linear);
                ++added;
            }
            changed = added > 0;
            return changed;
        });
        if (changed) {
            logEdit(QStringLiteral("%1 · %2 · %3 claves")
                        .arg(clipLabel(job.clipId),
                             job.maskIndex >= 0
                                 ? tr("la máscara %1 persigue al rasgo").arg(job.maskIndex + 1)
                                 : (job.kind == 1 ? tr("cámara estabilizada") : tr("rasgo clavado")),
                             QString::number(note.samples.size())));
            publish();
        }
    }
    emit trackDone(true, tr("%n muestras del seguimiento", "", int(note.samples.size())));
}

// ── quitar el seguimiento ───────────────────────────────────────────────────
void PreviewWorker::clearTracking(quint32 clipId) {
    if (!session_ || clipId == 0) return;
    bool changed = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        // Solo las claves del RANGO del clip: una base constante (clave en
        // t=0 ✓) o de otra parte del tiempo se conserva ✓. Las máscaras con
        // seguimiento también (los offsets que escribió el tracker ✓).
        size_t n = c->px.removeKeysBetween(c->start, c->end())
                 + c->py.removeKeysBetween(c->start, c->end());
        for (Mask& m : c->masks)
            n += m.px.removeKeysBetween(c->start, c->end())
               + m.py.removeKeysBetween(c->start, c->end());
        changed = n > 0;
        return changed;
    });
    if (changed) {
        logEdit(QStringLiteral("%1 · seguimiento quitado").arg(clipLabel(clipId)));
        publish();
    }
}

} // namespace dcore::studio
