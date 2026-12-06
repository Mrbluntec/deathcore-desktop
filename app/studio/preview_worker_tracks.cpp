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

// ── la malla de parches del estabilizador PLANAR ────────────────────────────
//
// El movimiento de la CÁMARA no es el desplazamiento de un punto: es una
// transformación de un plano (giro, zoom, traslación…). Se mide con una malla
// de parches de NCC (el mismo bloque de correlación del tracker de un punto
// ✓): cada parche se busca en el fotograma siguiente alrededor de donde estaba
// ✓, los pares van a la homografía RANSAC (`planar_tracker.h` ✓) y de ahí al
// estabilizador, que suaviza la trayectoria en el espacio de la SIMILITUD ✓
// (escala+giro+traslación ✓). Los nodos siguen al contenido: cada acierto
// mueve su posición (la malla viaja con el plano ✓); un parche que pierde su
// casamiento se retira de los pares ESE fotograma (el RANSAC tolera los
// mentirosos, pero no hace falta regalarle ruido ✓).
struct PatchMesh {
    struct Node { double x, y; };
    int patch = 16;                      // lado del parche (px ANALIZADOS ✓)
    int radius = 8;                      // búsqueda fotograma a fotograma ✓
    std::vector<Node> nodes;

    // Coloca la malla dentro de la caja del recuadro (px ANALIZADOS ✓).
    // Devuelve false si la caja no da para la malla (cae al estabilizador de
    // traslación ✓).
    bool layout(const GrayImage& g, double bx, double by, double bw, double bh) {
        nodes.clear();
        const int cols = std::clamp(int(bw / 60.0), 2, 6);
        const int rows = std::clamp(int(bh / 60.0), 2, 6);
        if (bw < patch || bh < patch || g.width < patch || g.height < patch) return false;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                const double x = bx + bw * (c + 1) / (cols + 1);
                const double y = by + bh * (r + 1) / (rows + 1);
                nodes.push_back({x, y});
            }
        return !nodes.empty();
    }

    // El recorte del parche (la plantilla de la NCC es la imagen ENTERA ✓:
    // hay que darla ya recortada ✓).
    GrayImage crop(const GrayImage& g, const Node& n) const {
        const int h = patch / 2;
        const int x0 = std::clamp(int(n.x) - h, 0, g.width - patch);
        const int y0 = std::clamp(int(n.y) - h, 0, g.height - patch);
        GrayImage out(patch, patch);
        for (int y = 0; y < patch; ++y)
            std::copy_n(&g.pixels[size_t(y0 + y) * size_t(g.width) + size_t(x0)], size_t(patch),
                        &out.pixels[size_t(y) * size_t(patch)]);
        return out;
    }

    // Los casamientos del fotograma `from` al `to`: los pares (RANSAC ✓) y
    // cuántos parches sobrevivieron ✓.
    size_t follow(const GrayImage& from, const GrayImage& to, std::vector<PointPair>& pairs) {
        pairs.clear();
        CorrelationBlock block;
        for (Node& n : nodes) {
            block.build(crop(from, n));     // la plantilla vive en el ANTERIOR ✓
            const CorrelationPeak pk = block.findPeak(to, int(n.x) - patch / 2, int(n.y) - patch / 2, radius);
            // La NCC vale [−1,1] ✓: por debajo de 0.45 el parche no casó con
            // nada decente (luz cambiada, oclusión ✓): sin par este fotograma ✓.
            if (!pk.valid || pk.score < 0.45) continue;
            const double nx = pk.x + patch / 2.0, ny = pk.y + patch / 2.0;
            pairs.push_back({n.x, n.y, nx, ny});
            n.x = nx; n.y = ny;             // la malla viaja con el plano ✓
        }
        return pairs.size();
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
void PreviewWorker::trackMotion(quint32 clipId, int kind, bool apply, int maskIndex, bool planar) {
    if (!session_ || trackRunning_) return;
    auto snap = session_->snapshot();
    if (!snap) return;
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) { emit notice(tr("No hay ningún clip que seguir."), true); return; }
    if (c->sourceType != SourceType::Video) {
        emit notice(tr("Solo se puede seguir la imagen de un vídeo."), true);
        return;
    }
    // El planar completo solo en el estabilizador (con «seguir rasgo» no pinta
    // nada ✓): sin él, cae al modo que venga ✓.
    if (planar && kind != 1 && kind != 2) planar = false;
    // El destino máscara: solo con «seguir rasgo» (el estabilizador mueve el
    // CONTENTIDO entero; una máscara que persigue un rasgo dentro de un
    // contenido estabilizado no tiene respuesta sólida ✓).
    if (maskIndex >= 0 && kind != 0) maskIndex = -1;
    // Una máscara pedida que NO existe: el trabajo falla con un aviso ✓ (no
    // se cae al seguimiento del rasgo ✗: eso clavaría la capa sin que nadie
    // lo pidiera ✗).
    if (maskIndex >= 0 && size_t(maskIndex) >= c->masks.size()) {
        emit notice(tr("El clip no tiene la máscara %1.").arg(maskIndex + 1), true);
        return;
    }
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
    job.kind = kind == 2 ? 2 : (kind == 1 ? 1 : 0);
    job.planar = (job.kind == 2) || (planar && job.kind == 1);
    job.maskIndex = maskIndex;
    job.apply = apply;
    job.path = it->second.path;          // el ORIGINAL (el proxy es para la vista ✓)
    job.timelineStart = c->start;        // las claves van en tiempo de línea ✓
    job.clipIn = c->in;
    job.clipDur = c->duration;
    job.timeMap = c->timeMap;            // las claves van al tiempo de la LÍNEA ✓
    job.compW = compW_;                  // el lienzo: NDC → px del camino ✓
    job.compH = compH_;
    job.region = (job.kind == 2) ? TrackerRegion{0.5f, 0.5f, 0.82f, 0.82f} : c->tracker;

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
void PreviewWorker::trackJob(TrackJob job) {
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

    // El planar completo pide fotograma SIN giro de la fuente (la rotación
    // del móvil cambia el eje del giro y la corrección saldría mal ✗): con
    // giro, cae al estabilizador de traslación con aviso ✓.
    if (job.planar && job.kind >= 1 && rot.deg != 0) {
        AppLog::post(AppLog::Warning, QStringLiteral("Seguimiento"),
                     tr("El vídeo trae giro de la fuente (%1°): el estabilizador planar completo no lo soporta aún; se estabiliza solo la posición.").arg(rot.deg));
        job.planar = false;
    }

    // La malla de parches del planar (solo con estabilizador completo ✓): se
    // coloca en el primer fotograma (abajo ✓); si la caja no da para la malla,
    // cae a la traslación ✓. La estimación RANSAC, con los defectos del núcleo ✓.
    PatchMesh mesh;
    PlanarTracker planarEst;
    PlanarSettings planarSettings;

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

        if (job.planar) {
            // ── planar completo: malla de parches → homografía RANSAC ──
            if (mesh.nodes.empty()) {
                // El primer fotograma: se coloca la malla ✓ (la caja del
                // recuadro, en px ANALIZADOS ✓). Sin malla (caja pequeña ✓):
                // cae a la traslación con aviso ✓.
                double rx, ry, rw, rh;
                rot.regionRaw(job.region, rx, ry, rw, rh);
                if (!mesh.layout(g, rx / factor, ry / factor, rw / factor, rh / factor)) {
                    AppLog::post(AppLog::Warning, QStringLiteral("Seguimiento"),
                                 tr("El recuadro es demasiado pequeño para la malla planar; se estabiliza solo la posición."));
                    job.planar = false;
                }
                pts.push_back(t);
                accX.push_back(0.0);
                accY.push_back(0.0);
            } else {
                std::vector<PointPair> pairs;
                const size_t good = mesh.follow(prev, g, pairs);
                Homography motion;
                if (good >= size_t(planarSettings.minPoints)) {
                    const PlanarResult pr = planarEst.estimate(pairs, planarSettings);
                    // Confianza baja o RANSAC vencido: el fotograma no mide
                    // nada fiable (identidad: la trayectoria no avanza ✓).
                    if (pr.tracked && pr.confidence >= 0.5) motion = pr.transform;
                    else ++lost;
                } else {
                    ++lost;
                }
                Homography correction;
                const int delivered = stabilizer.addAndCorrect(motion, correction, stab);
                if (delivered >= 0) corr.push_back(correction);
                pts.push_back(t);
                accX.push_back(0.0);
                accY.push_back(0.0);          // kind==1 no usa el acumulado ✓
            }
        } else if (!tracker.hasTemplate()) {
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
            if (job.kind >= 1) {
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
    if (ok && job.kind >= 1) stabilizer.flush(corr, stab);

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
        // El tiempo de la clave: el timeMap trabaja en coordenadas de CLIP
        // (local ✓, ver clip.h: sourceAt = in + toSource(t − start) ✓): la
        // clave va en tiempo ABSOLUTO de la línea ✓.
        const auto tlT = job.timeMap.timelineForSource(pts[i] - job.clipIn);
        if (!tlT) continue;                   // velocidad inversa/congelada: sin clave ✓
        double ddx = 0.0, ddy = 0.0;
        if (note.kind == 0) {
            rot.deltaDisplay(accX[i], accY[i], ddx, ddy);
            ddx = -ddx;                       // clavar el rasgo: mover CONTRA él ✓
            ddy = -ddy;
        } else if (i == 0) {
            // el fotograma 0 va con offset 0 ✓
        } else if (i - 1 < corr.size()) {
            const Homography& C = corr[i - 1];
            double rotRad = 0.0, scl = 1.0;
            if (job.planar) {
                // La corrección del estabilizador es una SIMILITUD (la
                // trayectoria se suaviza en ese espacio ✓): el 2×2 de la
                // homografía la da (giro atan2 ✓, escala la norma ✓).
                rotRad = std::atan2(C.h[3], C.h[0]);
                scl = std::sqrt(C.h[0] * C.h[0] + C.h[3] * C.h[3]);
                // La corrección actúa sobre el fotograma con ORIGEN en la
                // esquina ✓; el transform de la capa gira en el CENTRO del
                // lienzo ✓: re-anclar: T'' = (D−I)·centro + C.t (px analizados ✓).
                // Con D = I queda C.t ✓ (la regla verificada de la traslación ✓).
                const double cx = double(rawW) / (2.0 * factor), cy = double(rawH) / (2.0 * factor);
                const double co = std::cos(rotRad), si = std::sin(rotRad);
                const double Tx = scl * (co * cx - si * cy) - cx + C.h[2] * factor;
                const double Ty = scl * (si * cx + co * cy) - cy + C.h[5] * factor;
                rot.deltaDisplay(Tx, Ty, ddx, ddy);
                note.samples.push_back({job.timelineStart + *tlT, 2.0 * ddx / double(rot.dispW),
                                        2.0 * ddy / double(rot.dispH), rotRad, scl});
                continue;
            }
            rot.deltaDisplay(factor * C.h[2], factor * C.h[5], ddx, ddy);
        } else {
            continue;                         // sin corrección: no debería pasar ✓
        }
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
    if (job.apply && session_ && !note.samples.empty() && job.kind == 2) {
        // Bloque 4: Camera Tracker 3D → crea una capa de Cámara 3D animada
        // sincronizada con el movimiento real de la cámara del vídeo.
        ClipId camId = 0;
        const float halfW = float(std::max(1, job.compW)) * 0.5f;
        const float halfH = float(std::max(1, job.compH)) * 0.5f;
        constexpr float kRadToDeg = 57.2957795f;
        session_->edit([&](Timeline& tl) {
            const Clip* srcClip = EditSession::findClip(tl, job.clipId);
            if (!srcClip) return false;
            TrackId camTrack = TrackId(tl.videoTracks().size());
            for (size_t i = 0; i < tl.videoTracks().size(); ++i) {
                if (tl.videoTracks()[i]->type() != TrackType::Camera) continue;
                bool busy = false;
                for (auto& existing : tl.videoTracks()[i]->clips_)
                    if (existing->start < srcClip->end() && existing->end() > srcClip->start) { busy = true; break; }
                if (!busy) { camTrack = TrackId(i); break; }
            }
            if (camTrack >= tl.videoTracks().size()) camTrack = tl.addCameraTrack();
            auto cc = std::make_unique<Clip>();
            cc->id = tl.nextClipId();
            cc->start = srcClip->start;
            cc->duration = srcClip->duration;
            cc->cam = std::make_unique<Camera3DData>();
            cc->cam->enabled = true;
            const float fov = 50.f;
            cc->cam->fov.setKeys({{0, fov, Interp::Linear}});
            const float baseD = halfH / std::tan(fov * 0.5f / kRadToDeg);
            for (const auto& s : note.samples) {
                if (s.t < srcClip->start || s.t >= srcClip->end()) continue;
                const float cx = float(-s.vx) * halfW;
                const float cy = float(s.vy) * halfH;
                const float scl = std::clamp(float(s.scl), 0.35f, 3.0f);
                const float cz = -baseD / scl;
                const float rz = float(s.rot) * kRadToDeg;
                cc->cam->posX.setKey(s.t, cx, Interp::Linear);
                cc->cam->posY.setKey(s.t, cy, Interp::Linear);
                cc->cam->posZ.setKey(s.t, cz, Interp::Linear);
                cc->cam->rotZ.setKey(s.t, rz, Interp::Linear);
            }
            if (Clip* added = tl.addClip(camTrack, std::move(cc))) camId = added->id;
            return camId != 0;
        });
        if (camId) {
            logEdit(QStringLiteral("Camera Tracker 3D: cámara animada (%1 claves) generada de %2")
                        .arg(note.samples.size()).arg(clipLabel(job.clipId)));
            publish();
            emit clipCreated(camId);
        }
        emit trackDone(true, tr("Cámara 3D rastreada (%n fotogramas)", "", int(note.samples.size())));
        return;
    }
    if (job.apply && session_ && !note.samples.empty()) {
        bool changed = false;
        session_->edit([&](Timeline& tl) {
            Clip* c = EditSession::findClipMut(tl, job.clipId);
            if (!c) return false;
            // ── Aplicar a una MÁSCARA ──────────────────────────────────
            // La ROTOSCOPIA ✓: la máscara PERSIGUE al rasgo (el contenido NO
            // se mueve ✓). Lo que se guarda NO son claves clavadas ✓, sino
            // las MUESTRAS MEDIDAS ✓ (una por fotograma ✓), que el
            // renderizador evalúa en cada cabezal ✓: así el recorte sigue al
            // sujeto sin ensuciar la línea de tiempo ✓.
            //
            // El desplazamiento va en PÍXELES DE COMPOSICIÓN ✓ (el mismo
            // idioma que las claves px/py de la máscara ✓ y que el camino ✓).
            // El camino es relativo a su posición dibujada (la primera
            // muestra vale 0 ✓): se dibuja la máscara en el rasgo como esté
            // AL PRINCIPIO del clip y persigue desde ahí ✓. Sin la escala de
            // la capa (el camino vive en el lienzo, no en el espacio de la
            // capa ✓).
            if (job.maskIndex >= 0) {
                if (size_t(job.maskIndex) >= c->masks.size()) return false;
                Mask& m = c->masks[size_t(job.maskIndex)];
                // El interruptor primero ✓: se limpian las claves clavadas
                // que dejara un seguimiento anterior ✓ (si no, la máscara se
                // quedaría desplazada ✗ y el desplazamiento se sumaría dos
                // veces ✗).
                setMaskFollow(m, true);
                int added = 0;
                for (const auto& s : note.samples) {
                    if (s.t < c->start || s.t >= c->end()) continue;   // dentro del clip ✓
                    // La muestra trae el valor DE CLAVAR (−Δ en NDC ✓); el
                    // desplazamiento del rasgo es el NEGATIVO ✓, convertido a
                    // px de la composición por el ayudante del núcleo ✓.
                    m.track.push_back({s.t, trackNdcToCompPx(float(-s.vx), job.compW),
                                           trackNdcToCompPx(float(-s.vy), job.compH)});
                    ++added;
                }
                changed = added > 0;
                return changed;
            }
            // ── Aplicar a la POSICIÓN de la capa (clavar el rasgo ✓) ───
            // El arraigo (la posición base del clip, en el arranque ✓): las
            // claves de seguimiento son DELTAS; si el usuario tenía offset se
            // conserva ✓ (una clave constante en t=0 sobrevive al borrado por
            // rango ✓). El planar añade giro y escala: también ARRIBA de sus
            // bases evaluadas en el arranque ✓.
            const float baseX = c->px.evaluate(c->start), baseY = c->py.evaluate(c->start);
            c->px.removeKeysBetween(c->start, c->end());
            c->py.removeKeysBetween(c->start, c->end());
            // El planar completo: el giro y la escala de la capa entran al
            // rango del gesto (un deshacer lo quita todo ✓). Las bases del
            // clip en el ARRANQUE ✓ (offset del usuario conservado ✓).
            const bool planar = job.planar && job.kind == 1;
            const float baseRot = planar ? c->rot.evaluate(c->start) : 0.f;
            const float baseSx = planar ? c->sx.evaluate(c->start) : 0.f;
            const float baseSy = planar ? c->sy.evaluate(c->start) : 0.f;
            if (planar) {
                c->rot.removeKeysBetween(c->start, c->end());
                c->sx.removeKeysBetween(c->start, c->end());
                c->sy.removeKeysBetween(c->start, c->end());
            }
            int added = 0;
            for (const auto& s : note.samples) {
                if (s.t < c->start || s.t >= c->end()) continue;   // dentro del clip ✓
                // El valor lleva multiplicado por la escala de la capa EN el
                // tiempo de la clave (la regla del signo, arriba ✓).
                c->px.setKey(s.t, baseX + float(c->sx.evaluate(s.t) * s.vx), Interp::Linear);
                c->py.setKey(s.t, baseY + float(c->sy.evaluate(s.t) * s.vy), Interp::Linear);
                if (planar) {
                    // La clave del giro: la CÁMARA giró θ ⇒ el contenido
                    // dentro giró ∓θ (a verificar con el vídeo sintético ✓).
                    c->rot.setKey(s.t, baseRot - float(s.rot), Interp::Linear);
                    c->sx.setKey(s.t, baseSx * float(s.scl), Interp::Linear);
                    c->sy.setKey(s.t, baseSy * float(s.scl), Interp::Linear);
                }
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
                                 : (job.kind == 1
                                        ? (job.planar ? tr("cámara estabilizada (planar)") : tr("cámara estabilizada"))
                                        : tr("rasgo clavado")),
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
                 + c->py.removeKeysBetween(c->start, c->end())
                 + c->rot.removeKeysBetween(c->start, c->end())
                 + c->sx.removeKeysBetween(c->start, c->end())
                 + c->sy.removeKeysBetween(c->start, c->end());
        for (Mask& m : c->masks) {
            // Las claves clavadas del rango ✓ (como siempre ✓).
            n += m.px.removeKeysBetween(c->start, c->end())
               + m.py.removeKeysBetween(c->start, c->end());
            // Y la ROTOSCOPIA ✓: las muestras medidas se borran ✓ y el
            // interruptor se apaga ✓ — si no, la máscara se quedaría
            // desplazada ✗ (quitar el seguimiento tiene que devolverla a su
            // sitio ✓).
            if (!m.track.empty() || m.followsTrack) {
                m.track.clear();
                m.followsTrack = false;
                ++n;
            }
        }
        changed = n > 0;
        return changed;
    });
    if (changed) {
        logEdit(QStringLiteral("%1 · seguimiento quitado").arg(clipLabel(clipId)));
        publish();
    }
}

} // namespace dcore::studio
