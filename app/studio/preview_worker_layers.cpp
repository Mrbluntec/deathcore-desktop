// ESCRITORIO · Estudio: modo CAPAS (After Effects) de la línea de tiempo.
//
// En modo capas cada clip visual vive en su propia pista (una fila = una
// capa; arriba tapa a abajo), lo nuevo entra como capa nueva encima, las capas
// se reordenan arrastrando y hay «solo». El modo Pistas (editor: V1 principal,
// cierre de huecos) sigue igual: es solo cómo se organizan las pistas.
#include "preview_worker.h"
#include "app_log.h"
#include "work_area.h"
#include <algorithm>
#include <atomic>

using namespace dcore;
using namespace dcore::studio;

namespace {
std::atomic<bool> g_layerMode{false};
}

namespace dcore::studio {
bool layerModeOn() { return g_layerMode.load(); }
// Primera pista (de vídeo ≥ `from`, o de audio) libre en [a, b); si ninguna, una nueva.
TrackId firstFreeTrack(const Timeline& tl, bool audio, TimeUs a, TimeUs b, TrackId from) {
    const auto& tracks = audio ? tl.audioTracks() : tl.videoTracks();
    if (!audio && layerModeOn()) return TrackId(std::max<size_t>(tracks.size(), from));   // modo capas: capa nueva arriba
    for (size_t i = from; i < tracks.size(); ++i) {
        bool busy = false;
        for (auto& c : tracks[i]->clips_) if (c->start < b && c->end() > a) { busy = true; break; }
        if (!busy) return TrackId(i);
    }
    return TrackId(std::max<size_t>(tracks.size(), from));
}
void setLayerModeFlag(bool on) { g_layerMode = on; }
}

void PreviewWorker::setLayerMode(bool on) {
    if (on == layerMode_) { emit layerModeChanged(on); return; }
    layerMode_ = on;
    g_layerMode = on;
    settingsDirty_ = true; settingsAutosaved_ = false;
    // NO se reparte nada al entrar: en la vista de capas, una PISTA es una
    // CAPA (sus clips son segmentos de la misma fila y se animan juntos).
    // Antes se partía cada clip en su propia pista, y con ello se perdía el
    // grupo: una pista con tres clips se convertía en tres capas sueltas.
    // Repartir es ahora una orden explícita («Separar en capas»), para quien
    // quiera el modelo de After Effects (capas independientes que se pisan).
    logAt(AppLog::Info, "Línea de tiempo", on ? QStringLiteral("Modo capas (una pista = una capa)")
                                               : QStringLiteral("Modo pistas (editor)"));
    emit layerModeChanged(on);
}

// Reparte cada clip de una pista en su propia capa (el modelo de After
// Effects: capas independientes que se pisan). Los clips unidos por una
// transición siguen juntos (la transición vive entre dos clips de la MISMA
// pista). Es una orden explícita, no un efecto de cambiar de vista.
void PreviewWorker::explodeToLayers() {
    if (!session_) return;
    int moved = 0;
    session_->edit([&](Timeline& tl) {
        for (int i = int(tl.videoTracks().size()) - 1; i >= 0; --i) {
            const Track& tr = *tl.videoTracks()[size_t(i)];
            if (tr.clips_.size() <= 1) continue;
            // cadenas de clips unidos por transición
            std::vector<std::vector<std::pair<ClipId, TimeUs>>> chains;
            const Clip* prev = nullptr;
            for (auto& c : tr.clips_) {
                const bool linked = prev && prev->transitionOutType != 0 && prev->transitionOutDurationUs > 0 && std::llabs(prev->end() - c->start) <= 1000;
                if (!linked || chains.empty()) chains.emplace_back();
                chains.back().push_back({c->id, c->start});
                prev = c.get();
            }
            if (chains.size() <= 1) continue;
            const TrackType ty = tr.type() == TrackType::Main ? TrackType::Secondary : tr.type();
            TrackId insertAt = TrackId(i + 1);
            for (size_t k = 1; k < chains.size(); ++k) {
                const TrackId nt = tl.addVideoTrack(ty);
                for (auto& [id, st] : chains[k]) tl.moveClip(TrackId(i), nt, id, st);
                tl.moveVideoTrack(nt, insertAt++);
                ++moved;
            }
        }
        return moved > 0;
    });
    if (moved) { logEdit(QStringLiteral("Separado en capas: %1 capa(s) nueva(s)").arg(moved)); publish(); }
}

// Repartir las pistas en capas (una por clip). Se llama desde la orden.
void PreviewWorker::splitTracksToLayers() {
    explodeToLayers();
}

// Arrastrar una capa a otra altura (índice de pista = orden de apilado).
void PreviewWorker::moveLayer(int fromTrack, int toTrack) {
    if (!session_ || fromTrack == toTrack || fromTrack < 0 || toTrack < 0) return;
    const bool ok = session_->edit([&](Timeline& tl) {
        const int n = int(tl.videoTracks().size());
        if (fromTrack >= n || toTrack >= n) return false;
        tl.moveVideoTrack(TrackId(fromTrack), TrackId(toTrack));
        return true;
    });
    if (!ok) return;
    logEdit(QStringLiteral("Capa V%1 llevada a V%2").arg(fromTrack + 1).arg(toTrack + 1));
    publish();
}

// Solo (solo vista previa): con capas en solo, únicamente esas se dibujan.
void PreviewWorker::setSolo(const QVariantList& ids) {
    std::vector<uint32_t> v;
    for (const QVariant& x : ids) v.push_back(x.toUInt());
    if (renderer_) renderer_->setSolo(v);
    solo_ = v;
    dirty_ = true;
}

// ── área de trabajo y marcadores de la composición (After Effects) ────
// El área de trabajo acota la reproducción en bucle y, si se pide, la
// exportación. Los marcadores son puntos con nombre en la regla.
void PreviewWorker::setWorkArea(qint64 startUs, qint64 endUs) {
    startUs = std::max<qint64>(0, startUs);
    // El suelo es UN fotograma DEL PROYECTO (work_area.h): el mismo mínimo
    // que aplica el lienzo y el panel. Antes era 40 ms escritos a mano, que
    // a 30 fps (33,3 ms por fotograma) ampliaba en silencio un rango que el
    // lienzo daba por bueno.
    endUs = workAreaFloorEnd(startUs, endUs, fps_);
    if (startUs == 0 && (endUs <= 0 || endUs >= duration_)) { startUs = 0; endUs = 0; }   // entera
    if (startUs == workStart_ && endUs == workEnd_) return;
    workStart_ = startUs; workEnd_ = endUs;
    settingsDirty_ = true; settingsAutosaved_ = false;
    emitTimelineMeta();
    emitFileState();
}

void PreviewWorker::setMarkers(const QVariantList& markers) {
    QVariantList clean;
    for (const QVariant& v : markers) {
        const QVariantMap m = v.toMap();
        clean << QVariantMap{{"t", std::max<qint64>(0, m.value("t").toLongLong())}, {"name", m.value("name").toString().left(120)}};
    }
    std::sort(clean.begin(), clean.end(), [](const QVariant& a, const QVariant& b) { return a.toMap().value("t").toLongLong() < b.toMap().value("t").toLongLong(); });
    if (clean == markers_) return;
    markers_ = clean;
    settingsDirty_ = true; settingsAutosaved_ = false;
    logAt(AppLog::Debug, "Línea de tiempo", QStringLiteral("%1 marcador(es)").arg(markers_.size()));
    emitTimelineMeta();
    emitFileState();
}

void PreviewWorker::emitTimelineMeta() {
    emit timelineMetaChanged(QVariantMap{{"workStart", double(workStart_)}, {"workEnd", double(workEnd_)}, {"markers", markers_}});
}
