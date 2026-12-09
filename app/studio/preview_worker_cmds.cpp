// ESCRITORIO · Estudio: órdenes del motor pensadas para la paleta ⌘K y el
// servidor MCP (y reutilizables por la interfaz): comportamientos, clave en
// un instante exacto, escalonar varios clips y la "valla" que avisa cuando
// todo lo pedido antes ya está hecho y publicado.
// Cada orden que edita es UN paso de deshacer.
#include "preview_worker.h"
#include "../../core/timeline/motion_tools.h"
#include <QRandomGenerator>
#include "app_log.h"
#include "../../platform/desktop/gpu_transfer.h"
#include "../../core/timeline/behavior.h"
#include "../../core/timeline/transform_world.h"
#include <QPainter>
#include <algorithm>
#include <cmath>

using namespace dcore;
using namespace dcore::studio;
using namespace dcore::desktop;

static QString sec2(qint64 us) { return QString::number(double(us) / 1e6, 'f', 2) + QStringLiteral(" s"); }

QVariantList PreviewWorker::describeBehaviors(const Clip& c) {
    QVariantList out;
    for (const auto& b : c.behaviors)
        out << QVariantMap{{"type", QString::fromStdString(b.type)}, {"target", QString::fromStdString(b.target)},
                           {"amount", b.amount}, {"speed", b.speed}, {"seed", b.seed},
                           {"from", double(b.from)}, {"to", double(b.to)}, {"enabled", b.enabled},
                           {"expr", QString::fromStdString(b.expr)}};
    return out;
}

// Sustituye la pila entera (la interfaz y la IA mandan la lista completa).
void PreviewWorker::setBehaviors(quint32 clipId, const QVariantList& list) {
    if (!session_) return;
    std::vector<Behavior> stack;
    for (const QVariant& v : list) {
        const QVariantMap m = v.toMap();
        Behavior b;
        b.type = m.value(QStringLiteral("type")).toString().toStdString();
        const BehaviorType* t = findBehaviorType(b.type);
        if (!t) continue;                                                // desconocido: no se añade
        b.target = m.value(QStringLiteral("target"), QString::fromLatin1(t->defaultTarget)).toString().toStdString();
        if (std::find(behaviorTargets().begin(), behaviorTargets().end(), b.target) == behaviorTargets().end()) continue;
        b.amount = float(std::clamp(m.value(QStringLiteral("amount"), 1.0).toDouble(), -20.0, 20.0));
        b.speed = float(std::clamp(m.value(QStringLiteral("speed"), double(t->defaultSpeed)).toDouble(), 0.0, 60.0));
        b.seed = m.contains(QStringLiteral("seed")) ? m.value(QStringLiteral("seed")).toUInt() : uint32_t(clipId * 31u + stack.size() + 1);
        b.from = std::max<qint64>(0, m.value(QStringLiteral("from")).toLongLong());
        b.to = std::max<qint64>(0, m.value(QStringLiteral("to")).toLongLong());
        b.enabled = m.value(QStringLiteral("enabled"), true).toBool();
        b.expr = m.value(QStringLiteral("expr")).toString().left(4000).toStdString();
        if (b.type == "expression" && b.expr.empty()) continue;
        stack.push_back(std::move(b));
    }
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        c->behaviors = stack;
        return true;
    });
    if (!ok) return;
    if (inGesture_) { ++gestureSteps_; gestureWhat_ = QStringLiteral("Comportamientos de %1").arg(clipLabel(clipId)); }
    else {
        QStringList names;
        for (auto& b : stack) if (auto* t = findBehaviorType(b.type)) names << QStringLiteral("%1 en %2").arg(QString::fromUtf8(t->name), QString::fromStdString(b.target));
        logEdit(QStringLiteral("Comportamientos de %1: %2").arg(clipLabel(clipId), names.isEmpty() ? tr("ninguno") : names.join(QStringLiteral(", "))));
    }
    publish();
}

// Clave en un instante exacto (la IA no mueve el cabezal para animar).
// prop: pos_x, pos_y, scale, scale_x, scale_y, rotation (rad), opacity, las
// de audio (volume, eq_low…, fade_out) o un parámetro del efecto fxIndex.
// mode = curva de la clave (Interp 0..7).
void PreviewWorker::setKeyAt(quint32 clipId, int fxIndex, const QString& prop, qint64 atUs, double value, int mode) {
    if (!session_ || !std::isfinite(value)) return;
    if (fxIndex < 0 && clipId > 0) seedTrimCustomProps(clipId, prop);
    const Interp im = Interp(std::clamp(mode, 0, 8));
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        // Fuente única (EditSession): mismo nombre → misma propiedad en todas
        // las rutas, audio incluido. El switch local de aquí se desincronizó
        // históricamente de resolveProps.
        auto props = EditSession::resolveAnimProps(*c, fxIndex, prop.toStdString());
        if (props.empty()) return false;
        const TimeUs t = std::clamp<TimeUs>(atUs, c->start, c->end());
        for (auto* p : props) {
            // Un valor fijo (una clave en 0) pasa a ser la clave del inicio del
            // clip, para que la animación parta de él.
            if (p->keys().size() == 1 && p->keys()[0].t == 0) {
                const float v0 = p->keys()[0].value;
                p->setKeys({{c->start == t ? t + 1 : c->start, v0, im}});
            }
            p->setKey(t == 0 ? 1 : t, float(value), im);
        }
        return true;
    });
    if (!ok) return;
    if (inGesture_) ++gestureSteps_;
    else logEdit(QStringLiteral("%1 · clave de %2 = %3 en %4").arg(clipLabel(clipId), prop).arg(value, 0, 'g', 4).arg(sec2(atUs)));
    publish();
}

// Escalonar (Quick Offset de AE): el primero se queda, cada siguiente empieza
// `stepUs` después del anterior, en el orden recibido.
void PreviewWorker::stagger(const QVariantList& clipIds, qint64 stepUs) {
    if (!session_ || clipIds.size() < 2) return;
    std::vector<ClipId> ids;
    for (const QVariant& v : clipIds) ids.push_back(v.toUInt());
    auto snap = session_->snapshot();
    const Clip* first = EditSession::findClip(*snap, ids[0]);
    if (!first) return;
    const TimeUs base = first->start;
    // Un gesto = un solo paso de deshacer; moveClip respeta a los vecinos
    // (nunca monta dos clips en la misma pista).
    const bool own = !inGesture_ && session_->beginGesture();
    for (size_t i = 1; i < ids.size(); ++i) session_->moveClip(ids[i], std::max<TimeUs>(0, base + TimeUs(i) * stepUs));
    if (own) session_->endGesture(true);
    logEdit(QStringLiteral("Escalonados %1 clips cada %2").arg(ids.size()).arg(sec2(stepUs)));
    publish();
}

// Paneles Motion Tools: secuencia, claves, anclaje y profundidad. La lógica
// está en core/timeline/motion_tools.h; aquí solo se aplica en un paso.
void PreviewWorker::motionTool(const QString& op, const QVariantMap& args) {
    if (!session_) return;
    std::vector<ClipId> ids;
    for (const QVariant& v : args.value("clips").toList()) ids.push_back(v.toUInt());
    if (ids.empty()) return;
    const QString action = args.value("action").toString();
    int touched = 0;

    if (op == QLatin1String("sequence")) {
        auto snap = session_->snapshot();
        const FrameRate rate = frameRateFromFps(fps_);
        const auto order = action == QLatin1String("up") ? motion::Order::Up
                         : action == QLatin1String("random") ? motion::Order::Random : motion::Order::Down;
        const auto plan = action == QLatin1String("chain")
            ? motion::chainPlan(*snap, ids)
            : motion::sequencePlan(*snap, ids, order, frameTimeUs(args.value("offset", 5).toInt(), rate),
                                   args.value("step", 1).toInt(), QRandomGenerator::global()->generate());
        const bool own = !inGesture_ && session_->beginGesture();
        for (const auto& p : plan) session_->moveClip(p.id, p.start);
        if (own) session_->endGesture(true);
        touched = int(plan.size());
    } else {
        const TimeUs at = args.contains("at") ? TimeUs(args.value("at").toDouble() * 1e6) : TimeUs(position_);
        const float aspect = compW_ > 0 ? float(compH_) / float(compW_) : 1.f;
        static const QStringList loops{"cycle", "pingpong", "offset", "continue"};
        static const QStringList modes{"linear", "hold", "ease", "ease_in", "ease_out", "back", "elastic", "bounce"};
        session_->edit([&](Timeline& tl) {
            if (op == QLatin1String("depth") && action == QLatin1String("distribute")) {
                const bool ok = motion::distributeZ(tl, ids, float(args.value("step", 200).toDouble()));
                if (ok) touched = int(ids.size());
                return ok;
            }
            for (ClipId id : ids) {
                Clip* c = EditSession::findClipMut(tl, id);
                if (!c) continue;
                bool ok = false;
                if (op == QLatin1String("keys")) {
                    if (action == QLatin1String("snap")) ok = motion::snapKeys(*c, frameRateFromFps(fps_));
                    else if (action == QLatin1String("clone")) ok = motion::cloneKeys(*c, at, false);
                    else if (action == QLatin1String("clone_reverse")) ok = motion::cloneKeys(*c, at, true);
                    else if (action == QLatin1String("bezier"))
                        ok = motion::setBezier(*c, float(args.value("out", 33).toDouble() / 100.0),
                                               float(args.value("in", 33).toDouble() / 100.0));
                    else if (const int l = loops.indexOf(action); l >= 0) ok = motion::loopKeys(*c, motion::Loop(l));
                    else if (const int m = modes.indexOf(action); m >= 0) ok = motion::setInterp(*c, Interp(m));
                } else if (op == QLatin1String("anchor")) {
                    // Se compensa en la mitad del clip, la pose de reposo: en
                    // el cabezal podría estar a media entrada y la capa
                    // quedaría desplazada al terminar la animación.
                    ok = motion::setAnchorKeepingPlace(*c, float(args.value("x").toDouble()),
                                                       float(args.value("y").toDouble()),
                                                       c->start + c->duration / 2, aspect);
                } else if (action == QLatin1String("toggle_3d")) {
                    c->layer3d.is3D = !c->layer3d.is3D;
                    ok = true;
                } else if (action == QLatin1String("reset_rotation")) {
                    motion::resetRotation(*c);
                    ok = true;
                }
                touched += ok;
            }
            return touched > 0;
        });
    }
    if (touched == 0) {
        AppLog::post(AppLog::Warning, QStringLiteral("Motion Tools"),
                     QStringLiteral("%1 %2: nada que cambiar en la selección (sin claves, o la animación ya llega al final de la capa).")
                         .arg(op, action));
        return;
    }
    logEdit(QStringLiteral("Motion Tools %1 %2: %3 capa(s)").arg(op, action).arg(touched));
    publish();
}

// Valla: el hilo del motor atiende las órdenes en orden; cuando llega a esta,
// todas las anteriores están hechas y publicadas.
void PreviewWorker::fence(int seq) { emit fenceReached(seq); }

// Mate de seguimiento (After Effects): la capa se ve solo donde la capa de
// ARRIBA (o `matteClip`) tiene alfa / luz. El mate se oculta (como en AE) y
// sigue animándose. mode 0 = quitar (el mate vuelve a verse).
void PreviewWorker::setTrackMatte(quint32 clipId, int mode, quint32 matteClip) {
    if (!session_) return;
    mode = std::clamp(mode, 0, 4);
    auto snap = session_->snapshot();
    TrackId track = 0; bool audio = false;
    const Clip* c = EditSession::findClip(*snap, clipId, &track, &audio);
    if (!c || audio) return;
    ClipId matte = matteClip;
    if (mode != 0 && !matte) {
        // el clip de la pista de arriba que más se solapa con éste
        const auto& v = snap->videoTracks();
        TimeUs best = 0;
        if (size_t(track) + 1 < v.size())
            for (auto& o : v[size_t(track) + 1]->clips_) {
                const TimeUs ov = std::min(o->end(), c->end()) - std::max(o->start, c->start);
                if (ov > best) { best = ov; matte = o->id; }
            }
        if (!matte) { emit notice(tr("No hay ninguna capa encima de este clip para usarla como máscara."), true); return; }
    }
    const ClipId old = c->maskClipId;
    const uint8_t oldMode = c->matteMode;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        if (old && oldMode != 0)                                 // el mate anterior vuelve a verse
            if (Clip* prev = EditSession::findClipMut(tl, old)) prev->hidden = false;
        m->maskClipId = mode ? matte : 0;
        m->matteMode = uint8_t(mode);
        if (mode)
            if (Clip* mt = EditSession::findClipMut(tl, matte)) mt->hidden = true;
        return true;
    });
    if (!ok) return;
    static const char* names[] = {"sin máscara", "alfa", "alfa invertida", "luminancia", "luminancia invertida"};
    logEdit(mode ? QStringLiteral("%1 usa %2 como máscara (%3)").arg(clipLabel(clipId), clipLabel(matte), QString::fromUtf8(names[mode]))
                 : QStringLiteral("%1: %2").arg(clipLabel(clipId), QString::fromUtf8(names[0])));
    publish();
}

// Modo de fusión de la capa (Normal, Multiplicar, Pantalla… Superponer, Luz
// suave…). Los avanzados van por shader si la GPU no los trae (Mac).
void PreviewWorker::setBlendMode(quint32 clipId, int mode) {
    if (!session_) return;
    mode = std::clamp(mode, 0, int(BlendMode::COUNT) - 1);
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m || int(m->blend) == mode) return false;
        m->blend = BlendMode(mode);
        return true;
    });
    if (!ok) return;
    static const char* names[] = {"Normal", "Sumar", "Multiplicar", "Pantalla", "Oscurecer", "Aclarar", "Superponer",
                                  "Luz fuerte", "Luz suave", "Sobreexponer color", "Subexponer color", "Diferencia", "Exclusión"};
    logEdit(QStringLiteral("%1: fusión %2").arg(clipLabel(clipId), QString::fromUtf8(names[mode])));
    publish();
}

// Fotograma del visor tal como se ve (pestaña abierta, en el cabezal) para
// que un agente "mire" el resultado.
void PreviewWorker::grabFrame(int seq) {
    if (!session_ || !renderer_) { emit frameGrabbed(seq, QImage()); return; }
    auto snap = session_->snapshot();
    gpuGate_.lockVisor();   // el relevo con la exportación (misma GPU)
    const uint64_t v = renderer_->render(*snap, position_);
    const bool ok = v && renderer_->wait(v) && readbackRgba(*ctx_, renderer_->target(), pixels_);
    gpuGate_.unlockVisor();
    if (!ok) { emit frameGrabbed(seq, QImage()); return; }
    QImage img(pixels_.data(), int(w_), int(h_), int(w_) * 4, QImage::Format_RGBA8888_Premultiplied);
    emit frameGrabbed(seq, img.convertToFormat(QImage::Format_RGB888));
    dirty_ = true;
}

// «Ver» un tramo: N fotogramas de la composición (lo que se ve) en una hoja de
// contactos con su tiempo, más datos que no necesitan visión: brillo medio y
// cuánto cambia la imagen respecto a la muestra anterior (0-1; alto = corte de
// plano o movimiento fuerte). Lo usa un agente para decidir cortes.
void PreviewWorker::grabFrames(int seq, const QVariantList& timesUs) {
    QVariantList info;
    if (!session_ || !renderer_ || timesUs.isEmpty()) { emit framesGrabbed(seq, QImage(), info); return; }
    auto snap = session_->snapshot();
    const int n = int(std::min<qsizetype>(timesUs.size(), 16));
    const int cols = n <= 4 ? n : n <= 9 ? 3 : 4, rows = (n + cols - 1) / cols;
    // celda: el lado largo a 360 px (legible para la IA sin gastar de más)
    const double ar = double(w_) / double(std::max<uint32_t>(1, h_));
    const int cw = ar >= 1 ? 360 : int(std::lround(360 * ar)), ch = ar >= 1 ? int(std::lround(360 / ar)) : 360;
    constexpr int gap = 4;
    QImage sheet(cols * cw + (cols - 1) * gap, rows * ch + (rows - 1) * gap, QImage::Format_RGB888);
    sheet.fill(QColor(18, 18, 22));
    QPainter pt(&sheet);
    QFont f(QStringLiteral("Manrope")); f.setPixelSize(20); f.setWeight(QFont::Bold);
    pt.setFont(f);
    std::vector<float> prev;
    for (int i = 0; i < n; ++i) {
        const qint64 t = timesUs.at(i).toLongLong();
        gpuGate_.lockVisor();   // el relevo con la exportación (misma GPU)
        const uint64_t v = renderer_->render(*snap, TimeUs(t));
        QImage img;
        const bool ok = v && renderer_->wait(v) && readPreview(img);
        gpuGate_.unlockVisor();
        if (!ok) continue;
        const QImage cell = img.convertToFormat(QImage::Format_RGB888).scaled(cw, ch, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        const QPoint at((i % cols) * (cw + gap), (i / cols) * (ch + gap));
        pt.drawImage(at, cell);
        const QString label = QStringLiteral("%1 s").arg(double(t) / 1e6, 0, 'f', 1);
        const QRect lr(at.x() + 6, at.y() + 6, pt.fontMetrics().horizontalAdvance(label) + 12, 28);
        pt.fillRect(lr, QColor(0, 0, 0, 190));
        pt.setPen(Qt::white);
        pt.drawText(lr, Qt::AlignCenter, label);
        // huella diminuta en gris para medir el cambio entre muestras
        const QImage tiny = img.convertToFormat(QImage::Format_RGB888).scaled(32, 18, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        std::vector<float> g(32 * 18);
        double luma = 0;
        for (int y = 0; y < 18; ++y) {
            const uchar* row = tiny.constScanLine(y);
            for (int x = 0; x < 32; ++x) {
                const float l = (0.2126f * row[x * 3] + 0.7152f * row[x * 3 + 1] + 0.0722f * row[x * 3 + 2]) / 255.f;
                g[size_t(y * 32 + x)] = l; luma += l;
            }
        }
        double change = 0;
        if (!prev.empty()) { for (size_t k = 0; k < g.size(); ++k) change += std::fabs(g[k] - prev[k]); change /= double(g.size()); }
        prev = std::move(g);
        info << QVariantMap{{"t", std::round(double(t) / 1e4) / 100.0}, {"brightness", std::round(luma / (32 * 18) * 100) / 100.0},
                            {"change", i == 0 ? QVariant() : QVariant(std::round(std::min(1.0, change * 4) * 100) / 100.0)}};
    }
    pt.end();
    emit framesGrabbed(seq, info.isEmpty() ? QImage() : sheet, info);
    dirty_ = true;                                               // el visor vuelve a su cabezal
}

// «Seguir a» (emparentar, After Effects): la capa hereda el movimiento del
// padre. Se guarda la inversa del mundo del padre en el cabezal, así no salta.
// parentId 0 = suelta (vuelve a su movimiento propio).
void PreviewWorker::setParentClip(quint32 clipId, quint32 parentId) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return;
    if (parentId) {
        // sin ciclos: el padre no puede seguir (directa o indirectamente) a esta capa
        for (const Clip* p = EditSession::findClip(*snap, parentId); p; p = p->parentId ? EditSession::findClip(*snap, p->parentId) : nullptr)
            if (p->id == clipId) { emit notice(tr("Esa capa ya sigue a ésta: se formaría un círculo."), true); return; }
    }
    Mat3 inv = Mat3::identity();
    if (parentId)
        if (const Clip* p = EditSession::findClip(*snap, parentId)) {
            // Pose de referencia del padre: su punto medio (ya entró y aún no
            // sale). Así la capa queda donde está respecto a esa pose y
            // acompaña también la entrada y la salida del padre (si se tomara
            // el cabezal en plena entrada, la escala de ese instante se
            // "deshacería" y la capa saltaría al terminar la animación).
            const TimeUs mid = p->start + p->duration / 2;
            for (TimeUs at : {mid, p->end() - 1, p->start}) {
                const Mat3 w = worldTransform(*snap, *p, at, w_ ? float(h_) / float(w_) : 1.f);
                if (std::fabs(w.m[0] * w.m[4] - w.m[3] * w.m[1]) > 1e-3f) { inv = mat3Inverse(w); break; }
            }
        }
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m || (m->parentId == parentId && !parentId)) return false;
        m->parentId = parentId;
        const float v[6] = {inv.m[0], inv.m[1], inv.m[3], inv.m[4], inv.m[6], inv.m[7]};
        for (int i = 0; i < 6; ++i) m->parentInv[i] = v[i];
        return true;
    });
    if (!ok) return;
    logEdit(parentId ? QStringLiteral("%1 sigue a %2").arg(clipLabel(clipId), clipLabel(parentId))
                     : QStringLiteral("%1 ya no sigue a ninguna capa").arg(clipLabel(clipId)));
    publish();
}

void PreviewWorker::setMotionBlurOn(quint32 clipId, bool on) {
    if (!session_) return;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m || m->motionBlur == on) return false;
        m->motionBlur = on;
        return true;
    });
    if (!ok) return;
    logEdit(QStringLiteral("%1: desenfoque de movimiento %2").arg(clipLabel(clipId), on ? QStringLiteral("activado") : QStringLiteral("apagado")));
    publish();
}
