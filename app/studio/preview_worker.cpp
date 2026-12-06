#include "preview_worker.h"
#include <QJsonDocument>
#include <QJsonObject>
#include "../../platform/desktop/gpu_transfer.h"
#include "app_log.h"
#include <QBuffer>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include "../../core/interchange/lottie.h"
#include "../../core/interchange/lottie_import.h"
#include "../../core/interchange/fcpxml.h"
#include "live_audio.h"
#include "media_strips.h"
#include "proxy_manager.h"
#include "text_render.h"
#include "model3d_render.h"
#include "expressions.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include "../../core/resilience/project_io.h"
#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <set>
#include <tuple>

namespace dcore::studio {

using namespace dcore::desktop;

static constexpr TimeUs kStillDuration = 8'000'000;   // duración de una imagen al entrar al proyecto

static void logAt(AppLog::Level lv, const char* cat, const QString& text) { AppLog::post(lv, QString::fromUtf8(cat), text); }
// Piezas internas del dibujo (máscaras, mates): no son efectos para el usuario.
static bool internalEffect(const std::string& n) {
    return n == "mask_composite" || n == "matte_composite" || n == "mask_refine" || n == "dof_bokeh";
}
static QString secs(qint64 us) { return QString::number(double(us) / 1e6, 'f', 2) + QStringLiteral(" s"); }
static QString mb(size_t b) {
    return b >= size_t(1) << 30 ? QString::number(double(b) / double(size_t(1) << 30), 'f', 1) + QStringLiteral(" GB")
                                : QString::number(double(b) / double(1 << 20), 'f', 0) + QStringLiteral(" MB");
}

// Nombre visible de las transiciones del motor (los mismos que Theme.qml).
static QString transitionName(int type) {
    static const QHash<int, QString> names{
        {1, "Fundido"}, {118, "Destello"}, {128, "Desenfoque"}, {102, "Deslizar"}, {113, "Empujar"}, {114, "Caída"},
        {103, "Barrido"}, {110, "Barrido diagonal"}, {111, "Empuje de color"}, {104, "Zoom"}, {109, "Zoom cruzado"},
        {122, "Vértigo"}, {116, "Latigazo"}, {115, "Giro"}, {125, "Enrollar"}, {105, "Glitch"}, {126, "Neón"},
        {107, "Quemado"}, {108, "Píxeles"}, {123, "Mosaico"}, {127, "Estallido"}, {106, "Iris"}, {121, "Corazón"},
        {124, "Estrella"}, {112, "Molinete"}, {117, "Pasar página"}, {119, "Telón"}, {129, "Cortina ondulada"},
        {120, "Caleidoscopio"}, {130, "Rombo"}, {139, "Caja"}, {138, "Apertura"}, {131, "Persiana horizontal"},
        {132, "Persiana vertical"}, {133, "Damero"}, {134, "Espiral"}, {135, "Reloj"}, {136, "Rayas"},
        {137, "Ladrillos"}, {140, "Zigzag"}, {141, "Ruido"}};
    return names.value(type, QStringLiteral("tipo %1").arg(type));
}

// Propiedad del clip como la ve el usuario en el inspector: nombre y unidades.
static QString propLabel(const QString& prop) {
    static const QHash<QString, QString> names{
        {"pos_x", "Posición X"}, {"pos_y", "Posición Y"}, {"scale", "Escala"}, {"scale_x", "Escala X"},
        {"scale_y", "Escala Y"}, {"rotation", "Rotación"}, {"opacity", "Opacidad"}};
    return names.value(prop, prop);
}
static QString propValue(const QString& prop, double v, uint32_t w, uint32_t h) {
    if (prop == "pos_x") return QString::number(v * w / 2, 'f', 0) + QStringLiteral(" px");
    if (prop == "pos_y") return QString::number(v * h / 2, 'f', 0) + QStringLiteral(" px");
    if (prop.startsWith("scale") || prop == "opacity") return QString::number(v * 100, 'f', 1) + QStringLiteral(" %");
    if (prop == "rotation") return QString::number(v * 180 / M_PI, 'f', 1) + QStringLiteral(" °");
    return QString::number(v, 'g', 4);
}

// «nombre del medio» (clip N), tal como existe AHORA en el proyecto.
QString PreviewWorker::clipLabel(quint32 clipId) const {
    if (!session_ || !clipId) return QStringLiteral("clip %1").arg(clipId);
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return QStringLiteral("clip %1").arg(clipId);
    auto src = sources_.find(c->sourceId);
    return src != sources_.end() ? QStringLiteral("«%1» (clip %2)").arg(src->second.name).arg(clipId)
                                 : QStringLiteral("clip %1").arg(clipId);
}

// Las ediciones sueltas se anotan al momento; dentro de un gesto solo se
// recuerda la última y se anota una vez al confirmar o cancelar.
void PreviewWorker::logEdit(const QString& what) {
    if (inGesture_) { ++gestureSteps_; gestureWhat_ = what; return; }
    logAt(AppLog::Info, "Edición", what);
}

PreviewWorker::PreviewWorker(QString assetsDir, uint32_t w, uint32_t h)
    : assets_(std::move(assetsDir)), w_(w), h_(h) {
    const double a = double(w) / double(std::max<uint32_t>(1, h));   // composición: misma proporción, lado corto 1080
    if (a >= 1) { compH_ = 1080; compW_ = std::max(16, int(std::lround(1080 * a / 2)) * 2); }
    else { compW_ = 1080; compH_ = std::max(16, int(std::lround(1080 / a / 2)) * 2); }
    // La descarga de los modelos de voz ✓ (con su progreso ✓).
    voskDownload_ = new VoskDownloader(this);
    connect(voskDownload_, &VoskDownloader::progress, this, [](const QString& what, qint64 done, qint64 total) {
        if (total > 0)
            AppLog::post(AppLog::Info, QStringLiteral("Voz"), QStringLiteral("%1: %2%").arg(what)
                            .arg(double(done) / double(total) * 100.0, 0, 'f', 0));
        else
            AppLog::post(AppLog::Info, QStringLiteral("Voz"), what);
    });
    // El aviso de fin de un trabajo de exportación lo manda el hilo de la
    // cola; el motor lo recoge en su hilo (señal en cola ✓).
    connect(this, &PreviewWorker::exportJobDone, this, &PreviewWorker::onExportJobDone);
    connect(voskDownload_, &VoskDownloader::finished, this, [this](bool ok, const QString& message) {
        AppLog::post(ok ? AppLog::Info : AppLog::Warning, QStringLiteral("Voz"), message);
        emit notice(message, !ok);
    });
}

PreviewWorker::~PreviewWorker() { stop(); }

// ── arranque y cierre ─────────────────────────────────────────────────
void PreviewWorker::start(const QString& initialVideo, const QStringList& initialEffects, bool loadDemo) {
    setExpressionCanvas(compW_, compH_);
    ctx_ = std::make_unique<VulkanContext>();
    // Las capas de validación se pueden activar con DCORE_VALIDATION=1 (para
    // depurar: avisan de los errores de Vulkan que si no son invisibles).
    // El espacio de trabajo con margen se puede activar con la variable de
    // entorno (para probarlo sin tocar el proyecto).
    if (std::getenv("DCORE_FLOAT_WORKSPACE") != nullptr) floatWorkspace_ = true;
    // La GPU elegida en Preferencias (equipos con dos tarjetas). Se lee al
    // arrancar: cambiarla exige reiniciar (el dispositivo Vulkan es de toda
    // la sesión).
    ctx_->setPreferredGpu(QSettings().value(QStringLiteral("engine/gpu")).toString().toStdString());
    if (!ctx_->init(qEnvironmentVariableIsSet("DCORE_VALIDATION"))) {
        ctx_.reset();
        logAt(AppLog::Error, "Motor", QStringLiteral("Vulkan no arrancó en esta GPU."));
        emit engineFailed(tr("No se pudo iniciar Vulkan en esta GPU."));
        return;
    }
    renderer_ = std::make_unique<DesktopRenderer>();
    if (!renderer_->init(*ctx_, assets_.toStdString(), w_, h_)) {
        renderer_.reset();
        emit engineFailed(tr("No se pudo iniciar el motor de dibujo (¿faltan los shaders en %1?).").arg(assets_));
        return;
    }
    mainSession_ = makeSession();
    session_ = mainSession_.get();
    // Precomposiciones: el dibujo pide sus fotogramas al hilo del motor.
    renderer_->setNested([this](SourceId s) { return comps_.count(s) > 0; },
                         [this](SourceId s, TimeUs t, uint32_t w, uint32_t h, SourceFrame* f) { return renderComp(s, t, w, h, f, 0); });

    QStringList names;
    for (auto& n : EffectRegistry::names()) if (!internalEffect(n)) names << QString::fromStdString(n);
    logAt(AppLog::Info, "Motor", QStringLiteral("Motor listo: vista previa %1×%2, %3 efectos en el catálogo, shaders en %4")
        .arg(w_).arg(h_).arg(names.size()).arg(assets_));
    {
        const PipelineStats ps = renderer_->pipelineStats();
        logAt(AppLog::Info, "Video", QStringLiteral("Tubería de decodificación: %1 hilos de precarga, caché de fotogramas de %2, "
                                                   "hasta 4 lectores por archivo").arg(ps.threads).arg(mb(ps.budget)));
    }
    emit engineReady(tr("Vulkan · %1×%2 de vista previa").arg(w_).arg(h_), names);
    // La GPU con la que se dibuja: lo muestra el panel de preferencias.
    if (renderer_) {
        QStringList gpus;
        for (const std::string& g : ctx_->availableGpus()) gpus << QString::fromStdString(g);
        emit gpuInfo(QString::fromStdString(renderer_->gpuName()), gpus);
    }
    applyBackground();
    emit canvasChanged(compW_, compH_, int(w_), int(h_));
    emit compositionChanged(compositionInfo());

    // Arranque: en uso normal empieza como proyecto vacío (lienzo limpio).
    // Solo carga la escena de demostración o medios iniciales si se piden (--video, --effect o pruebas).
    auto tl = std::make_unique<Timeline>();
    const TrackId main = tl->addVideoTrack(TrackType::Main);
    QString why;
    const SourceId vid = initialVideo.isEmpty() ? 0 : registerVideo(initialVideo, &why);
    if (!why.isEmpty()) emit notice(why, true);
    if (loadDemo || vid || !initialEffects.isEmpty()) {
        auto bg = std::make_unique<Clip>();
        TimeUs dur = kStillDuration;
        if (vid) {
            dur = sources_[vid].durationUs;
            bg->sourceType = SourceType::Video; bg->sourceId = vid;
            bg->timeMap.setConstant(1.0);
        } else {
            const auto card = makeTestCard(w_, h_);
            const SourceId cardId = renderer_->addImage(card.data(), w_, h_);
            sources_[cardId] = {tr("Carta de ajuste"), "image", 0, tr("Generada · %1×%2").arg(w_).arg(h_), QStringLiteral("generated:testcard")};
            bg->sourceType = SourceType::Image; bg->sourceId = cardId;
        }
        bg->start = 0; bg->duration = dur;
        for (const QString& name : initialEffects) {
            auto fx = EffectRegistry::create(name.toStdString(), *ctx_);
            if (fx && fx->isValid()) bg->fxChain.push_back(std::move(fx));
            else emit notice(tr("Efecto desconocido: %1").arg(name), true);
        }
        tl->addClip(main, std::move(bg));

        const auto badge = makeOverlayBadge(640, 360);
        const SourceId badgeId = renderer_->addImage(badge.data(), 640, 360);
        sources_[badgeId] = {tr("Insignia"), "image", 0, tr("Generada · 640×360 · transparencia"), QStringLiteral("generated:badge")};
        const TrackId layer = tl->addSecondaryTrack();
        auto ov = std::make_unique<Clip>();
        ov->sourceType = SourceType::Image; ov->sourceId = badgeId;
        ov->start = 0; ov->duration = dur;
        const TimeUs fade = std::min<TimeUs>(600'000, dur / 4);
        ov->sx.setKey(0, 0.30f); ov->sy.setKey(0, 0.30f);
        ov->px.setKey(0, -0.60f, Interp::EaseInOut); ov->px.setKey(dur / 2, 0.60f, Interp::EaseInOut); ov->px.setKey(dur, -0.60f);
        ov->py.setKey(0, 0.55f);
        ov->rot.setKey(0, -0.12f, Interp::EaseInOut); ov->rot.setKey(dur / 2, 0.12f, Interp::EaseInOut); ov->rot.setKey(dur, -0.12f);
        ov->opacity.setKey(0, 0.0f); ov->opacity.setKey(fade, 1.0f); ov->opacity.setKey(dur - fade, 1.0f); ov->opacity.setKey(dur, 0.0f);
        tl->addClip(layer, std::move(ov));
        session_->reset(std::move(tl));

        logAt(AppLog::Info, "Proyecto", QStringLiteral("Proyecto inicial: %1 + insignia animada, %2")
            .arg(vid ? sources_[vid].name : QStringLiteral("carta de ajuste"), secs(dur)));
    } else {
        tl->addSecondaryTrack();
        session_->reset(std::move(tl));
        logAt(AppLog::Info, "Proyecto", QStringLiteral("Proyecto vacío listo (%1×%2)").arg(w_).arg(h_));
    }
    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setInterval(4);
    connect(timer_, &QTimer::timeout, this, &PreviewWorker::tick);
    timer_->start();
    audio_ = std::make_unique<LiveAudio>();
    audio_->setDucking(ducking_, float(duckingAmount_));
    // El medidor de sonoridad vive en el hilo de audio: se reenvía al hilo
    // de la interfaz para que la QML pueda leerlo.
    connect(audio_.get(), &LiveAudio::loudnessMeasured, this, &PreviewWorker::loudnessMeasured);
    audio_->startOutput();
    savedRevision_ = projectRevision();
    setupAutosave();
    // Sistema de proxies: la caché vive en los datos de la app y el modo se
    // recuerda de la última sesión. La carpeta se limpia al arrancar (tope de
    // 20 GB, primero lo más antiguo).
    ProxyManager::instance()->setCacheDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                                          + QStringLiteral("/proxies"));
    connect(ProxyManager::instance(), &ProxyManager::proxyReady, this, &PreviewWorker::onProxyReady);
    connect(ProxyManager::instance(), &ProxyManager::proxyFailed, this, [this](int, const QString& orig, const QString& err) {
        logAt(AppLog::Warning, "Medios", QStringLiteral("No se pudo generar el proxy de %1: %2")
                 .arg(QFileInfo(orig).fileName(), err));
    });
    connect(ProxyManager::instance(), &ProxyManager::statusChanged, this, [this] {
        emit proxyStatusChanged(ProxyManager::instance()->statusText());
    });
    proxyMode_ = QSettings().value(QStringLiteral("proxyMode"), 1).toInt();
    ProxyManager::instance()->setMode(proxyMode_);
    ProxyManager::instance()->enforceBudget(20LL * 1024 * 1024 * 1024);
    publish();
}

void PreviewWorker::stop() {
    if (timer_) { timer_->stop(); timer_->deleteLater(); timer_ = nullptr; }
    if (autosaveTimer_) { autosaveTimer_->stop(); autosaveTimer_->deleteLater(); autosaveTimer_ = nullptr; }
    // Cierre ordenado: ya no hace falta recuperar nada.
    if (!autosaveDir_.isEmpty()) {
        QFile::remove(autosaveDir_ + QStringLiteral("/session.lock"));
        QFile::remove(autosaveDir_ + QStringLiteral("/autosave.dcproj"));
    }
    // La exportación en marcha (o en cola): se cancela y se ESPERA al hilo
    // de la cola, para que no se quede trabajando con el motor debajo ✓.
    exportQueue_.join();
    if (exportRun_) {
        const QString path = QString::fromStdString(exportRun_->ajustes.path);
        exportRun_->cancelarTrabajo();   // cierra el codificador y borra el archivo a medias
        exportRun_.reset();
        emit exportFinished(false, path, tr("la aplicación se cerró"));
    }
    exportPendientes_.clear();
    // El seguimiento en curso: parar el análisis y esperar el hilo ✓.
    trackCancel_ = true;
    if (trackThread_.joinable()) trackThread_.join();
    if (audio_) { audio_->stopOutput(); audio_.reset(); }
    // Orden obligatorio: los estados del historial guardan efectos con
    // texturas propias → se liberan antes que el motor y que el dispositivo.
    if (mainSession_) {
        clearCompRenderers(false);
        for (auto& [id, comp] : comps_) if (comp.session) comp.session->destroy();
        comps_.clear();
        session_ = nullptr;
        mainSession_->destroy(); mainSession_.reset();
        logAt(AppLog::Info, "Motor", QStringLiteral("Motor detenido."));
    }
    previewReadback_.destroy();
    if (renderer_) { renderer_->shutdown(); renderer_.reset(); }
    if (ctx_) { ctx_->shutdown(); ctx_.reset(); }
}

SourceId PreviewWorker::registerVideo(const QString& path, QString* why) {
    std::string err;
    const SourceId id = renderer_->addVideo(path.toStdString(), &err);
    if (!id) { *why = tr("No se pudo abrir %1: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(err)); return 0; }
    const VideoInfo* vi = renderer_->videoInfo(id);
    if (!vi || vi->durationUs <= 0) { *why = tr("%1 no declara su duración.").arg(QFileInfo(path).fileName()); return 0; }
    sources_[id] = {QFileInfo(path).fileName(), "video", vi->durationUs,
                    QStringLiteral("%1 · %2×%3 · %4 fps")
                        .arg(QString::fromStdString(vi->codec).toUpper()).arg(vi->width).arg(vi->height)
                        .arg(vi->fps, 0, 'f', vi->fps == std::floor(vi->fps) ? 0 : 2),
                    QFileInfo(path).absoluteFilePath()};
    MediaStrips::instance()->analyze(id, QFileInfo(path).absoluteFilePath(), vi->durationUs);   // miniaturas y onda, en segundo plano
    maybeRequestProxy(id);   // si el material es grande, se pide su copia ligera
    logAt(AppLog::Info, "Medios", QStringLiteral("Video abierto: %1 · %2 · %3 · %4")
        .arg(sources_[id].name, sources_[id].detail, secs(vi->durationUs), path));
    return id;
}

// La curva de transferencia del proyecto: la del primer video con PQ o HLG
// (si todos son sRGB, no hay transformación que hacer y el proyecto se ve
// exactamente como antes).
//   1 = BT.709/sRGB · 16 = PQ (ST 2084) · 18 = HLG (BT.2100)
int PreviewWorker::projectTransfer() const {
    for (const auto& [id, src] : sources_) {
        if (src.kind != QLatin1String("video") && src.kind != QLatin1String("audio")) continue;
        const VideoInfo* vi = renderer_->videoInfo(id);
        if (!vi) continue;
        if (vi->colorTrc == 16) return 1;   // PQ
        if (vi->colorTrc == 18) return 2;   // HLG
    }
    return 0;
}

// ── publicar el estado ────────────────────────────────────────────────
void PreviewWorker::publish() {
    if (!session_) return;
    auto snap = session_->snapshot();
    contentDurUs_ = std::max<qint64>(snap->duration(), 1);
    duration_ = fixedDurUs_ > 0 ? fixedDurUs_ : contentDurUs_;          // composición con duración fija (AE) o la del contenido
    fps_ = 30;
    for (auto& [id, s] : sources_)
        if (const VideoInfo* vi = s.kind == "video" ? renderer_->videoInfo(id) : nullptr) { fps_ = vi->fps > 0 ? vi->fps : 30; break; }
    if (fixedFps_ > 0) fps_ = fixedFps_;
    renderer_->setMotionBlur(TimeUs(0.5e6 / std::max(1.0, double(fps_))), 6);   // obturador de 180°
    if (position_ >= duration_) position_ = duration_ - 1;
    // La curva del proyecto: con PQ/HLG, el lienzo se convierte al espacio
    // de la pantalla antes de mostrarlo (si no, se ve lavado).
    const int trc = projectTransfer();
    renderer_->setDisplayTransfer(trc);
    if (trc != lastTransfer_) {
        lastTransfer_ = trc;
        logAt(AppLog::Info, "Color",
              trc == 1 ? QStringLiteral("El proyecto es PQ (HDR): la imagen se convierte al espacio de la pantalla.")
                       : trc == 2 ? QStringLiteral("El proyecto es HLG (HDR): la imagen se convierte al espacio de la pantalla.")
                                  : QStringLiteral("El proyecto es sRGB/BT.709: sin conversión de color."));
    }
    if (audio_) {
        audio_->setTimeline(flattenForAudio(snap));   // con el sonido de dentro de las precomposiciones
        std::map<SourceId, std::string> paths;
        for (auto& [id, src] : sources_)
            if (src.kind == QLatin1String("video") || src.kind == QLatin1String("audio")) paths[id] = src.path.toStdString();
        audio_->setPaths(std::move(paths));
    }
    emit projectChanged(duration_, fps_, describeTracks(*snap), session_->canUndo(), session_->canRedo());
    // Los nombres de lo que se puede deshacer y rehacer (el historial los
    // guarda con cada paso): el registro los usa para la interfaz y para el
    // agente, que necesita saber QUÉ va a deshacer antes de hacerlo.
    emit historyLabelsChanged(QString::fromStdString(session_->undoLabel()),
                               QString::fromStdString(session_->redoLabel()));
    emit compositionChanged(compositionInfo());
    emitFileState();
    emit mediaChanged(describeMedia(*snap));
    dirty_ = true;
}

// Una propiedad animable tal cual: valor de fábrica y claves [t, valor, modo].
// La interfaz la evalúa en el cabezal con la misma fórmula que Property.
static QVariantMap describeProp(const Property<float>& p) {
    QVariantList keys;
    for (auto& k : p.keys()) keys << QVariant(QVariantList{double(k.t), double(k.value), int(k.mode)});
    return QVariantMap{{"def", double(p.defaultValue())}, {"keys", keys}};
}

// El catálogo no declara rangos: se deducen del nombre y del valor de fábrica.
// (min, max, paso). Ajustable cuando cada efecto publique sus límites reales.
static std::tuple<double, double, double> paramRange(const std::string& n, float def) {
    auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
    if (n == "type" || n == "mode" || n == "segments") return {0, std::max(8.0, double(def) * 2), 1};
    if (n == "echoes") return {1, 8, 1};
    if (n == "operatorMode") return {0, 6, 1};
    if (n == "inverted" || n == "absolute") return {0, 1, 1};
    if (n == "shape") return {0, 6, 1};
    if (n == "mirrorEdges" || n == "horizontalPhase") return {0, 1, 1};
    if (n == "tileWidth" || n == "tileHeight") return {5, 200, 1};
    if (n == "phase") return {-360, 360, 1};
    if (n == "animateFps") return {0, 30, 1};
    if (n == "strokeAngle" || n == "bend") return {-180, 180, 1};
    if (n == "width") return {0.01, 0.6, 0.005};
    if (n == "length" || n == "distance") return {0.0, 0.15, 0.002};
    if (n == "samples") return {3, 32, 1};
    if (n == "softness") return {0.0, 0.08, 0.001};
    if (n == "shadowOnly" || n == "unmult") return {0, 1, 0.01};
    if (n == "thresholdSmooth") return {0.0, 1.0, 0.01};
    if (n == "falloff") return {0.2, 4.0, 0.05};
    if (n == "aspectRatio") return {-1.0, 1.0, 0.02};
    if (n == "chromaticAb") return {0.0, 1.0, 0.01};
    if (n == "tintR" || n == "tintG" || n == "tintB") return {0.0, 2.0, 0.02};
    if (n == "radius" && std::fabs(def - 64.f) < 0.01f) return {0.0, 300.0, 1.0};
    if (n == "exposure" && std::fabs(def - 1.25f) < 0.01f) return {0.0, 5.0, 0.05};
    if (n == "completion" || n == "startX" || n == "startY" || n == "endX" || n == "endY" ||
        n == "colorR" || n == "colorG" || n == "colorB") return {0.0, 1.0, 0.01};
    if (n == "edgeIntensity") return {0.0, 2.5, 0.02};
    if (n == "edgeThickness") return {0.002, 0.08, 0.002};
    if (n == "offsetX" || n == "offsetY") return {-0.2, 0.2, 0.005};
    if (n.rfind("lift_", 0) == 0 || n.rfind("gamma_", 0) == 0 || n.rfind("gain_", 0) == 0 || n.rfind("offset_", 0) == 0) return {-1, 1, 0.01};
    if ((has("saturation") || has("contrast")) && def == 1) return {0, 2, 0.01};
    if (has("Deg") || ((has("angle") || has("rotation")) && std::fabs(def) > 6.3f)) return {-180, 180, 1};
    if (has("angle") || has("rotation")) return {-3.14159, 3.14159, 0.01};
    if (def == 0 && (has("temperature") || has("tint") || has("exposure") || has("contrast") || has("saturation") ||
                     has("shadows") || has("highlights") || has("offset") || has("center") || has("curvature")))
        return {-1, 1, 0.01};
    if (def >= 0 && def <= 1) return {0, 1, 0.01};
    if (def < 0 && def >= -1) return {-1, 1, 0.01};
    const double hi = std::max(1.0, std::fabs(double(def)) * 2);
    return {def < 0 ? -hi : 0, hi, hi > 20 ? 1 : 0.01};
}

static QString trackKind(TrackType t) {
    switch (t) {
    case TrackType::Main: return QStringLiteral("main");
    case TrackType::Effects: case TrackType::ColorAdjust: return QStringLiteral("fx");
    case TrackType::Text: return QStringLiteral("text");
    case TrackType::Audio: return QStringLiteral("audio");
    case TrackType::Camera: return QStringLiteral("camera");   // fase B1
    default: return QStringLiteral("layer");
    }
}

QVariantList PreviewWorker::describeTracks(const Timeline& tl) const {
    auto describeClip = [&](const Clip& c, bool audioTrack) {
        QStringList fx;
        QVariantList fxDetail;
        for (auto& e : c.fxChain) {
            fx << QString::fromStdString(e->typeName());
            QVariantList params;
            std::vector<std::string> names;
            for (auto& [n, p] : e->params()) names.push_back(n);
            std::sort(names.begin(), names.end());
            for (auto& n : names) {
                const Property<float>& p = *e->params().at(n);
                const auto [lo, hi, step] = paramRange(n, p.defaultValue());
                QVariantMap pm = describeProp(p);
                pm["name"] = QString::fromStdString(n);
                pm["min"] = lo; pm["max"] = hi; pm["step"] = step;
                params << pm;
            }
            QVariantMap fd{{"name", QString::fromStdString(e->typeName())}, {"params", params}};
            {   // curvas: 4 canales (general, R, G, B) de puntos [x, y]
                QVariantList chans;
                bool any = false;
                for (int ch = 0; ch < 4; ++ch) {
                    std::vector<std::pair<float, float>> pts;
                    QVariantList l;
                    if (e->getCurvePoints(ch, &pts)) { any = true; for (auto& [x, y] : pts) l << QVariant(QVariantList{double(x), double(y)}); }
                    chans << QVariant(l);
                }
                if (any) fd["curves"] = chans;
            }
            if (!e->assetPath.empty()) fd["asset"] = QString::fromStdString(e->assetPath);
            fxDetail << fd;
        }
        std::set<TimeUs> keys;
        // rombos de la línea de tiempo: las claves de audio también se ven
        // (arrastrarlas va por moveKeyframes, que usa la misma lista)
        for (const Property<float>* p : EditSession::allAnimProps(c))
            if (p->keys().size() > 1) for (auto& k : p->keys()) if (k.t >= c.start && k.t <= c.end()) keys.insert(k.t);
        QVariantList keyList;
        for (TimeUs k : keys) keyList << double(k);
        auto src = sources_.find(c.sourceId);
        QString kind = c.sourceType == SourceType::Video ? QStringLiteral("video") : QStringLiteral("image");
        if (src != sources_.end() && (src->second.kind == QLatin1String("audio") || src->second.kind == QLatin1String("comp")))
            kind = src->second.kind;
        if (audioTrack) kind = QStringLiteral("audio");
        TextStyle ts;
        const bool isText = TextStyle::fromClip(c, &ts);
        if (isText) kind = QStringLiteral("text");
        // Fase B1: una capa de cámara (sin fuente; su dato es la cámara).
        const bool isCam = c.isCameraLayer();
        if (isCam) kind = QStringLiteral("camera");
        const bool isLight = c.isLightLayer();
        if (isLight) kind = QStringLiteral("light");
        AnimSpec anim;
        if (isText) anim = ts.anim; else AnimSpec::fromClip(c, &anim);
        QString name = src != sources_.end() ? src->second.name : tr("Clip %1").arg(c.id);
        if (isText) name = ts.text.section(QLatin1Char('\n'), 0, 0).left(40);
        if (isCam) name = tr("Cámara");
        if (isLight) {
            const int lt = int(std::lround(c.light->lightType.evaluate(position_)));
            static const char* kLightNames[] = {"Luz Puntual", "Luz Foco (Spot)", "Luz Direccional", "Luz Ambiente"};
            name = QString::fromUtf8(kLightNames[std::clamp(lt, 0, 3)]);
        }
        QVariantMap m{
            {"id", c.id}, {"name", name}, {"source", c.sourceId}, {"start", double(c.start)}, {"duration", double(c.duration)},
            {"in", double(c.in)}, {"kind", kind},
            {"effects", fx}, {"keyframes", keyList}, {"hidden", c.hidden}, {"muted", c.muted},
            {"speed", c.timeMap.segments().empty() ? 1.0 : std::fabs(c.timeMap.segments().front().speed)},
            {"reversed", !c.timeMap.segments().empty() && c.timeMap.segments().front().speed < 0.0},
            {"speedRamp", c.timeMap.segments().size() > 1},
            {"fx", fxDetail},
            // El 3D: si la capa es 3D, si recibe luz y su profundidad ✓.
            {"is3D", c.layer3d.is3D}, {"acceptLights", c.layer3d.acceptLights}, {"posZ", double(c.layer3d.posZ.evaluate(0))},
              {"posterizeFps", c.posterizeFps},
            {"transitionOut", c.transitionOutType}, {"transitionDur", double(c.transitionOutDurationUs)}, {"transitionAlign", int(c.transitionAlign)}, {"blend", int(c.blend)},
            {"anim", anim.toMap()}, {"fillScale", fillRatio(c)},
            {"props", QVariantMap{{"opacity", describeProp(c.opacity)}, {"scale_x", describeProp(c.sx)},
                                  {"scale_y", describeProp(c.sy)}, {"pos_x", describeProp(c.px)},
                                  {"pos_y", describeProp(c.py)}, {"rotation", describeProp(c.rot)},
                                  {"anchor_x", describeProp(c.ax)}, {"anchor_y", describeProp(c.ay)},
                                  // El 3D: la profundidad, el pivote Z y la orientación ✓.
                                  {"pos_z", describeProp(c.layer3d.posZ)}, {"rot_x", describeProp(c.layer3d.rotX)},
                                  {"rot_y", describeProp(c.layer3d.rotY)}, {"rot_z", describeProp(c.layer3d.rotZ)},
                                  {"anchor_z", describeProp(c.layer3d.anchorZ)},
                                  // Audio (mezclador de escritorio): los PropertyRow del panel
                                  // las animan con ◆ y auto-clave igual que la opacidad.
                                  {"volume", describeProp(c.volume)},
                                  {"eq_low", describeProp(c.eqLowDb)}, {"eq_mid", describeProp(c.eqMidDb)},
                                  {"eq_high", describeProp(c.eqHighDb)}, {"pitch", describeProp(c.pitchSemitones)},
                                  {"reverb_room", describeProp(c.reverbRoomSize)}, {"reverb_wet", describeProp(c.reverbWetDry)},
                                  {"gate_amount", describeProp(c.noiseGateAmount)},
                                  {"fade_in", describeProp(c.audioFadeInMs)}, {"fade_out", describeProp(c.audioFadeOutMs)},
                                  {"duck_attack", describeProp(c.duckAttackMs)}, {"duck_release", describeProp(c.duckReleaseMs)}}}};
        if (!c.customProps.empty()) {
            QVariantMap cp = m["props"].toMap();
            for (const auto& kv : c.customProps)
                cp[QString::fromStdString(kv.first)] = describeProp(kv.second);
            m["props"] = cp;
        }
        if (c.parentId) {
            m["parent"] = c.parentId;
            m["parentInv"] = QVariantList{c.parentInv[0], c.parentInv[1], c.parentInv[2], c.parentInv[3], c.parentInv[4], c.parentInv[5]};
        }
        if (c.motionBlur) m["motionBlur"] = true;
        // El recuadro del seguimiento (0..1 del fotograma ✓): lo pinta la
        // pestaña de seguimiento del inspector ✓.
        m["track"] = QVariantMap{{"cx", c.tracker.cx}, {"cy", c.tracker.cy}, {"w", c.tracker.w}, {"h", c.tracker.h}};
        // Conmutadores de audio (cortes duros, sin animar) para el panel del mezclador.
        if (c.reverbEnabled) m["reverbOn"] = true;
        if (c.noiseGateEnabled) m["gateOn"] = true;
        if (c.duckRole != 0) m["duckRole"] = c.duckRole;
        if (c.sidechainSourceId != 0) m["sidechainSource"] = int(c.sidechainSourceId);
        {   // tamaño del contenido (para dibujar su caja en el visor)
            double sw = 0, sh = 0;
            if (const VideoInfo* vi = renderer_ ? renderer_->videoInfo(c.sourceId) : nullptr) {
                sw = vi->displayWidth(); sh = vi->displayHeight();
                if (vi->rotationDeg == 90 || vi->rotationDeg == 270) std::swap(sw, sh);
            } else if (uint32_t iw = 0, ih = 0; renderer_ && renderer_->imageSize(c.sourceId, &iw, &ih)) { sw = iw; sh = ih; }
            else if (comps_.count(c.sourceId) || (renderer_ && renderer_->isGenerator(c.sourceId))) { sw = w_; sh = h_; }
            m["srcW"] = sw; m["srcH"] = sh;
        }
        if (isText) {
            m["text"] = ts.toMap();
            // caja real del texto en el lienzo (NDC), para las manijas del visor
            if (auto u = textUv_.find(c.sourceId); u != textUv_.end() && u->second.width() > 0)
                m["contentRect"] = QVariantList{u->second.left() * 2 - 1, u->second.top() * 2 - 1, u->second.right() * 2 - 1, u->second.bottom() * 2 - 1};
        }
        ShapeStyle ss;
        if (ShapeStyle::fromClip(c, &ss) && w_ && h_) {
            const double sh = std::min(w_, h_), pad = ss.stroke || ss.draw != QLatin1String("none") ? ss.strokeWidth / 1080.0 * sh : 0;
            if (ss.type == QLatin1String("path")) {
                // La caja del camino libre (en fracciones del lienzo) más el
                // grosor del contorno.
                const QRectF b = shapeBounds(ss, int(w_), int(h_));
                const double px = pad / w_, py = pad / h_;
                m["contentRect"] = QVariantList{2 * b.left() - 1 - px, 2 * b.top() - 1 - py,
                                                2 * b.right() - 1 + px, 2 * b.bottom() - 1 + py};
            } else {
                const bool thin = ss.type == QLatin1String("line") || ss.type == QLatin1String("arrow");
                const double hx = (ss.w * sh + pad) / w_, hy = ((thin ? std::max(0.06, ss.h * 0.4) : ss.h) * sh + pad) / h_;
                m["contentRect"] = QVariantList{-hx, -hy, hx, hy};
            }
        }
        if (ShapeStyle::fromClip(c, &ss)) { m["kind"] = QStringLiteral("shape"); m["shape"] = ss.toMap(); m["anim"] = ss.anim.toMap(); m["name"] = sources_.count(c.sourceId) ? sources_.at(c.sourceId).name : tr("Forma"); }
        Model3DStyle m3d;
        if (Model3DStyle::fromClip(c, &m3d)) { m["kind"] = QStringLiteral("model3d"); m["model3d"] = m3d.toMap(); m["name"] = sources_.count(c.sourceId) ? sources_.at(c.sourceId).name : tr("Modelo 3D"); }
        if (isLight) {
            const Light3DData& l = *c.light;
            m["light"] = QVariantMap{
                {"enabled", l.enabled},
                {"light_type", int(std::lround(l.lightType.evaluate(position_)))},
                {"pos_x", double(l.posX.evaluate(position_))},
                {"pos_y", double(l.posY.evaluate(position_))},
                {"pos_z", double(l.posZ.evaluate(position_))},
                {"poi_x", double(l.poiX.evaluate(position_))},
                {"poi_y", double(l.poiY.evaluate(position_))},
                {"poi_z", double(l.poiZ.evaluate(position_))},
                {"intensity", double(l.intensity.evaluate(position_))},
                {"ambient", double(l.ambient.evaluate(position_))},
                {"specular", double(l.specular.evaluate(position_))},
                {"cone_angle", double(l.coneAngle.evaluate(position_))},
                {"cone_feather", double(l.coneFeather.evaluate(position_))},
                {"color_r", double(l.colorR.evaluate(position_))},
                {"color_g", double(l.colorG.evaluate(position_))},
                {"color_b", double(l.colorB.evaluate(position_))},
                {"casts_shadows", l.castsShadows.evaluate(position_) >= 0.5f},
                {"shadow_darkness", double(l.shadowDarkness.evaluate(position_))},
                {"fill_intensity", double(l.fillIntensity.evaluate(position_))},
                {"props", QVariantMap{
                    {"pos_x", describeProp(l.posX)}, {"pos_y", describeProp(l.posY)}, {"pos_z", describeProp(l.posZ)},
                    {"poi_x", describeProp(l.poiX)}, {"poi_y", describeProp(l.poiY)}, {"poi_z", describeProp(l.poiZ)},
                    {"intensity", describeProp(l.intensity)}, {"ambient", describeProp(l.ambient)},
                    {"specular", describeProp(l.specular)}, {"shininess", describeProp(l.shininess)},
                    {"light_type", describeProp(l.lightType)}, {"cone_angle", describeProp(l.coneAngle)},
                    {"cone_feather", describeProp(l.coneFeather)}, {"fill_intensity", describeProp(l.fillIntensity)},
                    {"color_r", describeProp(l.colorR)}, {"color_g", describeProp(l.colorG)}, {"color_b", describeProp(l.colorB)},
                    {"casts_shadows", describeProp(l.castsShadows)}, {"shadow_darkness", describeProp(l.shadowDarkness)}
                }}
            };
        }
        if (c.text.bitmapPath.rfind("solid:", 0) == 0) {
            const QString hex = QString::fromStdString(c.text.bitmapPath.substr(6));
            m["kind"] = QStringLiteral("solid");
            m["solidColor"] = hex;
            m["name"] = tr("Sólido %1").arg(hex.toUpper());
        } else if (c.text.bitmapPath == "null:") {
            m["kind"] = QStringLiteral("null");
            m["name"] = tr("Objeto Nulo");
        } else if (c.text.bitmapPath == "adj:") {
            m["kind"] = QStringLiteral("adjustment");
            m["name"] = tr("Capa de Ajuste");
        }
        if (!c.behaviors.empty()) m["behaviors"] = describeBehaviors(c);
        // Las máscaras vectoriales de la capa (para el inspector ✓).
        if (!c.masks.empty()) {
            QVariantList ms;
            const auto keysOf = [](const Property<float>& p) {
                // Un mapa por clave: una lista de listas se aplana en la
                // cadena<QVariant> ✗ (le pasa al path ✓: mapa por punto ✓).
                QVariantList ks;
                for (const auto& k : p.keys())
                    ks << QVariantMap{{"t", double(k.t) / 1e6}, {"v", double(k.value)}, {"c", int(k.mode)}};
                return ks;
            };
            for (const Mask& mk : c.masks) {
                QVariantList pts;
                for (const PathVertex& v : mk.path.vertices)
                    // Un mapa por punto: una lista de listas se aplana en QML ✗.
                    pts << QVariantMap{{"x", double(v.x)}, {"y", double(v.y)},
                                       {"inX", double(v.inX)}, {"inY", double(v.inY)},
                                       {"outX", double(v.outX)}, {"outY", double(v.outY)},
                                       {"closed", v.closed}};
                QVariantMap mm{{"mode", int(mk.mode)}, {"feather", mk.feather}, {"expansion", mk.expansion},
                               {"opacity", mk.opacity}, {"inverted", mk.inverted},
                               {"points", int(mk.path.vertices.size())}, {"path", pts}};
                // Los offsets animables del seguimiento (la máscara que
                // persigue un rasgo ✓): solo si tienen claves; el tiempo
                // de las claves en SEGUNDOS (como el transform ✓).
                if (!mk.px.keys().empty()) mm["px_keys"] = keysOf(mk.px);
                if (!mk.py.keys().empty()) mm["py_keys"] = keysOf(mk.py);
                // La ROTOSCOPIA ✓: el interruptor va con el estado del MODELO
                // ✓ (no se deduce de las claves ✗: una máscara puede tener
                // desplazamiento y no estar siguiendo al rasgo ✗).
                mm["followsTrack"] = mk.followsTrack;
                if (!mk.track.empty()) mm["trackSamples"] = int(mk.track.size());
                // El PLANO PROPIO de la máscara (3D ✓): su profundidad y sus
                // giros, relativos a la capa ✓ (el valor en el instante
                // actual ✓ y las claves ✓ para animarlos ✓).
                if (!mk.posZ.keys().empty()) {
                    mm["posZ"] = mk.posZ.evaluate(position_);
                    mm["posZ_keys"] = keysOf(mk.posZ);
                }
                if (!mk.rotX.keys().empty()) {
                    mm["rotX"] = mk.rotX.evaluate(position_);
                    mm["rotX_keys"] = keysOf(mk.rotX);
                }
                if (!mk.rotY.keys().empty()) {
                    mm["rotY"] = mk.rotY.evaluate(position_);
                    mm["rotY_keys"] = keysOf(mk.rotY);
                }
                ms << mm;
            }
            m["masks"] = ms;
        }
        if (c.maskClipId && c.matteMode) m["matte"] = QVariantMap{{"mode", int(c.matteMode)}, {"clip", c.maskClipId}};
        // Fase B1: en una capa de cámara, las propiedades que se animan y se
        // muestran en la gráfica son las DE LA CÁMARA (los mismos nombres que
        // resuelve resolveAnimProps para las capas de cámara ✓).
        if (isCam) {
            QVariantMap cp;
            for (const char* n : {"pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z",
                                  "rot_x", "rot_y", "rot_z", "fov",
                                  "dof_focus", "dof_aperture", "dof_blur", "iris_rotation"}) {
                auto props = EditSession::resolveAnimProps(const_cast<Clip&>(c), -1, n);
                if (!props.empty() && props.front()) cp[n] = describeProp(*props.front());
            }
            m["props"] = cp;
        }
        return m;
    };
    QVariantList tracks;
    const auto& v = tl.videoTracks();
    // De arriba abajo como se ve: la pista de más adelante primero.
    for (size_t i = v.size(); i-- > 0;) {
        const Track& t = *v[i];
        QVariantList clips;
        for (auto& c : t.clips_) clips << describeClip(*c, false);
        tracks << QVariantMap{{"index", int(i)}, {"label", QStringLiteral("V%1").arg(i + 1)},
                              {"name", i == 0 ? tr("Principal") : tr("Capa %1").arg(i)},
                              {"kind", trackKind(t.type())}, {"muted", t.muted}, {"locked", t.locked}, {"ducked", t.ducked},
                               {"tpx", describeProp(t.tpx)}, {"tpy", describeProp(t.tpy)},
                               {"tsx", describeProp(t.tsx)}, {"tsy", describeProp(t.tsy)},
                               {"trot", describeProp(t.trot)}, {"topacity", describeProp(t.topacity)},
                               {"tax", describeProp(t.tax)}, {"tay", describeProp(t.tay)},
                               {"layerIn", int(t.layerIn)}, {"layerInS", double(t.layerInUs) / 1e6},
                               {"layerOut", int(t.layerOut)}, {"layerOutS", double(t.layerOutUs) / 1e6},
                               {"isAudio", false}, {"clips", clips}};
    }
    // Pistas de audio (música, locución) debajo, como en cualquier editor.
    const auto& a = tl.audioTracks();
    for (size_t i = 0; i < a.size(); ++i) {
        QVariantList clips;
        for (auto& c : a[i]->clips_) clips << describeClip(*c, true);
        tracks << QVariantMap{{"index", int(i)}, {"label", QStringLiteral("A%1").arg(i + 1)},
                              {"name", i == 0 ? tr("Música y voz") : tr("Audio %1").arg(i + 1)},
                              {"kind", "audio"}, {"muted", a[i]->muted}, {"locked", a[i]->locked}, {"ducked", a[i]->ducked},
                           {"tpx", describeProp(a[i]->tpx)}, {"tpy", describeProp(a[i]->tpy)},
                           {"tsx", describeProp(a[i]->tsx)}, {"tsy", describeProp(a[i]->tsy)},
                           {"trot", describeProp(a[i]->trot)}, {"topacity", describeProp(a[i]->topacity)},
                           {"tax", describeProp(a[i]->tax)}, {"tay", describeProp(a[i]->tay)},
                           {"isAudio", true}, {"clips", clips}};
    }
    return tracks;
}

QVariantList PreviewWorker::describeMedia(const Timeline& tl) const {
    std::set<SourceId> used;
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks) for (auto& c : t->clips_) used.insert(c->sourceId);
    QVariantList media;
    for (auto& [id, s] : sources_)
        if (s.kind != QLatin1String("text") && s.kind != QLatin1String("shape"))   // las imágenes de los títulos no son medios del usuario
        media << QVariantMap{{"id", id}, {"name", s.name}, {"kind", s.kind}, {"duration", double(s.durationUs)},
                             {"detail", s.detail}, {"inTimeline", used.count(id) > 0},
                             {"path", s.path.startsWith(QLatin1String("generated:")) ? QString() : s.path}};
    return media;
}

ClipId PreviewWorker::resolveClip(quint32 clipId) const {
    if (clipId) return clipId;
    auto snap = session_->snapshot();
    const auto& v = snap->videoTracks();
    for (size_t i = v.size(); i-- > 0;)
        if (Clip* c = v[i]->clipAt(position_)) return c->id;
    return 0;
}

// ── transporte ────────────────────────────────────────────────────────
void PreviewWorker::setPlaying(bool playing) {
    if (!session_) playing = false;
    if (playing == playing_) return;
    playing_ = playing;
    if (!playing) {
        logPlayStats();
        // Al pausar, volver siempre al 100% de nitidez para editar y colorizar.
        if (adaptiveScale_ < 1.0) {
            adaptiveScale_ = 1.0;
            avgFrameMs_ = 0;
            applyPreviewSize();
            dirty_ = true;
        }
    }
    else { play_ = PlayStats{}; play_.clock.start(); play_.from = position_; }
    logAt(AppLog::Info, "Reproducción", (playing ? QStringLiteral("Reproducir desde %1") : QStringLiteral("Pausa en %1")).arg(secs(position_)));
    if (!playing && avMaxDrift_ > 0)
        logAt(AppLog::Debug, "Audio", QStringLiteral("Sincronía A/V de esta reproducción: desfase máximo %1 ms antes de corregir, %2 salto(s)")
                                          .arg(avMaxDrift_ / 1000.0, 0, 'f', 1).arg(avSnaps_));
    avMaxDrift_ = 0; avSnaps_ = 0;
    anchorPos_ = position_;
    clock_.restart();
    // La imagen espera lo que tarda el sonido en salir por los altavoces.
    playDelayUs_ = playing && audio_ && audio_->available() ? audio_->latencyUs() : 0;
    if (audio_) { if (playing) audio_->play(position_); else audio_->pause(); }
    dirty_ = true;
    emit playingChanged(playing_);
}

void PreviewWorker::seek(qint64 us) {
    if (playing_) ++play_.seeks;
    seekClock_.restart();
    position_ = std::clamp<qint64>(us, 0, std::max<qint64>(0, duration_ - 1));
    anchorPos_ = position_;
    clock_.restart();
    if (playing_ && audio_) { audio_->play(position_); playDelayUs_ = audio_->available() ? audio_->latencyUs() : 0; }
    dirty_ = true;
}

void PreviewWorker::step(int frames) {
    if (playing_) setPlaying(false);
    const qint64 frame = qint64(1e6 / fps_);
    const qint64 index = (position_ + frame / 2) / frame + frames;   // rejilla de fotogramas
    seek(index * frame + frame / 2);
    seekClock_.invalidate();                                      // paso a paso: el fotograma exacto
}

void PreviewWorker::tick() {
    if (!session_) return;
    if (playing_) {
        qint64 p = anchorPos_ + std::max<qint64>(0, clock_.nsecsElapsed() / 1000 - playDelayUs_);
        // El sonido manda: el reloj de la tarjeta y el del sistema no van
        // exactamente a la par. Desfase pequeño → se corrige poco a poco
        // (invisible); grande (atasco del sistema) → salto.
        if (TimeUs heard = 0; audio_ && audio_->clock(&heard) && heard >= 0) {
            const qint64 diff = heard - p;
            if (std::llabs(diff) > 250'000) {
                anchorPos_ += diff; p += diff; ++avSnaps_;
                logAt(AppLog::Debug, "Audio", QStringLiteral("Sincronía A/V: salto de %1 ms").arg(diff / 1000));
            } else if (std::llabs(diff) > 4'000) {
                anchorPos_ += diff / 8; p += diff / 8;
            }
            avMaxDrift_ = std::max<qint64>(avMaxDrift_, std::llabs(diff));
        }
        // bucle: al final de la composición o del área de trabajo vuelve a su
        // inicio (como After Effects), también el sonido
        const qint64 loopEnd = workEnd_ > 0 ? std::min<qint64>(workEnd_, duration_) : duration_;
        const qint64 loopStart = workEnd_ > 0 && workStart_ < loopEnd ? workStart_ : 0;
        if (p >= loopEnd && anchorPos_ < loopEnd) {
            ++play_.loops;
            p = loopStart + (p - loopEnd) % std::max<qint64>(1, loopEnd - loopStart); anchorPos_ = p; clock_.restart(); playDelayUs_ = 0;
            if (audio_) audio_->play(p);
        } else if (p >= duration_) {
            ++play_.loops;
            p %= duration_; anchorPos_ = p; clock_.restart(); playDelayUs_ = 0;
            if (audio_) audio_->play(p);
        }
        const qint64 frame = qint64(1e6 / fps_);
        if (!dirty_ && p / frame == position_ / frame) return;   // aún no toca fotograma nuevo
        if (const qint64 jump = p / frame - position_ / frame; jump > 1 && jump < 30) play_.dropped += int(jump - 1);
        else if (jump < 0 && jump > -30) ++play_.back;
        if (p > position_ && p - position_ < 1'000'000) play_.advanced += p - position_;
        position_ = p;
        dirty_ = true;
    }
    if (session_->revision() != renderedRevision_) { dirty_ = true; if (playing_) ++play_.edits; }
    // Se soltó el cabezal tras un arrastre: ahora el fotograma exacto.
    if (shortcutPending_ && !scrubbing()) { shortcutPending_ = false; dirty_ = true; }
    if (dirty_) { dirty_ = false; renderAt(position_); return; }
    // Miniaturas solo con el motor libre: nunca durante la reproducción.
    if (!playing_ && !thumbQueue_.isEmpty()) {
        for (int i = 0; i < 3 && !thumbQueue_.isEmpty(); ++i) renderThumb(thumbQueue_.takeFirst());
        if (thumbQueue_.isEmpty())
            logAt(AppLog::Debug, "Miniaturas", QStringLiteral("%1 miniaturas de efectos en %2 ms").arg(thumbTotal_).arg(thumbClock_.elapsed()));
    }
    if (!playing_ && !transQueue_.isEmpty()) {
        for (int i = 0; i < 3 && !transQueue_.isEmpty(); ++i) renderTransitionThumb(transQueue_.takeFirst());
        if (transQueue_.isEmpty())
            logAt(AppLog::Debug, "Miniaturas", QStringLiteral("%1 miniaturas de transiciones en %2 ms").arg(transTotal_).arg(transClock_.elapsed()));
    }
}

void PreviewWorker::renderAt(qint64 us) {
    using clk = std::chrono::steady_clock;
    auto msSince = [](clk::time_point a) { return std::chrono::duration<double, std::milli>(clk::now() - a).count(); };
    const auto t0 = clk::now();
    auto snap = session_->snapshot();
    const uint64_t rev = session_->revision();
    if (rev != renderedRevision_) {
        if (renderer_) renderer_->invalidateGenerators();
        for (auto& [cid, comp] : comps_)
            for (auto& [sz, r] : comp.renderers)
                if (r) r->invalidateGenerators();
    }
    renderedRevision_ = rev;
    const PipelineStats before = renderer_->pipelineStats();
    bool ok = false;
    double prepMs = 0.0, gpuMs = 0.0, readMs = 0.0;
    QImage img;
    {
        // EL RELEVO con la cola de exportación: el fotograma entero (dibujar,
        // esperar la GPU y leer) bajo el cerrojo, para que el visor y la
        // exportación no se pisen la GPU. El visor pide turno: el export le
        // cede el paso ✓ (la interfaz sigue viva mientras se exporta).
        gpuGate_.lockVisor();
        renderer_->setScrubbing(scrubbing());
        // Las máscaras vectoriales (solo se redibujan si han cambiado ✓; el
        // desplazamiento del seguimiento se evalúa en el cabezal ✓).
        refreshMasks(*snap, TimeUs(us));
        const uint64_t v = renderer_->render(*snap, TimeUs(us));      // preparar: decodificar si falta, títulos, comandos
        prepMs = msSince(t0);
        if (renderer_->tookShortcut()) shortcutPending_ = true;
        renderer_->setScrubbing(false);
        const auto t1 = clk::now();
        ok = v && renderer_->wait(v);
        gpuMs = msSince(t1);
        const auto t2 = clk::now();
        ok = ok && readPreview(img);
        readMs = msSince(t2);
        gpuGate_.unlockVisor();
    }
    // Lo que hará falta pronto, para los hilos de precarga (no bloquea).
    renderer_->prefetch(*snap, TimeUs(us), playing_);
    if (!ok) {
        if (!slowClock_.isValid() || slowClock_.elapsed() > 5000) {
            slowClock_.restart();
            logAt(AppLog::Error, "Motor", QStringLiteral("No se pudo dibujar el fotograma en %1.").arg(secs(us)));
        }
        return;
    }
    const double ms = msSince(t0);
    if (playing_) {
        ++play_.frames; play_.prep += prepMs; play_.gpu += gpuMs; play_.read += readMs;
        play_.worst = std::max(play_.worst, ms);
    }
    static const bool frameLog = qEnvironmentVariableIsSet("DCORE_FRAME_LOG");   // diagnóstico fino
    if (frameLog) {
        const PipelineStats after = renderer_->pipelineStats();
        logAt(AppLog::Debug, "Motor", QStringLiteral("fotograma %1: %2 ms (preparar %3) atajo=%4 decodificó %5 saltos %6")
              .arg(secs(us)).arg(ms, 0, 'f', 1).arg(prepMs, 0, 'f', 1).arg(shortcutPending_).arg(after.decoded - before.decoded).arg(after.seeks - before.seeks));
    }
    noteFrameTime(ms, us, before, renderer_->pipelineStats(), *snap);
    updateAdaptiveQuality(ms);
    maybeScopes(img);
    emit frameReady(img, us, ms, qint64(std::chrono::duration_cast<std::chrono::nanoseconds>(clk::now().time_since_epoch()).count()));
}

bool PreviewWorker::readPreview(QImage& out) {
    out = QImage(int(w_), int(h_), QImage::Format_RGBA8888_Premultiplied);
    if (out.isNull() || out.bytesPerLine() != qsizetype(w_) * 4) return false;
    static const bool legacy = qEnvironmentVariableIsSet("DCORE_LEGACY_READBACK");   // comparar (pruebas)
    if (legacy) {
        if (!readbackRgba(*ctx_, renderer_->target(), pixels_)) return false;
        std::memcpy(out.bits(), pixels_.data(), pixels_.size());
        return true;
    }
    if (previewReadback_.read(renderer_->target(), out.bits())) return true;
    // Primera vez o lienzo nuevo: se (re)crea el búfer a la medida.
    return previewReadback_.create(*ctx_, w_, h_) && previewReadback_.read(renderer_->target(), out.bits());
}

// Al pausar: cómo fue la reproducción (fluidez real y en qué se fue el tiempo).
void PreviewWorker::logPlayStats() {
    const int n = play_.frames;
    if (n < 10) { play_ = PlayStats{}; return; }
    const double secsPlayed = play_.clock.isValid() ? play_.clock.elapsed() / 1000.0 : 0;
    const double fpsReal = secsPlayed > 0 ? n / secsPlayed : 0;
    // Velocidad real: lo que avanzó el cabezal (sin contar saltos) frente al reloj.
    const double speed = secsPlayed > 0 ? double(play_.advanced) / 1e6 / secsPlayed : 0;
    const bool off = speed > 0 && std::fabs(speed - 1.0) > 0.03;
    logAt(play_.dropped > n / 20 || off ? AppLog::Warning : AppLog::Info, "Reproducción",
          QStringLiteral("%1 s · %2 fotogramas (%3 de %4 fps), %5 saltados · velocidad %6× · dibujo medio %7 ms (preparar %8 · GPU %9 · lectura %10), peor %11 ms")
              .arg(secsPlayed, 0, 'f', 1).arg(n).arg(fpsReal, 0, 'f', 1).arg(fps_, 0, 'f', 0).arg(play_.dropped).arg(speed, 0, 'f', 2)
              .arg((play_.prep + play_.gpu + play_.read) / n, 0, 'f', 1).arg(play_.prep / n, 0, 'f', 1)
              .arg(play_.gpu / n, 0, 'f', 1).arg(play_.read / n, 0, 'f', 1).arg(play_.worst, 0, 'f', 0)
          + (play_.seeks || play_.loops || play_.edits || play_.back
                 ? QStringLiteral(" · durante la reproducción: %1 saltos del cabezal, %2 vueltas al inicio, %3 ediciones, %4 retrocesos")
                       .arg(play_.seeks).arg(play_.loops).arg(play_.edits).arg(play_.back)
                 : QString()));
    play_ = PlayStats{};
}

// Fotogramas lentos: se agrupan y se anotan como mucho cada 5 s, con lo que
// pasaba (reproducir o saltar), dónde y cuánto tuvo que decodificar el dibujo.
// Reproduciendo, "lento" = más de 1,5 fotogramas; en pausa, más de 150 ms.
void PreviewWorker::noteFrameTime(double ms, qint64 us, const PipelineStats& before, const PipelineStats& after,
                                  const Timeline& tl) {
    const double limit = playing_ ? 1.5e3 / std::max(1.0, fps_) : 150.0;
    // El primer fotograma de la sesión crea texturas y programas de la GPU: no cuenta.
    if (ms > limit && framesRendered_++ > 0) {
        ++slow_.count;
        slow_.misses += after.misses - before.misses;
        slow_.decoded += after.decoded - before.decoded;
        slow_.seeks += after.seeks - before.seeks;
        if (ms > slow_.worst) {
            slow_.worst = ms; slow_.worstAt = us; slow_.playing = playing_;
            slow_.where.clear();
            const auto& vt = tl.videoTracks();
            for (size_t i = vt.size(); i-- > 0;)
                if (const Clip* c = vt[i]->clipAt(us); c && c->sourceType == SourceType::Video) {
                    auto src = sources_.find(c->sourceId);
                    slow_.where = QStringLiteral(" en «%1» (clip %2, %3 de la fuente)")
                        .arg(src != sources_.end() ? src->second.name : QString()).arg(c->id).arg(secs(c->frameAt(us).sourcePts));
                    break;
                }
        }
    }
    if (ms <= limit) ++framesRendered_;
    if (!slowClock_.isValid()) slowClock_.start();
    if (slow_.count > 0 && slowClock_.elapsed() >= 5000) {
        logAt(AppLog::Warning, "Motor",
              QStringLiteral("%1 fotograma%2 lento%2 en %3 s (el peor %4 ms a %5%6, %7). El dibujo tuvo que decodificar %8 "
                             "fotogramas y saltar %9 veces; la precarga no había llegado.")
                  .arg(slow_.count).arg(slow_.count == 1 ? "" : "s").arg(slowClock_.elapsed() / 1000)
                  .arg(slow_.worst, 0, 'f', 0).arg(secs(slow_.worstAt)).arg(slow_.where)
                  .arg(slow_.playing ? QStringLiteral("reproduciendo") : QStringLiteral("en pausa o saltando"))
                  .arg(slow_.decoded).arg(slow_.seeks));
        slow_ = SlowFrames{};
        slowClock_.restart();
    }
    // Estado de la caché, como mucho cada 30 s y solo si cambió.
    if (!cacheClock_.isValid()) cacheClock_.start();
    if (cacheClock_.elapsed() >= 30000 && after.decoded != lastLoggedDecoded_) {
        cacheClock_.restart();
        lastLoggedDecoded_ = after.decoded;
        const uint64_t asks = after.hits + after.misses;
        logAt(AppLog::Debug, "Video", QStringLiteral("Caché: %1 de %2, %3 fotogramas · aciertos %4 % · %5 precargados · "
                                                    "%6 lectores abiertos · %7 expulsados")
            .arg(mb(after.bytes)).arg(mb(after.budget)).arg(after.frames)
            .arg(asks ? 100.0 * double(after.hits) / double(asks) : 100.0, 0, 'f', 1)
            .arg(after.prefetched).arg(after.readers).arg(after.evicted));
    }
}

// ── medios ────────────────────────────────────────────────────────────
void PreviewWorker::importVideo(const QString& path) { importMedia(path); }   // vídeo, audio o imagen

void PreviewWorker::addSourceToTimeline(quint32 sourceId) {
    if (!session_) return;
    auto it = sources_.find(sourceId);
    if (it == sources_.end()) return;
    ClipId id = 0;
    if (it->second.kind == "missing") { emit notice(tr("%1 no está en el disco.").arg(it->second.name), true); return; }
    if (it->second.kind == "model3d") { addModel3D(it->second.path); return; }
    if (layerMode_ && it->second.kind == "video" && session_->snapshot()->videoTracks().size() > 0) { addSourceAsLayer(sourceId); return; }   // capa nueva arriba
    if (it->second.kind == "video") id = session_->appendVideoClip(sourceId);
    else if (it->second.kind == "audio") {
        // Música o voz: en la primera pista de audio libre, desde el cabezal.
        auto snap = session_->snapshot();
        TrackId at = 0;
        for (;; ++at) {
            if (at >= snap->audioTracks().size()) break;
            bool busy = false;
            for (auto& c : snap->audioTracks()[at]->clips_) if (c->start < position_ + it->second.durationUs && c->end() > position_) busy = true;
            if (!busy) break;
        }
        id = session_->addAudioClip(sourceId, at, position_);
    }
    else if (it->second.kind == "comp") id = addSpecialClip(sourceId, std::max<qint64>(1, it->second.durationUs));
    else id = addSpecialClip(sourceId, it->second.path.startsWith(QLatin1String("generated:")) ? kStillDuration : 5'000'000);
    publish();
    if (id) logEdit(QStringLiteral("%1 añadido a la línea de tiempo").arg(clipLabel(id)));
    if (id) emit clipCreated(id);
    else emit notice(tr("No se pudo añadir %1 a la línea de tiempo.").arg(it->second.name), true);
}

void PreviewWorker::addSourceToTimelineRange(quint32 sourceId, qint64 inUs, qint64 outUs) {
    if (!session_) return;
    auto it = sources_.find(sourceId);
    if (it == sources_.end()) return;
    if (outUs <= inUs || inUs < 0) {
        addSourceToTimeline(sourceId);
        return;
    }
    const qint64 dur = std::max<qint64>(100'000, outUs - inUs);
    ClipId id = 0;
    if (it->second.kind == "video") {
        id = session_->appendVideoClip(sourceId);
    } else if (it->second.kind == "audio") {
        auto snap = session_->snapshot();
        TrackId at = 0;
        for (;; ++at) {
            if (at >= snap->audioTracks().size()) break;
            bool busy = false;
            for (auto& c : snap->audioTracks()[at]->clips_)
                if (c->start < position_ + dur && c->end() > position_) { busy = true; break; }
            if (!busy) break;
        }
        id = session_->addAudioClip(sourceId, at, position_);
    } else {
        addSourceToTimeline(sourceId);
        return;
    }
    if (id) {
        session_->edit([&](Timeline& tl) {
            Clip* c = EditSession::findClipMut(tl, id);
            if (!c) return false;
            c->in = inUs;
            c->duration = dur;
            return true;
        });
        publish();
        logEdit(QStringLiteral("%1 (subclip %2 s) añadido desde Origen").arg(clipLabel(id)).arg(double(dur) / 1e6, 0, 'f', 2));
        emit clipCreated(id);
    }
}

// ── edición ───────────────────────────────────────────────────────────
void PreviewWorker::split(quint32 clipId) {
    if (!session_) return;
    const ClipId id = resolveClip(clipId);
    const ClipId right = id ? session_->splitClipAt(id, position_) : 0;
    if (!right) { emit notice(tr("El cabezal no está dentro del clip: no hay nada que dividir."), false); return; }
    logEdit(QStringLiteral("%1 dividido en %2 → la parte derecha es el clip %3").arg(clipLabel(id)).arg(secs(position_)).arg(right));
    publish();
    emit clipCreated(right);
}

void PreviewWorker::remove(quint32 clipId, bool ripple) {
    if (!session_) return;
    const QString label = clipLabel(clipId);   // antes de borrarlo
    // El siguiente clip de su pista: para saber si el hueco se cerró entero.
    ClipId nextId = 0; TimeUs nextStart = 0, dur = 0;
    if (ripple) {
        auto snap = session_->snapshot();
        for (auto* tracks : {&snap->videoTracks(), &snap->audioTracks()})
            for (auto& t : *tracks)
                for (size_t i = 0; i < t->clips_.size(); ++i)
                    if (t->clips_[i]->id == clipId) {
                        dur = t->clips_[i]->duration;
                        for (size_t j = i + 1; j < t->clips_.size(); ++j)
                            if (t->clips_[j]->start >= t->clips_[i]->end()) { nextId = t->clips_[j]->id; nextStart = t->clips_[j]->start; break; }
                    }
    }
    if (!session_->removeClip(clipId, ripple)) return;
    logEdit(ripple ? QStringLiteral("%1 borrado cerrando el hueco").arg(label) : QStringLiteral("%1 borrado").arg(label));
    if (nextId) {
        auto snap = session_->snapshot();
        if (const Clip* n = EditSession::findClip(*snap, nextId); n && nextStart - n->start < dur)
            emit notice(n->start == nextStart
                ? tr("El hueco no se cerró: otra pista tiene material en ese tramo y se desfasaría. Bloquee las pistas que no deban moverse (candado) para cerrarlo solo aquí.")
                : tr("El hueco se cerró en parte (%1 s): es lo que cabe en todas las pistas sin desfasarlas.").arg(double(nextStart - n->start) / 1e6, 0, 'f', 2), false);
    }
    publish();
}

void PreviewWorker::duplicate(quint32 clipId) {
    if (!session_) return;
    if (const ClipId d = session_->duplicateClip(clipId)) {
        logEdit(QStringLiteral("%1 duplicado → clip %2").arg(clipLabel(clipId)).arg(d));
        publish(); emit clipCreated(d);
    }
}

void PreviewWorker::addEffect(quint32 clipId, const QString& name) {
    if (!session_) return;
    const ClipId id = resolveClip(clipId);
    if (!id) { emit notice(tr("Seleccione un clip para aplicarle el efecto."), false); return; }
    if (session_->addEffect(id, name.toStdString())) { logEdit(QStringLiteral("Efecto %1 añadido a %2").arg(name).arg(clipLabel(id))); publish(); }
    else emit notice(tr("El efecto %1 no se pudo crear en la GPU.").arg(name), true);
}

void PreviewWorker::removeEffect(quint32 clipId, int index) {
    if (session_ && index >= 0 && session_->removeEffectAt(clipId, size_t(index))) {
        logEdit(QStringLiteral("Efecto n.º %1 quitado de %2").arg(index + 1).arg(clipLabel(clipId)));
        publish();
    }
}

void PreviewWorker::setHidden(quint32 clipId, bool hidden) {
    if (!session_) return;
    session_->setClipHidden(clipId, hidden);
    logEdit(QStringLiteral("%1 %2").arg(clipLabel(clipId)).arg(hidden ? QStringLiteral("oculto") : QStringLiteral("visible")));
    publish();
}
void PreviewWorker::setSpeed(quint32 clipId, double speed) {
    if (!session_) return;
    const bool own = !inGesture_ && session_->beginGesture();
    session_->setClipSpeed(clipId, speed);
    reapplyAnim(clipId);   // otra duración: la animación se reajusta en el mismo paso
    if (own) session_->endGesture(true);
    logEdit(QStringLiteral("%1 a velocidad ×%2").arg(clipLabel(clipId)).arg(speed, 0, 'g', 3));
    publish();
}

void PreviewWorker::beginGesture() {
    if (!session_) return;
    session_->beginGesture();
    inGesture_ = true; gestureSteps_ = 0; gestureWhat_.clear();
    gestureClip_ = 0; gestureTextSource_ = 0;
}
void PreviewWorker::moveClip(quint32 clipId, qint64 startUs) {
    if (!session_) return;
    gestureClip_ = clipId;
    session_->moveClip(clipId, startUs);
    logEdit(QStringLiteral("%1 movido a %2").arg(clipLabel(clipId)).arg(secs(startUs)));
    publish();
}
void PreviewWorker::trimClip(quint32 clipId, bool leftEdge, qint64 boundaryUs) {
    if (!session_) return;
    // Recorte + regenerar la animación (salida pegada al final, duración de
    // las letras) = UN solo paso de deshacer; si no, deshacer una vez dejaba
    // la duración recortada con la animación de la duración anterior.
    const bool own = !inGesture_ && session_->beginGesture();
    session_->trimClip(clipId, leftEdge, boundaryUs);
    gestureClip_ = clipId;
    if (!inGesture_) reapplyAnim(clipId);
    if (own) session_->endGesture(true);
    logEdit(QStringLiteral("%1 recortado por la %2 hasta %3").arg(clipLabel(clipId))
                .arg(leftEdge ? QStringLiteral("izquierda") : QStringLiteral("derecha")).arg(secs(boundaryUs)));
    publish();
}
// Roll: la unión entre dos clips pegados se mueve (como Premiere). Los dos
// clips cambian de longitud y nada más se mueve.
void PreviewWorker::rollClips(quint32 leftId, quint32 rightId, qint64 boundaryUs) {
    if (!session_) return;
    session_->rollClips(leftId, rightId, boundaryUs);
    logEdit(QStringLiteral("Unión movida a %1 (clip %2 y clip %3)").arg(secs(boundaryUs)).arg(leftId).arg(rightId));
    publish();
}

// Slide: el clip se desliza y sus vecinos pegados se estiran.
void PreviewWorker::slideClip(quint32 clipId, qint64 newStartUs) {
    if (!session_) return;
    session_->slideClip(clipId, newStartUs);
    logEdit(QStringLiteral("%1 deslizado a %2").arg(clipLabel(clipId)).arg(secs(newStartUs)));
    publish();
}

void PreviewWorker::moveClipToTrack(quint32 clipId, int track) {    if (!session_ || track < 0) return;
    session_->moveClipToTrack(clipId, TrackId(track));
    logEdit(QStringLiteral("%1 llevado a la pista V%2").arg(clipLabel(clipId)).arg(track + 1));
    publish();
}
void PreviewWorker::endGesture(bool commit) {
    if (!session_) return;
    if (commit && inGesture_ && gestureClip_) reapplyAnim(gestureClip_);   // dentro del mismo paso de deshacer
    session_->endGesture(commit);
    gestureClip_ = 0; gestureTextSource_ = 0;
    if (inGesture_ && gestureSteps_ > 0)
        logAt(AppLog::Info, "Edición", commit
            ? QStringLiteral("%1 (arrastre: %2 pasos, uno solo para deshacer)").arg(gestureWhat_).arg(gestureSteps_)
            : QStringLiteral("Gesto cancelado: %1").arg(gestureWhat_));
    inGesture_ = false; gestureSteps_ = 0; gestureWhat_.clear();
    publish();
}

void PreviewWorker::setProperty(quint32 clipId, int fxIndex, const QString& prop, double value) {
    if (!session_) return;
    if (fxIndex == -2) { setCameraProperty(prop, value); return; }
    if (fxIndex == -3) {
        if (clipId > 0) setLightLayerProperty(clipId, prop, value);
        else setLightProperty(prop, value);
        return;
    }
    if (session_->setProperty(clipId, fxIndex, prop.toStdString(), float(value), position_)) {
        logEdit(fxIndex < 0 ? QStringLiteral("%1 · %2 = %3 (en %4)").arg(clipLabel(clipId), propLabel(prop), propValue(prop, value, uint32_t(compW_), uint32_t(compH_)), secs(position_))
                            : QStringLiteral("%1 · efecto n.º %2 · %3 = %4 (en %5)").arg(clipLabel(clipId)).arg(fxIndex + 1).arg(prop)
                                  .arg(value, 0, 'g', 4).arg(secs(position_)));
        publish();
    }
}

// El transform de la CAPA: la misma propiedad en todos los clips de la pista
// a la que pertenece el clip dado.
void PreviewWorker::setLayerProperty(quint32 clipId, const QString& prop, double value) {
    if (!session_ || clipId == 0) return;
    // La pista del clip: el motor la sabe.
    int track = -1;
    bool isAudio = false;
    if (auto snap = session_->snapshot()) {
        for (const auto* tracks : {&snap->videoTracks(), &snap->audioTracks()}) {
            for (size_t i = 0; i < tracks->size(); ++i)
                for (const auto& c : (*tracks)[i]->clips_)
                    if (c->id == clipId) { track = int(i); isAudio = tracks == &snap->audioTracks(); }
        }
    }
    if (track < 0) return;
    if (session_->setLayerProperty(TrackId(track), isAudio, prop.toStdString(), float(value), position_)) {
        logEdit(QStringLiteral("Capa %1%2 · %3 = %4").arg(isAudio ? "A" : "V").arg(track + 1)
                    .arg(propLabel(prop), propValue(prop, value, uint32_t(compW_), uint32_t(compH_))));
        publish();
    }
}

// El transform de la CAPA, en la pista.
void PreviewWorker::setLayerTransform(quint32 clipId, const QString& prop, double value) {
    if (!session_ || clipId == 0) return;
    int track = -1;
    bool isAudio = false;
    if (auto snap = session_->snapshot()) {
        for (const auto* tracks : {&snap->videoTracks(), &snap->audioTracks()})
            for (size_t i = 0; i < tracks->size(); ++i)
                for (const auto& c : (*tracks)[i]->clips_)
                    if (c->id == clipId) { track = int(i); isAudio = tracks == &snap->audioTracks(); }
    }
    if (track < 0) return;
    if (session_->setLayerTransform(TrackId(track), isAudio, prop.toStdString(), float(value))) {
        logEdit(QStringLiteral("Capa %1%2 · %3 = %4").arg(isAudio ? "A" : "V").arg(track + 1)
                    .arg(propLabel(prop), propValue(prop, value, uint32_t(compW_), uint32_t(compH_))));
        publish();
    }
}

// El ◆ del transform de la CAPA: pone o quita una clave en el cabezal.
void PreviewWorker::toggleLayerKeyframe(quint32 clipId, const QString& prop) {
    if (!session_ || clipId == 0) return;
    int track = -1;
    bool isAudio = false;
    if (auto snap = session_->snapshot()) {
        for (const auto* tracks : {&snap->videoTracks(), &snap->audioTracks()})
            for (size_t i = 0; i < tracks->size(); ++i)
                for (const auto& c : (*tracks)[i]->clips_)
                    if (c->id == clipId) { track = int(i); isAudio = tracks == &snap->audioTracks(); }
    }
    if (track < 0) return;
    if (session_->toggleLayerKeyframe(TrackId(track), isAudio, prop.toStdString(), position_)) {
        logEdit(QStringLiteral("Capa %1%2 · clave de %3").arg(isAudio ? "A" : "V").arg(track + 1).arg(propLabel(prop)));
        publish();
    }
}

// El reset del transform de la CAPA.
void PreviewWorker::resetLayerProperty(quint32 clipId, const QString& prop) {
    if (!session_ || clipId == 0) return;
    int track = -1;
    bool isAudio = false;
    if (auto snap = session_->snapshot()) {
        for (const auto* tracks : {&snap->videoTracks(), &snap->audioTracks()})
            for (size_t i = 0; i < tracks->size(); ++i)
                for (const auto& c : (*tracks)[i]->clips_)
                    if (c->id == clipId) { track = int(i); isAudio = tracks == &snap->audioTracks(); }
    }
    if (track < 0) return;
    if (session_->resetLayerProperty(TrackId(track), isAudio, prop.toStdString())) {
        logEdit(QStringLiteral("Capa %1%2 · %3 al valor de fábrica").arg(isAudio ? "A" : "V").arg(track + 1).arg(propLabel(prop)));
        publish();
    }
}

// El posterize temporal del clip.
void PreviewWorker::setPosterizeFps(quint32 clipId, double fps) {
    if (!session_) return;
    session_->setPosterizeFps(clipId, float(fps));
    logEdit(QStringLiteral("%1 · posterize temporal %2").arg(clipLabel(clipId))
                .arg(fps > 0 ? QStringLiteral("%1 fps").arg(fps, 0, 'g', 3) : QStringLiteral("desactivado")));
    publish();
}

// Convierte la capa en 3D (o la deja en 2D).
void PreviewWorker::setLayer3D(quint32 clipId, bool is3D) {
    if (!session_) return;
    session_->setLayer3D(clipId, is3D);
    logEdit(QStringLiteral("%1 · %2").arg(clipLabel(clipId))
                .arg(is3D ? tr("capa 3D") : tr("capa 2D")));
    publish();
}

void PreviewWorker::setLayerAcceptLights(quint32 clipId, bool accept) {
    if (!session_) return;
    session_->setLayerAcceptLights(clipId, accept);
    logEdit(QStringLiteral("%1 · %2").arg(clipLabel(clipId))
                .arg(accept ? tr("recibe luz 3D") : tr("no recibe luz 3D")));
    publish();
}

void PreviewWorker::setCameraEnabled(bool enabled) {
    if (!session_) return;
    // Fase B1: la cámara activa (la capa de cámara si el proyecto la tiene ✓).
    if (session_->setCameraEnabled(enabled, position_))
        logEdit(enabled ? tr("Cámara 3D activada") : tr("Cámara 3D desactivada"));
    publish();
}

void PreviewWorker::setCameraDof(bool enabled, int irisSides) {
    if (!session_) return;
    if (session_->setCameraDof(enabled, irisSides, position_)) {
        logEdit(enabled ? tr("Profundidad de campo activada") : tr("Profundidad de campo desactivada"));
        publish();
    }
}

// Fase B1 · La CAPA DE CÁMARA: se crea en la pista de cámara (una sola, la
// primera vez) cubriendo el tramo que piden (por defecto, toda la duración
// fija de la composición, o 5 s si la duración es automática), con los
// valores de cámara que traigan las opciones (los mismos nombres de
// set_camera). Los cambios siguientes van con set_camera ✓.
void PreviewWorker::addCamera(const QVariantMap& opts) {
    if (!session_) return;
    const QString err = tr("Unión no válida: la duración debe estar entre 0.2 s y 24 h.");
    const TimeUs start = opts.contains(QStringLiteral("startUs")) ? std::max<TimeUs>(0, opts.value(QStringLiteral("startUs")).toLongLong()) : 0;
    TimeUs dur = opts.contains(QStringLiteral("durationUs")) ? opts.value(QStringLiteral("durationUs")).toLongLong() : 0;
    if (dur <= 0) dur = fixedDurUs_ > 0 ? TimeUs(fixedDurUs_) : std::max<TimeUs>(5'000'000, contentDurUs_);
    dur = std::clamp<TimeUs>(dur, 200'000, TimeUs(24) * 3600 * 1'000'000);
    Camera3DData with;
    static const char* kNames[] = {"pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z",
                                   "rot_x", "rot_y", "rot_z", "fov",
                                   "dof_focus", "dof_aperture", "dof_blur", "iris_rotation"};
    for (const char* n : kNames) {
        const QString key = QString::fromLatin1(n);
        if (!opts.contains(key)) continue;
        float v = float(opts.value(key).toDouble());
        if (Property<float>* p = camera3DPropByName(with, key.toStdString(), &v); p && std::isfinite(v))
            p->setKeys({{0, v, Interp::Linear}});
    }
    if (opts.contains(QStringLiteral("dof")) || opts.contains(QStringLiteral("iris_sides"))) {
        with.enabled = true;
        with.dofEnabled = opts.value(QStringLiteral("dof"), opts.value(QStringLiteral("iris_sides"), 0).toInt() >= 3).toBool();
        const int sides = opts.value(QStringLiteral("iris_sides")).toInt();
        with.irisSides = sides >= 3 ? std::min(sides, 10) : 0;
    }
    const bool hadCamera = [&] {
        auto snap = session_->snapshot();
        for (auto& t : snap->videoTracks()) if (t->type() == TrackType::Camera) return true;
        return false;
    }();
    const ClipId id = session_->addCameraLayer(start, dur, &with);
    if (!id) { emit notice(err, true); return; }
    if (!hadCamera)
        logEdit(tr("Capa de cámara nueva: la cámara 3D es ahora una capa más (se anima y se emparenta como las demás)"));
    else
        logEdit(tr("Capa de cámara nueva en %1 s, %2 s (clip %3)")
                    .arg(double(start) / 1e6, 0, 'f', 2).arg(double(dur) / 1e6, 0, 'f', 2).arg(id));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::setCameraProperty(const QString& prop, double value) {
    if (!session_) return;
    if (session_->setCameraProperty(prop.toStdString(), float(value), position_)) {
        logEdit(QStringLiteral("Cámara 3D · %1 = %2").arg(prop).arg(value, 0, 'g', 4));
        publish();
    }
}

void PreviewWorker::setLightEnabled(bool enabled) {
    if (!session_) return;
    session_->setLightEnabled(enabled);
    logEdit(enabled ? tr("Luz 3D activada") : tr("Luz 3D desactivada"));
    publish();
}

void PreviewWorker::setLightProperty(const QString& prop, double value) {
    if (!session_) return;
    if (session_->setLightProperty(prop.toStdString(), float(value), position_)) {
        logEdit(QStringLiteral("Luz 3D · %1 = %2").arg(prop).arg(value, 0, 'g', 4));
        publish();
    }
}

void PreviewWorker::addLightLayer(const QVariantMap& opts) {
    if (!session_) return;
    Light3DData ld;
    ld.enabled = true;
    auto setOpt = [&](const char* k, Property<float>& p) {
        const QString key = QString::fromLatin1(k);
        if (opts.contains(key)) p.setKeys({{0, float(opts.value(key).toDouble()), Interp::Linear}});
    };
    setOpt("light_type", ld.lightType);
    setOpt("pos_x", ld.posX); setOpt("pos_y", ld.posY); setOpt("pos_z", ld.posZ);
    setOpt("poi_x", ld.poiX); setOpt("poi_y", ld.poiY); setOpt("poi_z", ld.poiZ);
    setOpt("intensity", ld.intensity); setOpt("ambient", ld.ambient);
    setOpt("specular", ld.specular); setOpt("cone_angle", ld.coneAngle);
    setOpt("cone_feather", ld.coneFeather); setOpt("fill_intensity", ld.fillIntensity);
    setOpt("color_r", ld.colorR); setOpt("color_g", ld.colorG); setOpt("color_b", ld.colorB);
    setOpt("casts_shadows", ld.castsShadows); setOpt("shadow_darkness", ld.shadowDarkness);
    const TimeUs dur = opts.contains(QStringLiteral("durationUs"))
        ? std::max<TimeUs>(200'000, opts.value(QStringLiteral("durationUs")).toLongLong())
        : std::max<TimeUs>(5'000'000, contentDurUs_);
    const ClipId id = session_->addLightLayer(position_, dur, &ld);
    if (!id) return;
    logEdit(QStringLiteral("Capa de Luz 3D añadida en %1 s").arg(double(position_) / 1e6, 0, 'f', 2));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::setLightLayerProperty(quint32 clipId, const QString& prop, double value) {
    if (!session_ || clipId == 0) return;
    if (session_->setLightLayerProperty(clipId, prop.toStdString(), float(value), position_)) {
        publish();
    }
}

void PreviewWorker::orbitCamera(double dYawDeg, double dPitchDeg) {
    if (!session_) return;
    if (session_->orbitCamera(float(dYawDeg), float(dPitchDeg), position_)) {
        publish();
    }
}

void PreviewWorker::panCamera(double dxPx, double dyPx) {
    if (!session_) return;
    if (session_->panCamera(float(dxPx), float(dyPx), position_)) {
        publish();
    }
}

void PreviewWorker::dollyCamera(double dzPx) {
    if (!session_) return;
    if (session_->dollyCamera(float(dzPx), position_)) {
        publish();
    }
}

void PreviewWorker::nudgeClip(quint32 clipId, double dx, double dy, double pixels) {
    if (!session_) return;
    // El paso, en la fracción del lienzo que usa la posición: un píxel de la
    // composición (con ⇧, diez).
    const double stepX = pixels / std::max(1, int(compW_));
    const double stepY = pixels / std::max(1, int(compH_));
    if (session_->nudgeClip(clipId, dx, dy, stepX, stepY, position_)) {
        logEdit(QStringLiteral("%1 · posición %2,%3").arg(clipLabel(clipId))
                    .arg(dx != 0 ? QStringLiteral("%1").arg(dx * pixels, 0, 'g', 3) : QStringLiteral("—"))
                    .arg(dy != 0 ? QStringLiteral("%1").arg(dy * pixels, 0, 'g', 3) : QStringLiteral("—")));
        publish();
    }
}

void PreviewWorker::toggleKeyframe(quint32 clipId, int fxIndex, const QString& prop) {
    if (!session_) return;
    if (fxIndex == -2) {
        if (session_->toggleCameraKeyframe(prop.toStdString(), position_)) {
            logEdit(QStringLiteral("Keyframe de cámara 3D · %1 en %2").arg(prop, secs(position_)));
            publish();
        }
        return;
    }
    if (fxIndex == -3) {
        const bool ch = clipId > 0
            ? session_->toggleLightLayerKeyframe(clipId, prop.toStdString(), position_)
            : session_->toggleLightKeyframe(prop.toStdString(), position_);
        if (ch) {
            logEdit(QStringLiteral("Keyframe de luz 3D · %1 en %2").arg(prop, secs(position_)));
            publish();
        }
        return;
    }
    if (session_->toggleKeyframe(clipId, fxIndex, prop.toStdString(), position_)) {
        logEdit(QStringLiteral("Keyframe de %1 alternado en %2%3 en %4").arg(propLabel(prop), clipLabel(clipId))
                    .arg(fxIndex < 0 ? QString() : QStringLiteral(" (efecto n.º %1)").arg(fxIndex + 1)).arg(secs(position_)));
        publish();
    }
}

// Pone (o quita) el keyframe de varias propiedades del clip en el cabezal
// como UN solo paso de deshacer y una sola línea en el log.
void PreviewWorker::toggleKeyframes(quint32 clipId, const QStringList& props, bool adding) {
    if (!session_ || props.isEmpty()) return;
    session_->beginGesture();
    QStringList done;
    for (const QString& p : props)
        if (session_->toggleKeyframe(clipId, -1, p.toStdString(), position_)) done << propLabel(p);
    session_->endGesture(!done.isEmpty());
    if (done.isEmpty()) return;
    logAt(AppLog::Info, "Edición", QStringLiteral("%1 keyframes en %2 a %3: %4")
        .arg(adding ? QStringLiteral("Puestos") : QStringLiteral("Quitados"), clipLabel(clipId), secs(position_), done.join(", ")));
    publish();
}

void PreviewWorker::resetProperty(quint32 clipId, int fxIndex, const QString& prop) {
    if (!session_) return;
    if (fxIndex == -2) {
        if (session_->resetCameraProperty(prop.toStdString())) {
            logEdit(QStringLiteral("Cámara 3D · %1 vuelve al valor de fábrica").arg(prop));
            publish();
        }
        return;
    }
    if (fxIndex == -3) {
        const bool ch = clipId > 0
            ? session_->resetLightLayerProperty(clipId, prop.toStdString())
            : session_->resetLightProperty(prop.toStdString());
        if (ch) {
            logEdit(QStringLiteral("Luz 3D · %1 vuelve al valor de fábrica").arg(prop));
            publish();
        }
        return;
    }
    if (session_->resetProperty(clipId, fxIndex, prop.toStdString())) {
        logEdit(QStringLiteral("%1 de %2 vuelve al valor de fábrica").arg(propLabel(prop), clipLabel(clipId)));
        publish();
    }
}

// ── miniaturas de efectos ─────────────────────────────────────────────
void PreviewWorker::requestFxThumbs(quint32 clipId) {
    if (!session_) return;
    thumbClip_ = resolveClip(clipId);
    thumbTime_ = position_;
    if (!thumbClip_) { thumbQueue_.clear(); return; }
    // Mismo clip, mismo fotograma y el clip sin cambios: las miniaturas ya valen.
    {
        auto snap = session_->snapshot();
        const Clip* c = EditSession::findClip(*snap, thumbClip_);
        QString sig = QStringLiteral("%1|%2").arg(thumbClip_).arg(qint64(double(thumbTime_) * fps_ / 1e6));
        if (c) {
            sig += QStringLiteral("|%1|%2|%3|%4").arg(c->sourceId).arg(c->in).arg(c->start).arg(c->fxChain.size());
            for (auto& e : c->fxChain) {
                sig += QString::fromStdString(e->typeName());
                for (auto& [n, p] : e->params()) sig += QStringLiteral(":%1=%2/%3").arg(QString::fromStdString(n)).arg(p->defaultValue()).arg(p->keys().size());
            }
            sig += QStringLiteral("|%1,%2,%3,%4,%5").arg(c->px.evaluate(thumbTime_)).arg(c->py.evaluate(thumbTime_)).arg(c->sx.evaluate(thumbTime_)).arg(c->rot.evaluate(thumbTime_)).arg(c->opacity.evaluate(thumbTime_));
        }
        if (sig == thumbSig_) return;
        thumbSig_ = sig;
    }
    thumbQueue_.clear();
    for (auto& n : EffectRegistry::names()) if (!internalEffect(n)) thumbQueue_ << QString::fromStdString(n);
    thumbTotal_ = int(thumbQueue_.size());
    thumbClock_.restart();
}

void PreviewWorker::renderThumb(const QString& name) {
    // Copia del proyecto con el efecto añadido al final de la cadena del clip:
    // así la miniatura muestra cómo quedaría SU clip, con lo que ya lleva.
    auto snap = session_->snapshot();
    Timeline copy(*snap);
    Clip* c = const_cast<Clip*>(EditSession::findClip(copy, thumbClip_));
    if (!c) { thumbQueue_.clear(); return; }
    auto fx = EffectRegistry::create(name.toStdString(), *ctx_);
    if (!fx || !fx->isValid()) return;
    c->fxChain.push_back(std::move(fx));
    // Solo ese clip: las demás capas taparían el efecto en la miniatura.
    for (auto* tracks : {&copy.videoTracks()})
        for (auto& t : *tracks) for (auto& other : t->clips_) if (other.get() != c) other->hidden = true;
    const TimeUs at = std::clamp<TimeUs>(thumbTime_, c->start, c->end() - 1);
    gpuGate_.lockVisor();   // el relevo con la exportación (misma GPU)
    const uint64_t v = renderer_->render(copy, at);
    const bool ok = v && renderer_->wait(v) && readbackRgba(*ctx_, renderer_->target(), pixels_);
    gpuGate_.unlockVisor();
    if (!ok) return;
    QImage img(pixels_.data(), int(w_), int(h_), int(w_) * 4, QImage::Format_RGBA8888_Premultiplied);
    emit fxThumbReady(name, img.scaled(224, 126, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    dirty_ = true;      // el destino de dibujo se reutilizó: el visor vuelve a su fotograma
}

// ── transiciones ──────────────────────────────────────────────────────
void PreviewWorker::setTransition(quint32 aId, quint32 bId, int type, qint64 durUs, int align) {
    if (!session_) return;
    session_->setTransition(aId, bId, type, durUs, align);
    auto snap = session_->snapshot();
    const Clip* a = EditSession::findClip(*snap, aId);
    logEdit(QStringLiteral("Transición «%1» entre %2 y %3 (%4, %5)").arg(transitionName(type), clipLabel(aId), clipLabel(bId), secs(durUs),
            a && a->transitionAlign ? QStringLiteral("centrada en el corte") : QStringLiteral("al final del primero")));
    publish();
}

void PreviewWorker::setTrackLocked(int index, bool isAudio, bool locked) {
    if (!session_ || index < 0) return;
    session_->setTrackLocked(TrackId(index), locked, isAudio);
    logEdit(QStringLiteral("Pista %1%2 %3").arg(isAudio ? "A" : "V").arg(index + 1).arg(locked ? QStringLiteral("bloqueada") : QStringLiteral("desbloqueada")));
    publish();
}

void PreviewWorker::setTrackMuted(int index, bool isAudio, bool muted) {
    if (!session_ || index < 0) return;
    session_->setTrackMuted(TrackId(index), muted, isAudio);
    logEdit(QStringLiteral("Pista %1%2 %3").arg(isAudio ? "A" : "V").arg(index + 1).arg(muted ? QStringLiteral("silenciada") : QStringLiteral("con sonido")));
    publish();
}

void PreviewWorker::setLayerTransition(int index, bool in, int type, double seconds) {
    if (!session_ || index < 0 || type < 0 || type >= kLayerTransitionCount || !std::isfinite(seconds)) return;
    if (!session_->setLayerTransition(TrackId(index), in, LayerTransition(type), TimeUs(seconds * 1e6))) return;
    static const char* const kNames[] = {"ninguna", "fundido", "desde la izquierda", "desde la derecha",
                                         "desde arriba", "desde abajo", "zoom"};
    logEdit(QStringLiteral("Capa V%1: %2 %3 (%4 s)").arg(index + 1).arg(in ? QStringLiteral("entrada") : QStringLiteral("salida"))
                .arg(QString::fromLatin1(kNames[type])).arg(seconds, 0, 'f', 2));
    publish();
}

void PreviewWorker::setTrackDucked(int index, bool isAudio, bool ducked) {
    if (!session_ || index < 0) return;
    session_->setTrackDucked(TrackId(index), ducked, isAudio);
    logEdit(QStringLiteral("Pista %1%2 %3").arg(isAudio ? "A" : "V").arg(index + 1)
                .arg(ducked ? QStringLiteral("cede (la voz la baja)") : QStringLiteral("ya no cede")));
    publish();
}

void PreviewWorker::clearTransition(quint32 aId, quint32 bId) {
    if (!session_) return;
    session_->clearTransition(aId, bId);
    logEdit(QStringLiteral("Transición quitada entre %1 y %2").arg(clipLabel(aId), clipLabel(bId)));
    publish();
}

// Los tipos que entiende el motor: 1 = fundido (FrameRenderer pondera la
// opacidad) y 102–141 = ramas de shaders/copy.frag.
static QList<int> transitionTypes() {
    QList<int> t{1};
    for (int i = 102; i <= 141; ++i) t << i;
    return t;
}

void PreviewWorker::requestTransitionThumbs(quint32 aId, quint32 bId, qint64 durUs) {
    if (!session_) return;
    transA_ = aId; transB_ = bId; transDur_ = durUs;
    transQueue_ = transitionTypes();
    transTotal_ = int(transQueue_.size());
    transClock_.restart();
}

void PreviewWorker::renderTransitionThumb(int type) {
    // Copia del proyecto con ESA transición entre a y b, dibujada a mitad del
    // cruce (progreso 0,5), solo con la pista de esos dos clips a la vista.
    auto snap = session_->snapshot();
    Timeline copy(*snap);
    Clip* a = const_cast<Clip*>(EditSession::findClip(copy, transA_));
    Clip* b = const_cast<Clip*>(EditSession::findClip(copy, transB_));
    if (!a || !b || b->start != a->end()) { transQueue_.clear(); return; }
    const TimeUs dur = std::max<TimeUs>(1, std::min({TimeUs(transDur_), a->duration, b->duration}));
    if (a->transitionOutType == 0) a->transitionAlign = 1;   // una nueva nace centrada
    a->transitionOutType = type;
    a->transitionOutDurationUs = dur;
    b->transitionInLeadUs = a->transitionAlign ? 0 : dur;
    for (auto& t : copy.videoTracks())
        for (auto& other : t->clips_) if (other.get() != a && other.get() != b) other->hidden = true;
    gpuGate_.lockVisor();   // el relevo con la exportación (misma GPU)
    const uint64_t v = renderer_->render(copy, a->end() - a->transitionBefore() + dur / 2);
    const bool ok = v && renderer_->wait(v) && readbackRgba(*ctx_, renderer_->target(), pixels_);
    gpuGate_.unlockVisor();
    if (!ok) return;
    QImage img(pixels_.data(), int(w_), int(h_), int(w_) * 4, QImage::Format_RGBA8888_Premultiplied);
    emit fxThumbReady(QStringLiteral("tr_%1").arg(type), img.scaled(224, 126, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    dirty_ = true;
}

void PreviewWorker::undo() {
    if (!session_) return;
    if (session_->undo()) { logAt(AppLog::Info, "Edición", QStringLiteral("Deshacer")); publish(); } else emit notice(tr("No hay nada que deshacer."), false);
}
void PreviewWorker::redo() {
    if (!session_) return;
    if (session_->redo()) { logAt(AppLog::Info, "Edición", QStringLiteral("Rehacer")); publish(); } else emit notice(tr("No hay nada que rehacer."), false);
}

// El nombre del próximo paso: el registro de órdenes lo manda con el título
// de la orden que se va a ejecutar.
void PreviewWorker::setPendingUndoLabel(const QString& label) {
    if (!session_) return;
    session_->setPendingUndoLabel(label.toStdString());
}

// Las fuentes de VIDEO que usa una línea de tiempo: la exportación tiene que
// leerlas del ORIGINAL (el visor, del proxy ✓).
static void collectVideoSources(const Timeline& tl, std::set<SourceId>& out) {
    // Solo pistas de video: las pistas de audio nunca pasan por el dibujante
    // de video (su sonido se mezcla aparte con lineaAudio + rutas).
    for (const auto& track : tl.videoTracks())
        for (const auto& c : track->clips_)
            if (c->sourceType == SourceType::Video) out.insert(c->sourceId);
}

// ── exportar ──────────────────────────────────────────────────────────
// Registra una imagen de disco como medio: la sube a la GPU y la deja en la
// biblioteca (para las imágenes embebidas de un Lottie importado).
SourceId PreviewWorker::registerImageFile(const QString& path, QString* why) {
    QImage img(path);
    if (img.isNull()) { if (why) *why = tr("No se pudo leer la imagen %1").arg(QFileInfo(path).fileName()); return 0; }
    if (img.format() != QImage::Format_RGBA8888) img = img.convertToFormat(QImage::Format_RGBA8888);
    const SourceId id = renderer_->addImage(reinterpret_cast<const uint8_t*>(img.constBits()),
                                            uint32_t(img.width()), uint32_t(img.height()));
    if (!id) { if (why) *why = tr("No se pudo subir la imagen a la GPU."); return 0; }
    sources_[id] = {QFileInfo(path).fileName(), "image", 0,
                    QStringLiteral("%1×%2").arg(img.width()).arg(img.height()),
                    QFileInfo(path).absoluteFilePath()};
    return id;
}

// La pose de un estilo de animación, calculada por el MOTOR (no por el QML):
// se aplica la animación a una copia del clip y se evalúa en el instante
// pedido. Es la misma función que usa el render, así que la miniatura de la
// interfaz y el resultado dibujado no pueden discrepar.
QVariantMap PreviewWorker::animationPose(quint32 clipId, const QString& style, double phase,
                                         int mode, double cycleSec, double amt) {
    QVariantMap out;
    if (!session_ || style.isEmpty()) return out;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return out;

    // Una copia del clip con la duración del tramo que se está previsualizando:
    // así la fase (0..1) mapea directo a los tiempos de las claves.
    auto copy = c->deepCopy();
    const double dur = (mode == 2 && cycleSec > 0.05) ? cycleSec : 1.0;
    copy->start = 0;
    copy->duration = TimeUs(std::llround(dur * 1e6));
    copy->timeMap.setConstant(1.0);

    AnimSpec spec;
    if (mode == 1) { spec.out = style; spec.outDur = dur; }
    else if (mode == 2) { spec.loop = style; spec.loopAmt = amt; }
    else { spec.in = style; spec.inDur = dur; }

    // applyAnimation() no usa el contexto de Vulkan (la "máquina de escribir"
    // es una máscara que se aplica en el dibujado del texto).
    applyAnimation(*copy, spec, nullptr, QRectF(), 0);

    const TimeUs t = TimeUs(std::llround(std::clamp(phase, 0.0, 1.0) * dur * 1e6));
    const float px = copy->px.evaluate(t), py = copy->py.evaluate(t);
    const float sx = copy->sx.evaluate(t), sy = copy->sy.evaluate(t);
    const float rot = copy->rot.evaluate(t), op = copy->opacity.evaluate(t);
    // El motor trabaja en NDC (-1..1) y el QML en fracción del lienzo.
    out["x"] = double(px) * 0.5;
    out["y"] = double(py) * 0.5;
    // La escala va separada en x e y (el motor las tiene separadas); "s" es el
    // factor uniforme que la interfaz usa como referencia.
    out["s"] = 1.0;
    out["sx"] = double(sx);
    out["sy"] = double(sy);
    out["r"] = double(rot) * 180.0 / M_PI;
    out["o"] = double(op);
    return out;
}

// Importar una animación Lottie: el documento se convierte en capas del
// proyecto actual (cada capa de Lottie es una pista, como en el modo capas).
void PreviewWorker::startLottieImport(const QString& path) {
    if (!mainSession_ || path.isEmpty()) {
        emit lottieImported(false, path, tr("No hay proyecto donde importar."), 0, {});
        return;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        emit lottieImported(false, path, tr("No se pudo leer %1: %2").arg(path, f.errorString()), 0, {});
        return;
    }
    const QByteArray bytes = f.readAll();
    f.close();

    // Los assets embebidos se escriben junto al archivo importado.
    const QString dir = QFileInfo(path).absolutePath() + QStringLiteral("/lottie_assets");
    QDir().mkpath(dir);

    lottie::ImportOptions opt;
    opt.assetDir = dir.toStdString();
    // Las capas SÓLIDAS de Lottie (un rectángulo de color) no tienen tipo
    // propio en nuestro modelo: se genera la imagen y se importa como imagen.
    // Las formas vectoriales de Lottie se dibujan aquí (QPainter sabe
    // trazar Bézier) y entran en el proyecto como una imagen.
    opt.makeShape = [this](const lottie::ShapeSet& set, uint32_t w, uint32_t h) -> uint32_t {
        if (set.draws.empty() || w == 0 || h == 0) return 0;
        QImage img(int(w), int(h), QImage::Format_RGBA8888);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        // Un pincel de color plano.
        auto solidBrush = [](uint32_t c) {
            return QBrush(QColor(int((c >> 16) & 0xFF), int((c >> 8) & 0xFF), int(c & 0xFF)), Qt::SolidPattern);
        };
        // Un pincel de degradado (lineal o radial), con sus paradas y las
        // alfas de la cola de opacidad ✓ (los archivos que la llevan ✓). El
        // radio del radial es la distancia p0→p1 ✓ (así lo lee Lottie ✓).
        auto gradientBrush = [](const lottie::Gradient& g) {
            QBrush b{QColor(Qt::black)};
            if (g.stops.empty()) return b;
            QGradient* qg = (g.kind == lottie::Gradient::Kind::Radial)
                ? static_cast<QGradient*>(new QRadialGradient(QPointF(g.x0, g.y0),
                                        qMax(1.0, std::hypot(g.x1 - g.x0, g.y1 - g.y0))))
                : static_cast<QGradient*>(new QLinearGradient(QPointF(g.x0, g.y0), QPointF(g.x1, g.y1)));
            for (const auto& st : g.stops)
                qg->setColorAt(std::clamp(st.pos, 0.f, 1.f),
                               QColor(int((st.color >> 16) & 0xFF), int((st.color >> 8) & 0xFF), int(st.color & 0xFF),
                                      int(std::clamp(st.alpha, 0.f, 1.f) * 255.0 + 0.5)));
            b = QBrush(*qg);
            delete qg;
            return b;
        };
        // El trazado de una forma, como lo entiende QPainter.
        auto toPainterPath = [](const lottie::ShapePath& sp) {
            QPainterPath qp;
            if (sp.vertices.empty()) return qp;
            const auto& v = sp.vertices;
            qp.moveTo(v[0].x, v[0].y);
            for (size_t i = 1; i < v.size(); ++i) {
                const auto& prev = v[i - 1];
                const auto& cur = v[i];
                qp.cubicTo(prev.x + prev.outX, prev.y + prev.outY,
                          cur.x + cur.inX, cur.y + cur.inY, cur.x, cur.y);
            }
            if (v[0].closed) qp.closeSubpath();
            return qp;
        };
        for (const lottie::ShapeDraw& d : set.draws) {
            // La fusión de caminos: la operación booleana entre los operandos
            // (unión, resta, intersección o exclusión).
            if (d.kind == lottie::ShapeDraw::Kind::Merge) {
                if (d.operands.empty()) continue;
                QPainterPath merged = toPainterPath(d.operands[0]);
                for (size_t i = 1; i < d.operands.size(); ++i) {
                    const QPainterPath op = toPainterPath(d.operands[i]);
                    switch (d.mergeOp) {
                        case lottie::ShapeDraw::MergeOp::Subtract: merged = merged.subtracted(op); break;
                        case lottie::ShapeDraw::MergeOp::Intersect: merged = merged.intersected(op); break;
                        case lottie::ShapeDraw::MergeOp::Exclude:
                            // Exclusión: la unión menos la intersección.
                            merged = merged.united(op).subtracted(merged.intersected(op));
                            break;
                        default: merged = merged.united(op); break;
                    }
                }
                if (merged.isEmpty()) continue;
                if (d.hasFill) {
                    const QBrush br = d.hasGradient ? gradientBrush(d.gradient) : solidBrush(d.fillColor);
                    p.setPen(Qt::NoPen);
                    p.setBrush(br);
                    p.setOpacity(d.fillOpacity);
                    p.drawPath(merged);
                    p.setOpacity(1);
                }
                if (d.hasStroke) {
                    p.setBrush(Qt::NoBrush);
                    QPen pen(solidBrush(d.strokeColor), std::max(1.0, double(d.strokeWidth)));
                    pen.setCapStyle(Qt::RoundCap);
                    pen.setJoinStyle(Qt::RoundJoin);
                    p.setPen(pen);
                    p.setOpacity(d.strokeOpacity);
                    p.drawPath(merged);
                    p.setOpacity(1);
                }
                continue;
            }
            if (d.path.vertices.empty()) continue;
            QPainterPath path;
            const auto& v = d.path.vertices;
            path.moveTo(v[0].x, v[0].y);
            for (size_t i = 1; i < v.size(); ++i) {
                const auto& prev = v[i - 1];
                const auto& cur = v[i];
                path.cubicTo(prev.x + prev.outX, prev.y + prev.outY,
                            cur.x + cur.inX, cur.y + cur.inY, cur.x, cur.y);
            }
            if (v[0].closed) path.closeSubpath();
            const bool grad = d.kind == lottie::ShapeDraw::Kind::GradientFill ||
                              d.kind == lottie::ShapeDraw::Kind::GradientStroke;
            const QBrush brush = grad ? gradientBrush(d.gradient) : solidBrush(d.color);
            if (d.kind == lottie::ShapeDraw::Kind::Fill || d.kind == lottie::ShapeDraw::Kind::GradientFill) {
                p.setPen(Qt::NoPen);
                p.setBrush(brush);
                p.setOpacity(d.opacity);
                p.drawPath(path);
            } else {
                p.setBrush(Qt::NoBrush);
                QPen pen(brush, d.strokeWidth);
                pen.setCapStyle(Qt::RoundCap);
                pen.setJoinStyle(Qt::RoundJoin);
                p.setPen(pen);
                p.setOpacity(d.opacity);
                p.drawPath(path);
            }
        }
        p.end();
        {   // Dónde quedó dibujado (útil si la forma no aparece donde se espera).
            float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
            for (const auto& d : set.draws) for (const auto& v : d.path.vertices) {
                mnx = std::min(mnx, v.x); mxx = std::max(mxx, v.x);
                mny = std::min(mny, v.y); mxy = std::max(mxy, v.y);
            }
            if (mnx < 1e8f)
                logAt(AppLog::Info, "Lottie", QStringLiteral("formas dibujadas en %1,%2 – %3,%4 (lienzo %5×%6)")
                      .arg(int(mnx)).arg(int(mny)).arg(int(mxx)).arg(int(mxy)).arg(w).arg(h));
        }
        const SourceId id = renderer_->addImage(reinterpret_cast<const uint8_t*>(img.constBits()), w, h);
        if (id) sources_[id] = {tr("Formas"), "image", 0,
                                 tr("Vectoriales · %1×%2").arg(w).arg(h),
                                 QStringLiteral("shapes:%1").arg(id)};
        return id;
    };
    opt.makeSolid = [this](uint32_t r, uint32_t g, uint32_t b, uint32_t sw, uint32_t sh) -> uint32_t {
        if (sw == 0 || sh == 0) return 0;
        QImage img(int(sw), int(sh), QImage::Format_RGBA8888);
        img.fill(QColor(int(r), int(g), int(b), 255));
        const SourceId id = renderer_->addImage(reinterpret_cast<const uint8_t*>(img.constBits()), sw, sh);
        if (id) sources_[id] = {tr("Sólida"), "image", 0,
                                 tr("%1×%2 · %3,%4,%5").arg(sw).arg(sh).arg(r).arg(g).arg(b),
                                 QStringLiteral("solid:%1").arg(id)};
        return id;
    };
    opt.registerSource = [this](const std::string& p) -> uint32_t {
        QString why;
        const SourceId id = registerImageFile(QString::fromStdString(p), &why);
        if (!id) logAt(AppLog::Warning, "Lottie", why);
        return id;
    };
    const lottie::ImportResult r = lottie::importLottie(std::string(bytes.constData(), size_t(bytes.size())), opt);
    if (!r.ok() || !r.timeline) {
        QStringList w;
        for (const auto& s : r.warnings) w << QString::fromStdString(s);
        emit lottieImported(false, path, tr("No se pudo importar el archivo Lottie."), 0, w);
        return;
    }

    // Las capas importadas se añaden al proyecto (un gesto = un paso de deshacer).
    int added = 0;
    const bool ok = mainSession_->edit([&](Timeline& tl) {
        for (const auto& srcTrack : r.timeline->videoTracks()) {
            if (srcTrack->clips_.empty()) continue;
            const TrackType tt = srcTrack->type() == TrackType::Text ? TrackType::Text : TrackType::Secondary;
            const TrackId tr = tl.addVideoTrack(tt);
            if (tr < 0) continue;
            for (const auto& c : srcTrack->clips_) {
                // deepCopy() (el constructor de copia de Clip es privado a
                // propósito: obliga a la copia completa con sus efectos).
                auto copy = c->deepCopy();
                copy->id = tl.nextClipId();
                tl.addClip(tr, std::move(copy), /*audio*/false, /*overwrite*/false);
                ++added;
            }
        }
        return true;
    });
    if (!ok) {
        emit lottieImported(false, path, tr("No se pudieron añadir las capas al proyecto."), 0, {});
        return;
    }
    publish();
    QStringList warns;
    for (const auto& s : r.warnings) warns << QString::fromStdString(s);
    logAt(AppLog::Info, "Lottie", QStringLiteral("%1 capas importadas de %2").arg(added).arg(path));
    for (const auto& s : warns) logAt(AppLog::Warning, "Lottie", s);
    emit lottieImported(true, path, tr("%1 capas importadas de %2").arg(added).arg(path), added, warns);
}

// Exportación a Lottie: un documento JSON con las capas, sus transformaciones
// y sus keyframes. Corre aquí (en el hilo del motor) porque la línea de tiempo
// vive en este hilo.
void PreviewWorker::startLottieExport(const QString& path) {
    if (!mainSession_ || path.isEmpty()) {
        emit lottieExported(false, path, tr("No hay proyecto que exportar."), 0, {});
        return;
    }
    lottie::ExportOptions opt;
    opt.width = uint32_t(std::max(16, compW_));
    opt.height = uint32_t(std::max(16, compH_));
    opt.fps = fps_ > 0 ? fps_ : 30.0;
    opt.name = projectPath_.isEmpty() ? std::string("Deathcore Studio")
                                       : QFileInfo(projectPath_).completeBaseName().toStdString();
    // Las imágenes se embeben como data URI: se leen del disco y se codifican
    // en PNG. Las generadas por el editor (carta de ajuste, insignia) no
    // tienen archivo: se avisa y se omiten.
    // Las formas se exportan como vectores (no como una imagen rasterizada):
    // el archivo pesa menos y se puede editar en cualquier programa. El GRUPO
    // entero: cada parte, con su trazado ya recortado ✓, su estilo (con sus
    // degradados ✓) y su grupo de Lottie ✓; el grupo con fusión, con su "mm" ✓.
    opt.shape = [this](const Clip& c, std::vector<lottie::ShapeGroup>& groups) -> bool {
        ShapeStyle st;
        if (!ShapeStyle::fromClip(c, &st)) return false;
        shapeStyleToLottieGroups(st, double(compW_), double(compH_), groups);
        return !groups.empty();
    };
    opt.image = [this](uint32_t sourceId, std::vector<uint8_t>& png, std::string& ext) -> bool {
        auto it = sources_.find(sourceId);
        if (it == sources_.end()) return false;
        const QString& path = it->second.path;
        if (path.isEmpty() || path.startsWith(QLatin1String("generated:"))) return false;
        QImage img(path);
        if (img.isNull()) return false;
        QBuffer buf;
        if (!buf.open(QIODevice::WriteOnly)) return false;
        if (!img.save(&buf, "PNG")) return false;
        const QByteArray bytes = buf.data();
        png.assign(bytes.constData(), bytes.constData() + bytes.size());
        ext = "png";
        return true;
    };
    const auto tl = mainSession_->snapshot();
    const lottie::ExportResult r = lottie::exportTimeline(*tl, opt);
    if (!r.ok()) {
        emit lottieExported(false, path, tr("No se pudo generar el documento Lottie."), 0, {});
        return;
    }
    // Escritura atómica: se escribe aparte y se sustituye de golpe, para no
    // dejar un .json a medias.
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit lottieExported(false, path, tr("No se pudo escribir %1: %2").arg(path, sf.errorString()), 0, {});
        return;
    }
    sf.write(QByteArray::fromStdString(r.json));
    if (!sf.commit()) {
        emit lottieExported(false, path, tr("No se pudo guardar %1: %2").arg(path, sf.errorString()), 0, {});
        return;
    }
    QStringList warns;
    for (const auto& w : r.warnings) warns << QString::fromStdString(w);
    logAt(AppLog::Info, "Lottie",
          QStringLiteral("%1 capas exportadas a %2").arg(r.layers).arg(path));
    for (const QString& w : warns)
        AppLog::post(AppLog::Warning, QStringLiteral("Lottie"), w);
    emit lottieExported(true, path,
                        tr("%1 capas exportadas a %2").arg(r.layers).arg(path), int(r.layers), warns);
}
// Exportación a FCPXML: la línea de tiempo como la abren Resolve y Premiere.
// Corre aquí (en el hilo del motor) porque la línea de tiempo vive en este
// hilo.
void PreviewWorker::startFcpxmlExport(const QString& path) {
    if (!mainSession_ || path.isEmpty()) {
        emit fcpxmlExported(false, path, tr("No hay proyecto que exportar."), 0, {});
        return;
    }
    fcpxml::ExportOptions opt;
    opt.width = uint32_t(std::max(16, compW_));
    opt.height = uint32_t(std::max(16, compH_));
    opt.fps = fps_ > 0 ? fps_ : 30.0;
    opt.name = projectPath_.isEmpty() ? std::string("Deathcore Studio")
                                       : QFileInfo(projectPath_).completeBaseName().toStdString();
    // La ruta en disco de cada medio: el <asset> del FCPXML la lleva
    // completa (file://) para que el otro editor encuentre el fichero.
    // Los medios que el editor genera (carta de ajuste, insignia) no
    // tienen archivo, y los que están en la biblioteca pero ya no están en
    // disco tampoco sirven: en ambos casos se avisa y el clip se omite.
    opt.source = [this](uint32_t sourceId, std::string& out) -> bool {
        auto it = sources_.find(sourceId);
        if (it == sources_.end()) return false;
        const QString& p = it->second.path;
        if (p.isEmpty() || p.startsWith(QLatin1String("generated:"))) return false;
        if (!QFileInfo::exists(p)) return false;
        out = p.toStdString();
        return true;
    };
    const auto tl = mainSession_->snapshot();
    const fcpxml::ExportResult r = fcpxml::exportTimeline(*tl, opt);
    if (!r.ok()) {
        emit fcpxmlExported(false, path, tr("No se pudo generar el documento FCPXML."), 0, {});
        return;
    }
    // Escritura atómica: se escribe aparte y se sustituye de golpe, para no
    // dejar un .fcpxml a medias.
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit fcpxmlExported(false, path, tr("No se pudo escribir %1: %2").arg(path, sf.errorString()), 0, {});
        return;
    }
    sf.write(QByteArray::fromStdString(r.xml));
    if (!sf.commit()) {
        emit fcpxmlExported(false, path, tr("No se pudo guardar %1: %2").arg(path, sf.errorString()), 0, {});
        return;
    }
    QStringList warns;
    for (const auto& w : r.warnings) warns << QString::fromStdString(w);
    logAt(AppLog::Info, "FCPXML",
          QStringLiteral("%1 clips exportados a %2").arg(r.clips).arg(path));
    for (const QString& w : warns)
        AppLog::post(AppLog::Warning, QStringLiteral("FCPXML"), w);
    emit fcpxmlExported(true, path,
                        tr("%1 clips exportados a %2").arg(r.clips).arg(path), int(r.clips), warns);
}

// ── exportar ──────────────────────────────────────────────────────────
// La exportación va en SEGUNDO PLANO (fase A2): el motor PREPARA el trabajo
// aquí, en su hilo (que es el único que puede leer el proyecto) y la cola lo
// BOMBEA en el suyo. Mientras corre, el motor sigue editando y dibujando el
// visor ✓; los dos se reparten la GPU con el relevo (gpuGate_) ✓ y los envíos
// los serializa el propio contexto de Vulkan ✓.
//
// Lo que NO cambia: lo que se exporta es una FOTO del proyecto del momento en
// que empieza (igual que antes ✓) y el archivo sale igual (el mismo codificador,
// el mismo audio, el mismo nombre) ✓.
void PreviewWorker::startExport(const QVariantMap& m) {
    if (!session_) return;
    if (exportRun_ || !exportPendientes_.isEmpty()) {
        // Ya hay una exportación en marcha: esta espera su turno. La prepara
        // el motor cuando llegue (en su hilo ✓, sin tocar el trabajo en curso).
        exportPendientes_.append(m);
        logAt(AppLog::Info, "Exportar",
              QStringLiteral("Exportación en cola (%1 en espera)").arg(exportPendientes_.size()));
        emit notice(tr("La exportación se ha añadido a la cola."), false);
        return;
    }
    prepararExport(m);
}

// Prepara un trabajo de exportación y lo encola. Todo esto pasa en el hilo
// del motor: la línea de tiempo es una foto del proyecto, las precomposiciones
// también, y el dibujo de exportación se monta con SU dibujante (otro tamaño,
// las mismas imágenes en la GPU y su propia tubería de decodificación).
bool PreviewWorker::prepararExport(const QVariantMap& m) {
    setPlaying(false);
    desktop::ExportSettings s;
    s.path = m.value("path").toString().toStdString();
    s.width = uint32_t(std::max(16, m.value("width", 1920).toInt()));
    s.height = uint32_t(std::max(16, m.value("height", 1080).toInt()));
    s.fps = std::max(1.0, m.value("fps", fps_).toDouble());
    s.format = m.value("format", "").toString().toStdString();
    s.hevc = m.value("hevc", false).toBool() || (s.format == "hevc");
    s.quality = m.value("quality", 1).toInt();
    s.audio = m.value("audio", true).toBool();
    s.ducking = ducking_;
    s.duckingAmount = float(duckingAmount_);
    // Normalización de sonoridad (EBU R128): el objetivo viene en LUFS
    // (−14 para redes, −16 para música, −23 para podcast).
    s.loudnessNormalize = m.value("loudness", false).toBool();
    s.loudnessTarget = float(m.value("loudnessTarget", -14.0).toDouble());
    s.loudnessCeiling = float(m.value("loudnessCeiling", -1.0).toDouble());
    // ProRes 4444 y OpenEXR aprovechan los 16 bits por canal del espacio flotante.
    s.wide = (s.format == "prores" || s.format == "exr") && floatWorkspace_;
    s.hdr = (s.format == "prores") && s.wide && projectTransfer() > 0;
    s.transfer = projectTransfer();

    const QString path = QString::fromStdString(s.path);
    if (s.path.empty()) {
        logAt(AppLog::Error, "Exportar", QStringLiteral("No se pudo empezar: falta el archivo de destino"));
        emit exportFinished(false, path, tr("falta el archivo de destino"));
        return false;
    }
    // Con espacio flotante el export usa el destino de display de 16 bits
    // (no se lee el lienzo RGBA16F: esa copia se cuelga en MoltenVK).
    QDir().mkpath(QFileInfo(path).absolutePath());

    auto run = std::make_unique<desktop::ExportRun>();
    run->ajustes = s;
    // El proyecto entero, aunque haya una precomposición abierta ✓.
    run->linea = mainSession_->snapshot();
    s.startUs = std::max<qint64>(0, m.value("start", 0).toLongLong());
    const qint64 end = m.value("end", 0).toLongLong();
    s.endUs = end > s.startUs ? end : (fixedDurUs_ > 0 ? fixedDurUs_ : run->linea->duration());
    run->ajustes = s;
    // El SONIDO: el proyecto con las precomposiciones sustituidas por sus
    // clips (el mezclador no sabe de precomposiciones ✓).
    run->lineaAudio = flattenForAudio(run->linea);
    // Los archivos de las fuentes (el audio del exportador los abre por su
    // cuenta ✓).
    for (auto& [id, src] : sources_) if (!src.path.isEmpty()) run->rutas[id] = src.path.toStdString();
    // Las precomposiciones: foto de sus líneas de tiempo ✓. El trabajo las
    // dibuja con SUS dibujantes: los del visor no se tocan ✓.
    for (auto& [id, comp] : comps_) if (comp.session) run->lineasComp[id] = comp.session->snapshot();
    // Los ORIGINALES de las fuentes de video que usa el trabajo. El visor
    // sigue leyendo su proxy mientras la exportación lee el original, a la
    // vez ✓ (antes, con la tubería compartida, había que cambiar el archivo
    // de la fuente en los límites de la exportación y el visor se quedaba
    // sin proxy justo mientras se exportaba ✗).
    std::set<SourceId> usadas;
    collectVideoSources(*run->linea, usadas);
    for (auto& [id, tl] : run->lineasComp) collectVideoSources(*tl, usadas);
    std::map<SourceId, std::string> originales;
    for (SourceId id : usadas) {
        auto it = sources_.find(id);
        if (it != sources_.end() && it->second.kind == QLatin1String("video") && !it->second.path.isEmpty())
            originales[id] = it->second.path.toStdString();
    }
    // El fondo del lienzo y el relevo con el visor.
    run->fondo[0] = float(bgColor_.redF());
    run->fondo[1] = float(bgColor_.greenF());
    run->fondo[2] = float(bgColor_.blueF());
    run->fondo[3] = float(bgColor_.alphaF());
    run->relevo = &gpuGate_;
    run->cancelar = std::make_shared<std::atomic_bool>(false);
    // El progreso llega en tandas (cada 120 ms ✓ como antes); lo emite el
    // hilo de la cola y Qt lo entrega al hilo de la interfaz ✓.
    run->progreso = [this](int64_t hecho, int64_t total, double fps, double eta, int64_t bytes) {
        emit exportProgress(hecho, total, fps, eta, bytes);
    };

    if (!run->preparar(*ctx_, assets_.toStdString(), *renderer_, originales)) {
        const QString why = QString::fromStdString(run->motivo);
        logAt(AppLog::Error, "Exportar", QStringLiteral("No se pudo empezar: %1").arg(why));
        emit exportFinished(false, path, why);
        return false;
    }
    exportRun_ = std::move(run);
    const QString enc = QStringLiteral("%1%2").arg(QString::fromStdString(exportRun_->exportador.videoEncoderName()),
        s.audio ? QStringLiteral(" + %1").arg(QString::fromStdString(exportRun_->exportador.audioEncoderName())) : QString());
    logAt(AppLog::Info, "Exportar", QStringLiteral("Exportando %1 s a %2×%3, %4 fps, %5 %6 Mb/s (%7) → %8")
        .arg(double(s.endUs - s.startUs) / 1e6, 0, 'f', 2).arg(s.width).arg(s.height).arg(s.fps, 0, 'g', 5)
        .arg(s.hevc ? "HEVC" : "H.264").arg(double(desktop::exportBitrate(s)) / 1e6, 0, 'f', 1).arg(enc, path));
    emit exportStarted(path, exportRun_->exportador.totalFrames(), enc);

    // A la cola: su hilo bombea los fotogramas ✓ y avisa al terminar.
    desktop::ExportRun* raw = exportRun_.get();
    desktop::ExportQueue::Job job;
    job.objetivo = s.path;
    job.cancelar = raw->cancelar;
    job.bompear = [raw] { raw->bompear(); };
    job.acabar = [this, raw](bool corrio) {
        emit exportJobDone(corrio, raw->ok, QString::fromStdString(raw->motivo));
    };
    exportQueue_.add(std::move(job));
    return true;
}

// Cancelar: el trabajo en marcha se aborta (el hilo de la cola se entera en
// el siguiente fotograma) y los que esperaban turno se retiran (su archivo no
// llega a crearse ✓).
void PreviewWorker::cancelExport() {
    if (exportRun_ && exportRun_->cancelar) exportRun_->cancelar->store(true);
    while (!exportPendientes_.isEmpty()) {
        exportPendientes_.takeFirst();
        logAt(AppLog::Info, "Exportar", QStringLiteral("Una exportación de la cola se canceló"));
    }
}

// El fin de un trabajo (el aviso llega del hilo de la cola, por señal ✓).
void PreviewWorker::onExportJobDone(bool corrio, bool ok, const QString& motivo) {
    if (!exportRun_) return;              // ya se recogió (la aplicación se cerró)
    desktop::ExportRun& run = *exportRun_;
    const QString path = QString::fromStdString(run.ajustes.path);
    const double secs = run.segundos();
    const double media = double(run.ajustes.endUs - run.ajustes.startUs) / 1e6;
    const int64_t total = run.exportador.totalFrames();
    if (!corrio) run.cancelarTrabajo();     // cancelado antes de empezar: se cierra todo
    exportRun_.reset();                    // los restos del trabajo (solo datos)
    dirty_ = true;

    QString message;
    if (ok) {
        const qint64 bytes = QFileInfo(path).size();
        message = tr("%1 · %2 en %3 s (%4× tiempo real)").arg(QFileInfo(path).fileName(), mb(size_t(bytes)))
                      .arg(secs, 0, 'f', 1).arg(media / std::max(1e-3, secs), 0, 'f', 1);
        logAt(AppLog::Info, "Exportar", QStringLiteral("Terminado: %1 · %2 fotogramas · %3 · %4 s (%5 fps, %6× tiempo real)")
            .arg(path).arg(total).arg(mb(size_t(bytes))).arg(secs, 0, 'f', 1)
            .arg(double(total) / std::max(1e-3, secs), 0, 'f', 0).arg(media / std::max(1e-3, secs), 0, 'f', 1));
    } else {
        if (motivo == QLatin1String("cancelada")) message = tr("cancelada");
        else if (motivo == QLatin1String("gpu"))
            message = tr("la GPU no pudo dibujar el fotograma %1").arg(run.fotograma);
        else if (motivo == QLatin1String("gpuPreparar"))
            message = tr("la GPU no pudo preparar el dibujo a %1×%2").arg(run.ajustes.width).arg(run.ajustes.height);
        else if (motivo == QLatin1String("gpuMemoria"))
            message = tr("sin memoria de GPU para leer los fotogramas");
        else message = motivo;
        logAt(motivo == QLatin1String("cancelada") ? AppLog::Info : AppLog::Error, "Exportar",
              QStringLiteral("No terminó (%1). Se borró el archivo a medias.").arg(message));
    }
    emit exportFinished(ok, path, message);
    // El turno del siguiente trabajo en cola (si lo hay).
    if (!exportPendientes_.isEmpty()) {
        const QVariantMap m = exportPendientes_.takeFirst().toMap();
        prepararExport(m);
    }
}

// ── proyecto en disco ─────────────────────────────────────────────────
// .dcproj = el JSON del núcleo (project_io: pistas, clips, claves, efectos,
// transiciones, mapa fuente→ruta) + un bloque "app" de escritorio con el
// lienzo, los nombres de las fuentes y sus rutas relativas al proyecto (para
// que una carpeta de proyecto movida entera siga abriendo).
static constexpr int kProjectFormat = 1;

void PreviewWorker::emitFileState() {
    if (!session_) return;
    emit fileStateChanged(projectPath_, projectRevision() != savedRevision_ || settingsDirty_, savedAtMs_);
}

bool PreviewWorker::writeProject(const QString& path, QString* error) {
    auto snap = mainSession_->snapshot();   // el proyecto entero, aunque se esté dentro de una precomposición
    SourceMap map;
    for (auto& [id, src] : sources_) if (!src.path.isEmpty()) map[id] = src.path.toStdString();
    json::Value root;
    try { root = json::parse(dcore::toJson(*snap, map)); }
    catch (const std::exception& e) { if (error) *error = QString::fromUtf8(e.what()); return false; }
    const QDir base = QFileInfo(path).absoluteDir();
    json::Value app = json::Value::makeObj();
    app.set("name", json::Value::makeStr("Deathcore Studio"));
    app.set("format", json::Value::makeNum(kProjectFormat));
    app.set("canvasW", json::Value::makeNum(w_));
    app.set("canvasH", json::Value::makeNum(h_));
    if (layerMode_) app.set("layerMode", json::Value::makeNum(1));
    app.set("compW", json::Value::makeNum(compW_));
    app.set("compH", json::Value::makeNum(compH_));
    if (fixedFps_ > 0) app.set("compFps", json::Value::makeNum(fixedFps_));
    if (fixedDurUs_ > 0) app.set("compDur", json::Value::makeNum(double(fixedDurUs_)));
    if (bgColor_.alpha()) app.set("compBg", json::Value::makeStr(bgColor_.name(QColor::HexArgb).toStdString()));
    if (previewRes_) app.set("previewRes", json::Value::makeNum(previewRes_));
    if (floatWorkspace_) app.set("floatWorkspace", json::Value::makeNum(1));
    if (ducking_) {
        app.set("ducking", json::Value::makeNum(1));
        app.set("duckingAmount", json::Value::makeNum(duckingAmount_));
    }
    // El estilo de los subtítulos (el que comparten ✓).
    app.set("subtitleStyle", json::Value::makeStr(
        QJsonDocument(QJsonObject::fromVariantMap(subtitleStyle_.toMap())).toJson(QJsonDocument::Compact).toStdString()));
    if (workEnd_ > 0) { json::Value wa = json::Value::makeArr(); wa.push(json::Value::makeNum(double(workStart_))); wa.push(json::Value::makeNum(double(workEnd_))); app.set("workArea", std::move(wa)); }
    if (!markers_.isEmpty()) {
        json::Value mk = json::Value::makeArr();
        for (const QVariant& v : markers_) {
            json::Value o = json::Value::makeObj();
            o.set("t", json::Value::makeNum(v.toMap().value("t").toDouble()));
            o.set("name", json::Value::makeStr(v.toMap().value("name").toString().toStdString()));
            mk.push(std::move(o));
        }
        app.set("markers", std::move(mk));
    }
    app.set("fps", json::Value::makeNum(fps_));
    json::Value names = json::Value::makeObj(), rel = json::Value::makeObj();
    for (auto& [id, src] : sources_) {
        names.set(std::to_string(id), json::Value::makeStr(src.name.toStdString()));
        if (!src.path.isEmpty() && !src.path.startsWith(QLatin1String("generated:")))
            rel.set(std::to_string(id), json::Value::makeStr(base.relativeFilePath(src.path).toStdString()));
    }
    app.set("sourceNames", std::move(names));
    app.set("relativeSources", std::move(rel));
    // Precomposiciones: cada una con su propia línea de tiempo (mismo formato del núcleo).
    json::Value comps = json::Value::makeArr();
    for (auto& [id, comp] : comps_) {
        json::Value o = json::Value::makeObj();
        o.set("id", json::Value::makeNum(double(id)));
        o.set("name", json::Value::makeStr(comp.name.toStdString()));
        try { o.set("timeline", json::parse(dcore::toJson(*comp.session->snapshot()))); }
        catch (const std::exception& e) { if (error) *error = QString::fromUtf8(e.what()); return false; }
        comps.push(std::move(o));
    }
    app.set("comps", std::move(comps));
    root.set("app", std::move(app));
    QSaveFile f(path);   // se escribe aparte y se sustituye de golpe: nunca queda un proyecto a medias
    if (!f.open(QIODevice::WriteOnly)) { if (error) *error = f.errorString(); return false; }
    const std::string text = json::dump(root, true);
    f.write(text.data(), qint64(text.size()));
    if (!f.commit()) { if (error) *error = f.errorString(); return false; }
    return true;
}

void PreviewWorker::saveProject(const QString& path) {
    if (!session_ || path.isEmpty()) return;
    QString err;
    if (!writeProject(path, &err)) {
        logAt(AppLog::Error, "Proyecto", QStringLiteral("No se pudo guardar %1: %2").arg(path, err));
        emit projectSaved(false, path, err);
        return;
    }
    projectPath_ = QFileInfo(path).absoluteFilePath();
    savedRevision_ = projectRevision();
    settingsDirty_ = false;
    savedAtMs_ = QDateTime::currentMSecsSinceEpoch();
    logAt(AppLog::Info, "Proyecto", QStringLiteral("Guardado: %1 (%2)").arg(projectPath_, mb(size_t(QFileInfo(path).size()))));
    emit projectSaved(true, projectPath_, {});
    emitFileState();
}

// Bloque 2: Empaquetar proyecto (Collect Files estilo AE / MOGA Video Edit)
void PreviewWorker::packageProject(const QString& destDir) {
    if (!session_ || destDir.isEmpty()) return;
    QString dirPath = destDir;
    if (dirPath.startsWith(QLatin1String("file://")))
        dirPath = QUrl(dirPath).toLocalFile();
    QDir rootDir(dirPath);
    if (!rootDir.exists() && !QDir().mkpath(dirPath)) {
        emit notice(tr("No se pudo crear la carpeta de empaquetado: %1").arg(dirPath), true);
        return;
    }
    const QString mediaDirPath = rootDir.filePath(QStringLiteral("media"));
    QDir().mkpath(mediaDirPath);

    std::map<SourceId, QString> originalPaths;
    int copied = 0;
    for (auto& [id, src] : sources_) {
        if (src.path.isEmpty() || src.path.startsWith(QLatin1String("generated:")) ||
            src.path.startsWith(QLatin1String("shader:")) || src.path.startsWith(QLatin1String("solid:")) ||
            src.path.startsWith(QLatin1String("null:")) || src.path.startsWith(QLatin1String("primitive:")))
            continue;
        QFileInfo fi(src.path);
        if (!fi.exists() || !fi.isFile()) continue;
        QString dstName = fi.fileName();
        QString dstPath = QDir(mediaDirPath).filePath(dstName);
        if (QFileInfo::exists(dstPath) && QFileInfo(dstPath).absoluteFilePath() != fi.absoluteFilePath()) {
            dstName = QStringLiteral("%1_%2.%3").arg(fi.completeBaseName()).arg(id).arg(fi.suffix());
            dstPath = QDir(mediaDirPath).filePath(dstName);
        }
        if (QFileInfo(dstPath).absoluteFilePath() != fi.absoluteFilePath()) {
            QFile::remove(dstPath);
            if (!QFile::copy(fi.absoluteFilePath(), dstPath)) continue;
            // Si es un modelo .obj, copiar también su .mtl compañero si existe
            if (fi.suffix().compare(QLatin1String("obj"), Qt::CaseInsensitive) == 0) {
                const QString mtlSrc = fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".mtl"));
                if (QFileInfo::exists(mtlSrc)) {
                    const QString mtlDst = QDir(mediaDirPath).filePath(fi.completeBaseName() + QStringLiteral(".mtl"));
                    QFile::remove(mtlDst);
                    QFile::copy(mtlSrc, mtlDst);
                }
            }
        }
        originalPaths[id] = src.path;
        src.path = dstPath;
        ++copied;
    }

    const QString baseName = projectPath_.isEmpty()
        ? QStringLiteral("proyecto_empaquetado.dcproj")
        : QFileInfo(projectPath_).fileName();
    const QString dcprojOut = rootDir.filePath(baseName.endsWith(QLatin1String(".dcproj")) ? baseName : baseName + QStringLiteral(".dcproj"));
    QString err;
    const bool ok = writeProject(dcprojOut, &err);

    // Restaurar las rutas originales de la sesión abierta
    for (const auto& [id, orig] : originalPaths)
        sources_[id].path = orig;

    if (!ok) {
        emit notice(tr("Error al empaquetar proyecto: %1").arg(err), true);
        return;
    }
    logAt(AppLog::Info, "Proyecto", QStringLiteral("Proyecto empaquetado en %1 (%2 archivos)").arg(dirPath).arg(copied));
    emit notice(tr("Proyecto empaquetado en %1 (%2 archivos copiados).").arg(dirPath).arg(copied), false);
}

// Quita del proyecto las fuentes actuales (la biblioteca empieza de cero).
void PreviewWorker::resetSources() {
    sources_.clear();
    thumbQueue_.clear();
    transQueue_.clear();
}

SourceId PreviewWorker::registerGenerated(const QString& kind) {
    if (kind == QLatin1String("generated:testcard")) {
        const auto card = makeTestCard(w_, h_);
        const SourceId id = renderer_->addImage(card.data(), w_, h_);
        if (id) sources_[id] = {tr("Carta de ajuste"), "image", 0, tr("Generada · %1×%2").arg(w_).arg(h_), kind};
        return id;
    }
    if (kind == QLatin1String("generated:badge")) {
        const auto badge = makeOverlayBadge(640, 360);
        const SourceId id = renderer_->addImage(badge.data(), 640, 360);
        if (id) sources_[id] = {tr("Insignia"), "image", 0, tr("Generada · 640×360 · transparencia"), kind};
        return id;
    }
    return 0;
}

void PreviewWorker::newProject() {
    if (!session_) return;
    setPlaying(false);
    dropComps();
    resetSources();
    auto tl = std::make_unique<Timeline>();
    tl->addVideoTrack(TrackType::Main);
    tl->addSecondaryTrack();
    session_->reset(std::move(tl));
    projectPath_.clear();
    savedRevision_ = projectRevision();
    settingsDirty_ = false;
    savedAtMs_ = 0;
    position_ = 0;
    // El espacio de trabajo flotante de los proyectos nuevos sale de las
    // preferencias (QSettings): el del proyecto actual se guarda con él.
    if (QSettings().value(QStringLiteral("project/floatWorkspace"), false).toBool() && !floatWorkspace_)
        setFloatWorkspace(true);
    logAt(AppLog::Info, "Proyecto", QStringLiteral("Proyecto nuevo (%1×%2)").arg(w_).arg(h_));
    emit projectOpened(true, {}, {});
    publish();
}

void PreviewWorker::openProject(const QString& path, bool recovered) {
    if (!session_) return;
    setPlaying(false);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        emit projectOpened(false, path, f.errorString());
        return;
    }
    const QByteArray bytes = f.readAll();
    json::Value root;
    try { root = json::parse(bytes.toStdString()); }
    catch (const std::exception& e) {
        logAt(AppLog::Error, "Proyecto", QStringLiteral("%1 no es un proyecto válido: %2").arg(path, QString::fromUtf8(e.what())));
        emit projectOpened(false, path, tr("el archivo no es un proyecto válido"));
        return;
    }
    const json::Value* app = root.find("app");
    // 1) Lienzo del proyecto, antes de crear las imágenes generadas (dependen de él).
    if (app) {
        const int cw = int(app->find("canvasW") ? app->find("canvasW")->asNum() : 1280);
        const int ch = int(app->find("canvasH") ? app->find("canvasH")->asNum() : 720);
        QVariantMap comp;
        if (app->find("compW") && app->find("compH")) { comp["width"] = int(app->find("compW")->asNum()); comp["height"] = int(app->find("compH")->asNum()); }
        else if (cw >= 16 && ch >= 16) {   // proyecto anterior a las composiciones: misma proporción, lado corto 1080
            const double a = double(cw) / double(ch);
            comp["width"] = a >= 1 ? int(std::lround(1080 * a / 2)) * 2 : 1080;
            comp["height"] = a >= 1 ? 1080 : int(std::lround(1080 / a / 2)) * 2;
        }
        comp["fps"] = app->find("compFps") ? app->find("compFps")->asNum() : 0.0;
        comp["durationUs"] = app->find("compDur") ? qlonglong(app->find("compDur")->asNum()) : 0LL;
        comp["background"] = app->find("compBg") ? QString::fromStdString(app->find("compBg")->asStr()) : QString();
        comp["preview"] = app->find("previewRes") ? int(app->find("previewRes")->asNum()) : 0;
        comp["floatWorkspace"] = app->find("floatWorkspace") && app->find("floatWorkspace")->asNum() != 0;
        // Ducking del proyecto (los proyectos antiguos no lo traen: apagado).
        setDucking(app->find("ducking") && app->find("ducking")->asNum() != 0,
                   app->find("duckingAmount") ? app->find("duckingAmount")->asNum() : 0.6);
        // El estilo de los subtítulos (los proyectos antiguos no lo traen: el
        // de fábrica ✓).
        if (auto* v = app->find("subtitleStyle")) {
            const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString(v->asStr()));
            if (d.isObject()) subtitleStyle_ = TextStyle::fromMap(d.object().toVariantMap(), subtitleStyle_);
        }
        workStart_ = workEnd_ = 0; markers_.clear();
        if (auto* wa = app->find("workArea"); wa && wa->type == json::Value::Type::Arr && wa->arr.size() >= 2) { workStart_ = qint64(wa->arr[0].asNum()); workEnd_ = qint64(wa->arr[1].asNum()); }
        if (auto* mk = app->find("markers"); mk && mk->type == json::Value::Type::Arr)
            for (auto& o : mk->arr) markers_ << QVariantMap{{"t", qint64(o.find("t") ? o.find("t")->asNum() : 0)}, {"name", o.find("name") ? QString::fromStdString(o.find("name")->asStr()) : QString()}};
        emitTimelineMeta();
        setComposition(comp);
        pendingLayerMode_ = app->find("layerMode") && app->find("layerMode")->asNum() != 0;
    }
    // 2) Timeline (crea los efectos en la GPU).
    SourceMap oldMap;
    std::unique_ptr<Timeline> tl;
    try { tl = dcore::fromJson(root, &oldMap); if (tl) reloadLutAssets(*tl); }
    catch (const std::exception& e) {
        logAt(AppLog::Error, "Proyecto", QStringLiteral("No se pudo cargar %1: %2").arg(path, QString::fromUtf8(e.what())));
        emit projectOpened(false, path, QString::fromUtf8(e.what()));
        return;
    }
    // 3) Fuentes: se vuelven a abrir y se renumeran (los ids son de la sesión, no del archivo).
    dropComps();
    resetSources();
    std::map<SourceId, QString> compNames;   // id nuevo → nombre, para las precomposiciones
    const QDir base = QFileInfo(path).absoluteDir();
    std::map<SourceId, SourceId> remap;
    QStringList missing;
    for (auto& [oldId, p] : oldMap) {
        const QString stored = QString::fromStdString(p);
        SourceId nid = 0;
        if (stored.startsWith(QLatin1String("generated:"))) nid = registerGenerated(stored);
        else if (stored.startsWith(QLatin1String("comp:"))) {
            nid = renderer_->allocateId();
            Comp comp;
            comp.session = makeSession();
            comps_.emplace(nid, std::move(comp));
        }
        else {
            QString use = stored;
            if (!QFileInfo::exists(use) && app) {
                if (auto* rel = app->find("relativeSources"))
                    if (auto* r = rel->find(std::to_string(oldId).c_str())) {
                        const QString cand = base.absoluteFilePath(QString::fromStdString(r->asStr()));
                        if (QFileInfo::exists(cand)) use = cand;
                    }
            }
            QString why;
            if (QFileInfo::exists(use)) nid = registerMedia(use, &why);
            if (!nid) {
                // Falta en disco: los clips se conservan y la biblioteca lo marca.
                nid = nextMissingId_++;
                QString name = QFileInfo(stored).fileName();
                if (app) if (auto* n = app->find("sourceNames")) if (auto* v = n->find(std::to_string(oldId).c_str())) name = QString::fromStdString(v->asStr());
                sources_[nid] = {name, "missing", 0, tr("No se encuentra · %1").arg(stored), stored};
                missing << name;
            }
        }
        remap[oldId] = nid;
    }
    auto remapTl = [&](Timeline& t) {
        for (auto* tracks : {&t.videoTracks(), &t.audioTracks()})
            for (auto& tr : *tracks)
                for (auto& c : tr->clips_)
                    if (c->sourceType != SourceType::Text) {
                        auto it = remap.find(c->sourceId);
                        if (it != remap.end()) c->sourceId = it->second;
                    }
        regenTexts(t);   // los títulos se redibujan desde su estilo
    };
    // 4) Precomposiciones: sus líneas de tiempo, con las mismas fuentes renumeradas.
    if (app) if (const json::Value* cs = app->find("comps"); cs && cs->type == json::Value::Type::Arr)
        for (auto& o : cs->arr) {
            const SourceId oldId = SourceId(o.find("id") ? o.find("id")->asNum() : 0);
            auto r = remap.find(oldId);
            if (r == remap.end() || !comps_.count(r->second) || !o.find("timeline")) continue;
            try {
                auto ctl = dcore::fromJson(*o.find("timeline"));
                reloadLutAssets(*ctl);
                remapTl(*ctl);
                Comp& comp = comps_[r->second];
                comp.name = o.find("name") ? QString::fromStdString(o.find("name")->asStr()) : tr("Precomposición");
                const qint64 d = std::max<qint64>(1, ctl->duration());
                comp.session->reset(std::move(ctl));
                sources_[r->second] = {comp.name, "comp", d, tr("Precomposición"), QStringLiteral("comp:%1").arg(r->second)};
            } catch (const std::exception& e) {
                logAt(AppLog::Error, "Proyecto", QStringLiteral("Precomposición ilegible: %1").arg(QString::fromUtf8(e.what())));
            }
        }
    for (auto it = comps_.begin(); it != comps_.end();) {   // las que no se pudieron leer
        if (!sources_.count(it->first)) { it->second.session->destroy(); it = comps_.erase(it); } else ++it;
    }
    remapTl(*tl);
    session_->reset(std::move(tl));
    projectPath_ = recovered ? QString() : QFileInfo(path).absoluteFilePath();
    savedRevision_ = recovered ? ~0ull : projectRevision();   // recuperado: hay que guardarlo
    settingsDirty_ = false;
    savedAtMs_ = recovered ? 0 : QFileInfo(path).lastModified().toMSecsSinceEpoch();
    position_ = 0;
    logAt(missing.isEmpty() ? AppLog::Info : AppLog::Warning, "Proyecto",
          QStringLiteral("%1 %2: %3 fuentes%4").arg(recovered ? QStringLiteral("Recuperado") : QStringLiteral("Abierto"), path)
              .arg(oldMap.size())
              .arg(missing.isEmpty() ? QString() : QStringLiteral("; faltan en disco: %1").arg(missing.join(", "))));
    // el proyecto recuerda si se editaba como capas (After Effects)
    if (pendingLayerMode_ != layerMode_) { layerMode_ = pendingLayerMode_; setLayerModeFlag(layerMode_); emit layerModeChanged(layerMode_); }
    pendingLayerMode_ = false;
    emit projectOpened(true, projectPath_,
                       missing.isEmpty() ? QString() : tr("Faltan %n archivo(s): %1", "", int(missing.size())).arg(missing.join(", ")));
    publish();
}

// Cierra y olvida todas las precomposiciones (nuevo proyecto, abrir otro).
void PreviewWorker::dropComps() {
    compStack_.clear();
    tabPos_.clear();
    session_ = mainSession_.get();
    clearCompRenderers(false);
    for (auto& [id, comp] : comps_) if (comp.session) comp.session->destroy();
    comps_.clear();
    emitCompState();
}

// ── resolución adaptativa de la vista previa ────────────────────────────
// Si el fotograma tarda más que el presupuesto (1/cadencia), la vista previa
// se dibuja más pequeña: a la mitad o a un cuarto. Cuando sobra margen, se
// vuelve a subir. Con eso, un 4K con efectos se ve a la velocidad de
// reproducción en vez de ir a trompicones.
//
// Es una degradación SOLO de la vista previa: el lienzo de la composición y la
// exportación no se tocan (el vídeo exportado es siempre a resolución
// completa).
void PreviewWorker::updateAdaptiveQuality(double frameMs) {
    // Solo degradar resolución durante reproducción continua (nunca en pausa o saltos).
    if (!renderer_ || !playing_ || frameMs <= 0) return;
    avgFrameMs_ = avgFrameMs_ <= 0 ? frameMs : (avgFrameMs_ * 0.85 + frameMs * 0.15);

    const double fps = std::max(1.0, double(fps_));
    const double budget = 1000.0 / fps;                 // ms por fotograma
    const int64_t now = clock_.nsecsElapsed() / 1000;   // µs
    if (now - lastQualityChange_ < 500'000) return;     // no cambiar más de una vez cada 0,5 s

    if (avgFrameMs_ > budget * 1.25 && adaptiveScale_ > 0.51) {
        adaptiveScale_ = 0.5;
    } else if (avgFrameMs_ < budget * 0.65 && adaptiveScale_ < 1.0) {
        adaptiveScale_ = 1.0;
    } else {
        return;
    }
    lastQualityChange_ = now;
    const double measured = avgFrameMs_;
    avgFrameMs_ = 0;   // la media anterior ya no describe el nuevo tamaño
    applyPreviewSize();
    logAt(AppLog::Info, "Motor",
          QStringLiteral("Vista previa al %1% (el fotograma tardaba %2 ms de un presupuesto de %3)")
              .arg(int(adaptiveScale_ * 100)).arg(measured, 0, 'f', 1).arg(budget, 0, 'f', 1));
}

// ── tamaño de la vista previa (la composición está en preview_worker_comp.cpp) ──
void PreviewWorker::resizePreview(int w, int h) {
    if (!renderer_) return;
    w = std::max(16, w) & ~1; h = std::max(16, h) & ~1;
    if (uint32_t(w) == w_ && uint32_t(h) == h_) return;
    if (!renderer_->resize(uint32_t(w), uint32_t(h))) {
        emit notice(tr("La GPU no pudo preparar un lienzo de %1×%2.").arg(w).arg(h), true);
        renderer_->resize(w_, h_);
        return;
    }
    w_ = uint32_t(w); h_ = uint32_t(h);
    clearCompRenderers(false);   // se rehacen al nuevo tamaño cuando se pidan
    retextAll();                 // los títulos tienen la proporción del lienzo
    settingsDirty_ = true; settingsAutosaved_ = false;
    dirty_ = true;
    logAt(AppLog::Debug, "Proyecto", QStringLiteral("Vista previa: %1×%2").arg(w_).arg(h_));
}

// ── autoguardado y recuperación ───────────────────────────────────────
// Cada 30 s, si hubo cambios, el proyecto se escribe en una copia aparte
// (nunca sobre el archivo del usuario). Un candado marca la sesión abierta:
// si al arrancar sigue ahí, la anterior terminó mal y se ofrece recuperarla.
void PreviewWorker::setupAutosave() {
    autosaveDir_ = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/autosave");
    QDir().mkpath(autosaveDir_);
    const QString lock = autosaveDir_ + QStringLiteral("/session.lock");
    const QString file = autosaveDir_ + QStringLiteral("/autosave.dcproj");
    if (QFileInfo::exists(lock) && QFileInfo::exists(file)) {
        // La sesión anterior no cerró bien: su copia se aparta para no pisarla.
        const QString keep = autosaveDir_ + QStringLiteral("/recuperado.dcproj");
        QFile::remove(keep);
        QFile::rename(file, keep);
        logAt(AppLog::Warning, "Proyecto", QStringLiteral("La sesión anterior se cerró sin guardar; hay una copia para recuperar."));
        emit recoveryAvailable(keep, QFileInfo(keep).lastModified().toMSecsSinceEpoch());
    }
    QFile lf(lock);
    if (lf.open(QIODevice::WriteOnly)) lf.write(QByteArray::number(QCoreApplication::applicationPid()));
    autosaveTimer_ = new QTimer(this);
    autosaveTimer_->setInterval(30000);
    connect(autosaveTimer_, &QTimer::timeout, this, &PreviewWorker::autosave);
    autosaveTimer_->start();
}

void PreviewWorker::autosave() {
    if (!session_ || autosaveDir_.isEmpty()) return;
    const uint64_t rev = projectRevision();
    const bool settingsPending = settingsDirty_ && !settingsAutosaved_;
    if (rev == savedRevision_ && !settingsPending) return;      // nada sin guardar
    if (rev == autosavedRevision_ && !settingsPending) return;  // ya copiado (antes se reescribía cada 30 s sin fin)
    QString err;
    if (writeProject(autosaveDir_ + QStringLiteral("/autosave.dcproj"), &err)) {
        autosavedRevision_ = rev;
        settingsAutosaved_ = settingsDirty_;
        logAt(AppLog::Debug, "Proyecto", QStringLiteral("Autoguardado"));
    } else {
        logAt(AppLog::Warning, "Proyecto", QStringLiteral("Autoguardado fallido: %1").arg(err));
    }
}

} // namespace dcore::studio
