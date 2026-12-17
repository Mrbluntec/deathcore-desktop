// ESCRITORIO · Estudio: hilo del motor.
// Vive en su propio QThread y es el ÚNICO que toca Vulkan y el proyecto: posee
// el contexto, el dibujo (DesktopRenderer), las fuentes y la sesión de edición
// (EditSession). La interfaz le pide cosas por señales en cola; él le devuelve
// fotogramas (QImage) y la descripción del proyecto tras cada cambio.
//
// Fotograma provisional: se lee de la GPU y Qt lo vuelve a subir (Qt Quick
// dibuja con Metal en macOS y D3D en Windows; el motor, con Vulkan).
#pragma once
#include "../../engine/edit_session.h"
#include "../../platform/desktop/demo_scene.h"
#include "../../platform/desktop/export_job.h"
#include "../../platform/desktop/gpu_transfer.h"
#include <QVariantMap>
#include "text_render.h"
#include "vosk_transcriber.h"
#include "shape_render.h"
#include <QElapsedTimer>
#include <QColor>
#include <QImage>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <functional>
#include <mutex>
#include <thread>
#include <atomic>
#include <map>
#include <memory>

namespace dcore::studio {
bool layerModeOn();
void setLayerModeFlag(bool on);
TrackId firstFreeTrack(const Timeline& tl, bool audio, TimeUs a, TimeUs b, TrackId from);
}

namespace dcore::studio {

class LiveAudio;

// Cómo se inserta un medio. Auto = según el modo de la vista (pistas o
// capas); ForceLayer = la orden explícita «añadir como capa» (pista nueva
// encima, esté o no el modo capas).
enum class SourceInsertMode { Auto, ForceLayer };

class PreviewWorker : public QObject {
    Q_OBJECT
public:
    PreviewWorker(QString assetsDir, uint32_t w, uint32_t h);
    ~PreviewWorker() override;

public slots:
    void start(const QString& initialVideo, const QStringList& initialEffects, bool loadDemo = false);
    void stop();

    // transporte
    void setPlaying(bool playing);
    void seek(qint64 us);
    void step(int frames);

    // medios
    void importVideo(const QString& path);
    void addSourceToTimeline(quint32 sourceId);
    void addSourceToTimelineRange(quint32 sourceId, qint64 inUs, qint64 outUs);
    // La inserción por MODO: un solo camino para el medio con rango y sin
    // rango (antes cada uno iba por el suyo y el mismo medio se colocaba y
    // se registraba de dos maneras distintas).
    //   `inUs`/`durUs`: el subclip (durUs > 0) o el medio entero (durUs ≤ 0).
    void insertSourceByMode(quint32 sourceId, qint64 inUs, qint64 durUs, SourceInsertMode mode);

    // edición (clipId 0 = el clip bajo el cabezal en la pista más alta que tenga uno)
    void split(quint32 clipId);
    void remove(quint32 clipId, bool ripple);
    void duplicate(quint32 clipId);
    void addEffect(quint32 clipId, const QString& name);
    void removeEffect(quint32 clipId, int index);
    void setHidden(quint32 clipId, bool hidden);
    void setSpeed(quint32 clipId, double speed);
    void beginGesture();
    void moveClip(quint32 clipId, qint64 startUs);
    void trimClip(quint32 clipId, bool leftEdge, qint64 boundaryUs);
    // Roll y slide (como Premiere): la unión entre dos clips pegados se
    // mueve, o el clip se desliza y sus vecinos se estiran.
    void rollClips(quint32 leftId, quint32 rightId, qint64 boundaryUs);
    void slideClip(quint32 clipId, qint64 newStartUs);
    void moveClipToTrack(quint32 clipId, int track);
    void endGesture(bool commit);
    void undo();
    void redo();
    // El NOMBRE del próximo paso del historial: lo pone el registro de
    // órdenes (el título de la orden que se va a ejecutar) a través del
    // controlador. El motor es quien lo guarda con el paso.
    void setPendingUndoLabel(const QString& label);
    // propiedades animables (en el instante del cabezal)
    void setProperty(quint32 clipId, int fxIndex, const QString& prop, double value);
    void nudgeClip(quint32 clipId, double dx, double dy, double pixels);
    void toggleKeyframe(quint32 clipId, int fxIndex, const QString& prop);
    void toggleKeyframes(quint32 clipId, const QStringList& props, bool adding);
    void resetProperty(quint32 clipId, int fxIndex, const QString& prop);
    // miniaturas de efectos: el efecto aplicado al clip (0 = el del cabezal)
    // en el instante del cabezal. Se dibujan de pocas en pocas entre fotogramas.
    void requestFxThumbs(quint32 clipId);
    // transiciones entre dos clips pegados de la misma pista (a → b)
    void setTransition(quint32 aId, quint32 bId, int type, qint64 durUs, int align);
    void setTrackLocked(int index, bool isAudio, bool locked);
    void setTrackMuted(int index, bool isAudio, bool muted);
    // Pista que cede (sidechain): su audio baja cuando hay voz.
    void setTrackDucked(int index, bool isAudio, bool ducked);
    void setLayerTransition(int index, bool in, int type, double seconds);
    // El posterize temporal del clip (la imagen solo cambia N veces/segundo).
    void setPosterizeFps(quint32 clipId, double fps);
    // Convierte la capa en 3D (o la deja en 2D).
    void setLayer3D(quint32 clipId, bool is3D);
    void setLayerAcceptLights(quint32 clipId, bool accept);
    // La CÁMARA y la LUZ 3D de la composición.
    void setCameraEnabled(bool enabled);
    void setCameraDof(bool enabled, int irisSides);
    void setCameraProperty(const QString& prop, double value);
    // Fase B1: la capa de cámara (los valores que traigan las opciones van
    // con los nombres de set_camera; «dof» e «iris_sides» apagan o encienden).
    void addCamera(const QVariantMap& opts);
    void setLightEnabled(bool enabled);
    void setLightProperty(const QString& prop, double value);
    // Capas de Luz 3D (AE) y control interactivo de Cámara 3D (Órbita/Paneo/Dolly)
    void addLightLayer(const QVariantMap& opts = {});
    void setLightLayerProperty(quint32 clipId, const QString& prop, double value);
    void orbitCamera(double dYawDeg, double dPitchDeg);
    void panCamera(double dxPx, double dyPx);
    void dollyCamera(double dzPx);
    // El transform de la CAPA (la pista entera): la propiedad en todos los
    // clips de la pista del clip dado, en un solo paso de deshacer.
    void setLayerProperty(quint32 clipId, const QString& prop, double value);
    // El transform de la CAPA, en la pista (se compone con el de cada clip).
    void setLayerTransform(quint32 clipId, const QString& prop, double value);
    // El ◆ y el reset del transform de la CAPA.
    void toggleLayerKeyframe(quint32 clipId, const QString& prop);
    void resetLayerProperty(quint32 clipId, const QString& prop);
    void clearTransition(quint32 aId, quint32 bId);
    // miniaturas de cada tipo de transición, a mitad del cruce a → b
    void requestTransitionThumbs(quint32 aId, quint32 bId, qint64 durUs);
    // exportar: {path, width, height, fps, hevc, quality, audio, start, end (µs; 0 = hasta el final)}
    // La exportación va en segundo plano (fase A2): el motor la PREPARA en su
    // hilo y la cola la bombea en el suyo; el visor sigue dibujando ✓. Si
    // ya hay una en marcha, esta espera su turno ✓.
    void startExport(const QVariantMap& settings);
    // Exportación a Lottie (JSON para web y apps). Corre en el hilo del
    // motor, que es donde vive la línea de tiempo.
    void startLottieExport(const QString& path);
    // Importar una animación Lottie (.json) al proyecto actual.
    void startLottieImport(const QString& path);
    // Exportación a FCPXML (la línea de tiempo que abren Resolve y Premiere).
    // Corre en el hilo del motor, que es donde vive la línea de tiempo.
    void startFcpxmlExport(const QString& path);
    // La pose de un estilo de animación, TAL COMO la va a dibujar el motor:
    // se aplica la animación a una copia del clip y se evalúa en el instante
    // pedido. Así la vista previa y el render no pueden discrepar (antes las
    // fórmulas estaban duplicadas en QML).
    // mode: 0 = entrada · 1 = salida · 2 = bucle continuo.
    QVariantMap animationPose(quint32 clipId, const QString& style, double phase,
                              int mode, double cycleSec, double amt);
    // medios de cualquier tipo, títulos y animación
    void importMedia(const QString& path);
    void addText();
    // Subtítulos: importar SRT/WebVTT como clips de texto (un paso de deshacer)
    // y exportar los textos del proyecto a SRT.
    void importSubtitles(const QString& path);
    void exportSubtitles(const QString& path);
    // La TRANSCRIPCIÓN: el audio del clip elegido se pasa por el reconocedor
    // de voz (Vosk ✓, sin conexión ✓) y sale en subtítulos ✓.
    void transcribeMedia(quint32 clipId, const QString& lang);
    // Descarga el modelo de voz del idioma (o el motor, si no está) ✓.
    void downloadVoiceModel(const QString& lang);
    void setTextStyle(quint32 clipId, const QVariantMap& changes);
    // El ESTILO DE LOS SUBTÍTULOS: el que comparten (la fuente, el ancho de
    // línea, la velocidad de lectura y la animación ✓). Vive en el proyecto
    // y se puede aplicar a todos los subtítulos de golpe ✓.
    void setSubtitleStyle(const QVariantMap& changes);
    void applySubtitleStyleToAll();
    QVariantMap subtitleStyleMap() const;
    void setFitMode(quint32 clipId, int mode);                       // 0 ajustar · 1 rellenar
    // El SEGUVIMIENTO (preview_worker_tracks.cpp): el recuadro del rasgo y
    // el análisis (sigue el rasgo «0» o estabiliza la cámara «1») ✓.
    void setTrackerRegion(quint32 clipId, const QVariantMap& region);
    void trackMotion(quint32 clipId, int kind, bool apply, int maskIndex = -1, bool planar = false);
    void cancelTracking();
    void clearTracking(quint32 clipId);                              // quitar las claves del rango del clip
    void setClipAnimation(quint32 clipId, const QVariantMap& changes);
    void setKeyInterp(quint32 clipId, int fxIndex, const QString& prop, int mode, qint64 at);
    void moveKeyframes(quint32 clipId, qint64 fromUs, qint64 toUs);
    // precomposiciones
    void precompose(const QVariantList& clipIds, const QString& name);
    // órdenes para ⌘K y la IA (preview_worker_cmds.cpp)
    void addTitle(const QVariantMap& opts);
    void setBehaviors(quint32 clipId, const QVariantList& list);
    void setKeyAt(quint32 clipId, int fxIndex, const QString& prop, qint64 atUs, double value, int mode);
    void stagger(const QVariantList& clipIds, qint64 stepUs);
    void motionTool(const QString& op, const QVariantMap& args);   // paneles Motion Tools
    void fence(int seq);
    void grabFrame(int seq);
    // etalonaje (preview_worker_color.cpp)
    void setScopesEnabled(bool on);
    void requestScopes(int seq);
    void setCurvePoints(quint32 clipId, int fxIndex, int channel, const QVariantList& points);
    // Sistema de proxies (preview_worker_proxy.cpp): 0 nunca · 1 automático ·
    // 2 siempre. La edición y la vista previa leen el proxy; la exportación,
    // siempre el original.
    void setProxyMode(int mode);
    int proxyMode() const { return proxyMode_; }
    void editKey(quint32 clipId, const QString& prop, qint64 fromUs, qint64 toUs, double value, bool remove);
    void ensureColorGrade(quint32 clipId);   // ruedas + curvas + LUT, un paso de deshacer
    // modo capas (After Effects) — preview_worker_layers.cpp
    void setLayerMode(bool on);
    void moveLayer(int fromTrack, int toTrack);
    // Reparte cada clip de una pista en su propia capa (modelo After Effects).
    void splitTracksToLayers();
    void setSolo(const QVariantList& clipIds);
    void setWorkArea(qint64 startUs, qint64 endUs);   // 0,0 = toda la composición
    void setMarkers(const QVariantList& markers);     // [{t, name}]
    void loadLut(quint32 clipId, int fxIndex, const QString& path);
    void grabFrames(int seq, const QVariantList& timesUs);   // hoja de contactos (ver un tramo)
    // formas animadas (preview_worker_shapes.cpp)
    void addShape(const QVariantMap& opts);
    void addShaderElement(const QString& preset, const QVariantMap& opts = {});
    void addModel3D(const QString& source, const QVariantMap& opts = {});
    void setModel3DStyle(quint32 clipId, const QVariantMap& changes);
    void addText3D(const QString& text, const QVariantMap& opts = {});
    void extrudeClipTo3D(quint32 clipId, double depth = 0.28);
    // Capas AE + MOGA (Bloque 1): Sólido, Nulo, Capa de ajuste, Congelar, Invertir, Separar audio
    void addSolid(const QString& colorHex = QStringLiteral("#1e1b4b"), qint64 durationUs = 5'000'000);
    void setSolidColor(quint32 clipId, const QString& colorHex);
    void addNullLayer(qint64 durationUs = 5'000'000);
    void addAdjustmentLayer(qint64 durationUs = 5'000'000);
    void freezeFrame(quint32 clipId, qint64 durationUs = 2'000'000);
    void reverseClip(quint32 clipId);
    void detachAudio(quint32 clipId);
    // Bloque 2: Rampa de velocidad y Empaquetado de proyecto
    void setSpeedRamp(quint32 clipId, const QVariantList& keys);
    void packageProject(const QString& destDir);
    void setShapeStyle(quint32 clipId, const QVariantMap& changes);
    // El camino libre de una forma (type == "path"), editable en el lienzo:
    // coordenadas en fracciones del lado corto, con el origen en el centro.
    void editShapePoint(quint32 clipId, int point, double x, double y);
    void editShapeTangent(quint32 clipId, int point, bool inTangent, double x, double y, bool symmetric = false);
    void addShapePoint(quint32 clipId, double x, double y);
    void removeShapePoint(quint32 clipId, int point);
    // El camino del texto sobre un trazado (las mismas coordenadas que el de
    // una forma: fracciones del lado corto, origen en el centro).
    void editTextPathPoint(quint32 clipId, int point, double x, double y);
    void editTextPathTangent(quint32 clipId, int point, bool inTangent, double x, double y, bool symmetric = false);
    void addTextPathPoint(quint32 clipId, double x, double y);
    void removeTextPathPoint(quint32 clipId, int point);
    void setTrackMatte(quint32 clipId, int mode, quint32 matteClip);
    void setBlendMode(quint32 clipId, int mode);
    void setParentClip(quint32 clipId, quint32 parentId);
    // menús contextuales (preview_worker_menu.cpp)
    void setClipMuted(quint32 clipId, bool muted);
    void setClipAudioFlags(quint32 clipId, bool reverb, bool gate);
    void setClipSidechain(quint32 clipId, int duckRole, quint32 sourceClipId);
    void copyClips(const QVariantList& ids);
    void pasteClips();
    void pasteAttributes(quint32 clipId);
    void resetTransform(quint32 clipId);
    void addSourceAsLayer(quint32 sourceId);
    void renameMedia(quint32 sourceId, const QString& name);
    void removeMedia(quint32 sourceId);
    // Borra el archivo del medio del disco y lo quita de la biblioteca.
    void deleteMediaFile(quint32 sourceId);
    void keepRanges(quint32 clipId, const QVariantList& ranges);              // [[a,b] µs de la línea de tiempo]
    void removeSilences(quint32 clipId, double minSilenceSec, double padSec);
    int keepRangesIn(quint32 clipId, std::vector<std::pair<TimeUs, TimeUs>> keep);
    void setMotionBlurOn(quint32 clipId, bool on);
    void activateComp(const QVariantList& path);   // pestañas de la línea de tiempo
    void openComp(quint32 sourceId);
    void closeComp(int levels);
    // proyecto en disco (.dcproj) y formato del lienzo
    void newProject();
    void saveProject(const QString& path);
    void openProject(const QString& path, bool recovered);
    void setCanvas(int w, int h);                       // proporción (lado corto 1080)
    void setFloatWorkspace(bool on);                    // RGBA16F (HDR con margen)
    void setDucking(bool on, double amount);            // ducking del proyecto (música bajo la voz)
    // Las máscaras vectoriales de las capas: se rasterizan a un medio y se
    // le pasan al renderizador ✓ (que recorta el alfa de la capa).
    void refreshMasks(const Timeline& tl, TimeUs head);
    void addMask(quint32 clipId);
    void addMaskPath(quint32 clipId, const QVariantList& path);
    void setMask(quint32 clipId, int index, const QVariantMap& changes);
    void removeMask(quint32 clipId, int index);
    // El camino de la máscara, editable (en el espacio de la capa ✓).
    void editMaskPoint(quint32 clipId, int maskIndex, int point, double x, double y);
    void editMaskTangent(quint32 clipId, int maskIndex, int point, bool inTangent, double x, double y, bool symmetric = false);
    void addMaskPoint(quint32 clipId, int maskIndex, double x, double y);
    void removeMaskPoint(quint32 clipId, int maskIndex, int point);
    void setComposition(const QVariantMap& m);          // ajustes de composición (preview_worker_comp.cpp)
    void cancelExport();

signals:
    void lottieExported(bool ok, const QString& path, const QString& message, int layers, const QStringList& warnings);
    void lottieImported(bool ok, const QString& path, const QString& message, int layers, const QStringList& warnings);
    void fcpxmlExported(bool ok, const QString& path, const QString& message, int clips, const QStringList& warnings);
    void engineReady(const QString& info, const QStringList& effectNames);
    void engineFailed(const QString& why);
    void projectChanged(qint64 durationUs, double fps, const QVariantList& tracks, bool canUndo, bool canRedo);
    // El nombre de la acción que se va a deshacer y el de la que se va a
    // rehacer: el historial guarda el nombre de cada paso, no solo su
    // instantánea. Lo publica el motor con cada cambio del proyecto.
    void historyLabelsChanged(const QString& undoLabel, const QString& redoLabel);
    void mediaChanged(const QVariantList& media);
    void clipCreated(quint32 clipId);
    void fenceReached(int seq);
    void frameGrabbed(int seq, const QImage& image);
    void layerModeChanged(bool on);
    void timelineMetaChanged(const QVariantMap& meta);   // workStart, workEnd, markers
    void proxyModeChanged(int mode);
    void proxyStatusChanged(const QString& status);
    void scopesReady(int seq, const QImage& waveform, const QImage& parade, const QImage& vectorscope, const QImage& histogram, const QVariantMap& stats);
    void framesGrabbed(int seq, const QImage& sheet, const QVariantList& info);
    void clipboardChanged(int count);                 // para que la interfaz lo seleccione
    void notice(const QString& text, bool isError);
    void frameReady(const QImage& frame, qint64 positionUs, double renderMs, qint64 sentNs);   // sentNs: reloj steady
    void playingChanged(bool playing);
    void fxThumbReady(const QString& name, const QImage& image);
    void exportStarted(const QString& path, qint64 totalFrames, const QString& encoder);
    // El aviso de fin de un trabajo de exportación: lo emite el hilo de la
    // cola (llega al motor por la cola de señales ✓).
    void exportJobDone(bool corrio, bool ok, const QString& motivo);
    void exportProgress(qint64 framesDone, qint64 framesTotal, double fps, double etaSec, qint64 bytes);
    void exportFinished(bool ok, const QString& path, const QString& message);
    void canvasChanged(int compW, int compH, int previewW, int previewH);
    void compositionChanged(const QVariantMap& info);
    void duckingChanged(bool on, double amount);
    void subtitleStyleChanged();        // el estilo de los subtítulos cambió
    void transcribeStarted(const QString& lang);       // la transcripción empezó ✓
    void transcribeFinished(bool ok, const QString& message);
    // El seguimiento (After Effects ✓): el análisis empezó (kind 0 = seguir
    // rasgo · 1 = estabilizar cámara ✓), su progreso y su fin ✓.
    void trackStarted(quint32 clipId, int kind);
    void trackProgress(quint32 clipId, int percent);
    void trackDone(bool ok, const QString& message);
    // Sonoridad del sonido que está sonando (EBU R128): momentaria e
    // integrada. NaN cuando no hay señal medible.
    void loudnessMeasured(double momentaryLufs, double integratedLufs);
    // La GPU con la que se está dibujando (la elige el motor).
    void gpuInfo(const QString& name, const QStringList& available);   // la GPU en uso y las que hay
    void fileStateChanged(const QString& path, bool modified, qint64 savedAtMs);
    void projectSaved(bool ok, const QString& path, const QString& message);
    void projectOpened(bool ok, const QString& path, const QString& message);
    void recoveryAvailable(const QString& path, qint64 modifiedMs);
    void compChanged(const QVariantList& path);   // [{id, name}] desde el proyecto hasta la precomposición abierta

private:
    struct Source { QString name; QString kind; qint64 durationUs = 0; QString detail; QString path; };

    // Sistema de proxies (preview_worker_proxy.cpp)
    void applyProxyPolicy(bool originals);          // true = volver al original (exportación)
    void maybeRequestProxy(SourceId id);            // al abrir una fuente
    void onProxyReady(int sourceId, const QString& proxyPath, const QString& originalPath);
    int proxyMode_ = 1;                             // 0 nunca · 1 automático · 2 siempre
    std::map<SourceId, QString> proxyPath_;         // fuente → proxy en uso ("" = original)

    void tick();
    // Curva de transferencia del proyecto (0 = sRGB, 1 = PQ, 2 = HLG).
    int projectTransfer() const;
    int lastTransfer_ = -1;        // para avisar solo cuando cambia
    void emitFileState();
    void setupAutosave();
    void autosave();
    bool writeProject(const QString& path, QString* error);
    void resetSources();
    SourceId registerGenerated(const QString& kind);
    void renderThumb(const QString& name);
    void renderTransitionThumb(int type);
    void renderAt(qint64 us);
    void noteFrameTime(double ms, qint64 us, const desktop::PipelineStats& before, const desktop::PipelineStats& after, const Timeline& tl);
    QString clipLabel(quint32 clipId) const;
    void publish();                                   // tras cada edición
    ClipId resolveClip(quint32 clipId) const;
    QVariantList describeTracks(const Timeline& tl) const;
    QVariantList describeMedia(const Timeline& tl) const;
    SourceId registerVideo(const QString& path, QString* why);
    // Registra una imagen de disco como medio del proyecto (para Lottie).
    SourceId registerImageFile(const QString& path, QString* why);

    QString assets_;
    uint32_t w_, h_;
    std::unique_ptr<VulkanContext> ctx_;
    std::unique_ptr<desktop::DesktopRenderer> renderer_;
    std::unique_ptr<EditSession> mainSession_;   // el proyecto
    EditSession* session_ = nullptr;             // la que se edita ahora: el proyecto o una precomposición abierta
    // Precomposiciones: cada una es una línea de tiempo propia (con su historial)
    // que en el proyecto aparece como UN clip. Se dibujan con su propio dibujante
    // (que comparte fuentes y caché) a demanda del dibujo principal.
    struct Comp {
        QString name;
        std::unique_ptr<EditSession> session;
        std::map<std::pair<uint32_t, uint32_t>, std::unique_ptr<desktop::DesktopRenderer>> renderers;   // por tamaño
    };
    std::map<SourceId, Comp> comps_;
    struct ClipboardItem { std::unique_ptr<Clip> clip; TrackId track = 0; bool audio = false; };
    std::vector<ClipboardItem> clipboard_;      // copiar/pegar clips (con efectos y claves)
    std::map<SourceId, QRectF> textUv_;         // caja del texto (0..1) de cada imagen de título: manijas del visor
    std::vector<SourceId> compStack_;
    double adaptiveScale_ = 1.0;   // factor de la vista previa adaptativa
    double avgFrameMs_ = 0.0;      // media móvil del tiempo de fotograma
    int64_t lastQualityChange_ = 0; // para no cambiar de resolución cada fotograma
    std::map<SourceId, qint64> tabPos_;           // cabezal de cada pestaña (0 = proyecto)            // precomposiciones abiertas, de fuera a dentro
    std::unique_ptr<EditSession> makeSession();
    static QVariantList describeBehaviors(const Clip& c);
    SourceId shapeSource(const ShapeStyle& s, SourceId reuse);
    void seedTrimCustomProps(quint32 clipId, const QString& prop);
    SourceId shaderSource(const QString& preset, SourceId reuse = 0);
    SourceId model3DSource(const struct Model3DStyle& s, SourceId reuse = 0);
    SourceId solidSource(const QString& colorHex, SourceId reuse = 0);
    SourceId nullSource(SourceId reuse = 0);
    bool refreshShape(Clip& c, bool force);
    // Mutar el camino libre y rehacer la fuente en un solo paso de deshacer.
    void editShapePath(quint32 clipId, const std::function<void(dcore::Path&)>& fn, const QString& what);
    void editTextPath(quint32 clipId, const std::function<void(dcore::Path&)>& fn, const QString& what);
    // Revisión de TODO el proyecto (principal + precomposiciones): "sin guardar" y autoguardado.
    uint64_t projectRevision() const;
    bool renderComp(SourceId id, TimeUs t, uint32_t w, uint32_t h, SourceFrame* out, int depth);
    std::shared_ptr<const Timeline> flattenForAudio(std::shared_ptr<const Timeline> tl, int depth = 0) const;
    void clearCompRenderers(bool keepCanvas);
    void dropComps();
    SourceId registerMedia(const QString& path, QString* why);
    // La EXPORTACIÓN (fase A2). El motor prepara el trabajo en SU hilo (que
    // es el único que puede leer el proyecto) y la cola lo bombea en el suyo:
    // mientras corre, el visor sigue editando y dibujando ✓ (los dos se
    // reparten la GPU con el relevo de gpuGate_ ✓).
    bool prepararExport(const QVariantMap& m);
    // El fin de un trabajo (por señal, desde el hilo de la cola).
    void onExportJobDone(bool corrio, bool ok, const QString& motivo);
    ClipId addSpecialClip(SourceId src, TimeUs dur);
    double fillRatio(const Clip& c) const;
    SourceId textSource(const TextStyle& s, QRectF* uv, SourceId reuse);
    // Un texto con animación es una FUENTE GENERADA (se pinta en cada
    // fotograma ✓); uno fijo, una imagen ✓.
    static void setTextKind(Clip& c, const TextStyle& s);
    void reapplyAnimIn(Clip& c);
    void reapplyAnim(quint32 clipId);
    void regenTexts(Timeline& tl);
    void retextAll();
    ClipId gestureClip_ = 0;
    SourceId gestureTextSource_ = 0;
    void emitCompState();
    std::map<SourceId, Source> sources_;
    std::vector<uint8_t> pixels_;
    QTimer* timer_ = nullptr;
    QElapsedTimer clock_;
    qint64 position_ = 0, anchorPos_ = 0, duration_ = 0;
    double fps_ = 30;
    uint64_t renderedRevision_ = ~0ull;
    qint64 scopesPos_ = -1;               // instante del último fotograma medido por los scopes
    bool playing_ = false, dirty_ = false;
    qint64 avMaxDrift_ = 0; int avSnaps_ = 0;     // sincronía con el reloj del audio (para el log)
    QStringList thumbQueue_;
    // registro: un gesto (arrastre de clip o de deslizador) se anota una sola
    // vez al terminar, con su última acción y cuántos pasos tuvo.
    bool inGesture_ = false;
    int gestureSteps_ = 0;
    QString gestureWhat_;
    QElapsedTimer thumbClock_, transClock_, slowClock_;
    int thumbTotal_ = 0, transTotal_ = 0;
    struct SlowFrames { int count = 0; double worst = 0; qint64 worstAt = 0; bool playing = false; QString where;
                        uint64_t misses = 0, decoded = 0, seeks = 0; } slow_;
    QElapsedTimer cacheClock_;
    uint64_t lastLoggedDecoded_ = 0;
    uint64_t framesRendered_ = 0;
    // Rendimiento de la reproducción en curso (se anota al pausar).
    // Saltar o arrastrar el cabezal en pausa: si el fotograma no está
    // decodificado se muestra al instante lo más cercano (o el fotograma clave)
    // y, 200 ms después del último salto, el exacto. Paso a paso: siempre exacto.
    QElapsedTimer seekClock_;
    bool shortcutPending_ = false;
    bool scrubbing() const { static const bool off = qEnvironmentVariableIsSet("DCORE_NO_SCRUB");
                             return !off && !playing_ && seekClock_.isValid() && seekClock_.elapsed() < 200; }
    struct PlayStats { int frames = 0, dropped = 0, seeks = 0, loops = 0, edits = 0, back = 0; qint64 from = 0, advanced = 0;
                      double prep = 0, gpu = 0, read = 0, worst = 0; QElapsedTimer clock; } play_;
    void logPlayStats();
    // Lectura del visor: búfer persistente y mapeado, directo a un QImage nuevo
    // (antes: reservar memoria de GPU y copiar dos veces en cada fotograma).
    desktop::FrameReadback previewReadback_;
    bool layerMode_ = false, pendingLayerMode_ = false;
    // composición (After Effects): tamaño real, fps y duración fijos (0 = automáticos), fondo, vista previa
    int compW_ = 1920, compH_ = 1080;
    double fixedFps_ = 0;
    qint64 fixedDurUs_ = 0, contentDurUs_ = 0;
    QColor bgColor_{0, 0, 0, 0};
    qint64 workStart_ = 0, workEnd_ = 0;
    QVariantList markers_;
    void emitTimelineMeta();
    int previewRes_ = 0;                       // 0 auto · 1 completa · 2 mitad · 3 tercio · 4 cuarto
    bool floatWorkspace_ = false;              // el lienzo de trabajo en RGBA16F (HDR con margen)
    // Ducking del proyecto (baja la música cuando hay voz). Vive en el
    // AudioMixer del núcleo; aquí solo se guarda para el proyecto y el visor.
    bool ducking_ = false;
    double duckingAmount_ = 0.6;
    // El estilo de los subtítulos (el que comparten ✓).
    TextStyle subtitleStyle_ = defaultSubtitleStyle();
    // La transcripción en curso (el hilo y su resultado ✓).
    std::thread transcribeThread_;
    std::mutex transcribeMutex_;
    QVector<TranscribedCue> transcribeResult_;
    bool transcribing_ = false;
    // El seguimiento en curso (preview_worker_tracks.cpp ✓): el análisis
    // corre en su propio hilo; las claves se escriben SOLO en el hilo del
    // worker (la muestra llega en cola ✓).
    struct TrackSample { qint64 t; double vx, vy;
        // El planar completo añade la corrección de GIRO (rad ✓) y de
        // ESCALA (1 = nada ✓) sobre las bases de la capa ✓; en los modos
        // de traslación valen 0 y 1 ✓.
        double rot = 0, scl = 1;
    };
    // El resultado del análisis: las muestras (tiempo de la LÍNEA ✓ y el
    // desplazamiento deseado en NDC del contenido, ANTES del factor de la
    // capa ✓) y, si falló, el motivo ✓.
    struct TrackNote {
        quint32 clipId = 0;
        int kind = 0;
        bool apply = false;
        QString message;
        std::vector<TrackSample> samples;
    };
    struct TrackJob {
        quint32 clipId = 0;
        int kind = 0;                      // 0 seguir rasgo · 1 estabilizar cámara
        // El estabilizador planar: con la homografía entera (giro+escala ✓)
        // en vez de solo la traslación ✓. Solo vale con kind==1 ✓.
        bool planar = false;
        // Dónde se aplican las claves: -1 = la posición de la capa (clavar
        // el rasgo ✓); 0..n = la máscara `n` de la capa (la máscara sigue al
        // rasgo ✓; solo con «seguir rasgo» ✓).
        int maskIndex = -1;
        bool apply = false;
        QString path;
        TimeUs timelineStart = 0, clipIn = 0, clipDur = 0;
        int compW = 0, compH = 0;          // el lienzo: para pasar NDC a px ✓
        TimeMap timeMap;
        TrackerRegion region;
    };
    void trackJob(TrackJob job);
    void wrapTrack(const TrackJob& job, bool ok, TrackNote note);
    void trackFinished(const TrackJob& job, bool ok, TrackNote note);
    std::thread trackThread_;
    std::atomic<bool> trackRunning_{false};
    std::atomic<bool> trackCancel_{false};
    class VoskDownloader* voskDownload_ = nullptr;
    void onTranscribeFinished(bool ok, const QString& message);
    QVariantMap compositionInfo() const;
    void applyBackground();
    void applyPreviewSize();
    void resizePreview(int w, int h);
    // Ajusta la resolución INTERNA de la vista previa según lo que tarda cada
    // fotograma: si no llega al ritmo del proyecto, la baja (a la mitad o a un
    // cuarto) y, cuando sobra margen, la vuelve a subir. Es lo que hace que
    // un 4K con efectos se pueda ver a velocidad de reproducción.
    void updateAdaptiveQuality(double frameMs);
    std::vector<uint32_t> solo_;
    void explodeToLayers();

    bool scopesOn_ = false;
    QImage lastFrame_;
    QElapsedTimer scopesClock_;
    void maybeScopes(const QImage& frame);
    void emitScopes(int seq);
    void reloadLutAssets(Timeline& tl);
    bool readPreview(QImage& out);
    void logEdit(const QString& what);
    QList<int> transQueue_;
    ClipId transA_ = 0, transB_ = 0;
    qint64 transDur_ = 0;
    ClipId thumbClip_ = 0;
    QString thumbSig_;                         // lo que ya muestran las miniaturas
    qint64 thumbTime_ = 0;

    // La EXPORTACIÓN EN MARCHA: el trabajo (el dibujo, el codificador y sus
    // lecturas) es suyo y nadie más lo toca mientras corre ✓. El motor solo
    // lo prepara y, al recibir el aviso de fin, lo recoge.
    std::unique_ptr<desktop::ExportRun> exportRun_;
    QVariantList exportPendientes_;             // los que esperan turno
    desktop::ExportQueue exportQueue_;           // la cola (con su hilo propio)
    desktop::GpuGate gpuGate_;                   // el relevo de dibujo con el visor
    std::map<ClipId, uint64_t> maskSigs_;  // la firma de cada máscara (para no redibujarla)
    std::vector<uint16_t> previewWide_;   // el lienzo de display en 16 bits (espacio flotante)
    std::unique_ptr<LiveAudio> audio_;      // sonido del visor (hilo propio)
    qint64 playDelayUs_ = 0;

    // archivo del proyecto
    QString projectPath_, autosaveDir_;
    uint64_t savedRevision_ = 0, autosavedRevision_ = ~0ull;
    bool settingsDirty_ = false;
    bool settingsAutosaved_ = false;      // esos cambios ya están en la copia de autoguardado          // cambios fuera del historial (formato del lienzo)
    qint64 savedAtMs_ = 0;
    QTimer* autosaveTimer_ = nullptr;
    SourceId nextMissingId_ = 0x40000000;   // fuentes que faltan en disco: nunca coinciden con una real
};

} // namespace dcore::studio
