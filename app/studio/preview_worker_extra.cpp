// ESCRITORIO · Estudio: segunda mitad del hilo del motor (ver preview_worker.cpp):
// medios de cualquier tipo (video, audio, imagen), títulos con animación,
// animaciones al estilo After Effects para cualquier clip, curvas de keyframes,
// ajustar/rellenar y precomposiciones.
#include "preview_worker.h"
#include "app_log.h"
#include "media_strips.h"
#include "model3d_render.h"
#include "text_render.h"
#include "../../platform/desktop/audio_decoder.h"
#include "../../platform/desktop/gpu_transfer.h"
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <algorithm>
#include <cmath>
#include <set>

namespace dcore::studio {

using namespace dcore::desktop;

static void logX(AppLog::Level lv, const char* cat, const QString& text) { AppLog::post(lv, QString::fromUtf8(cat), text); }
static QString sec(qint64 us) { return QString::number(double(us) / 1e6, 'f', 2) + QStringLiteral(" s"); }

static constexpr TimeUs kTextDuration = 3'000'000;

std::unique_ptr<EditSession> PreviewWorker::makeSession() {
    // Duración de cualquier fuente: video y audio por su archivo, precomposiciones por su línea de tiempo.
    return std::make_unique<EditSession>([this](SourceId s) -> TimeUs {
        if (const VideoInfo* vi = renderer_ ? renderer_->videoInfo(s) : nullptr) return vi->durationUs;
        if (renderer_ && renderer_->isGenerator(s)) return TimeUs(24) * 3600 * 1'000'000;   // fuentes generadas: sin fin
        auto it = sources_.find(s);
        return it != sources_.end() ? it->second.durationUs : 0;
    });
}

// ── tipos de medio ────────────────────────────────────────────────────
static QString mediaKind(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    static const QStringList audio{"mp3", "wav", "m4a", "aac", "flac", "ogg", "opus", "aif", "aiff", "caf", "wma"};
    static const QStringList image{"png", "jpg", "jpeg", "webp", "bmp", "tif", "tiff", "gif", "heic", "heif", "tga"};
    if (audio.contains(ext)) return QStringLiteral("audio");
    if (image.contains(ext)) return QStringLiteral("image");
    return QStringLiteral("video");
}

SourceId PreviewWorker::registerMedia(const QString& path, QString* why) {
    const QString kind = mediaKind(path);
    const QString name = QFileInfo(path).fileName();
    const QString abs = QFileInfo(path).absoluteFilePath();
    if (kind == QLatin1String("image")) {
        QImageReader reader(path);
        reader.setAutoTransform(true);                    // respeta la orientación EXIF de las fotos
        QImage img = reader.read();
        if (img.isNull()) { *why = tr("No se pudo abrir %1: %2").arg(name, reader.errorString()); return 0; }
        // Las texturas de más de 8K no aportan nada al lienzo y gastan memoria de GPU.
        if (std::max(img.width(), img.height()) > 8192) img = img.scaled(8192, 8192, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        img = img.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        const SourceId id = renderer_->addImage(img.constBits(), uint32_t(img.width()), uint32_t(img.height()));
        if (!id) { *why = tr("La GPU no aceptó %1.").arg(name); return 0; }
        sources_[id] = {name, "image", 0, tr("Imagen · %1×%2").arg(img.width()).arg(img.height()), abs};
        logX(AppLog::Info, "Medios", QStringLiteral("Imagen abierta: %1 · %2×%3").arg(name).arg(img.width()).arg(img.height()));
        return id;
    }
    if (kind == QLatin1String("audio")) {
        AudioDecoder probe;
        if (!probe.open(path.toUtf8().constData()) || probe.durationUs() <= 0) {
            *why = tr("No se pudo abrir el audio %1.").arg(name);
            return 0;
        }
        const SourceId id = renderer_->allocateId();
        sources_[id] = {name, "audio", probe.durationUs(),
                        tr("Audio · %1 Hz · %2 canales · %3").arg(probe.sampleRate()).arg(probe.channelCount()).arg(sec(probe.durationUs())), abs};
        MediaStrips::instance()->analyze(id, abs, probe.durationUs());   // onda para la línea de tiempo
        logX(AppLog::Info, "Medios", QStringLiteral("Audio abierto: %1 · %2").arg(name, sources_[id].detail));
        return id;
    }
    return registerVideo(path, why);
}

void PreviewWorker::importMedia(const QString& path) {
    if (!session_) return;
    const QString abs = QFileInfo(path).absoluteFilePath();
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("obj") || ext == QLatin1String("glb")) {
        // Registrar el modelo 3D en la Biblioteca sin bajarlo automáticamente a la línea de tiempo.
        Model3DStyle s;
        s.source = abs;
        const SourceId src = model3DSource(s, 0);
        if (!src) return;
        publish();
        emit notice(tr("Modelo 3D importado a la Biblioteca: %1 (doble clic o Insertar para añadir al timeline)").arg(QFileInfo(abs).fileName()), false);
        return;
    }
    QString why;
    const SourceId id = registerMedia(path, &why);
    if (!id) { emit notice(why, true); publish(); return; }
    // Flujo Premiere / After Effects: importar deja el medio en la Biblioteca (y listo en Origen)
    // sin bajarlo automáticamente a la línea de tiempo.
    publish();
    emit notice(tr("Importado a la Biblioteca: %1 (doble clic o Insertar para añadir al timeline)").arg(QFileInfo(abs).fileName()), false);
}

// Primera pista (de vídeo ≥ 1 o de audio) libre en [a, b); si ninguna, una nueva.
static TrackId freeTrack(const Timeline& tl, bool audio, TimeUs a, TimeUs b, TrackId from) {
    const auto& tracks = audio ? tl.audioTracks() : tl.videoTracks();
    if (!audio && dcore::studio::layerModeOn()) return TrackId(std::max<size_t>(tracks.size(), from));   // modo capas: capa nueva arriba
    for (size_t i = from; i < tracks.size(); ++i) {
        bool busy = false;
        for (auto& c : tracks[i]->clips_) if (c->start < b && c->end() > a) { busy = true; break; }
        if (!busy) return TrackId(i);
    }
    return TrackId(std::max<size_t>(tracks.size(), from));
}

ClipId PreviewWorker::addSpecialClip(SourceId src, TimeUs dur) {
    // Precomposición o imagen: como capa desde el cabezal, en la primera pista libre.
    auto snap = session_->snapshot();
    const TrackId track = snap->videoTracks().empty() ? 0 : freeTrack(*snap, false, position_, position_ + dur, 1);
    const bool comp = comps_.count(src) > 0;
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = src;
        c->sourceType = comp ? SourceType::Video : SourceType::Image;
        c->start = position_;
        c->duration = dur;
        if (comp) c->timeMap.setConstant(1.0);
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    return id;
}

// ── ajustar / rellenar ────────────────────────────────────────────────
// El compositor ENCAJA cada fuente en el lienzo (todo visible, con bandas).
// Rellenar = escala que cubre el lienzo entero (recorta lo que sobra): clave
// para pasar material 16:9 a 9:16.
double PreviewWorker::fillRatio(const Clip& c) const {
    double sw = 0, sh = 0;
    if (const VideoInfo* vi = renderer_ ? renderer_->videoInfo(c.sourceId) : nullptr) {
        sw = vi->displayWidth(); sh = vi->displayHeight();
        if (vi->rotationDeg == 90 || vi->rotationDeg == 270) std::swap(sw, sh);
    } else {
        uint32_t w = 0, h = 0;
        if (renderer_ && renderer_->imageSize(c.sourceId, &w, &h)) { sw = w; sh = h; }
    }
    if (sw <= 0 || sh <= 0 || w_ == 0 || h_ == 0) return 1.0;
    const double fit = std::min(double(w_) / sw, double(h_) / sh), fill = std::max(double(w_) / sw, double(h_) / sh);
    return fill / fit;
}

void PreviewWorker::setFitMode(quint32 clipId, int mode) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return;
    const float s = mode == 1 ? float(fillRatio(*c)) : 1.f;
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        m->sx.setKeys({{0, s, Interp::Linear}}); m->sy.setKeys({{0, s, Interp::Linear}});
        m->px.setKeys({{0, 0.f, Interp::Linear}}); m->py.setKeys({{0, 0.f, Interp::Linear}});
        reapplyAnimIn(*m);
        return true;
    });
    logX(AppLog::Info, "Edición", QStringLiteral("%1: %2").arg(clipLabel(clipId), mode == 1 ? QStringLiteral("Rellenar el lienzo") : QStringLiteral("Ajustar al lienzo")));
    publish();
}

// ── títulos ───────────────────────────────────────────────────────────
// Cada estilo distinto es una imagen distinta: el clip apunta a la suya, así
// deshacer vuelve a la imagen anterior sin redibujar nada. Mientras se
// escribe (dentro de un gesto) se reutiliza la misma imagen para no llenar
// la GPU de borradores.
SourceId PreviewWorker::textSource(const TextStyle& s, QRectF* uv, SourceId reuse) {
    // Animado por letra o con animación de subtítulo: fuente generada, se
    // pinta en cada fotograma ✓.
    if (!s.letters.isNone() || s.subAnim != QLatin1String("none")) {
        const QRectF box = renderText(s, int(w_), int(h_), 512).uv;
        if (uv) *uv = box;
        const SourceId id = reuse && renderer_->isGenerator(reuse) ? reuse : renderer_->allocateId();
        const TextStyle copy = s;
        renderer_->setGenerator(id, [copy](TimeUs local, uint32_t W, uint32_t H, std::vector<uint8_t>& out) {
            return renderTextFrame(copy, double(local) / 1e6, int(W), int(H), out.data());
        });
        sources_[id] = {s.text.left(30), "text", 0, tr("Título"), QString()};
        textUv_[id] = box;
        return id;
    }
    const RenderedText r = renderText(s, int(w_), int(h_));
    if (uv) *uv = r.uv;
    const QRectF box = r.uv;
    const uint32_t iw = uint32_t(r.image.width()), ih = uint32_t(r.image.height());
    if (reuse && sources_.count(reuse) && renderer_->replaceImage(reuse, r.image.constBits(), iw, ih)) { textUv_[reuse] = box; return reuse; }
    const SourceId id = renderer_->addImage(r.image.constBits(), iw, ih);
    if (id) { sources_[id] = {s.text.left(30), "text", 0, tr("Título"), QString()}; textUv_[id] = box; }
    return id;
}

static int letterCount(const QString& t) { int n = 0; for (QChar ch : t) if (!ch.isSpace()) ++n; return n; }

// Un título por letra avanza en el tiempo (como un video); uno fijo es una imagen.
void PreviewWorker::setTextKind(Clip& c, const TextStyle& s) {
    if (!s.letters.isNone() || s.subAnim != QLatin1String("none")) {
        if (c.sourceType != SourceType::Video) { c.sourceType = SourceType::Video; c.in = 0; }
    }
    else c.sourceType = SourceType::Image;
}

void PreviewWorker::addText() { addTitle(QVariantMap()); }

// Título completo en UN paso de deshacer: texto y estilo, animación, inicio y
// duración (opciones: lo que no venga, de fábrica / en el cabezal / 3 s).
// Lo usan el botón T, la paleta ⌘K y el servidor MCP.
void PreviewWorker::addTitle(const QVariantMap& opts) {
    if (!session_) return;
    TextStyle s = TextStyle::fromMap(opts.value(QStringLiteral("style")).toMap());
    if (opts.contains(QStringLiteral("text"))) s.text = opts.value(QStringLiteral("text")).toString();
    if (opts.contains(QStringLiteral("anim"))) s.anim = AnimSpec::fromMap(opts.value(QStringLiteral("anim")).toMap(), s.anim);
    const TimeUs at = opts.contains(QStringLiteral("startUs")) ? std::max<TimeUs>(0, opts.value(QStringLiteral("startUs")).toLongLong()) : position_;
    const TimeUs dur = std::clamp<TimeUs>(opts.value(QStringLiteral("durationUs"), qlonglong(kTextDuration)).toLongLong(), 200'000, 600'000'000);
    if (opts.contains(QStringLiteral("letters"))) s.letters = LetterAnim::fromMap(opts.value(QStringLiteral("letters")).toMap(), s.letters);
    s.letters.clipDur = double(dur) / 1e6;
    s.clipDur = s.letters.clipDur;
    QRectF uv;
    const SourceId src = textSource(s, &uv, 0);
    if (!src) { emit notice(tr("No se pudo dibujar el título."), true); return; }
    auto snap = session_->snapshot();
    const TrackId track = snap->videoTracks().empty() ? 0 : freeTrack(*snap, false, at, at + dur, 1);
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = src;
        c->sourceType = SourceType::Image;
        setTextKind(*c, s);
        c->start = at;
        c->duration = dur;
        if (opts.contains(QStringLiteral("pos_x"))) c->px.setKeys({{0, float(opts.value(QStringLiteral("pos_x")).toDouble()), Interp::Linear}});
        if (opts.contains(QStringLiteral("pos_y"))) c->py.setKeys({{0, float(opts.value(QStringLiteral("pos_y")).toDouble()), Interp::Linear}});
        c->text.text = s.text.toStdString();
        c->text.fontFamily = s.family.toStdString();
        c->text.bitmapPath = s.toClipString();
        applyAnimation(*c, s.anim, ctx_.get(), uv, letterCount(s.text));
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logX(AppLog::Info, "Edición", QStringLiteral("Título nuevo «%1» en %2 (pista V%3)").arg(s.text.section(QLatin1Char('\n'), 0, 0).left(40), sec(at)).arg(track + 1));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::setTextStyle(quint32 clipId, const QVariantMap& changes) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    TextStyle s;
    if (!c || !TextStyle::fromClip(*c, &s)) return;
    s = TextStyle::fromMap(changes, s);
    s.letters.clipDur = double(c->duration) / 1e6;
    s.clipDur = s.letters.clipDur;
    // Dentro de un gesto (escribiendo, arrastrando un deslizador) la imagen del
    // gesto se rehace en su sitio; fuera, cada estilo tiene la suya.
    const SourceId reuse = inGesture_ && gestureTextSource_ && c->sourceId == gestureTextSource_ ? gestureTextSource_ : 0;
    QRectF uv;
    const SourceId src = textSource(s, &uv, reuse);
    if (!src) return;
    if (inGesture_) gestureTextSource_ = src;
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        m->sourceId = src;
        setTextKind(*m, s);
        m->text.text = s.text.toStdString();
        m->text.fontFamily = s.family.toStdString();
        m->text.bitmapPath = s.toClipString();
        applyAnimation(*m, s.anim, ctx_.get(), uv, letterCount(s.text));
        return true;
    });
    logEdit(QStringLiteral("Título %1: %2").arg(clipLabel(clipId), changes.keys().join(", ")));
    dirty_ = true;
    publish();
}

// El camino del título: cada arrastre rehace la imagen (y su fuente) en UN
// paso de deshacer, igual que el camino libre de las formas.
void PreviewWorker::editTextPath(quint32 clipId, const std::function<void(dcore::Path&)>& fn, const QString& what) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    TextStyle s;
    if (!c || !TextStyle::fromClip(*c, &s) || !s.onPath) return;
    fn(s.path);
    s.letters.clipDur = double(c->duration) / 1e6;
    s.clipDur = s.letters.clipDur;
    const SourceId reuse = inGesture_ && gestureTextSource_ && c->sourceId == gestureTextSource_ ? gestureTextSource_ : 0;
    QRectF uv;
    const SourceId src = textSource(s, &uv, reuse);
    if (!src) return;
    if (inGesture_) {
        gestureTextSource_ = src;
        ++gestureSteps_;
        gestureWhat_ = what;
    }
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        m->sourceId = src;
        setTextKind(*m, s);
        m->text.text = s.text.toStdString();
        m->text.fontFamily = s.family.toStdString();
        m->text.bitmapPath = s.toClipString();
        applyAnimation(*m, s.anim, ctx_.get(), uv, letterCount(s.text));
        return true;
    });
    if (!inGesture_) logEdit(what);
    dirty_ = true;
    publish();
}

void PreviewWorker::editTextPathPoint(quint32 clipId, int point, double x, double y) {
    editTextPath(clipId, [&](dcore::Path& p) {
        if (point < 0 || size_t(point) >= p.vertices.size()) return;
        p.vertices[size_t(point)].x = float(x);
        p.vertices[size_t(point)].y = float(y);
    }, QStringLiteral("Punto del camino del título movido"));
}

void PreviewWorker::editTextPathTangent(quint32 clipId, int point, bool inTangent, double x, double y, bool symmetric) {
    editTextPath(clipId, [&](dcore::Path& p) {
        if (point < 0 || size_t(point) >= p.vertices.size()) return;
        dcore::PathVertex& v = p.vertices[size_t(point)];
        if (inTangent) { v.inX = float(x - v.x); v.inY = float(y - v.y); }
        else { v.outX = float(x - v.x); v.outY = float(y - v.y); }
        if (symmetric) {
            if (inTangent) { v.outX = -v.inX; v.outY = -v.inY; }
            else { v.inX = -v.outX; v.inY = -v.outY; }
        }
    }, QStringLiteral("Tangente del camino del título movida"));
}

void PreviewWorker::addTextPathPoint(quint32 clipId, double x, double y) {
    editTextPath(clipId, [&](dcore::Path& p) {
        dcore::PathVertex v;
        v.x = float(x);
        v.y = float(y);
        p.vertices.push_back(v);
    }, QStringLiteral("Punto añadido al camino del título"));
}

void PreviewWorker::removeTextPathPoint(quint32 clipId, int point) {
    editTextPath(clipId, [&](dcore::Path& p) {
        if (point < 0 || size_t(point) >= p.vertices.size() || p.vertices.size() <= 2) return;
        p.vertices.erase(p.vertices.begin() + point);
    }, QStringLiteral("Punto quitado del camino del título"));
}

// Vuelve a generar las claves de animación de un clip (tras recortarlo, por ejemplo).
void PreviewWorker::reapplyAnimIn(Clip& c) {
    if (refreshShape(c, false)) return;
    TextStyle ts;
    if (TextStyle::fromClip(c, &ts)) {
        if (!ts.letters.isNone() && std::fabs(ts.letters.clipDur - double(c.duration) / 1e6) > 1e-3) {
            // la salida por letra se cuenta desde el final: otra duración, otro dibujo
            ts.letters.clipDur = double(c.duration) / 1e6;
            ts.clipDur = ts.letters.clipDur;
            if (const SourceId src = textSource(ts, nullptr, 0)) c.sourceId = src;
            c.text.bitmapPath = ts.toClipString();
        }
        applyAnimation(c, ts.anim, ctx_.get(), renderText(ts, int(w_), int(h_), 256).uv, letterCount(ts.text));
        return;
    }
    AnimSpec a;
    if (AnimSpec::fromClip(c, &a)) applyAnimation(c, a, ctx_.get());
}

void PreviewWorker::reapplyAnim(quint32 clipId) {
    if (!session_ || !clipId) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return;
    AnimSpec a;
    if (!TextStyle::fromClip(*c, nullptr) && !ShapeStyle::fromClip(*c, nullptr) && !AnimSpec::fromClip(*c, &a)) return;   // sin animación propia: nada
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        reapplyAnimIn(*m);
        return true;
    });
}

// Animación de entrada, salida y continua para cualquier clip (los textos la
// llevan en su estilo).
void PreviewWorker::setClipAnimation(quint32 clipId, const QVariantMap& changes) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return;
    TextStyle ts;
    if (TextStyle::fromClip(*c, &ts)) {
        QVariantMap m = ts.anim.toMap();
        for (auto it = changes.begin(); it != changes.end(); ++it) m[it.key()] = it.value();
        setTextStyle(clipId, m);
        return;
    }
    if (ShapeStyle::fromClip(*c, nullptr)) { setShapeStyle(clipId, changes); return; }   // las formas la llevan en su estilo
    AnimSpec a;
    AnimSpec::fromClip(*c, &a);
    const std::string before = a.isNone() ? std::string() : a.toClipString();
    a = AnimSpec::fromMap(changes, a);
    if ((a.isNone() ? std::string() : a.toClipString()) == before) return;   // sin cambios: ni paso de deshacer ni línea en el log
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        m->text.bitmapPath = a.isNone() ? std::string() : a.toClipString();
        applyAnimation(*m, a, ctx_.get());
        return true;
    });
    logEdit(QStringLiteral("Animación de %1: entrada %2 (%3 s), salida %4 (%5 s), continua %6")
                .arg(clipLabel(clipId), a.in).arg(a.inDur, 0, 'f', 2).arg(a.out).arg(a.outDur, 0, 'f', 2).arg(a.loop));
    publish();
}

// ── curvas de keyframes (After Effects: Easy Ease, Hold, Rebote…) ─────
// (Resolución de nombres: EditSession::resolveAnimProps, la fuente única.)

// mode: 0 lineal · 1 mantener · 2 suavizado (Easy Ease) · 3 acelerar · 4 frenar · 5 pasarse · 6 muelle · 7 rebote.
// prop "*" = todas las del clip. Se aplica a las claves en `at` (± 1 ms) o, con
// at < 0, a todas las claves del clip.
void PreviewWorker::setKeyInterp(quint32 clipId, int fxIndex, const QString& prop, int mode, qint64 at) {
    if (!session_) return;
    mode = std::clamp(mode, 0, 7);
    int changed = 0;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        std::vector<Property<float>*> props;
        if (fxIndex >= 0) {
            if (size_t(fxIndex) < c->fxChain.size())
                for (auto& [n, p] : c->fxChain[size_t(fxIndex)]->params())
                    if (prop == QLatin1String("*") || QString::fromStdString(n) == prop) props.push_back(p);
        } else if (prop == QLatin1String("*")) {
            // F9 «suavizar todas» alcanza también a las claves de audio
            props = EditSession::allAnimProps(*c);
        } else {
            props = EditSession::resolveAnimProps(*c, -1, prop.toStdString());
        }
        for (auto* p : props) {
            auto keys = p->keys();
            for (auto& k : keys) if (at < 0 || std::llabs(k.t - at) <= 1000) { if (k.mode != Interp(mode)) ++changed; k.mode = Interp(mode); }
            p->setKeys(std::move(keys));
        }
        return changed > 0;
    });
    static const char* names[] = {"lineal", "mantener", "suavizado", "acelerar", "frenar", "pasarse", "muelle", "rebote"};
    if (changed) { logEdit(QStringLiteral("Curva «%1» en %2 claves de %3").arg(names[mode]).arg(changed).arg(clipLabel(clipId))); publish(); }
}

// Editor de gráficas: UNA clave de una propiedad a otro instante y/o valor
// (la curva de esa clave se conserva). value en unidades del motor; NaN = igual.
// remove = quitar esa clave.
void PreviewWorker::editKey(quint32 clipId, const QString& prop, qint64 fromUs, qint64 toUs, double value, bool remove) {
    if (!session_) return;
    bool done = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        // Fuente única: la gráfica edita las mismas propiedades que el
        // inspector, el audio incluido ("scale" llega como x e y).
        auto props = EditSession::resolveAnimProps(*c, -1, prop.toStdString());
        if (props.empty()) return false;
        const qint64 to = std::clamp<qint64>(toUs, c->start, c->end());
        const float sx0 = c->sx.evaluate(fromUs);
        for (auto* p : props) {
            auto keys = p->keys();
            auto it = std::find_if(keys.begin(), keys.end(), [&](auto& k) { return std::llabs(k.t - fromUs) <= 1000; });
            if (it == keys.end()) continue;
            if (remove) { keys.erase(it); }
            else {
                auto moved = *it;
                const float old = moved.value;
                moved.t = to;
                if (std::isfinite(value)) moved.value = (p == &c->sy && props.size() > 1 && std::fabs(sx0) > 1e-6f) ? float(value) * old / sx0 : float(value);
                keys.erase(it);
                keys.erase(std::remove_if(keys.begin(), keys.end(), [&](auto& k) { return std::llabs(k.t - to) <= 1000; }), keys.end());
                keys.push_back(moved);
                std::sort(keys.begin(), keys.end(), [](auto& a, auto& b) { return a.t < b.t; });
            }
            p->setKeys(std::move(keys));
            done = true;
        }
        return done;
    });
    if (!done) return;
    if (!inGesture_) logEdit(remove ? QStringLiteral("%1: clave quitada en %2").arg(clipLabel(clipId), prop)
                                    : QStringLiteral("%1: clave de %2 editada").arg(clipLabel(clipId), prop));
    publish();
}

// Mueve TODAS las claves del clip que caen en `fromUs` a `toUs` (arrastrar el rombo).
void PreviewWorker::moveKeyframes(quint32 clipId, qint64 fromUs, qint64 toUs) {
    if (!session_ || fromUs == toUs) return;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        toUs = std::clamp<qint64>(toUs, c->start, c->end());
        bool any = false;
        // fuente única: visual + audio, y encima los parámetros de los efectos
        std::vector<Property<float>*> props = EditSession::allAnimProps(*c);
        for (auto& fx : c->fxChain) for (auto& [n, p] : fx->params()) props.push_back(p);
        for (auto* p : props) {
            std::vector<Property<float>::Key> keys, moved;
            for (auto& k : p->keys()) (std::llabs(k.t - fromUs) <= 1000 ? moved : keys).push_back(k);
            if (moved.empty()) continue;
            // Si ya había una clave en el destino, gana la que se arrastra.
            keys.erase(std::remove_if(keys.begin(), keys.end(), [&](auto& k) { return std::llabs(k.t - toUs) <= 1000; }), keys.end());
            for (auto& k : moved) { k.t = toUs; keys.push_back(k); }
            p->setKeys(std::move(keys));
            any = true;
        }
        return any;
    });
    if (inGesture_) { ++gestureSteps_; gestureWhat_ = QStringLiteral("Keyframes de %1 movidos a %2").arg(clipLabel(clipId), sec(toUs)); }
    else logEdit(QStringLiteral("Keyframes de %1 movidos de %2 a %3").arg(clipLabel(clipId), sec(fromUs), sec(toUs)));
    publish();
}

// ── precomposiciones ──────────────────────────────────────────────────
uint64_t PreviewWorker::projectRevision() const {
    uint64_t r = mainSession_ ? mainSession_->revision() : 0;
    for (auto& [id, c] : comps_) if (c.session) r += c.session->revision() + 1;   // +1: crear o quitar una comp también cuenta
    return r;
}
bool PreviewWorker::renderComp(SourceId id, TimeUs t, uint32_t w, uint32_t h, SourceFrame* out, int depth) {
    if (depth > 4) return false;                          // anidamiento absurdo o ciclo
    auto it = comps_.find(id);
    if (it == comps_.end() || !it->second.session) return false;
    auto& r = it->second.renderers[{w, h}];
    if (!r) {
        r = std::make_unique<DesktopRenderer>();
        if (!r->initShared(*ctx_, assets_.toStdString(), w, h, *renderer_)) { r.reset(); return false; }
        r->setNested([this](SourceId s) { return comps_.count(s) > 0; },
                     [this, depth](SourceId s, TimeUs lt, uint32_t ww, uint32_t hh, SourceFrame* f) { return renderComp(s, lt, ww, hh, f, depth + 1); });
    }
    auto snap = it->second.session->snapshot();
    const uint64_t v = r->render(*snap, t);
    if (!v || !r->wait(v)) return false;
    GpuImage& img = r->target();
    VkCommandBuffer cmd = ctx_->beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ctx_->endOneShot(cmd);
    *out = SourceFrame{};
    out->view = img.view;
    out->srcW = w;
    out->srcH = h;
    return true;
}

void PreviewWorker::clearCompRenderers(bool keepCanvas) {
    for (auto& [id, comp] : comps_) {
        for (auto it = comp.renderers.begin(); it != comp.renderers.end();) {
            if (keepCanvas && it->first == std::make_pair(w_, h_)) { ++it; continue; }
            it->second->shutdown();
            it = comp.renderers.erase(it);
        }
    }
}

// Copia del proyecto para el SONIDO: cada precomposición se sustituye por sus
// clips (en pistas de audio extra), recortados a la ventana del clip que la usa.
std::shared_ptr<const Timeline> PreviewWorker::flattenForAudio(std::shared_ptr<const Timeline> tl, int depth) const {
    if (!tl || comps_.empty() || depth > 4) return tl;
    bool hasComp = false;
    for (auto& t : tl->videoTracks()) for (auto& c : t->clips_) if (comps_.count(c->sourceId)) hasComp = true;
    if (!hasComp) return tl;
    auto flat = std::make_shared<Timeline>(*tl);
    for (auto& t : tl->videoTracks())
        for (auto& c : t->clips_) {
            auto it = comps_.find(c->sourceId);
            if (it == comps_.end() || c->muted) continue;
            auto inner = flattenForAudio(it->second.session->snapshot(), depth + 1);
            for (auto* tracks : {&inner->videoTracks(), &inner->audioTracks()})
                for (auto& it2 : *tracks) {
                    TrackId dst = flat->addAudioTrack();
                    for (auto& ic : it2->clips_) {
                        if (ic->sourceType != SourceType::Video || ic->muted) continue;
                        auto copy = ic->deepCopy();
                        copy->fxChain.clear();
                        TimeUs start = c->start + (ic->start - c->in);
                        TimeUs dur = ic->duration;
                        if (start < c->start) { const TimeUs cut = c->start - start; copy->in += cut; dur -= cut; start = c->start; }
                        if (start + dur > c->end()) dur = c->end() - start;
                        if (dur <= 0) continue;
                        copy->moveTo(start);
                        copy->duration = dur;
                        copy->id = flat->nextClipId();
                        flat->addClip(dst, std::move(copy), /*isAudioTrack=*/true, /*overwrite=*/false);
                    }
                }
        }
    return flat;
}

void PreviewWorker::emitCompState() {
    QVariantList path;
    path << QVariantMap{{"id", 0}, {"name", tr("Proyecto")}};
    for (SourceId id : compStack_) {
        auto it = comps_.find(id);
        path << QVariantMap{{"id", int(id)}, {"name", it != comps_.end() ? it->second.name : QStringLiteral("?")}};
    }
    emit compChanged(path);
}

void PreviewWorker::precompose(const QVariantList& ids, const QString& wantedName) {
    if (!session_ || ids.isEmpty()) return;
    auto snap = session_->snapshot();
    std::set<ClipId> want;
    for (auto& v : ids) want.insert(ClipId(v.toUInt()));
    // Clips elegidos (solo de pistas de vídeo) y sus pistas.
    TimeUs t0 = INT64_MAX, t1 = 0;
    std::set<TrackId> usedTracks;
    for (size_t ti = 0; ti < snap->videoTracks().size(); ++ti)
        for (auto& c : snap->videoTracks()[ti]->clips_)
            if (want.count(c->id)) { t0 = std::min(t0, c->start); t1 = std::max(t1, c->end()); usedTracks.insert(TrackId(ti)); }
    if (usedTracks.empty() || t1 <= t0) { emit notice(tr("Elija uno o más clips de vídeo para precomponer."), false); return; }

    // La línea de tiempo nueva: mismas capas relativas, desde 0.
    auto compTl = std::make_unique<Timeline>();
    std::map<TrackId, TrackId> trackMap;
    for (TrackId t : usedTracks) {
        trackMap[t] = compTl->addVideoTrack(compTl->videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
    }
    for (TrackId t : usedTracks)
        for (auto& c : snap->videoTracks()[t]->clips_)
            if (want.count(c->id)) {
                auto copy = c->deepCopy();
                copy->moveTo(copy->start - t0);
                compTl->addClip(trackMap[t], std::move(copy), false, /*overwrite=*/false);
            }
    // Enlaces de transición dentro de la precomposición.
    for (auto& t : compTl->videoTracks())
        for (size_t i = 0; i + 1 < t->clips_.size(); ++i) {
            Clip* a = t->clips_[i].get(); Clip* b = t->clips_[i + 1].get();
            b->transitionInLeadUs = a->transitionOutType && b->start == a->end() ? a->transitionOutDurationUs : 0;
        }

    const SourceId compId = renderer_->allocateId();
    const QString name = wantedName.trimmed().isEmpty() ? tr("Precomposición %1").arg(comps_.size() + 1) : wantedName.trimmed();
    Comp comp;
    comp.name = name;
    comp.session = makeSession();
    comp.session->reset(std::move(compTl));
    comps_.emplace(compId, std::move(comp));
    sources_[compId] = {name, "comp", t1 - t0, tr("Precomposición · %n clip(s)", "", int(want.size())),
                        QStringLiteral("comp:%1").arg(compId)};

    const TrackId low = *usedTracks.begin();
    ClipId newId = 0;
    session_->edit([&](Timeline& tl) {
        for (TrackId t : usedTracks) for (ClipId id : want) tl.removeClip(t, id, false);
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = compId;
        c->sourceType = SourceType::Video;
        c->start = t0;
        c->duration = t1 - t0;
        c->timeMap.setConstant(1.0);
        if (Clip* added = tl.addClip(low, std::move(c))) newId = added->id;
        return true;
    });
    logX(AppLog::Info, "Edición", QStringLiteral("Precomposición «%1»: %2 clips de %3 a %4 → clip %5")
         .arg(name).arg(want.size()).arg(sec(t0), sec(t1)).arg(newId));
    publish();
    if (newId) emit clipCreated(newId);
}

void PreviewWorker::openComp(quint32 sourceId) {
    auto it = comps_.find(sourceId);
    if (it == comps_.end()) return;
    if (std::find(compStack_.begin(), compStack_.end(), sourceId) != compStack_.end()) return;   // ya abierta
    setPlaying(false);
    if (inGesture_) endGesture(true);
    tabPos_[compStack_.empty() ? 0 : compStack_.back()] = position_;
    compStack_.push_back(sourceId);
    session_ = it->second.session.get();
    { const auto p = tabPos_.find(sourceId); position_ = p != tabPos_.end() ? p->second : 0; }
    logX(AppLog::Info, "Edición", QStringLiteral("Dentro de la precomposición «%1»").arg(it->second.name));
    emitCompState();
    publish();
}

void PreviewWorker::closeComp(int levels) {
    if (compStack_.empty()) return;
    setPlaying(false);
    if (inGesture_) endGesture(true);
    while (levels-- > 0 && !compStack_.empty()) {
        const SourceId id = compStack_.back();
        compStack_.pop_back();
        // Lo que dura ahora la precomposición: límite para alargar sus clips.
        if (auto it = comps_.find(id); it != comps_.end())
            sources_[id].durationUs = std::max<qint64>(1, it->second.session->snapshot()->duration());
    }
    session_ = compStack_.empty() ? mainSession_.get() : comps_[compStack_.back()].session.get();
    { const auto p = tabPos_.find(compStack_.empty() ? 0 : compStack_.back()); position_ = p != tabPos_.end() ? p->second : 0; }
    emitCompState();
    publish();
}

// Pestañas de la línea de tiempo (como After Effects): salta directamente a
// cualquier composición abierta. path = ids de precomposición desde el
// proyecto (vacío = el proyecto). Cada pestaña recuerda su cabezal.
void PreviewWorker::activateComp(const QVariantList& path) {
    std::vector<SourceId> want;
    for (const QVariant& v : path) {
        const SourceId id = v.toUInt();
        if (!comps_.count(id) || std::find(want.begin(), want.end(), id) != want.end()) return;   // pestaña de algo que ya no existe
        want.push_back(id);
    }
    if (want == compStack_) return;
    setPlaying(false);
    if (inGesture_) endGesture(true);
    tabPos_[compStack_.empty() ? 0 : compStack_.back()] = position_;
    for (SourceId id : compStack_)            // lo que dura cada una ahora (límite de sus clips fuera)
        if (std::find(want.begin(), want.end(), id) == want.end())
            if (auto it = comps_.find(id); it != comps_.end())
                sources_[id].durationUs = std::max<qint64>(1, it->second.session->snapshot()->duration());
    compStack_ = want;
    session_ = compStack_.empty() ? mainSession_.get() : comps_[compStack_.back()].session.get();
    const auto p = tabPos_.find(compStack_.empty() ? 0 : compStack_.back());
    position_ = p != tabPos_.end() ? p->second : 0;
    logX(AppLog::Info, "Edición", compStack_.empty() ? QStringLiteral("Pestaña: Proyecto")
                                                     : QStringLiteral("Pestaña: «%1»").arg(comps_[compStack_.back()].name));
    emitCompState();
    publish();
}

// ── títulos al cambiar de lienzo o al abrir ───────────────────────────
// Las imágenes de los títulos tienen la proporción del lienzo: se rehacen.
void PreviewWorker::regenTexts(Timeline& tl) {
    for (auto* tracks : {&tl.videoTracks()})
        for (auto& t : *tracks)
            for (auto& c : t->clips_) {
                if (refreshShape(*c, true)) continue;
                TextStyle s;
                if (!TextStyle::fromClip(*c, &s)) continue;
                s.letters.clipDur = double(c->duration) / 1e6;
                s.clipDur = s.letters.clipDur;
                if (const SourceId src = textSource(s, nullptr, 0)) c->sourceId = src;
                setTextKind(*c, s);
            }
}

void PreviewWorker::retextAll() {
    auto redo = [this](EditSession& es) {
        es.edit([&](Timeline& tl) {
            bool any = false;
            for (auto& t : tl.videoTracks()) for (auto& c : t->clips_) if (TextStyle::fromClip(*c, nullptr) || ShapeStyle::fromClip(*c, nullptr)) any = true;
            if (any) regenTexts(tl);
            return any;
        });
    };
    if (mainSession_) redo(*mainSession_);
    for (auto& [id, comp] : comps_) if (comp.session) redo(*comp.session);
}

} // namespace dcore::studio
