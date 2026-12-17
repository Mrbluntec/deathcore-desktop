#include <algorithm>
#include "studio_controller.h"
#include "../../core/timeline/curves.h"
#include <chrono>
#include "../../core/timeline/behavior.h"
#include "preview_worker.h"
#include "fx_thumbs.h"
#include "expressions.h"
#include "app_log.h"
#include "text_editing.h"
#include "work_area.h"
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QFontDatabase>
#include <QFileInfo>
#include <QProcess>
#include <QDesktopServices>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include "../../platform/desktop/exporter.h"
#include <cmath>

namespace dcore::studio {

static StudioController* g_instance = nullptr;
StudioController* StudioController::instance() { return g_instance; }

StudioController::StudioController(const QString& assetsDir, int w, int h, const QString& initialVideo,
                                   const QStringList& initialEffects, bool loadDemo, QObject* parent)
    : QObject(parent), w_(w), h_(h) {
    g_instance = this;
    proxyMode_ = QSettings().value(QStringLiteral("proxyMode"), 1).toInt();
    qRegisterMetaType<QImage>();
    worker_ = new PreviewWorker(assetsDir, uint32_t(w), uint32_t(h));
    worker_->moveToThread(&thread_);
    thread_.setObjectName(QStringLiteral("dcore-engine"));
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);

    auto* W = worker_;
    connect(this, &StudioController::reqStart, W, &PreviewWorker::start);
    connect(this, &StudioController::reqStop, W, &PreviewWorker::stop, Qt::BlockingQueuedConnection);
    connect(this, &StudioController::reqPlaying, W, &PreviewWorker::setPlaying);
    connect(this, &StudioController::reqSeek, W, &PreviewWorker::seek);
    connect(this, &StudioController::reqStep, W, &PreviewWorker::step);
    connect(this, &StudioController::reqImport, W, &PreviewWorker::importVideo);
    connect(this, &StudioController::reqAddSource, W, &PreviewWorker::addSourceToTimeline);
    connect(this, &StudioController::reqAddSourceRange, W, &PreviewWorker::addSourceToTimelineRange);
    connect(this, &StudioController::reqSplit, W, &PreviewWorker::split);
    connect(this, &StudioController::reqRemove, W, &PreviewWorker::remove);
    connect(this, &StudioController::reqDuplicate, W, &PreviewWorker::duplicate);
    connect(this, &StudioController::reqAddEffect, W, &PreviewWorker::addEffect);
    connect(this, &StudioController::reqRemoveEffect, W, &PreviewWorker::removeEffect);
    connect(this, &StudioController::reqHidden, W, &PreviewWorker::setHidden);
    connect(this, &StudioController::reqSpeed, W, &PreviewWorker::setSpeed);
    connect(this, &StudioController::reqBeginGesture, W, &PreviewWorker::beginGesture);
    connect(this, &StudioController::reqMove, W, &PreviewWorker::moveClip);
    connect(this, &StudioController::reqTrim, W, &PreviewWorker::trimClip);
    connect(this, &StudioController::reqRoll, W, &PreviewWorker::rollClips);
    connect(this, &StudioController::reqSlide, W, &PreviewWorker::slideClip);
    connect(this, &StudioController::reqMoveToTrack, W, &PreviewWorker::moveClipToTrack);
    connect(this, &StudioController::reqEndGesture, W, &PreviewWorker::endGesture);
    connect(this, &StudioController::reqUndo, W, &PreviewWorker::undo);
    connect(this, &StudioController::reqRedo, W, &PreviewWorker::redo);
    // El historial CON NOMBRE: el registro de órdenes manda el título de la
    // orden que se va a ejecutar y el motor devuelve los nombres de lo que se
    // puede deshacer y rehacer. El puente se instala aquí (una sola conexión).
    connect(this, &StudioController::reqPendingUndoLabel, W, &PreviewWorker::setPendingUndoLabel);
    connect(W, &PreviewWorker::historyLabelsChanged, this, &StudioController::onLabels);
    Commands::instance()->setHistoryBridge(this);
    connect(this, &StudioController::reqSetProperty, W, &PreviewWorker::setProperty);
    connect(this, &StudioController::reqToggleKeyframe, W, &PreviewWorker::toggleKeyframe);
    connect(this, &StudioController::reqToggleKeyframes, W, &PreviewWorker::toggleKeyframes);
    connect(this, &StudioController::reqResetProperty, W, &PreviewWorker::resetProperty);
    connect(this, &StudioController::reqFxThumbs, W, &PreviewWorker::requestFxThumbs);
    connect(this, &StudioController::reqSetTransition, W, &PreviewWorker::setTransition);
    connect(this, &StudioController::reqSetTrackLocked, W, &PreviewWorker::setTrackLocked);
    connect(this, &StudioController::reqSetTrackMuted, W, &PreviewWorker::setTrackMuted);
    connect(this, &StudioController::reqSetTrackDucked, W, &PreviewWorker::setTrackDucked);
    connect(this, &StudioController::reqSetLayerTransition, W, &PreviewWorker::setLayerTransition);
    connect(this, &StudioController::reqSetPosterizeFps, W, &PreviewWorker::setPosterizeFps);
    connect(this, &StudioController::reqSetLayer3D, W, &PreviewWorker::setLayer3D);
    connect(this, &StudioController::reqSetLayerAcceptLights, W, &PreviewWorker::setLayerAcceptLights);
    connect(this, &StudioController::reqSetCameraEnabled, W, &PreviewWorker::setCameraEnabled);
    connect(this, &StudioController::reqAddCamera, W, &PreviewWorker::addCamera);
    connect(this, &StudioController::reqSetCameraDof, W, &PreviewWorker::setCameraDof);
    connect(this, &StudioController::reqSetCameraProperty, W, &PreviewWorker::setCameraProperty);
    connect(this, &StudioController::reqSetSubtitleStyle, W, &PreviewWorker::setSubtitleStyle);
    connect(W, &PreviewWorker::subtitleStyleChanged, this, &StudioController::subtitleStyleChanged);
    connect(this, &StudioController::reqApplySubtitleStyleToAll, W, &PreviewWorker::applySubtitleStyleToAll);
    connect(this, &StudioController::reqTranscribeMedia, W, &PreviewWorker::transcribeMedia);
    connect(this, &StudioController::reqDownloadVoiceModel, W, &PreviewWorker::downloadVoiceModel);
    // El seguimiento (After Effects ✓): el análisis corre en el worker ✓.
    connect(this, &StudioController::reqSetTrackerRegion, W, &PreviewWorker::setTrackerRegion);
    connect(this, &StudioController::reqTrackMotion, W, &PreviewWorker::trackMotion);
    connect(this, &StudioController::reqCancelTracking, W, &PreviewWorker::cancelTracking);
    connect(this, &StudioController::reqClearTracking, W, &PreviewWorker::clearTracking);
    connect(W, &PreviewWorker::trackStarted, this, [this](quint32, int) {
        tracking_ = true; trackPercent_ = 0; trackMessage_.clear();
        emit trackingChanged();
    });
    connect(W, &PreviewWorker::trackProgress, this, [this](quint32, int pct) {
        if (trackPercent_ != pct) { trackPercent_ = pct; emit trackingChanged(); }
    });
    connect(W, &PreviewWorker::trackDone, this, [this](bool ok, const QString& msg) {
        tracking_ = false; trackPercent_ = 0;
        trackMessage_ = ok ? msg : tr("Seguimiento: %1").arg(msg);
        emit trackingChanged();
    });
    connect(W, &PreviewWorker::transcribeStarted, this, &StudioController::transcribeStarted);
    connect(W, &PreviewWorker::transcribeFinished, this, &StudioController::transcribeFinished);
    connect(this, &StudioController::reqSetProxyMode, W, &PreviewWorker::setProxyMode);
    connect(W, &PreviewWorker::proxyModeChanged, this, [this](int m) {
        if (proxyMode_ != m) { proxyMode_ = m; emit proxyChanged(); }
    });
    connect(W, &PreviewWorker::proxyStatusChanged, this, [this](const QString& s) {
        if (proxyStatus_ != s) { proxyStatus_ = s; emit proxyChanged(); }
    });
    connect(this, &StudioController::reqSetLightEnabled, W, &PreviewWorker::setLightEnabled);
    connect(this, &StudioController::reqSetLightProperty, W, &PreviewWorker::setLightProperty);
    connect(this, &StudioController::reqAddLightLayer, W, &PreviewWorker::addLightLayer);
    connect(this, &StudioController::reqSetLightLayerProperty, W, &PreviewWorker::setLightLayerProperty);
    connect(this, &StudioController::reqOrbitCamera, W, &PreviewWorker::orbitCamera);
    connect(this, &StudioController::reqPanCamera, W, &PreviewWorker::panCamera);
    connect(this, &StudioController::reqDollyCamera, W, &PreviewWorker::dollyCamera);
    connect(this, &StudioController::reqSetLayerProperty, W, &PreviewWorker::setLayerProperty);
    connect(this, &StudioController::reqSetLayerTransform, W, &PreviewWorker::setLayerTransform);
    connect(this, &StudioController::reqToggleLayerKeyframe, W, &PreviewWorker::toggleLayerKeyframe);
    connect(this, &StudioController::reqResetLayerProperty, W, &PreviewWorker::resetLayerProperty);
    connect(this, &StudioController::reqClearTransition, W, &PreviewWorker::clearTransition);
    connect(this, &StudioController::reqTransitionThumbs, W, &PreviewWorker::requestTransitionThumbs);
    connect(this, &StudioController::reqStartExport, W, &PreviewWorker::startExport);
    connect(this, &StudioController::reqStartLottieExport, W, &PreviewWorker::startLottieExport);
    connect(this, &StudioController::reqStartLottieImport, W, &PreviewWorker::startLottieImport);
    connect(this, &StudioController::reqStartFcpxmlExport, W, &PreviewWorker::startFcpxmlExport);
    connect(W, &PreviewWorker::lottieImported, this, &StudioController::lottieImported);
    connect(W, &PreviewWorker::lottieExported, this, &StudioController::lottieExported);
    connect(W, &PreviewWorker::fcpxmlExported, this, &StudioController::fcpxmlExported);
    connect(this, &StudioController::reqNewProject, W, &PreviewWorker::newProject);
    connect(this, &StudioController::reqImportMedia, W, &PreviewWorker::importMedia);
    connect(this, &StudioController::reqAddText, W, &PreviewWorker::addText);
    connect(this, &StudioController::reqImportSubtitles, W, &PreviewWorker::importSubtitles);
    connect(this, &StudioController::reqExportSubtitles, W, &PreviewWorker::exportSubtitles);
    connect(this, &StudioController::reqSetTextStyle, W, &PreviewWorker::setTextStyle);
    connect(this, &StudioController::reqSetFitMode, W, &PreviewWorker::setFitMode);
    connect(this, &StudioController::reqSetClipAnimation, W, &PreviewWorker::setClipAnimation);
    connect(this, &StudioController::reqSetKeyInterp, W, &PreviewWorker::setKeyInterp);
    connect(this, &StudioController::reqMoveKeyframes, W, &PreviewWorker::moveKeyframes);
    connect(this, &StudioController::reqNudgeClip, W, &PreviewWorker::nudgeClip);
    connect(this, &StudioController::reqPrecompose, W, &PreviewWorker::precompose);
    connect(this, &StudioController::reqSetBehaviors, W, &PreviewWorker::setBehaviors);
    connect(this, &StudioController::reqAddTitle, W, &PreviewWorker::addTitle);
    connect(this, &StudioController::reqSetKeyAt, W, &PreviewWorker::setKeyAt);
    connect(this, &StudioController::reqStagger, W, &PreviewWorker::stagger);
    connect(this, &StudioController::reqMotionTool, W, &PreviewWorker::motionTool);
    connect(this, &StudioController::reqFence, W, &PreviewWorker::fence);
    connect(this, &StudioController::reqAddShape, W, &PreviewWorker::addShape);
    connect(this, &StudioController::reqAddShaderElement, W, &PreviewWorker::addShaderElement);
    connect(this, &StudioController::reqAddModel3D, W, &PreviewWorker::addModel3D);
    connect(this, &StudioController::reqSetModel3DStyle, W, &PreviewWorker::setModel3DStyle);
    connect(this, &StudioController::reqAddText3D, W, &PreviewWorker::addText3D);
    connect(this, &StudioController::reqExtrudeClipTo3D, W, &PreviewWorker::extrudeClipTo3D);
    connect(this, &StudioController::reqAddSolid, W, &PreviewWorker::addSolid);
    connect(this, &StudioController::reqSetSolidColor, W, &PreviewWorker::setSolidColor);
    connect(this, &StudioController::reqAddNullLayer, W, &PreviewWorker::addNullLayer);
    connect(this, &StudioController::reqAddAdjustmentLayer, W, &PreviewWorker::addAdjustmentLayer);
    connect(this, &StudioController::reqFreezeFrame, W, &PreviewWorker::freezeFrame);
    connect(this, &StudioController::reqReverseClip, W, &PreviewWorker::reverseClip);
    connect(this, &StudioController::reqDetachAudio, W, &PreviewWorker::detachAudio);
    connect(this, &StudioController::reqSetSpeedRamp, W, &PreviewWorker::setSpeedRamp);
    connect(this, &StudioController::reqPackageProject, W, &PreviewWorker::packageProject);
    connect(this, &StudioController::reqSetShapeStyle, W, &PreviewWorker::setShapeStyle);
    connect(this, &StudioController::reqAddMask, W, &PreviewWorker::addMask);
    connect(this, &StudioController::reqAddMaskPath, W, &PreviewWorker::addMaskPath);
    connect(this, &StudioController::reqSetMask, W, &PreviewWorker::setMask);
    connect(this, &StudioController::reqRemoveMask, W, &PreviewWorker::removeMask);
    connect(this, &StudioController::reqEditMaskPoint, W, &PreviewWorker::editMaskPoint);
    connect(this, &StudioController::reqEditMaskTangent, W, &PreviewWorker::editMaskTangent);
    connect(this, &StudioController::reqAddMaskPoint, W, &PreviewWorker::addMaskPoint);
    connect(this, &StudioController::reqRemoveMaskPoint, W, &PreviewWorker::removeMaskPoint);
    connect(this, &StudioController::reqEditShapePoint, W, &PreviewWorker::editShapePoint);
    connect(this, &StudioController::reqEditShapeTangent, W, &PreviewWorker::editShapeTangent);
    connect(this, &StudioController::reqAddShapePoint, W, &PreviewWorker::addShapePoint);
    connect(this, &StudioController::reqRemoveShapePoint, W, &PreviewWorker::removeShapePoint);
    connect(this, &StudioController::reqEditTextPathPoint, W, &PreviewWorker::editTextPathPoint);
    connect(this, &StudioController::reqEditTextPathTangent, W, &PreviewWorker::editTextPathTangent);
    connect(this, &StudioController::reqAddTextPathPoint, W, &PreviewWorker::addTextPathPoint);
    connect(this, &StudioController::reqRemoveTextPathPoint, W, &PreviewWorker::removeTextPathPoint);
    connect(this, &StudioController::reqSetTrackMatte, W, &PreviewWorker::setTrackMatte);
    connect(this, &StudioController::reqSetBlendMode, W, &PreviewWorker::setBlendMode);
    connect(this, &StudioController::reqSetClipMuted, W, &PreviewWorker::setClipMuted);
    connect(this, &StudioController::reqCopyClips, W, &PreviewWorker::copyClips);
    connect(this, &StudioController::reqPasteClips, W, &PreviewWorker::pasteClips);
    connect(this, &StudioController::reqPasteAttributes, W, &PreviewWorker::pasteAttributes);
    connect(this, &StudioController::reqResetTransform, W, &PreviewWorker::resetTransform);
    connect(this, &StudioController::reqAddSourceAsLayer, W, &PreviewWorker::addSourceAsLayer);
    connect(this, &StudioController::reqRenameMedia, W, &PreviewWorker::renameMedia);
    connect(this, &StudioController::reqRemoveMedia, W, &PreviewWorker::removeMedia);
    connect(this, &StudioController::reqDeleteMediaFile, W, &PreviewWorker::deleteMediaFile);
    connect(this, &StudioController::reqKeepRanges, W, &PreviewWorker::keepRanges);
    connect(this, &StudioController::reqRemoveSilences, W, &PreviewWorker::removeSilences);
    connect(W, &PreviewWorker::clipboardChanged, this, [this](int n) { clipboardCount_ = n; emit clipboardChanged(); });
    connect(this, &StudioController::reqSetParentClip, W, &PreviewWorker::setParentClip);
    connect(this, &StudioController::reqSetMotionBlur, W, &PreviewWorker::setMotionBlurOn);
    connect(this, &StudioController::reqActivateComp, W, &PreviewWorker::activateComp);
    connect(W, &PreviewWorker::fenceReached, this, &StudioController::fenceReached);
    connect(W, &PreviewWorker::frameGrabbed, this, &StudioController::frameGrabbed);
    connect(this, &StudioController::reqGrabFrame, W, &PreviewWorker::grabFrame);
    connect(W, &PreviewWorker::framesGrabbed, this, &StudioController::framesGrabbed);
    connect(this, &StudioController::reqGrabFrames, W, &PreviewWorker::grabFrames);
    connect(this, &StudioController::reqScopesEnabled, W, &PreviewWorker::setScopesEnabled);
    connect(this, &StudioController::reqScopes, W, &PreviewWorker::requestScopes);
    connect(this, &StudioController::reqCurvePoints, W, &PreviewWorker::setCurvePoints);
    connect(this, &StudioController::reqLoadLut, W, &PreviewWorker::loadLut);
    connect(this, &StudioController::reqEnsureColorGrade, W, &PreviewWorker::ensureColorGrade);
    connect(this, &StudioController::reqSetClipAudioFlags, W, &PreviewWorker::setClipAudioFlags);
    connect(this, &StudioController::reqSetClipSidechain, W, &PreviewWorker::setClipSidechain);
    connect(this, &StudioController::reqEditKey, W, &PreviewWorker::editKey);
    connect(this, &StudioController::reqLayerMode, W, &PreviewWorker::setLayerMode);
    connect(this, &StudioController::reqSplitTracksToLayers, W, &PreviewWorker::splitTracksToLayers);
    connect(this, &StudioController::reqMoveLayer, W, &PreviewWorker::moveLayer);
    connect(this, &StudioController::reqSolo, W, &PreviewWorker::setSolo);
    connect(this, &StudioController::reqWorkArea, W, &PreviewWorker::setWorkArea);
    connect(this, &StudioController::reqMarkers, W, &PreviewWorker::setMarkers);
    connect(W, &PreviewWorker::timelineMetaChanged, this, [this](const QVariantMap& m) { meta_ = m; emit timelineMetaChanged(); });
    connect(W, &PreviewWorker::layerModeChanged, this, [this](bool on) { if (on != layerMode_) { layerMode_ = on; emit layerModeChanged(); } });
    connect(W, &PreviewWorker::scopesReady, this, [this](int seq, const QImage& wave, const QImage& parade, const QImage& vec, const QImage& hist, const QVariantMap& stats) {
        if (seq) { emit scopesStats(seq, stats); return; }
        if (auto* p = FxThumbProvider::instance()) {
            p->set(QStringLiteral("scope_wave"), wave); p->set(QStringLiteral("scope_parade"), parade);
            p->set(QStringLiteral("scope_vector"), vec); p->set(QStringLiteral("scope_hist"), hist);
        }
        scopeStats_ = stats; ++scopeRev_;
        emit scopesChanged();
    });
    connect(this, &StudioController::reqOpenComp, W, &PreviewWorker::openComp);
    connect(this, &StudioController::reqCloseComp, W, &PreviewWorker::closeComp);
    connect(W, &PreviewWorker::compChanged, this, [this](const QVariantList& p) { compPath_ = p; emit compChanged(); });
    connect(this, &StudioController::reqSaveProject, W, &PreviewWorker::saveProject);
    connect(this, &StudioController::reqOpenProject, W, &PreviewWorker::openProject);
    connect(this, &StudioController::reqSetCanvas, W, &PreviewWorker::setCanvas);
    connect(W, &PreviewWorker::fileStateChanged, this, [this](const QString& path, bool mod, qint64 at) {
        if (path == projectPath_ && mod == modified_ && at == savedAt_) return;
        projectPath_ = path; modified_ = mod; savedAt_ = at;
        emit fileChanged();
    });
    connect(W, &PreviewWorker::compositionChanged, this, [this](const QVariantMap& m) {
        composition_ = m;
        // Al abrir un proyecto, el espacio de trabajo flotante llega aquí:
        // sin esto, el interruptor de la barra seguía mostrando el anterior.
        if (m.contains("floatWorkspace")) {
            const bool on = m.value("floatWorkspace").toBool();
            if (floatWorkspace_ != on) { floatWorkspace_ = on; emit floatWorkspaceChanged(); }
        }
        emit compositionChanged();
    });
    connect(this, &StudioController::reqSetComposition, W, &PreviewWorker::setComposition);
    connect(this, &StudioController::reqSetDucking, W, &PreviewWorker::setDucking);
    connect(W, &PreviewWorker::duckingChanged, this, [this](bool on, double amount) {
        if (ducking_ == on && std::abs(duckingAmount_ - amount) < 1e-6) return;
        ducking_ = on; duckingAmount_ = amount;
        emit duckingChanged();
    });
    // La sonoridad en vivo: el medidor va en el hilo de audio y avisa cinco
    // veces por segundo; aquí solo se guarda el último valor.
    connect(W, &PreviewWorker::loudnessMeasured, this, [this](double momentary, double integrated) {
        if (std::isnan(loudnessLufs_) == std::isnan(momentary) &&
            (std::isnan(momentary) || std::fabs(loudnessLufs_ - momentary) < 0.05) &&
            (std::isnan(loudnessIntegrated_) == std::isnan(integrated) ||
             (!std::isnan(integrated) && std::fabs(loudnessIntegrated_ - integrated) < 0.05)))
            return;
        loudnessLufs_ = momentary;
        loudnessIntegrated_ = integrated;
        emit loudnessChanged();
    });
    connect(W, &PreviewWorker::gpuInfo, this, [this](const QString& name, const QStringList& available) {
        if (gpuName_ == name && gpus_ == available) return;
        gpuName_ = name;
        gpus_ = available;
        emit engineChanged();
    });
    connect(W, &PreviewWorker::canvasChanged, this, [this](int w, int h, int pw, int ph) {
        w_ = w; h_ = h;
        engineInfo_ = tr("Vulkan · composición %1×%2 · vista previa %3×%4").arg(w).arg(h).arg(pw).arg(ph);
        emit canvasChanged();
        emit engineChanged();
    });
    connect(W, &PreviewWorker::projectSaved, this, [this](bool ok, const QString& path, const QString& msg) {
        if (ok && !path.isEmpty()) recordRecentProject(path);
        emit projectSaved(ok, path, msg);
    });
    connect(W, &PreviewWorker::projectOpened, this, [this](bool ok, const QString& path, const QString& msg) {
        if (ok && !path.isEmpty()) recordRecentProject(path);
        emit projectOpened(ok, path, msg);
        if (!msg.isEmpty()) emit notice(ok ? msg : tr("No se pudo abrir el proyecto: %1").arg(msg), !ok);
    });
    connect(W, &PreviewWorker::recoveryAvailable, this, [this](const QString& path, qint64 ms) { emit recoveryAvailable(path, double(ms)); });
    connect(this, &StudioController::reqCancelExport, W, &PreviewWorker::cancelExport);   // llega entre dos tandas de fotogramas
    connect(W, &PreviewWorker::exportStarted, this, [this](const QString&, qint64 total, const QString& enc) {
        exporting_ = true; exportDone_ = 0; exportTotal_ = double(total); exportFps_ = 0; exportEta_ = -1; exportBytes_ = 0;
        exportEncoder_ = enc;
        emit exportChanged();
    });
    connect(W, &PreviewWorker::exportProgress, this, [this](qint64 done, qint64 total, double fps, double eta, qint64 bytes) {
        exportDone_ = double(done); exportTotal_ = double(total); exportFps_ = fps; exportEta_ = eta; exportBytes_ = double(bytes);
        emit exportChanged();
    });
    connect(W, &PreviewWorker::exportFinished, this, [this](bool ok, const QString& path, const QString& msg) {
        exporting_ = false;
        emit exportChanged();
        emit exportFinished(ok, path, msg);
    });
    connect(W, &PreviewWorker::fxThumbReady, this, [this](const QString& name, const QImage& img) {
        if (auto* p = FxThumbProvider::instance()) p->set(name, img);
        thumbVersions_[name] = ++thumbCounter_;
        emit thumbsChanged();
    });

    connect(W, &PreviewWorker::engineReady, this, [this](const QString& info, const QStringList& names) {
        engineReady_ = true; engineInfo_ = info; effectNames_ = names;
        emit engineChanged();
    });
    connect(W, &PreviewWorker::engineFailed, this, [this](const QString& why) {
        AppLog::post(AppLog::Error, QStringLiteral("Motor"), why);
        setError(why);
    });
    connect(W, &PreviewWorker::projectChanged, this,
            [this](qint64 dur, double fps, const QVariantList& tracks, bool canUndo, bool canRedo) {
        duration_ = dur; fps_ = fps; tracks_ = tracks; canUndo_ = canUndo; canRedo_ = canRedo;
        if (position_ >= duration_) { position_ = std::max<qint64>(0, duration_ - 1); emit positionChanged(); }
        emit projectChanged();
    });
    connect(W, &PreviewWorker::mediaChanged, this, [this](const QVariantList& m) { media_ = m; emit mediaChanged(); });
    connect(W, &PreviewWorker::clipCreated, this, [this](quint32 id) { emit clipCreated(int(id)); });
    connect(W, &PreviewWorker::notice, this, [this](const QString& t, bool err) {
        AppLog::post(err ? AppLog::Error : AppLog::Info, QStringLiteral("Aviso"), t);
        if (err) setError(t);
        emit notice(t, err);
    });
    connect(W, &PreviewWorker::frameReady, this, [this](const QImage& img, qint64 pos, double ms, qint64 sentNs) {
        if (playing_) {   // cuánto esperó el fotograma a que la interfaz quedara libre
            const double lat = double(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() - sentNs) / 1e6;
            ++uiGot_; uiLatSum_ += lat; uiLatMax_ = std::max(uiLatMax_, lat);
        }
        { QMutexLocker lock(&frameMtx_); frame_ = img; }
        position_ = pos; renderMs_ = ms;
        emit positionChanged();
        emit frameChanged();
    });
    connect(W, &PreviewWorker::playingChanged, this, [this](bool p) {
        if (p != playing_) {
            if (!p) logUiStats();
            uiGot_ = 0; uiLatSum_ = 0; uiLatMax_ = 0; uiShown_ = 0; uiUploadNs_ = 0;
            playing_ = p; emit playingChanged();
        }
    });
    thread_.start();
    emit reqStart(initialVideo, initialEffects, loadDemo);
}

StudioController::~StudioController() {
    if (thread_.isRunning()) {
        emit reqStop();          // libera Vulkan dentro de su hilo
        thread_.quit();
        thread_.wait();
    }
    g_instance = nullptr;
}

void StudioController::logUiStats() {
    const int shown = uiShown_.load();
    if (uiGot_ < 10) return;
    const double lat = uiLatSum_ / uiGot_, up = shown > 0 ? double(uiUploadNs_.load()) / shown / 1e6 : 0;
    const bool bad = shown < uiGot_ * 9 / 10 || lat > 20;
    AppLog::post(bad ? AppLog::Warning : AppLog::Info, QStringLiteral("Visor"),
                 tr("La interfaz recibió %1 fotogramas y mostró %2 · espera hasta la interfaz media %3 ms (peor %4 ms) · subir a pantalla %5 ms")
                     .arg(uiGot_).arg(shown).arg(lat, 0, 'f', 1).arg(uiLatMax_, 0, 'f', 0).arg(up, 0, 'f', 1));
}

QImage StudioController::latestFrame() const { QMutexLocker lock(&frameMtx_); return frame_; }

void StudioController::togglePlay() { setPlaying(!playing_); }
void StudioController::setPlaying(bool p) { emit reqPlaying(p); }
void StudioController::seek(double us) {
    position_ = qint64(std::clamp(us, 0.0, std::max(0.0, double(duration_) - 1)));
    emit positionChanged();      // el cabezal responde al instante, sin esperar al fotograma
    emit reqSeek(position_);
}
void StudioController::stepFrames(int n) { emit reqStep(n); }

void StudioController::importVideo(const QUrl& url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (!QFileInfo::exists(path)) {
        setError(tr("No existe el archivo %1").arg(path));
        AppLog::post(AppLog::Error, QStringLiteral("Medios"), error_);
        emit notice(error_, true);
        return;
    }
    AppLog::post(AppLog::Info, QStringLiteral("Medios"), QStringLiteral("Importar %1").arg(path));
    emit reqImport(path);
}
void StudioController::addSourceToTimeline(int id) { if (id > 0) emit reqAddSource(quint32(id)); }
void StudioController::addSourceToTimelineRange(int id, qint64 inUs, qint64 outUs) { if (id > 0) emit reqAddSourceRange(quint32(id), inUs, outUs); }

void StudioController::split(int id) { emit reqSplit(quint32(std::max(0, id))); }
void StudioController::removeClip(int id, bool ripple) { if (id > 0) emit reqRemove(quint32(id), ripple); }
void StudioController::duplicateClip(int id) { if (id > 0) emit reqDuplicate(quint32(id)); }
void StudioController::addEffect(int id, const QString& name) { emit reqAddEffect(quint32(std::max(0, id)), name); }
void StudioController::removeEffect(int id, int index) { if (id > 0) emit reqRemoveEffect(quint32(id), index); }
void StudioController::setClipHidden(int id, bool hidden) { if (id > 0) emit reqHidden(quint32(id), hidden); }
void StudioController::setClipSpeed(int id, double speed) { if (id > 0) emit reqSpeed(quint32(id), speed); }
void StudioController::beginGesture() { emit reqBeginGesture(); }
void StudioController::moveClip(int id, double startUs) { if (id > 0) emit reqMove(quint32(id), qint64(startUs)); }
void StudioController::trimClip(int id, bool left, double b) { if (id > 0) emit reqTrim(quint32(id), left, qint64(b)); }
void StudioController::rollClips(int leftId, int rightId, double b) {
    if (leftId > 0 && rightId > 0) emit reqRoll(quint32(leftId), quint32(rightId), qint64(b));
}
void StudioController::slideClip(int id, double ns) { if (id > 0) emit reqSlide(quint32(id), qint64(ns)); }
void StudioController::moveClipToTrack(int id, int track) { if (id > 0) emit reqMoveToTrack(quint32(id), track); }
void StudioController::endGesture(bool commit) { emit reqEndGesture(commit); }
void StudioController::undo() { emit reqUndo(); }
void StudioController::redo() { emit reqRedo(); }

// ── puente con el historial ──────────────────────────────────────────────
// El registro de órdenes manda el título de la orden que se va a ejecutar;
// ese título es el nombre del paso de deshacer, y lo guarda el motor.
void StudioController::onAction(const QString& title, const QString& name) {
    Q_UNUSED(name);
    emit reqPendingUndoLabel(title);
}

// El motor publica los nombres de lo que se puede deshacer y rehacer: el
// registro los guarda para la interfaz y para el agente.
void StudioController::onLabels(const QString& undoLabel, const QString& redoLabel) {
    Commands::instance()->setHistoryLabels(undoLabel, redoLabel);
}
void StudioController::clearError() { setError({}); }
void StudioController::setProperty(int id, int fx, const QString& prop, double v) { if (id > 0 || fx <= -2) emit reqSetProperty(quint32(std::max(0, id)), fx, prop, v); }
void StudioController::nudgeClip(int id, double dx, double dy, double pixels) {
    if (id > 0) emit reqNudgeClip(quint32(id), dx, dy, pixels);
}
void StudioController::toggleKeyframe(int id, int fx, const QString& prop) { if (id > 0 || fx <= -2) emit reqToggleKeyframe(quint32(std::max(0, id)), fx, prop); }
void StudioController::toggleKeyframes(int id, const QStringList& props, bool adding) { if (id > 0 && !props.isEmpty()) emit reqToggleKeyframes(quint32(id), props, adding); }
void StudioController::resetProperty(int id, int fx, const QString& prop) { if (id > 0 || fx <= -2) emit reqResetProperty(quint32(std::max(0, id)), fx, prop); }
void StudioController::setTransition(int a, int b, int type, double dur, int align) { if (a > 0 && b > 0) emit reqSetTransition(quint32(a), quint32(b), type, qint64(dur), align); }
void StudioController::setTrackLocked(int index, bool isAudio, bool locked) { emit reqSetTrackLocked(index, isAudio, locked); }
void StudioController::setTrackMuted(int index, bool isAudio, bool muted) { emit reqSetTrackMuted(index, isAudio, muted); }
void StudioController::setTrackDucked(int index, bool isAudio, bool ducked) { emit reqSetTrackDucked(index, isAudio, ducked); }
void StudioController::setLayerTransition(int index, bool in, int type, double seconds) { emit reqSetLayerTransition(index, in, type, seconds); }
void StudioController::setPosterizeFps(int clipId, double fps) { if (clipId > 0) emit reqSetPosterizeFps(quint32(clipId), fps); }
void StudioController::setLayer3D(int clipId, bool is3D) { if (clipId > 0) emit reqSetLayer3D(quint32(clipId), is3D); }
void StudioController::setLayerAcceptLights(int clipId, bool accept) { if (clipId > 0) emit reqSetLayerAcceptLights(quint32(clipId), accept); }
void StudioController::setCameraEnabled(bool enabled) { emit reqSetCameraEnabled(enabled); }
void StudioController::setCameraDof(bool enabled, int irisSides) { emit reqSetCameraDof(enabled, irisSides); }
void StudioController::setCameraProperty(const QString& prop, double value) { emit reqSetCameraProperty(prop, value); }
QVariantMap StudioController::subtitleStyle() const { auto* W = worker_; return W ? W->subtitleStyleMap() : QVariantMap{}; }
void StudioController::setSubtitleStyle(const QVariantMap& changes) { emit reqSetSubtitleStyle(changes); }
void StudioController::applySubtitleStyleToAll() { emit reqApplySubtitleStyleToAll(); }
QVariantList StudioController::voiceModels() const {
    QVariantList out;
    auto* W = worker_;
    if (!W) return out;
    for (const VoskModelInfo& m : voskModels())
        out.append(QVariantMap{{"id", m.id}, {"name", m.name}, {"ready", voskModelReady(m.id)}});
    return out;
}
void StudioController::transcribeMedia(int clipId, const QString& lang) {
    if (clipId > 0) emit reqTranscribeMedia(quint32(clipId), lang);
}
// El seguimiento (After Effects ✓): la región y el análisis (el que aplica
// las claves al terminar ✓); cancelar y quitar ✓.
void StudioController::setTrackerRegion(int clipId, const QVariantMap& region) {
    if (clipId > 0) emit reqSetTrackerRegion(quint32(clipId), region);
}
void StudioController::trackPoint(int clipId, int maskIndex) { if (clipId > 0) emit reqTrackMotion(quint32(clipId), 0, true, maskIndex, false); }
void StudioController::stabilizeMotion(int clipId, bool planar) { if (clipId > 0) emit reqTrackMotion(quint32(clipId), 1, true, -1, planar); }
void StudioController::trackCamera3D(int clipId) { if (clipId > 0) emit reqTrackMotion(quint32(clipId), 2, true, -1, true); }
void StudioController::cancelTracking() { emit reqCancelTracking(); }
void StudioController::clearTracking(int clipId) { if (clipId > 0) emit reqClearTracking(quint32(clipId)); }
void StudioController::downloadVoiceModel(const QString& lang) { emit reqDownloadVoiceModel(lang); }
void StudioController::setLightEnabled(bool enabled) { emit reqSetLightEnabled(enabled); }
void StudioController::setLightProperty(const QString& prop, double value) { emit reqSetLightProperty(prop, value); }
void StudioController::addLightLayer(const QVariantMap& opts) { emit reqAddLightLayer(opts); }
void StudioController::setLightLayerProperty(int clipId, const QString& prop, double value) { if (clipId > 0) emit reqSetLightLayerProperty(quint32(clipId), prop, value); }
void StudioController::orbitCamera(double dYawDeg, double dPitchDeg) { emit reqOrbitCamera(dYawDeg, dPitchDeg); }
void StudioController::panCamera(double dxPx, double dyPx) { emit reqPanCamera(dxPx, dyPx); }
void StudioController::dollyCamera(double dzPx) { emit reqDollyCamera(dzPx); }
void StudioController::setLayerProperty(int clipId, const QString& prop, double value) {
    if (clipId > 0) emit reqSetLayerProperty(quint32(clipId), prop, value);
}
void StudioController::setLayerTransform(int clipId, const QString& prop, double value) {
    if (clipId > 0) emit reqSetLayerTransform(quint32(clipId), prop, value);
}
void StudioController::toggleLayerKeyframe(int clipId, const QString& prop) {
    if (clipId > 0) emit reqToggleLayerKeyframe(quint32(clipId), prop);
}
void StudioController::resetLayerProperty(int clipId, const QString& prop) {
    if (clipId > 0) emit reqResetLayerProperty(quint32(clipId), prop);
}
void StudioController::clearTransition(int a, int b) { if (a > 0 && b > 0) emit reqClearTransition(quint32(a), quint32(b)); }
void StudioController::requestTransitionThumbs(int a, int b, double dur) { if (a > 0 && b > 0) emit reqTransitionThumbs(quint32(a), quint32(b), qint64(dur)); }
void StudioController::requestFxThumbs(int id) { emit reqFxThumbs(quint32(std::max(0, id))); }

QString StudioController::projectName() const {
    return projectPath_.isEmpty() ? tr("Proyecto sin título") : QFileInfo(projectPath_).completeBaseName();
}
void StudioController::newProject() { emit reqNewProject(); }
void StudioController::createNewProject(int width, int height) {
    emit reqNewProject();
    if (width > 0 && height > 0) emit reqSetCanvas(width, height);
}
void StudioController::openRecentProject(const QString& path) {
    if (path.isEmpty()) return;
    if (!QFileInfo::exists(path)) {
        emit notice(tr("No se encontró el proyecto %1").arg(path), true);
        return;
    }
    emit reqOpenProject(path, false);
}
void StudioController::removeRecentProject(const QString& path) {
    QSettings s;
    QStringList list = s.value(QStringLiteral("projects/recent")).toStringList();
    list.removeAll(QFileInfo(path).absoluteFilePath());
    list.removeAll(path);
    s.setValue(QStringLiteral("projects/recent"), list);
    emit recentProjectsChanged();
}
void StudioController::recordRecentProject(const QString& path) {
    const QString abs = QFileInfo(path).absoluteFilePath();
    if (abs.isEmpty()) return;
    QSettings s;
    QStringList list = s.value(QStringLiteral("projects/recent")).toStringList();
    list.removeAll(abs);
    list.prepend(abs);
    while (list.size() > 16) list.removeLast();
    s.setValue(QStringLiteral("projects/recent"), list);
    emit recentProjectsChanged();
}
QVariantList StudioController::recentProjects() const {
    const QStringList list = QSettings().value(QStringLiteral("projects/recent")).toStringList();
    QVariantList out;
    out.reserve(list.size());
    for (const QString& p : list) {
        const QFileInfo fi(p);
        out << QVariantMap{
            {QStringLiteral("path"), p},
            {QStringLiteral("name"), fi.completeBaseName().isEmpty() ? fi.fileName() : fi.completeBaseName()},
            {QStringLiteral("dir"), fi.absolutePath()},
            {QStringLiteral("modifiedMs"), fi.exists() ? double(fi.lastModified().toMSecsSinceEpoch()) : 0.0},
            {QStringLiteral("exists"), fi.exists()}
        };
    }
    return out;
}
void StudioController::importMedia(const QUrl& url) {
    const QString path = urlToPath(url);
    if (!QFileInfo::exists(path)) { setError(tr("No existe el archivo %1").arg(path)); emit notice(error_, true); return; }
    AppLog::post(AppLog::Info, QStringLiteral("Medios"), QStringLiteral("Importar %1").arg(path));
    emit reqImportMedia(path);
}
void StudioController::addText() { emit reqAddText(); }
void StudioController::importSubtitles(const QString& path) { if (!path.isEmpty()) emit reqImportSubtitles(path); }
void StudioController::exportSubtitles(const QString& path) { if (!path.isEmpty()) emit reqExportSubtitles(path); }
void StudioController::setTextStyle(int id, const QVariantMap& m) { if (id > 0) emit reqSetTextStyle(quint32(id), m); }
void StudioController::setFitMode(int id, int mode) { if (id > 0) emit reqSetFitMode(quint32(id), mode); }
void StudioController::setClipAnimation(int id, const QVariantMap& m) { if (id > 0) emit reqSetClipAnimation(quint32(id), m); }
void StudioController::setKeyInterp(int id, int fx, const QString& prop, int mode, bool all) {
    if (id > 0) emit reqSetKeyInterp(quint32(id), fx, prop, mode, all ? -1 : position_);
}
void StudioController::moveKeyframes(int id, double from, double to) { if (id > 0) emit reqMoveKeyframes(quint32(id), qint64(from), qint64(to)); }
QStringList StudioController::fontFamilies() const { return QFontDatabase::families(); }
void StudioController::precompose(const QVariantList& ids, const QString& name) { if (!ids.isEmpty()) emit reqPrecompose(ids, name); }
void StudioController::openComp(int src) { if (src > 0) emit reqOpenComp(quint32(src)); }
void StudioController::closeComp(int levels) { emit reqCloseComp(std::max(1, levels)); }
void StudioController::setBehaviors(int id, const QVariantList& list) { if (id > 0) emit reqSetBehaviors(quint32(id), list); }
QVariantList StudioController::behaviorTypes() const {
    QVariantList out;
    for (const auto& t : dcore::behaviorTypes())
        out << QVariantMap{{"id", QString::fromLatin1(t.id)}, {"name", QString::fromUtf8(t.name)}, {"hint", QString::fromUtf8(t.hint)},
                           {"target", QString::fromLatin1(t.defaultTarget)}, {"speed", t.defaultSpeed}};
    return out;
}
void StudioController::addTitle(const QVariantMap& opts) { emit reqAddTitle(opts); }
void StudioController::addCamera(const QVariantMap& opts) { emit reqAddCamera(opts); }
void StudioController::setKeyAt(int id, int fx, const QString& prop, double at, double value, int mode) {
    if (id > 0) emit reqSetKeyAt(quint32(id), fx, prop, qint64(at), value, mode);
}
void StudioController::stagger(const QVariantList& ids, double stepUs) { if (ids.size() > 1) emit reqStagger(ids, qint64(stepUs)); }
void StudioController::motionTool(const QString& op, const QVariantMap& args) { emit reqMotionTool(op, args); }
void StudioController::addShape(const QVariantMap& opts) { emit reqAddShape(opts); }
void StudioController::addShaderElement(const QString& preset, const QVariantMap& opts) { emit reqAddShaderElement(preset, opts); }
void StudioController::addModel3D(const QString& source, const QVariantMap& opts) { emit reqAddModel3D(source, opts); }
void StudioController::setModel3DStyle(int clipId, const QVariantMap& changes) { if (clipId > 0) emit reqSetModel3DStyle(quint32(clipId), changes); }
void StudioController::addText3D(const QString& text, const QVariantMap& opts) { emit reqAddText3D(text, opts); }
void StudioController::extrudeClipTo3D(int clipId, double depth) { if (clipId > 0) emit reqExtrudeClipTo3D(quint32(clipId), depth); }
void StudioController::addSolid(const QString& colorHex, double durationSec) { emit reqAddSolid(colorHex, qint64(std::max(0.2, durationSec) * 1e6)); }
void StudioController::setSolidColor(int clipId, const QString& colorHex) { if (clipId > 0) emit reqSetSolidColor(quint32(clipId), colorHex); }
void StudioController::addNullLayer(double durationSec) { emit reqAddNullLayer(qint64(std::max(0.2, durationSec) * 1e6)); }
void StudioController::addAdjustmentLayer(double durationSec) { emit reqAddAdjustmentLayer(qint64(std::max(0.2, durationSec) * 1e6)); }
void StudioController::freezeFrame(int clipId, double durationSec) { emit reqFreezeFrame(quint32(std::max(0, clipId)), qint64(std::max(0.2, durationSec) * 1e6)); }
void StudioController::reverseClip(int clipId) { if (clipId > 0) emit reqReverseClip(quint32(clipId)); }
void StudioController::detachAudio(int clipId) { if (clipId > 0) emit reqDetachAudio(quint32(clipId)); }
void StudioController::setSpeedRamp(int clipId, const QVariantList& keys) { if (clipId > 0) emit reqSetSpeedRamp(quint32(clipId), keys); }
void StudioController::packageProject(const QString& destDir) { if (!destDir.isEmpty()) emit reqPackageProject(destDir); }
void StudioController::setShapeStyle(int id, const QVariantMap& m) { if (id > 0) emit reqSetShapeStyle(quint32(id), m); }
void StudioController::addMask(int clipId) { if (clipId > 0) emit reqAddMask(quint32(clipId)); }
void StudioController::addMaskPath(int clipId, const QVariantList& path) { if (clipId > 0) emit reqAddMaskPath(quint32(clipId), path); }
void StudioController::setMask(int clipId, int index, const QVariantMap& changes) { if (clipId > 0) emit reqSetMask(quint32(clipId), index, changes); }
void StudioController::removeMask(int clipId, int index) { if (clipId > 0) emit reqRemoveMask(quint32(clipId), index); }
void StudioController::editMaskPoint(int clipId, int maskIndex, int point, double x, double y) { if (clipId > 0) emit reqEditMaskPoint(quint32(clipId), maskIndex, point, x, y); }
void StudioController::editMaskTangent(int clipId, int maskIndex, int point, bool inTangent, double x, double y, bool symmetric) { if (clipId > 0) emit reqEditMaskTangent(quint32(clipId), maskIndex, point, inTangent, x, y, symmetric); }
void StudioController::addMaskPoint(int clipId, int maskIndex, double x, double y) { if (clipId > 0) emit reqAddMaskPoint(quint32(clipId), maskIndex, x, y); }
void StudioController::removeMaskPoint(int clipId, int maskIndex, int point) { if (clipId > 0) emit reqRemoveMaskPoint(quint32(clipId), maskIndex, point); }
void StudioController::editShapePoint(int clipId, int point, double x, double y) { if (clipId > 0) emit reqEditShapePoint(quint32(clipId), point, x, y); }
void StudioController::editShapeTangent(int clipId, int point, bool inTangent, double x, double y, bool symmetric) { if (clipId > 0) emit reqEditShapeTangent(quint32(clipId), point, inTangent, x, y, symmetric); }
void StudioController::addShapePoint(int clipId, double x, double y) { if (clipId > 0) emit reqAddShapePoint(quint32(clipId), x, y); }
void StudioController::removeShapePoint(int clipId, int point) { if (clipId > 0) emit reqRemoveShapePoint(quint32(clipId), point); }
void StudioController::editTextPathPoint(int clipId, int point, double x, double y) { if (clipId > 0) emit reqEditTextPathPoint(quint32(clipId), point, x, y); }
void StudioController::editTextPathTangent(int clipId, int point, bool inTangent, double x, double y, bool symmetric) { if (clipId > 0) emit reqEditTextPathTangent(quint32(clipId), point, inTangent, x, y, symmetric); }
void StudioController::addTextPathPoint(int clipId, double x, double y) { if (clipId > 0) emit reqAddTextPathPoint(quint32(clipId), x, y); }
void StudioController::removeTextPathPoint(int clipId, int point) { if (clipId > 0) emit reqRemoveTextPathPoint(quint32(clipId), point); }
void StudioController::activateComp(const QVariantList& path) { emit reqActivateComp(path); }
void StudioController::setParentClip(int id, int parent) { if (id > 0) emit reqSetParentClip(quint32(id), quint32(std::max(0, parent))); }
void StudioController::setMotionBlur(int id, bool on) { if (id > 0) emit reqSetMotionBlur(quint32(id), on); }
void StudioController::setClipMuted(int id, bool m) { if (id > 0) emit reqSetClipMuted(quint32(id), m); }
void StudioController::copyClips(const QVariantList& ids) { if (!ids.isEmpty()) emit reqCopyClips(ids); }
void StudioController::pasteClips() { emit reqPasteClips(); }
void StudioController::pasteAttributes(int id) { if (id > 0) emit reqPasteAttributes(quint32(id)); }
void StudioController::resetTransform(int id) { if (id > 0) emit reqResetTransform(quint32(id)); }
void StudioController::addSourceAsLayer(int s) { if (s > 0) emit reqAddSourceAsLayer(quint32(s)); }
void StudioController::renameMedia(int s, const QString& n) { if (s > 0) emit reqRenameMedia(quint32(s), n); }
void StudioController::keepRanges(int id, const QVariantList& r) { if (id > 0) emit reqKeepRanges(quint32(id), r); }
void StudioController::removeSilences(int id, double ms, double pad) { if (id > 0) emit reqRemoveSilences(quint32(id), ms, pad); }
void StudioController::removeMedia(int s) { if (s > 0) emit reqRemoveMedia(quint32(s)); }
void StudioController::deleteMediaFile(int s) { if (s > 0) emit reqDeleteMediaFile(quint32(s)); }
void StudioController::setBlendMode(int id, int mode) { if (id > 0) emit reqSetBlendMode(quint32(id), mode); }
void StudioController::setTrackMatte(int id, int mode, int matte) { if (id > 0) emit reqSetTrackMatte(quint32(id), mode, quint32(std::max(0, matte))); }
int StudioController::requestFence() { const int n = ++fenceSeq_; emit reqFence(n); return n; }
int StudioController::requestFrames(const QVariantList& timesUs) { const int n = ++fenceSeq_; emit reqGrabFrames(n, timesUs); return n; }
QString StudioController::checkExpression(const QString& code) const { return dcore::studio::checkExpression(code); }
void StudioController::editKey(int id, const QString& prop, double from, double to, double value, bool remove) { if (id > 0) emit reqEditKey(quint32(id), prop, qint64(from), qint64(to), value, remove); }
void StudioController::setKeyInterpAt(int id, const QString& prop, int mode, double at) { if (id > 0) emit reqSetKeyInterp(quint32(id), -1, prop, mode, qint64(at)); }
void StudioController::setLayerMode(bool on) { emit reqLayerMode(on); }
void StudioController::setShowLayerControls(bool on) {
    if (showLayerControls_ == on) return;
    showLayerControls_ = on;
    emit viewerControlsChanged();
}
void StudioController::setShowTransparencyGrid(bool on) {
    if (showTransparencyGrid_ == on) return;
    showTransparencyGrid_ = on;
    emit viewerControlsChanged();
}
void StudioController::splitTracksToLayers() { emit reqSplitTracksToLayers(); }
void StudioController::moveLayer(int from, int to) { emit reqMoveLayer(from, to); }
void StudioController::setSolo(const QVariantList& ids) { emit reqSolo(ids); }
// optimistas: el valor se ve al instante; el worker confirma con timelineMetaChanged
void StudioController::setWorkArea(double s, double e) {
    double ns = 0.0;
    double ne = 0.0;
    if (e > 0.0) {
        // Una sola regla (work_area.h): el lienzo, el panel y el motor
        // comparten el mínimo (un fotograma DEL PROYECTO) y el acotado a la
        // composición. Si el rango es inválido (más corto que un fotograma),
        // no se toca nada.
        WorkRange r;
        if (!applyWorkRange(s, e, double(duration_), fps_, r)) return;
        ns = r.startUs;
        ne = r.endUs;
    }
    meta_["workStart"] = ns;
    meta_["workEnd"] = ne;
    emit timelineMetaChanged();
    emit reqWorkArea(qint64(ns), qint64(ne));
}

// El estado de edición de texto: lo pone la interfaz (que sabe qué objeto
// tiene el foco dentro de la ventana) y lo consultan los atajos de la línea
// de tiempo.
void StudioController::setTextEditing(bool on) {
    if (textEditing_ == on) return;
    textEditing_ = on;
    emit textEditingChanged();
}

bool StudioController::isTextEditingObject(QObject* obj) const {
    // La función libre de text_editing.h (no esta misma: se llamaría a sí
    // misma).
    return ::dcore::studio::isTextEditingObject(obj);
}
void StudioController::setMarkers(const QVariantList& m) {
    QVariantList sorted = m;
    std::sort(sorted.begin(), sorted.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value("t").toDouble() < b.toMap().value("t").toDouble(); });
    meta_["markers"] = sorted;
    emit timelineMetaChanged();
    emit reqMarkers(sorted);
}
void StudioController::setScopesEnabled(bool on) { emit reqScopesEnabled(on); }
int StudioController::requestScopes() { const int n = ++fenceSeq_; emit reqScopes(n); return n; }
void StudioController::setCurvePoints(int clipId, int fxIndex, int channel, const QVariantList& points) { emit reqCurvePoints(quint32(clipId), fxIndex, channel, points); }
void StudioController::loadLut(int clipId, int fxIndex, const QUrl& file) { emit reqLoadLut(quint32(clipId), fxIndex, file.isLocalFile() ? file.toLocalFile() : file.toString()); }
void StudioController::ensureColorGrade(int clipId) { emit reqEnsureColorGrade(quint32(clipId)); }
void StudioController::setClipAudioFlags(int clipId, bool reverb, bool gate) { if (clipId > 0) emit reqSetClipAudioFlags(quint32(clipId), reverb, gate); }
void StudioController::setClipSidechain(int clipId, int duckRole, int sourceClipId) { if (clipId > 0) emit reqSetClipSidechain(quint32(clipId), duckRole, quint32(std::max(0, sourceClipId))); }
int StudioController::requestFrame() { const int n = ++fenceSeq_; emit reqGrabFrame(n); return n; }
void StudioController::openProject(const QUrl& url) { emit reqOpenProject(urlToPath(url), false); }
void StudioController::openRecovered(const QString& path) { emit reqOpenProject(path, true); }
bool StudioController::saveProject() {
    if (projectPath_.isEmpty()) return false;
    emit reqSaveProject(projectPath_);
    return true;
}
void StudioController::saveProjectAs(const QUrl& url) {
    QString p = urlToPath(url);
    if (!p.endsWith(QLatin1String(".dcproj"), Qt::CaseInsensitive)) p += QStringLiteral(".dcproj");
    emit reqSaveProject(p);
}
// Las curvas del motor, expuestas a QML. La interfaz las usa para las
// miniaturas y las gráficas: al ser la MISMA función que la del motor, no
// pueden divergir (antes estaban copiadas en QML).
double StudioController::easeCurve(int mode, double f, double outInf, double inInf) const {
    if (static_cast<dcore::Interp>(mode) == dcore::Interp::Bezier)
        return dcore::bezierEase(float(f), float(outInf), float(inInf));
    return dcore::easeCurve(static_cast<dcore::Interp>(mode), float(f));
}

double StudioController::evalCurve(const QVariantList& points, double x) const {
    std::vector<std::pair<float, float>> pts;
    pts.reserve(size_t(points.size()));
    for (const QVariant& v : points) {
        const QVariantList pair = v.toList();
        if (pair.size() < 2) continue;
        pts.emplace_back(float(pair[0].toDouble()), float(pair[1].toDouble()));
    }
    return dcore::evalCurve(pts, float(x));
}

void StudioController::setCanvas(int w, int h) { emit reqSetCanvas(w, h); }
void StudioController::setFloatWorkspace(bool on) {
    if (floatWorkspace_ == on) return;
    floatWorkspace_ = on;
    emit floatWorkspaceChanged();
    emit reqSetComposition(QVariantMap{{"floatWorkspace", on}});
}
void StudioController::setDucking(bool on, double amount) {
    const double amt = std::clamp(amount, 0.0, 1.0);
    if (ducking_ == on && std::abs(duckingAmount_ - amt) < 1e-6) return;
    ducking_ = on;
    duckingAmount_ = amt;
    emit duckingChanged();
    emit reqSetDucking(ducking_, duckingAmount_);
}
void StudioController::setActiveTrackTarget(int idx) {
    const int target = std::max(0, idx);
    if (activeTrackTarget_ != target) { activeTrackTarget_ = target; emit activeTrackTargetChanged(); }
}
void StudioController::setComposition(const QVariantMap& m) { emit reqSetComposition(m); }

// La exportación va en segundo plano (fase A2): si ya hay una en marcha, el
// motor la ENCOLA (se hace en cuanto la anterior termine ✓). La interfaz no
// cambia: el diálogo sigue mostrando el progreso del trabajo en curso ✓.
void StudioController::startExport(const QVariantMap& s) { emit reqStartExport(s); }

void StudioController::startLottieExport(const QString& path) { emit reqStartLottieExport(path); }

void StudioController::startLottieImport(const QString& path) { emit reqStartLottieImport(path); }
void StudioController::startFcpxmlExport(const QString& path) { emit reqStartFcpxmlExport(path); }

QVariantMap StudioController::animationPose(quint32 clipId, const QString& style, double phase,
                                            int mode, double cycleSec, double amt) {
    // El motor vive en otro hilo y no espera a la interfaz: se le puede
    // pedir de forma síncrona sin riesgo de interbloqueo.
    QVariantMap out;
    auto* W = worker_;
    if (!W) return out;
    const bool ok = QMetaObject::invokeMethod(W, "animationPose", Qt::BlockingQueuedConnection,
                                              Q_RETURN_ARG(QVariantMap, out),
                                              Q_ARG(quint32, clipId), Q_ARG(QString, style),
                                              Q_ARG(double, phase), Q_ARG(int, mode),
                                              Q_ARG(double, cycleSec), Q_ARG(double, amt));
    return ok ? out : QVariantMap{};
}

void StudioController::lottieImported(bool ok, const QString& path, const QString& message,
                                     int layers, const QStringList& warnings) {
    if (ok) {
        notice(message, false);
        for (const QString& w : warnings) notice(w, true);
    } else {
        notice(message, true);
    }
    emit lottieDone(ok, path, message, layers, warnings);
}

void StudioController::lottieExported(bool ok, const QString& path, const QString& message,
                                      int layers, const QStringList& warnings) {
    if (ok) {
        notice(message, false);
        for (const QString& w : warnings) notice(w, true);
    } else {
        notice(message, true);
    }
    emit lottieDone(ok, path, message, layers, warnings);
}
void StudioController::fcpxmlExported(bool ok, const QString& path, const QString& message,
                                      int clips, const QStringList& warnings) {
    if (ok) {
        notice(message, false);
        for (const QString& w : warnings) notice(w, true);
    } else {
        notice(message, true);
    }
    emit fcpxmlDone(ok, path, message, clips, warnings);
}
void StudioController::cancelExport() { emit reqCancelExport(); }

void StudioController::selectClip(int clipId) { if (clipId >= 0) emit reqSelectClip(clipId); }

double StudioController::exportBitrate(int w, int h, double fps, bool hevc, int quality, const QString& format) const {
    desktop::ExportSettings s;
    s.width = uint32_t(std::max(16, w)); s.height = uint32_t(std::max(16, h));
    s.fps = fps; s.hevc = hevc; s.quality = quality;
    s.format = format.toStdString();
    return double(desktop::exportBitrate(s));
}

QString StudioController::exportMp3Encoder() const {
    return QString::fromStdString(desktop::mp3EncoderName());
}

QString StudioController::defaultExportFolder() const {
    // La carpeta de exportación es una PREFERENCIA: si la persona la cambió,
    // se respeta; si no, va a Películas/Deathcore Studio.
    const QString saved = QSettings().value(QStringLiteral("export/folder")).toString();
    if (!saved.isEmpty()) return saved;
    QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (dir.isEmpty()) dir = QDir::homePath();
    return dir + QStringLiteral("/Deathcore Studio");
}

// ── preferencias (QSettings) ────────────────────────────────────────────
// Los ajustes de la persona, no del proyecto: viven en QSettings (plataforma)
// y se leen en cada uso, así que no hace falta reiniciar salvo el idioma.

QString StudioController::language() const {
    return QSettings().value(QStringLiteral("ui/language"), QStringLiteral("system")).toString();
}

void StudioController::setLanguage(const QString& lang) {
    const QString v = lang.isEmpty() ? QStringLiteral("system") : lang;
    if (v != language()) {
        QSettings().setValue(QStringLiteral("ui/language"), v);
        emit preferencesChanged();
        emit notice(tr("Idioma: %1. Se aplica al reiniciar la app.").arg(v), false);
    }
}

QString StudioController::exportFolder() const { return defaultExportFolder(); }

void StudioController::setExportFolder(const QString& dir) {
    if (dir.isEmpty() || dir == exportFolder()) return;
    QSettings().setValue(QStringLiteral("export/folder"), dir);
    emit preferencesChanged();
}

int StudioController::exportQuality() const {
    return std::clamp(QSettings().value(QStringLiteral("export/quality"), 1).toInt(), 0, 2);
}

void StudioController::setExportQuality(int q) {
    const int v = std::clamp(q, 0, 2);
    if (v == exportQuality()) return;
    QSettings().setValue(QStringLiteral("export/quality"), v);
    emit preferencesChanged();
}

QString StudioController::preferredGpu() const {
    return QSettings().value(QStringLiteral("engine/gpu")).toString();
}

void StudioController::setPreferredGpu(const QString& name) {
    if (name == preferredGpu()) return;
    QSettings().setValue(QStringLiteral("engine/gpu"), name);
    emit preferencesChanged();
    emit notice(name.isEmpty() ? tr("GPU automática: se aplica al volver a abrir Deathcore Studio.")
                               : tr("GPU «%1»: se aplica al volver a abrir Deathcore Studio.").arg(name), false);
}

void StudioController::setProxyMode(int mode) {
    emit reqSetProxyMode(std::clamp(mode, 0, 2));
}

bool StudioController::exportLoudness() const {
    return QSettings().value(QStringLiteral("export/loudness"), false).toBool();
}

void StudioController::setExportLoudness(bool on) {
    if (on == exportLoudness()) return;
    QSettings().setValue(QStringLiteral("export/loudness"), on);
    emit preferencesChanged();
}

double StudioController::loudnessTarget() const {
    const double v = QSettings().value(QStringLiteral("export/loudnessTarget"), -14.0).toDouble();
    return std::clamp(v, -40.0, -6.0);
}

void StudioController::setLoudnessTarget(double lufs) {
    const double v = std::clamp(lufs, -40.0, -6.0);
    if (std::fabs(v - loudnessTarget()) < 1e-6) return;
    QSettings().setValue(QStringLiteral("export/loudnessTarget"), v);
    emit preferencesChanged();
}

// La bienvenida se muestra solo la primera vez (se recuerda en QSettings).
bool StudioController::firstRun() const {
    if (testMode_) return false;   // en las pruebas no sale la bienvenida
    return !QSettings().value(QStringLiteral("ui/seenWelcome"), false).toBool();
}

void StudioController::markWelcomeSeen() {
    if (QSettings().value(QStringLiteral("ui/seenWelcome"), false).toBool()) return;
    QSettings().setValue(QStringLiteral("ui/seenWelcome"), true);
    emit firstRunChanged();
}

bool StudioController::floatWorkspaceDefault() const {
    return QSettings().value(QStringLiteral("project/floatWorkspace"), false).toBool();
}

void StudioController::setFloatWorkspaceDefault(bool on) {
    if (on == floatWorkspaceDefault()) return;
    QSettings().setValue(QStringLiteral("project/floatWorkspace"), on);
    emit preferencesChanged();
}

bool StudioController::fileExists(const QString& path) const { return QFileInfo::exists(path); }

void StudioController::revealInFinder(const QString& path) const {
#if defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), path});
#elif defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

QVariantMap StudioController::findClip(int clipId) const {
    for (const QVariant& tv : tracks_) {
        const QVariantMap t = tv.toMap();
        for (const QVariant& cv : t.value("clips").toList()) {
            const QVariantMap c = cv.toMap();
            if (c.value("id").toInt() == clipId) return QVariantMap{{"clip", c}, {"track", t}};
        }
    }
    return {};
}

QString StudioController::timecode(double us) const {
    const double fps = fps_ > 0 ? fps_ : 30;
    const qint64 totalFrames = qint64(std::floor(us / 1e6 * fps + 1e-6));
    const int nominal = std::max(1, int(std::lround(fps)));
    const qint64 secs = totalFrames / nominal;
    return QStringLiteral("%1:%2:%3:%4")
        .arg(secs / 3600, 2, 10, QLatin1Char('0')).arg((secs / 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(secs % 60, 2, 10, QLatin1Char('0')).arg(totalFrames % nominal, 2, 10, QLatin1Char('0'));
}

void StudioController::setError(const QString& e) { if (e != error_) { error_ = e; emit errorChanged(); } }

QString StudioController::captureWindow(const QString& path) {
    // La ventana principal: la QQuickWindow visible más grande (los diálogos
    // y la ventana del registro también son ventanas de nivel superior).
    QQuickWindow* win = nullptr;
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        auto* q = qobject_cast<QQuickWindow*>(w);
        if (!q || !q->isVisible()) continue;
        if (!win || q->width() * q->height() > win->width() * win->height()) win = q;
    }
    if (!win) { emit notice(tr("No hay ventana que capturar."), true); return {}; }
    QString out = path;
    if (out.isEmpty()) {
        QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (dir.isEmpty()) dir = QDir::homePath();
        dir = QDir(dir).filePath(QStringLiteral("Deathcore Studio"));
        if (!QDir().mkpath(dir)) { emit notice(tr("No se pudo crear la carpeta %1.").arg(dir), true); return {}; }
        out = QDir(dir).filePath(QStringLiteral("captura-%1.png")
                                     .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    }
    if (!win->grabWindow().save(out)) {
        emit notice(tr("No se pudo guardar la captura en %1.").arg(out), true);
        return {};
    }
    AppLog::post(AppLog::Info, QStringLiteral("Captura"), out);
    emit notice(tr("Captura guardada en %1").arg(QDir::toNativeSeparators(out)), false);
    return out;
}

} // namespace dcore::studio
