// ESCRITORIO · Estudio: órdenes de los menús contextuales (clic derecho) de la
// línea de tiempo y de la biblioteca: copiar/pegar clips y atributos, silenciar
// el audio de un clip, restablecer la transformación, añadir un medio como capa
// en el cabezal, renombrar y quitar medios. Cada orden que edita es UN paso de
// deshacer.
#include "preview_worker.h"
#include "app_log.h"
#include "speech.h"
#include <algorithm>
#include <map>

using namespace dcore;
using namespace dcore::studio;

namespace {
QString secs(qint64 us) { return QString::number(double(us) / 1e6, 'f', 2) + QStringLiteral(" s"); }
}

// ── audio del clip ────────────────────────────────────────────────────
void PreviewWorker::setClipMuted(quint32 clipId, bool muted) {
    if (!session_) return;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || c->muted == muted) return false;
        c->muted = muted;
        return true;
    });
    if (!ok) return;
    logEdit(QStringLiteral("%1: audio %2").arg(clipLabel(clipId), muted ? QStringLiteral("silenciado") : QStringLiteral("activo")));
    publish();
}

// Reverb y puerta de ruido (mezclador): cortes duros por clip, el mismo
// patrón que muted — activar no toca los valores de sala/mezcla/gate ya
// configurados, se preservan para cuando se vuelvan a conectar.
void PreviewWorker::setClipAudioFlags(quint32 clipId, bool reverb, bool gate) {
    if (!session_) return;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || (c->reverbEnabled == reverb && c->noiseGateEnabled == gate)) return false;
        c->reverbEnabled = reverb;
        c->noiseGateEnabled = gate;
        return true;
    });
    if (!ok) return;
    logEdit(QStringLiteral("%1: reverb %2 · puerta %3").arg(clipLabel(clipId),
              reverb ? QStringLiteral("sí") : QStringLiteral("no"),
              gate ? QStringLiteral("sí") : QStringLiteral("no")));
    publish();
}

void PreviewWorker::setClipSidechain(quint32 clipId, int duckRole, quint32 sourceClipId) {
    if (!session_) return;
    session_->setClipSidechain(clipId, duckRole, sourceClipId);
    const QString roleTxt = duckRole == 1 ? QStringLiteral("voz (manda)")
                          : duckRole == 2 ? QStringLiteral("música (cede)")
                                          : QStringLiteral("según pista");
    logEdit(QStringLiteral("%1: sidechain %2").arg(clipLabel(clipId), roleTxt));
    publish();
}

// ── copiar y pegar ────────────────────────────────────────────────────
// El portapapeles guarda copias completas (efectos, claves, comportamientos)
// con su pista y su posición relativa; vale entre pestañas de composición.
void PreviewWorker::copyClips(const QVariantList& ids) {
    if (!session_ || ids.isEmpty()) return;
    auto snap = session_->snapshot();
    clipboard_.clear();
    for (const QVariant& v : ids) {
        TrackId track = 0; bool audio = false;
        if (const Clip* c = EditSession::findClip(*snap, ClipId(v.toUInt()), &track, &audio))
            clipboard_.push_back({c->deepCopy(), track, audio});
    }
    std::sort(clipboard_.begin(), clipboard_.end(), [](const ClipboardItem& a, const ClipboardItem& b) { return a.clip->start < b.clip->start; });
    logAt(AppLog::Info, "Edición", QStringLiteral("%1 clip(s) copiado(s)").arg(clipboard_.size()));
    emit notice(tr("%n clip(s) copiado(s). ⌘V los pega en el cabezal.", "", int(clipboard_.size())), false);
    emit clipboardChanged(int(clipboard_.size()));
}

void PreviewWorker::pasteClips() {
    if (!session_ || clipboard_.empty()) return;
    const TimeUs base = clipboard_.front().clip->start;
    std::map<ClipId, ClipId> remap;
    ClipId last = 0;
    session_->edit([&](Timeline& tl) {
        // ids nuevos primero, para reenlazar «Seguir a» y mates dentro de lo pegado
        ClipId next = tl.nextClipId();
        for (auto& it : clipboard_) remap[it.clip->id] = next++;
        for (auto& it : clipboard_) {
            auto c = it.clip->deepCopy();
            c->id = remap[it.clip->id];
            c->moveTo(position_ + (it.clip->start - base));
            c->transitionOutType = 0; c->transitionOutDurationUs = 0; c->transitionInLeadUs = 0; c->transitionAlign = 0;
            if (c->parentId) { auto p = remap.find(c->parentId); if (p != remap.end()) c->parentId = p->second; else if (!EditSession::findClip(tl, c->parentId)) c->parentId = 0; }
            if (c->maskClipId) { auto m = remap.find(c->maskClipId); if (m != remap.end()) c->maskClipId = m->second; else { c->maskClipId = 0; c->matteMode = 0; } }
            if (c->sidechainSourceId) { auto sc = remap.find(c->sidechainSourceId); if (sc != remap.end()) c->sidechainSourceId = sc->second; else if (!EditSession::findClip(tl, c->sidechainSourceId)) c->sidechainSourceId = 0; }
            const TrackId track = firstFreeTrack(tl, it.audio, c->start, c->end(), it.track);
            auto& tracks = it.audio ? tl.audioTracks() : tl.videoTracks();
            while (tracks.size() <= track) {
                if (it.audio) tl.addAudioTrack();
                else tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
            }
            if (Clip* added = tl.addClip(track, std::move(c), it.audio)) last = added->id;
        }
        return last != 0;
    });
    if (!last) return;
    logEdit(QStringLiteral("%1 clip(s) pegado(s) en %2").arg(clipboard_.size()).arg(secs(position_)));
    publish();
    emit clipCreated(last);
}

// Pegar atributos: efectos, comportamientos, fusión, desenfoque y animación de
// transformación del clip copiado (el primero), sobre otro clip.
void PreviewWorker::pasteAttributes(quint32 clipId) {
    if (!session_ || clipboard_.empty()) return;
    const Clip& src = *clipboard_.front().clip;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        c->fxChain.clear();
        for (auto& fx : src.fxChain) c->fxChain.push_back(fx->clone());
        c->behaviors = src.behaviors;
        c->blend = src.blend;
        c->motionBlur = src.motionBlur;
        // la animación viaja con el tiempo relativo al inicio de cada clip
        const TimeUs d = c->start - src.start;
        auto copyProp = [&](Property<float>& dst, const Property<float>& from) {
            std::vector<Property<float>::Key> keys = from.keys();
            for (auto& k : keys) if (k.t != 0) k.t += d;
            dst.setKeys(keys);
        };
        copyProp(c->px, src.px); copyProp(c->py, src.py); copyProp(c->sx, src.sx); copyProp(c->sy, src.sy);
        copyProp(c->rot, src.rot); copyProp(c->opacity, src.opacity); copyProp(c->ax, src.ax); copyProp(c->ay, src.ay);
        return true;
    });
    if (!ok) return;
    logEdit(QStringLiteral("Atributos pegados en %1 (efectos, animación, fusión)").arg(clipLabel(clipId)));
    publish();
}

// ── transformación de fábrica ─────────────────────────────────────────
void PreviewWorker::resetTransform(quint32 clipId) {
    if (!session_) return;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        for (auto* p : {&c->px, &c->py, &c->sx, &c->sy, &c->rot, &c->ax, &c->ay}) p->setKeys({});
        return true;
    });
    if (!ok) return;
    logEdit(QStringLiteral("%1: posición, escala, giro y anclaje de fábrica").arg(clipLabel(clipId)));
    publish();
}

// ── biblioteca ────────────────────────────────────────────────────────
// Como capa en el cabezal (encima de lo que haya), sea video, imagen o
// precomposición. El audio va a la primera pista de audio libre.
void PreviewWorker::addSourceAsLayer(quint32 sourceId) {
    if (!session_) return;
    auto it = sources_.find(sourceId);
    if (it == sources_.end()) return;
    if (it->second.kind == QLatin1String("missing")) { emit notice(tr("%1 no está en el disco.").arg(it->second.name), true); return; }
    if (it->second.kind != QLatin1String("video")) { addSourceToTimeline(sourceId); return; }
    const TimeUs dur = std::max<qint64>(1, it->second.durationUs);
    auto snap = session_->snapshot();
    const TrackId track = snap->videoTracks().empty() ? 0 : firstFreeTrack(*snap, false, position_, position_ + dur, 1);
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = sourceId;
        c->sourceType = SourceType::Video;
        c->start = position_;
        c->duration = dur;
        c->timeMap.setConstant(1.0);
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("%1 añadido como capa en %2 (pista V%3)").arg(clipLabel(id), secs(position_)).arg(track + 1));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::renameMedia(quint32 sourceId, const QString& name) {
    const QString n = name.trimmed().left(80);
    auto it = sources_.find(sourceId);
    if (it == sources_.end() || n.isEmpty() || n == it->second.name) return;
    const QString old = it->second.name;
    it->second.name = n;
    if (auto c = comps_.find(sourceId); c != comps_.end()) c->second.name = n;
    logAt(AppLog::Info, "Medios", QStringLiteral("«%1» renombrado a «%2»").arg(old, n));
    dirty_ = true;
    publish();
    emitCompState();
}

static bool sourceInUseInTimeline(const Timeline& tl, quint32 sourceId) {
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks)
            for (auto& c : t->clips_)
                if (c->sourceId == sourceId) return true;
    return false;
}

static bool purgeSourceClips(EditSession* ses, quint32 sourceId) {
    if (!ses) return false;
    return ses->edit([&](Timeline& tl) {
        bool changed = false;
        for (size_t ti = 0; ti < tl.videoTracks().size(); ++ti) {
            std::vector<ClipId> ids;
            for (const auto& c : tl.videoTracks()[ti]->clips_)
                if (c->sourceId == sourceId) ids.push_back(c->id);
            for (ClipId cid : ids)
                changed |= tl.removeClip(TrackId(ti), cid, false, false);
        }
        for (size_t ti = 0; ti < tl.audioTracks().size(); ++ti) {
            std::vector<ClipId> ids;
            for (const auto& c : tl.audioTracks()[ti]->clips_)
                if (c->sourceId == sourceId) ids.push_back(c->id);
            for (ClipId cid : ids)
                changed |= tl.removeClip(TrackId(ti), cid, false, true);
        }
        return changed;
    });
}

void PreviewWorker::removeMedia(quint32 sourceId) {
    auto it = sources_.find(sourceId);
    if (it == sources_.end() || !session_) return;
    // Al quitar un elemento del proyecto, también se eliminan sus clips de
    // las líneas de tiempo (un import lo añade directo, así que Suprimir /
    // papelera siempre lo quita del proyecto limpiamente).
    purgeSourceClips(mainSession_.get(), sourceId);
    for (auto& [cid, comp] : comps_) purgeSourceClips(comp.session.get(), sourceId);
    const QString name = it->second.name;
    removedSources_[sourceId] = it->second;
    sources_.erase(it);
    revivedSources_.erase(sourceId);
    if (auto node = comps_.extract(sourceId)) {
        removedComps_.insert(std::move(node));
        emitCompState();
    }
    logAt(AppLog::Info, "Medios", QStringLiteral("«%1» eliminado del proyecto").arg(name));
    dirty_ = true;
    publish();
}

// Tras deshacer o rehacer: el medio vuelve a la biblioteca si algún clip lo
// usa otra vez, y vuelve a salir si el rehacer lo dejó sin clips.
void PreviewWorker::reviveRemovedSources() {
    if (removedSources_.empty() && revivedSources_.empty()) return;
    std::set<SourceId> used;
    const auto collect = [&used](EditSession* ses) {
        if (!ses) return;
        const auto snap = ses->snapshot();
        for (const auto& track : snap->videoTracks())
            for (const auto& c : track->clips_) used.insert(c->sourceId);
        for (const auto& track : snap->audioTracks())
            for (const auto& c : track->clips_) used.insert(c->sourceId);
    };
    collect(mainSession_.get());
    for (auto& [id, comp] : comps_) collect(comp.session.get());

    for (auto it = removedSources_.begin(); it != removedSources_.end();) {
        if (!used.count(it->first)) { ++it; continue; }
        sources_[it->first] = it->second;
        revivedSources_.insert(it->first);
        if (auto node = removedComps_.extract(it->first)) comps_.insert(std::move(node));
        it = removedSources_.erase(it);
        emitCompState();
    }
    for (auto it = revivedSources_.begin(); it != revivedSources_.end();) {
        const auto src = sources_.find(*it);
        if (used.count(*it) || src == sources_.end()) { ++it; continue; }
        removedSources_[*it] = src->second;
        sources_.erase(src);
        if (auto node = comps_.extract(*it)) removedComps_.insert(std::move(node));
        it = revivedSources_.erase(it);
        emitCompState();
    }
}

// Borra el ARCHIVO del medio y lo quita de la biblioteca. La UI lo pide
// con confirmación: esto borra el archivo del disco (no se puede deshacer).
void PreviewWorker::deleteMediaFile(quint32 sourceId) {
    auto it = sources_.find(sourceId);
    if (it == sources_.end() || !session_) return;
    const QString path = it->second.path;
    if (path.isEmpty() || path.startsWith(QLatin1String("generated:"))) {
        emit notice(tr("«%1» no es un archivo: solo se puede quitar de la biblioteca.").arg(it->second.name), true);
        return;
    }
    bool inUse = sourceInUseInTimeline(*mainSession_->snapshot(), sourceId);
    for (auto& [cid, comp] : comps_) if (comp.session && sourceInUseInTimeline(*comp.session->snapshot(), sourceId)) inUse = true;
    if (inUse) {
        emit notice(tr("«%1» se está usando en la línea de tiempo: quítelo primero del proyecto o de las pistas antes de borrar el archivo del disco.").arg(it->second.name), true);
        return;
    }
    removeMedia(sourceId);
    if (!sources_.count(sourceId)) {
        removedSources_.erase(sourceId);   // sin archivo no hay nada que devolver
        if (QFile::remove(path))
            logAt(AppLog::Info, "Medios", QStringLiteral("«%1» borrado del disco").arg(it->second.name));
        else
            emit notice(tr("No se pudo borrar el archivo «%1».").arg(path), true);
        dirty_ = true;
        publish();
    }
}

// ── cortes por contenido ──────────────────────────────────────────────
// Deja solo los tramos indicados (tiempo de la línea de tiempo) de un clip y
// cierra los huecos: el corte de "jump cut" de los creadores de contenido.
// Todo es UN paso de deshacer. Se recorre de atrás hacia delante para que los
// tiempos de lo que falta por cortar no cambien.
int PreviewWorker::keepRangesIn(quint32 clipId, std::vector<std::pair<TimeUs, TimeUs>> keep) {
    if (!session_) return 0;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return 0;
    const TimeUs S = c->start, E = c->end();
    for (auto& k : keep) { k.first = std::clamp(k.first, S, E); k.second = std::clamp(k.second, S, E); }
    keep.erase(std::remove_if(keep.begin(), keep.end(), [](auto& k) { return k.second - k.first < 40'000; }), keep.end());
    std::sort(keep.begin(), keep.end());
    std::vector<std::pair<TimeUs, TimeUs>> merged;
    for (auto& k : keep) { if (!merged.empty() && k.first <= merged.back().second) merged.back().second = std::max(merged.back().second, k.second); else merged.push_back(k); }
    if (merged.empty()) { emit notice(tr("No quedó ningún tramo que conservar en %1.").arg(clipLabel(clipId)), true); return 0; }
    std::vector<std::pair<TimeUs, TimeUs>> cut;                   // lo que se quita
    TimeUs cur = S;
    for (auto& k : merged) { if (k.first - cur >= 40'000) cut.push_back({cur, k.first}); cur = k.second; }
    if (E - cur >= 40'000) cut.push_back({cur, E});
    if (cut.empty()) return 0;
    const bool own = session_->beginGesture();
    int removed = 0;
    for (auto it = cut.rbegin(); it != cut.rend(); ++it) {
        const auto [a, b] = *it;
        auto now = session_->snapshot();
        const Clip* piece = EditSession::findClip(*now, clipId);
        if (!piece) break;
        if (b < piece->end()) session_->splitClipAt(clipId, b);
        ClipId target = clipId;
        if (a > piece->start) target = session_->splitClipAt(clipId, a);
        if (target && session_->removeClip(target, true)) ++removed;
    }
    if (own) session_->endGesture(true);
    return removed;
}

void PreviewWorker::keepRanges(quint32 clipId, const QVariantList& ranges) {
    std::vector<std::pair<TimeUs, TimeUs>> keep;
    for (const QVariant& v : ranges) {
        const QVariantList r = v.toList();
        if (r.size() >= 2) keep.push_back({TimeUs(r[0].toDouble()), TimeUs(r[1].toDouble())});
    }
    const QString label = clipLabel(clipId);
    const int n = keepRangesIn(clipId, std::move(keep));
    if (n <= 0) return;
    logEdit(QStringLiteral("%1: %2 tramo(s) quitado(s), huecos cerrados").arg(label).arg(n));
    publish();
}

// Quita los silencios del audio del clip (pausas de más de minSilence).
void PreviewWorker::removeSilences(quint32 clipId, double minSilenceSec, double padSec) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return;
    auto src = sources_.find(c->sourceId);
    if (src == sources_.end() || src->second.path.isEmpty() || (src->second.kind != QLatin1String("video") && src->second.kind != QLatin1String("audio"))) {
        emit notice(tr("Quitar silencios funciona con clips de video o audio."), true); return;
    }
    const double speed = std::max(0.01, double(c->timeMap.toSource(1'000'000)) / 1e6);
    const TimeUs srcIn = c->in, srcOut = c->in + c->timeMap.toSource(c->duration);
    QString err;
    const auto speech = detectSpeech(src->second.path, srcIn, srcOut, TimeUs(std::max(0.1, minSilenceSec) * 1e6), TimeUs(std::max(0.0, padSec) * 1e6), &err);
    if (speech.empty()) { emit notice(err.isEmpty() ? tr("No se detectó voz en %1.").arg(clipLabel(clipId)) : tr("No se pudo analizar el audio: %1").arg(err), true); return; }
    std::vector<std::pair<TimeUs, TimeUs>> keep;
    for (auto& r : speech) keep.push_back({c->start + TimeUs(double(r.a - srcIn) / speed), c->start + TimeUs(double(r.b - srcIn) / speed)});
    const QString label = clipLabel(clipId);
    const TimeUs before = c->duration;
    const int n = keepRangesIn(clipId, std::move(keep));
    if (n <= 0) { emit notice(tr("%1 no tiene silencios largos que quitar.").arg(label), false); return; }
    TimeUs kept = 0;
    for (auto& r : speech) kept += TimeUs(double(r.b - r.a) / speed);
    logEdit(QStringLiteral("%1: %2 silencio(s) quitado(s) (de %3 a ~%4)").arg(label).arg(n).arg(secs(before)).arg(secs(std::min(kept, before))));
    emit notice(tr("%n silencio(s) quitado(s). ⌘Z lo deshace de una vez.", "", n), false);
    publish();
}
