// ESCRITORIO · Estudio: etalonaje en el motor — scopes del visor, curvas y
// LUT (.cube / Hald). Cada edición es UN paso de deshacer.
#include "preview_worker.h"
#include "app_log.h"
#include "color_tools.h"
#include <QFileInfo>

using namespace dcore;
using namespace dcore::studio;

namespace {
void logAt(AppLog::Level lv, const char* cat, const QString& text) { AppLog::post(lv, QString::fromUtf8(cat), text); }
}

// ── scopes ────────────────────────────────────────────────────────────
void PreviewWorker::setScopesEnabled(bool on) {
    scopesOn_ = on;
    if (on && !lastFrame_.isNull()) emitScopes(0);
}

// Tras cada fotograma del visor (si están a la vista). Reproduciendo, a ~10 Hz.
void PreviewWorker::maybeScopes(const QImage& frame) {
    lastFrame_ = frame;                                           // copia superficial
    if (!scopesOn_) return;
    if (playing_ && scopesClock_.isValid() && scopesClock_.elapsed() < 100) return;
    scopesClock_.restart();
    emitScopes(0);
}

void PreviewWorker::emitScopes(int seq) {
    const Scopes s = computeScopes(lastFrame_);
    emit scopesReady(seq, s.waveform, s.parade, s.vectorscope, s.histogram, s.stats);
}

// Para la IA: las cifras del fotograma actual aunque el panel esté cerrado.
void PreviewWorker::requestScopes(int seq) {
    // con ediciones pendientes de dibujar, primero el fotograma al día
    // con ediciones pendientes o el cabezal movido (la IA mide varios instantes
    // seguidos), primero el fotograma EXACTO al día: nunca el atajo de arrastre
    if (session_ && (lastFrame_.isNull() || session_->revision() != renderedRevision_ || position_ != scopesPos_)) {
        seekClock_.invalidate();
        renderAt(position_);
        scopesPos_ = position_;
    }
    emitScopes(seq);
}

// ── curvas ────────────────────────────────────────────────────────────
void PreviewWorker::setCurvePoints(quint32 clipId, int fxIndex, int channel, const QVariantList& points) {
    if (!session_) return;
    std::vector<std::pair<float, float>> pts;
    for (const QVariant& v : points) {
        const QVariantList p = v.toList();
        if (p.size() >= 2) pts.emplace_back(std::clamp(float(p[0].toDouble()), 0.f, 1.f), std::clamp(float(p[1].toDouble()), 0.f, 1.f));
    }
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || fxIndex < 0 || fxIndex >= int(c->fxChain.size())) return false;
        ok = c->fxChain[size_t(fxIndex)]->setCurvePoints(channel, pts);
        return ok;
    });
    if (!ok) { emit notice(tr("Ese efecto no es de curvas."), true); return; }
    static const char* names[] = {"general", "rojo", "verde", "azul"};
    if (!inGesture_) logEdit(QStringLiteral("%1: curva %2 con %3 puntos").arg(clipLabel(clipId), QString::fromUtf8(names[std::clamp(channel, 0, 3)])).arg(pts.size()));
    publish();
}

// ── LUT ───────────────────────────────────────────────────────────────
void PreviewWorker::loadLut(quint32 clipId, int fxIndex, const QString& path) {
    if (!session_) return;
    std::vector<uint8_t> hald;
    QString err;
    if (!dcore::studio::loadLut(path, hald, &err)) { emit notice(tr("No se pudo cargar la LUT: %1").arg(err), true); return; }
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || fxIndex < 0 || fxIndex >= int(c->fxChain.size()) || c->fxChain[size_t(fxIndex)]->typeName() != "lut") return false;
        auto& fx = c->fxChain[size_t(fxIndex)];
        ok = fx->setLutImage(hald, 512, 512);
        if (ok) fx->assetPath = QFileInfo(path).absoluteFilePath().toStdString();
        return ok;
    });
    if (!ok) { emit notice(tr("Ese efecto no es una LUT."), true); return; }
    logEdit(QStringLiteral("%1: LUT «%2»").arg(clipLabel(clipId), QFileInfo(path).fileName()));
    publish();
}

// Al abrir un proyecto: las LUT se vuelven a leer de su archivo.
void PreviewWorker::reloadLutAssets(Timeline& tl) {
    for (auto* tracks : {&tl.videoTracks()})
        for (auto& t : *tracks)
            for (auto& c : t->clips_)
                for (auto& fx : c->fxChain) {
                    if (fx->typeName() != "lut" || fx->assetPath.empty()) continue;
                    std::vector<uint8_t> hald;
                    QString err;
                    const QString p = QString::fromStdString(fx->assetPath);
                    if (dcore::studio::loadLut(p, hald, &err) && fx->setLutImage(hald, 512, 512)) continue;
                    logAt(AppLog::Warning, "Proyecto", QStringLiteral("LUT no disponible: %1 (%2)").arg(p, err.isEmpty() ? tr("archivo no encontrado") : err));
                }
}

// ── pila de etalonaje ────────────────────────────────────────────────
// El espacio de trabajo Color abre con ruedas + curvas + LUT listas sobre
// el clip seleccionado (convención de Resolve: la página Color nunca pide
// "añada primero el efecto"). Se crean solo las que falten y no se toca el
// resto de la cadena de efectos. Todo el aprovisionamiento es UN paso de
// deshacer (patrón de trimClip), no uno por herramienta.
void PreviewWorker::ensureColorGrade(quint32 clipId) {
    if (!session_) return;
    const ClipId id = resolveClip(clipId);
    if (!id) { emit notice(tr("Seleccione un clip para etalonarlo."), false); return; }
    bool wheels = false, curves = false, lut = false;
    {
        auto snap = session_->snapshot();
        const Clip* c = EditSession::findClip(*snap, id);
        if (!c) return;
        for (auto& fx : c->fxChain) {
            const std::string t = fx->typeName();
            if (t == "color_wheels") wheels = true;
            else if (t == "curves") curves = true;
            else if (t == "lut") lut = true;
        }
        if (wheels && curves && lut) return;   // ya está la pila completa
    }
    const bool own = !inGesture_ && session_->beginGesture();
    QStringList added;
    // solo las que falten: una pila a medias (p. ej. ruedas de una sesión
    // anterior) no se duplica
    auto put = [&](const char* name, bool exists) {
        if (exists) return;
        if (session_->addEffect(id, name)) added << QString::fromUtf8(name);
        else emit notice(tr("El efecto %1 no se pudo crear en la GPU.").arg(QString::fromUtf8(name)), true);
    };
    put("color_wheels", wheels);
    put("curves", curves);
    put("lut", lut);
    if (own) session_->endGesture(true);
    if (!added.isEmpty())
        logEdit(QStringLiteral("%1: etalonaje listo (%2)").arg(clipLabel(id), added.join(", ")));
    publish();
}
