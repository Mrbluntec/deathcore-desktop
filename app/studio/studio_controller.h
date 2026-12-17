// ESCRITORIO · Estudio: puente entre la interfaz QML y el hilo del motor.
// Vive en el hilo de la interfaz; todo lo que toca Vulkan o el proyecto se le
// pide al PreviewWorker por señales en cola. Expuesto a QML como `Studio`.
#pragma once
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQmlEngine>
#include <QStringList>
#include <QThread>
#include <atomic>
#include <cmath>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>
#include "commands.h"

namespace dcore::studio {

class PreviewWorker;

// El controlador es el PUENTE entre el registro de órdenes y el historial del
// motor: el registro sabe el título de cada orden (ese título es el nombre del
// paso de deshacer) y el motor es quien guarda la pila. El puente lleva el
// nombre al motor y trae de vuelta los nombres de lo que se puede deshacer y
// rehacer (ver Commands::HistoryBridge).
class StudioController : public QObject, public HistoryBridge {
    Q_OBJECT
    QML_NAMED_ELEMENT(Studio)
    QML_SINGLETON
    Q_PROPERTY(bool engineReady READ engineReady NOTIFY engineChanged)
    Q_PROPERTY(int clipboardCount READ clipboardCount NOTIFY clipboardChanged)
    Q_PROPERTY(QString engineInfo READ engineInfo NOTIFY engineChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool layerMode READ layerMode NOTIFY layerModeChanged)
    Q_PROPERTY(double workStart READ workStart NOTIFY timelineMetaChanged)
    Q_PROPERTY(double workEnd READ workEnd NOTIFY timelineMetaChanged)
    // ¿Se está escribiendo en un campo de texto? La ventana publica el
    // estado (ella sabe qué objeto tiene el foco) y el puente decide si ese
    // objeto es un campo de texto (text_editing.h). Los atajos que tocan el
    // área de trabajo (y el resto de los de la línea de tiempo) se apartan
    // mientras se escribe, para no limpiar el rango en silencio.
    Q_PROPERTY(bool textEditing READ textEditing WRITE setTextEditing NOTIFY textEditingChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY timelineMetaChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)       // µs
    Q_PROPERTY(int scopeRev READ scopeRev NOTIFY scopesChanged)
    Q_PROPERTY(QVariantMap scopeStats READ scopeStats NOTIFY scopesChanged)
    Q_PROPERTY(double duration READ duration NOTIFY projectChanged)        // µs
    Q_PROPERTY(double fps READ fps NOTIFY projectChanged)
    Q_PROPERTY(double renderMs READ renderMs NOTIFY positionChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY projectChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY projectChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY projectChanged)
    Q_PROPERTY(QVariantList media READ media NOTIFY mediaChanged)
    Q_PROPERTY(QStringList effectNames READ effectNames NOTIFY engineChanged)
    Q_PROPERTY(QVariantMap thumbVersions READ thumbVersions NOTIFY thumbsChanged)   // efecto → versión de su miniatura
    Q_PROPERTY(QString projectName READ projectName NOTIFY fileChanged)
    Q_PROPERTY(QString projectPath READ projectPath NOTIFY fileChanged)
    Q_PROPERTY(bool modified READ modified NOTIFY fileChanged)
    Q_PROPERTY(QVariantList compPath READ compPath NOTIFY compChanged)    // [{id, name}]: proyecto › precomposición abierta
    Q_PROPERTY(double savedAt READ savedAt NOTIFY fileChanged)            // ms desde 1970; 0 = nunca
    // exportación en curso
    Q_PROPERTY(bool exporting READ exporting NOTIFY exportChanged)
    Q_PROPERTY(double exportDone READ exportDone NOTIFY exportChanged)
    Q_PROPERTY(double exportTotal READ exportTotal NOTIFY exportChanged)
    Q_PROPERTY(double exportFps READ exportFps NOTIFY exportChanged)
    Q_PROPERTY(double exportEta READ exportEta NOTIFY exportChanged)       // s; -1 = aún sin estimar
    Q_PROPERTY(double exportBytes READ exportBytes NOTIFY exportChanged)
    Q_PROPERTY(QString exportEncoder READ exportEncoder NOTIFY exportChanged)
    Q_PROPERTY(QVariantMap composition READ composition NOTIFY compositionChanged)
    // El seguimiento en curso: el análisis del tracker (progressBar ✓).
    Q_PROPERTY(bool tracking READ tracking NOTIFY trackingChanged)
    Q_PROPERTY(int trackPercent READ trackPercent NOTIFY trackingChanged)
    Q_PROPERTY(QString trackMessage READ trackMessage NOTIFY trackingChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY canvasChanged)
    // El espacio de trabajo flotante (RGBA16F): el lienzo de trabajo guarda
    // valores por encima de 1.0, así el HDR tiene margen real.
    Q_PROPERTY(bool floatWorkspace READ floatWorkspace NOTIFY floatWorkspaceChanged)
    // Ducking del proyecto: la música baja sola cuando hay voz.
    Q_PROPERTY(bool ducking READ ducking NOTIFY duckingChanged)
    // El estilo de los subtítulos (el que comparten) ✓.
    Q_PROPERTY(QVariantMap subtitleStyle READ subtitleStyle NOTIFY subtitleStyleChanged)
    Q_PROPERTY(double duckingAmount READ duckingAmount NOTIFY duckingChanged)
    // Track target (Premiere): pista destino para operaciones de inserción
    Q_PROPERTY(int activeTrackTarget READ activeTrackTarget NOTIFY activeTrackTargetChanged)
    // Primera ejecución: la bienvenida se muestra una vez (se recuerda).
    Q_PROPERTY(bool firstRun READ firstRun NOTIFY firstRunChanged)
    // Modo de pruebas (--action/--capture): no sale la bienvenida ni el inicio.
    Q_PROPERTY(bool testMode READ testMode WRITE setTestMode NOTIFY testModeChanged)
    Q_PROPERTY(QVariantList recentProjects READ recentProjects NOTIFY recentProjectsChanged)
    Q_PROPERTY(int proxyMode READ proxyMode NOTIFY proxyChanged)
    Q_PROPERTY(QString proxyStatus READ proxyStatus NOTIFY proxyChanged)
    // Sonoridad de lo que está sonando (EBU R128). NaN = sin señal.
    Q_PROPERTY(double loudnessLufs READ loudnessLufs NOTIFY loudnessChanged)
    Q_PROPERTY(double loudnessIntegrated READ loudnessIntegrated NOTIFY loudnessChanged)
    // ── preferencias (panel de ajustes) ──────────────────────────────
    // Todo se guarda con QSettings: son ajustes de la persona, no del
    // proyecto (los del proyecto van dentro del .dcproj).
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY preferencesChanged)
    Q_PROPERTY(QString exportFolder READ exportFolder WRITE setExportFolder NOTIFY preferencesChanged)
    Q_PROPERTY(int exportQuality READ exportQuality WRITE setExportQuality NOTIFY preferencesChanged)
    Q_PROPERTY(bool exportLoudness READ exportLoudness WRITE setExportLoudness NOTIFY preferencesChanged)
    Q_PROPERTY(double loudnessTarget READ loudnessTarget WRITE setLoudnessTarget NOTIFY preferencesChanged)
    Q_PROPERTY(bool floatWorkspaceDefault READ floatWorkspaceDefault WRITE setFloatWorkspaceDefault NOTIFY preferencesChanged)
    Q_PROPERTY(QString gpuName READ gpuName NOTIFY engineChanged)
    Q_PROPERTY(QStringList gpus READ gpus NOTIFY engineChanged)             // las GPUs utilizables
    Q_PROPERTY(QString preferredGpu READ preferredGpu WRITE setPreferredGpu NOTIFY preferencesChanged)   // "" = automática
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY canvasChanged)
    // Controles del Visor AE: resolución rápida, controles de capa y cuadrícula de transparencia.
    Q_PROPERTY(bool showLayerControls READ showLayerControls WRITE setShowLayerControls NOTIFY viewerControlsChanged)
    Q_PROPERTY(bool showTransparencyGrid READ showTransparencyGrid WRITE setShowTransparencyGrid NOTIFY viewerControlsChanged)

public:
    StudioController(const QString& assetsDir, int w, int h, const QString& initialVideo,
                     const QStringList& initialEffects, bool loadDemo = false, QObject* parent = nullptr);
    ~StudioController() override;
    static StudioController* instance();
    // QML recibe siempre la instancia creada en main(); su vida la gestiona C++.
    static StudioController* create(QQmlEngine*, QJSEngine*) {
        QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
        return instance();
    }

    bool engineReady() const { return engineReady_; }
    QString engineInfo() const { return engineInfo_; }
    QString error() const { return error_; }
    bool playing() const { return playing_; }
    double position() const { return double(position_); }
    double duration() const { return double(duration_); }
    int scopeRev() const { return scopeRev_; }
    bool layerMode() const { return layerMode_; }
    double workStart() const { return meta_.value("workStart").toDouble(); }
    double workEnd() const { return meta_.value("workEnd").toDouble(); }
    bool textEditing() const { return textEditing_; }
    Q_INVOKABLE void setTextEditing(bool on);
    // ¿El objeto con el foco es un campo de texto? (QML: TextInput, TextEdit
    // y TextField.) Lo pregunta la interfaz, que es quien sabe qué objeto
    // tiene el foco DENTRO de la ventana.
    Q_INVOKABLE bool isTextEditingObject(QObject* obj) const;
    QVariantList markers() const { return meta_.value("markers").toList(); }
    Q_INVOKABLE void setWorkArea(double startUs, double endUs);
    Q_INVOKABLE void setMarkers(const QVariantList& markers);
    Q_INVOKABLE void setLayerMode(bool on);
    // Reparte cada clip de una pista en su propia capa (modelo After Effects).
    Q_INVOKABLE void splitTracksToLayers();
    Q_INVOKABLE void moveLayer(int fromTrack, int toTrack);
    Q_INVOKABLE void setSolo(const QVariantList& clipIds);
    QVariantMap scopeStats() const { return scopeStats_; }
    double fps() const { return fps_; }
    double renderMs() const { return renderMs_; }
    QVariantList tracks() const { return tracks_; }
    bool canUndo() const { return canUndo_; }
    bool canRedo() const { return canRedo_; }
    QVariantList media() const { return media_; }
    QStringList effectNames() const { return effectNames_; }
    QVariantMap thumbVersions() const { return thumbVersions_; }
    QString projectName() const;
    QString projectPath() const { return projectPath_; }
    bool modified() const { return modified_; }
    double savedAt() const { return double(savedAt_); }
    QVariantList compPath() const { return compPath_; }
    int frameWidth() const { return w_; }
    int frameHeight() const { return h_; }
    bool showLayerControls() const { return showLayerControls_; }
    bool showTransparencyGrid() const { return showTransparencyGrid_; }
    Q_INVOKABLE void setShowLayerControls(bool on);
    Q_INVOKABLE void setShowTransparencyGrid(bool on);
    bool exporting() const { return exporting_; }
    double exportDone() const { return exportDone_; }
    double exportTotal() const { return exportTotal_; }
    double exportFps() const { return exportFps_; }
    double exportEta() const { return exportEta_; }
    double exportBytes() const { return exportBytes_; }
    QString exportEncoder() const { return exportEncoder_; }

    QImage latestFrame() const;

    // transporte
    Q_INVOKABLE void togglePlay();
    // Captura la ventana principal a un PNG (⌥⌘C, ⌘P, la IA y los agentes).
    // Sin ruta: Imágenes/Deathcore Studio/captura-AAAAMMDD-HHMMSS.png.
    // Devuelve la ruta guardada, o vacío si falló (y lo avisa).
    Q_INVOKABLE QString captureWindow(const QString& path = QString());
    Q_INVOKABLE void setPlaying(bool playing);
    Q_INVOKABLE void seek(double us);
    Q_INVOKABLE void stepFrames(int n);
    // medios
    Q_INVOKABLE void importVideo(const QUrl& url);
    Q_INVOKABLE void addSourceToTimeline(int sourceId);
    Q_INVOKABLE void addSourceToTimelineRange(int sourceId, qint64 inUs, qint64 outUs);
    // edición (clipId 0 = clip bajo el cabezal)
    Q_INVOKABLE void split(int clipId);
    Q_INVOKABLE void removeClip(int clipId, bool ripple);
    Q_INVOKABLE void duplicateClip(int clipId);
    Q_INVOKABLE void addEffect(int clipId, const QString& name);
    Q_INVOKABLE void removeEffect(int clipId, int index);
    Q_INVOKABLE void setClipHidden(int clipId, bool hidden);
    Q_INVOKABLE void setClipSpeed(int clipId, double speed);
    Q_INVOKABLE void beginGesture();
    Q_INVOKABLE void moveClip(int clipId, double startUs);
    Q_INVOKABLE void trimClip(int clipId, bool leftEdge, double boundaryUs);
    // Roll y slide (como Premiere).
    Q_INVOKABLE void rollClips(int leftId, int rightId, double boundaryUs);
    Q_INVOKABLE void slideClip(int clipId, double newStartUs);
    Q_INVOKABLE void moveClipToTrack(int clipId, int track);
    Q_INVOKABLE void endGesture(bool commit);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    // ── puente con el historial (Commands::HistoryBridge) ───────────────
    // El registro de órdenes avisa del título de la orden que se va a
    // ejecutar (ese título es el nombre del paso de deshacer) y el motor
    // devuelve los nombres de lo que se puede deshacer y rehacer.
    void onAction(const QString& title, const QString& name) override;
    void onLabels(const QString& undoLabel, const QString& redoLabel) override;
    // propiedades animables en el instante del cabezal (fxIndex -1 = el clip)
    Q_INVOKABLE void setProperty(int clipId, int fxIndex, const QString& prop, double value);
    // Mueve el clip un píxel de la composición (con ⇧, diez), como en AE.
    Q_INVOKABLE void nudgeClip(int clipId, double dx, double dy, double pixels = 1.0);
    // Elegir un clip (como si se hubiera hecho clic): la interfaz lo refleja
    // y a partir de ahí los atajos de teclado lavoran sobre él.
    Q_INVOKABLE void selectClip(int clipId);
    Q_INVOKABLE void toggleKeyframe(int clipId, int fxIndex, const QString& prop);
    Q_INVOKABLE void toggleKeyframes(int clipId, const QStringList& props, bool adding);   // un solo paso de deshacer
    Q_INVOKABLE void resetProperty(int clipId, int fxIndex, const QString& prop);
    Q_INVOKABLE void requestFxThumbs(int clipId);
    Q_INVOKABLE void setTransition(int aId, int bId, int type, double durUs, int align = -1);   // align: 1 centrada, 0 al final de A
    Q_INVOKABLE void setTrackLocked(int index, bool isAudio, bool locked);
    Q_INVOKABLE void setTrackMuted(int index, bool isAudio, bool muted);
    // La pista que cede cuando hay voz (sidechain).
    Q_INVOKABLE void setTrackDucked(int index, bool isAudio, bool ducked);
    // La entrada (in) o la salida de la capa V(index+1): type 0 ninguna,
    // 1 fundido, 2..5 desde izquierda/derecha/arriba/abajo, 6 zoom.
    Q_INVOKABLE void setLayerTransition(int index, bool in, int type, double seconds);
    // El posterize temporal del clip (0 = apagado).
    Q_INVOKABLE void setPosterizeFps(int clipId, double fps);
    // Convierte la capa en 3D (o la deja en 2D).
    Q_INVOKABLE void setLayer3D(int clipId, bool is3D);
    // El estilo de los SUBTÍTULOS (el que comparten) ✓.
    Q_INVOKABLE QVariantMap subtitleStyle() const;
    Q_INVOKABLE void setSubtitleStyle(const QVariantMap& changes);
    Q_INVOKABLE void applySubtitleStyleToAll();
    // La TRANSCRIPCIÓN: los modelos de voz que se ofrecen (con los que ya
    // están en la máquina ✓) y la transcripción del clip elegido ✓.
    Q_INVOKABLE QVariantList voiceModels() const;
    Q_INVOKABLE void transcribeMedia(int clipId, const QString& lang);
    Q_INVOKABLE void downloadVoiceModel(const QString& lang);
    // El SEGUIMIENTO (After Effects · Fase 4): el recuadro del rasgo a
    // seguir (0..1 del fotograma ✓), el análisis (clava el punto o
    // estabiliza la cámara; aplica las claves al terminar ✓), su cancelación
    // y «Quitar seguimiento» ✓.
    bool tracking() const { return tracking_; }
    int trackPercent() const { return trackPercent_; }
    QString trackMessage() const { return trackMessage_; }
    Q_INVOKABLE void setTrackerRegion(int clipId, const QVariantMap& region);
    Q_INVOKABLE void trackPoint(int clipId, int maskIndex = -1);
    Q_INVOKABLE void stabilizeMotion(int clipId, bool planar = false);
    Q_INVOKABLE void trackCamera3D(int clipId);
    Q_INVOKABLE void cancelTracking();
    Q_INVOKABLE void clearTracking(int clipId);
    Q_INVOKABLE void setLayerAcceptLights(int clipId, bool accept);
    // La CÁMARA y la LUZ 3D de la composición.
    Q_INVOKABLE void setCameraEnabled(bool enabled);
    // Profundidad de campo de la cámara 3D: encendida y lados del iris (0 = disco).
    Q_INVOKABLE void setCameraDof(bool enabled, int irisSides);
    Q_INVOKABLE void setCameraProperty(const QString& prop, double value);
    Q_INVOKABLE void setLightEnabled(bool enabled);
    Q_INVOKABLE void setLightProperty(const QString& prop, double value);
    Q_INVOKABLE void addLightLayer(const QVariantMap& opts = {});
    Q_INVOKABLE void setLightLayerProperty(int clipId, const QString& prop, double value);
    Q_INVOKABLE void orbitCamera(double dYawDeg, double dPitchDeg);
    Q_INVOKABLE void panCamera(double dxPx, double dyPx);
    Q_INVOKABLE void dollyCamera(double dzPx);
    // El transform de la CAPA (la pista entera): la propiedad en todos los
    // clips de la pista del clip dado.
    Q_INVOKABLE void setLayerProperty(int clipId, const QString& prop, double value);
    // El transform de la CAPA, en la pista (se compone con el de cada clip).
    Q_INVOKABLE void setLayerTransform(int clipId, const QString& prop, double value);
    Q_INVOKABLE void toggleLayerKeyframe(int clipId, const QString& prop);
    Q_INVOKABLE void resetLayerProperty(int clipId, const QString& prop);
    Q_INVOKABLE void clearTransition(int aId, int bId);
    Q_INVOKABLE void requestTransitionThumbs(int aId, int bId, double durUs);
    // exportar (ver PreviewWorker::startExport para las claves)
    Q_INVOKABLE void startExport(const QVariantMap& settings);
    // Exportar a Lottie (JSON para web y apps). El archivo se escribe en el
    // hilo del motor, que es donde vive la línea de tiempo.
    Q_INVOKABLE void startLottieExport(const QString& path);
    // Importar una animación Lottie (.json) al proyecto actual.
    Q_INVOKABLE void startLottieImport(const QString& path);
    // Exportar a FCPXML (la línea de tiempo que abren Resolve y Premiere).
    // El archivo se escribe en el hilo del motor, que es donde vive la
    // línea de tiempo.
    Q_INVOKABLE void startFcpxmlExport(const QString& path);
    // La pose de un estilo de animación, calculada por el motor.
    // mode: 0 = entrada · 1 = salida · 2 = bucle continuo.
    Q_INVOKABLE QVariantMap animationPose(quint32 clipId, const QString& style, double phase,
                                           int mode, double cycleSec, double amt);
    void lottieExported(bool ok, const QString& path, const QString& message, int layers, const QStringList& warnings);
    void lottieImported(bool ok, const QString& path, const QString& message, int layers, const QStringList& warnings);
    void fcpxmlExported(bool ok, const QString& path, const QString& message, int clips, const QStringList& warnings);
    Q_INVOKABLE void cancelExport();
    Q_INVOKABLE double exportBitrate(int w, int h, double fps, bool hevc, int quality,
                                      const QString& format = QStringLiteral("h264")) const;   // b/s
    // El codificador MP3 que hay en este FFmpeg ("libmp3lame", "shine") o ""
    // si no hay ninguno: el de Windows es un binario precompilado y no se
    // puede dar por hecho qué trae.
    Q_INVOKABLE QString exportMp3Encoder() const;
    Q_INVOKABLE QString defaultExportFolder() const;
    Q_INVOKABLE bool fileExists(const QString& path) const;
    Q_INVOKABLE void revealInFinder(const QString& path) const;
    // medios, títulos y animación
    Q_INVOKABLE void importMedia(const QUrl& url);
    Q_INVOKABLE void addText();
    // Subtítulos: importar SRT/WebVTT (cada bloque = un clip de texto) y
    // exportar los textos del proyecto a SRT.
    Q_INVOKABLE void importSubtitles(const QString& path);
    Q_INVOKABLE void exportSubtitles(const QString& path);
    Q_INVOKABLE void setTextStyle(int clipId, const QVariantMap& changes);
    Q_INVOKABLE void setFitMode(int clipId, int mode);
    Q_INVOKABLE void setClipAnimation(int clipId, const QVariantMap& changes);
    Q_INVOKABLE void setKeyInterp(int clipId, int fxIndex, const QString& prop, int mode, bool allKeys);
    Q_INVOKABLE void moveKeyframes(int clipId, double fromUs, double toUs);
    Q_INVOKABLE QStringList fontFamilies() const;
    // precomposiciones
    Q_INVOKABLE void precompose(const QVariantList& clipIds, const QString& name);
    Q_INVOKABLE void openComp(int sourceId);
    Q_INVOKABLE void closeComp(int levels);
    // comportamientos, títulos completos, claves exactas, escalonar (⌘K e IA)
    Q_INVOKABLE void setBehaviors(int clipId, const QVariantList& list);
    Q_INVOKABLE QVariantList behaviorTypes() const;
    Q_INVOKABLE void addTitle(const QVariantMap& opts);
    // Fase B1: la cámara como capa (los valores van con los nombres de set_camera).
    Q_INVOKABLE void addCamera(const QVariantMap& opts);
    Q_INVOKABLE void setKeyAt(int clipId, int fxIndex, const QString& prop, double atUs, double value, int mode);
    Q_INVOKABLE void stagger(const QVariantList& clipIds, double stepUs);
    Q_INVOKABLE void motionTool(const QString& op, const QVariantMap& args);
    // Valla: devuelve un número; fenceReached(n) llega cuando el motor terminó
    // todo lo pedido antes (y la interfaz ya recibió el proyecto publicado).
    Q_INVOKABLE int requestFence();
    int requestFrames(const QVariantList& timesUs);   // framesGrabbed(n, hoja, datos)
    int requestFrame();
    // etalonaje
    Q_INVOKABLE void setScopesEnabled(bool on);
    Q_INVOKABLE QString checkExpression(const QString& code) const;   // "" = válida
    int requestScopes();                    // scopesStats(n, cifras) con el fotograma actual
    Q_INVOKABLE void setCurvePoints(int clipId, int fxIndex, int channel, const QVariantList& points);

    // ── Las mismas curvas que usa el motor, para que la interfaz no pueda
    // discrepar de lo que se dibuja (antes estaban copiadas en QML).
    Q_INVOKABLE double easeCurve(int mode, double f, double outInf = 1.0 / 3.0, double inInf = 1.0 / 3.0) const;   // = dcore::easeCurve
    Q_INVOKABLE double evalCurve(const QVariantList& points, double x) const;  // Catmull-Rom
    Q_INVOKABLE void loadLut(int clipId, int fxIndex, const QUrl& file);
    Q_INVOKABLE void ensureColorGrade(int clipId = 0);          // ruedas+curvas+LUT en el clip (0 = del cabezal)
    Q_INVOKABLE void setClipAudioFlags(int clipId, bool reverb, bool gate);
    Q_INVOKABLE void setClipSidechain(int clipId, int duckRole, int sourceClipId = 0);
    // gráfica de animación: mover/cambiar/quitar UNA clave (value NaN = no cambiar)
    Q_INVOKABLE void editKey(int clipId, const QString& prop, double fromUs, double toUs, double value, bool remove = false);
    Q_INVOKABLE void setKeyInterpAt(int clipId, const QString& prop, int mode, double atUs);                     // frameGrabbed(n, imagen) con el fotograma del visor
    // formas animadas, elementos de shader y modelos 3D
    Q_INVOKABLE void addShape(const QVariantMap& opts);
    Q_INVOKABLE void addShaderElement(const QString& preset, const QVariantMap& opts = {});
    Q_INVOKABLE void addModel3D(const QString& source, const QVariantMap& opts = {});
    Q_INVOKABLE void setModel3DStyle(int clipId, const QVariantMap& changes);
    Q_INVOKABLE void addText3D(const QString& text = QStringLiteral("DEATHCORE"), const QVariantMap& opts = {});
    Q_INVOKABLE void extrudeClipTo3D(int clipId, double depth = 0.28);
    // Capas AE + MOGA (Bloque 1)
    Q_INVOKABLE void addSolid(const QString& colorHex = QStringLiteral("#1e1b4b"), double durationSec = 5.0);
    Q_INVOKABLE void setSolidColor(int clipId, const QString& colorHex);
    Q_INVOKABLE void addNullLayer(double durationSec = 5.0);
    Q_INVOKABLE void addAdjustmentLayer(double durationSec = 5.0);
    Q_INVOKABLE void freezeFrame(int clipId, double durationSec = 2.0);
    Q_INVOKABLE void reverseClip(int clipId);
    Q_INVOKABLE void detachAudio(int clipId);
    // Bloque 2: Rampa de velocidad y Empaquetado de proyecto
    Q_INVOKABLE void setSpeedRamp(int clipId, const QVariantList& keys);
    Q_INVOKABLE void packageProject(const QString& destDir);
    Q_INVOKABLE void setShapeStyle(int clipId, const QVariantMap& changes);
    // Las máscaras vectoriales de una capa (After Effects ✓).
    Q_INVOKABLE void addMask(int clipId);
    Q_INVOKABLE void addMaskPath(int clipId, const QVariantList& path);
    Q_INVOKABLE void setMask(int clipId, int index, const QVariantMap& changes);
    Q_INVOKABLE void removeMask(int clipId, int index);
    // El camino de la máscara, editable ✓.
    Q_INVOKABLE void editMaskPoint(int clipId, int maskIndex, int point, double x, double y);
    Q_INVOKABLE void editMaskTangent(int clipId, int maskIndex, int point, bool inTangent, double x, double y, bool symmetric = false);
    Q_INVOKABLE void addMaskPoint(int clipId, int maskIndex, double x, double y);
    Q_INVOKABLE void removeMaskPoint(int clipId, int maskIndex, int point);
    Q_INVOKABLE void editShapePoint(int clipId, int point, double x, double y);
    Q_INVOKABLE void editShapeTangent(int clipId, int point, bool inTangent, double x, double y, bool symmetric = false);
    Q_INVOKABLE void addShapePoint(int clipId, double x, double y);
    Q_INVOKABLE void removeShapePoint(int clipId, int point);
    Q_INVOKABLE void editTextPathPoint(int clipId, int point, double x, double y);
    Q_INVOKABLE void editTextPathTangent(int clipId, int point, bool inTangent, double x, double y, bool symmetric = false);
    Q_INVOKABLE void addTextPathPoint(int clipId, double x, double y);
    Q_INVOKABLE void removeTextPathPoint(int clipId, int point);
    Q_INVOKABLE void setTrackMatte(int clipId, int mode, int matteClip = 0);
    Q_INVOKABLE void setBlendMode(int clipId, int mode);
    Q_INVOKABLE void setParentClip(int clipId, int parentId);   // «Seguir a»; 0 = suelta
    Q_INVOKABLE void setMotionBlur(int clipId, bool on);
    // menús contextuales
    Q_INVOKABLE void setClipMuted(int clipId, bool muted);
    Q_INVOKABLE void copyClips(const QVariantList& ids);
    Q_INVOKABLE void pasteClips();
    Q_INVOKABLE void pasteAttributes(int clipId);
    Q_INVOKABLE void resetTransform(int clipId);
    Q_INVOKABLE void addSourceAsLayer(int sourceId);
    Q_INVOKABLE void renameMedia(int sourceId, const QString& name);
    Q_INVOKABLE void removeMedia(int sourceId);
    // Borra el archivo del medio del disco (la UI lo pide con confirmación).
    Q_INVOKABLE void deleteMediaFile(int sourceId);
    Q_INVOKABLE void keepRanges(int clipId, const QVariantList& rangesUs);
    Q_INVOKABLE void removeSilences(int clipId, double minSilenceSec = 0.35, double padSec = 0.12);
    int clipboardCount() const { return clipboardCount_; }
    Q_INVOKABLE void activateComp(const QVariantList& path);   // [] = proyecto
    // proyecto (.dcproj)
    Q_INVOKABLE void newProject();
    Q_INVOKABLE void createNewProject(int width, int height);
    Q_INVOKABLE void openProject(const QUrl& url);
    Q_INVOKABLE void openRecentProject(const QString& path);
    Q_INVOKABLE void removeRecentProject(const QString& path);
    QVariantList recentProjects() const;
    Q_INVOKABLE void openRecovered(const QString& path);
    Q_INVOKABLE bool saveProject();                       // false = no tiene archivo aún: pedir "Guardar como"
    Q_INVOKABLE void saveProjectAs(const QUrl& url);
    Q_INVOKABLE void setCanvas(int w, int h);
    Q_INVOKABLE void setFloatWorkspace(bool on);
    bool floatWorkspace() const { return floatWorkspace_; }
    // amount: cuánto baja la música con voz (0 = nada, 1 = silencio).
    Q_INVOKABLE void setDucking(bool on, double amount);
    bool ducking() const { return ducking_; }
    double duckingAmount() const { return duckingAmount_; }
    int activeTrackTarget() const { return activeTrackTarget_; }
    Q_INVOKABLE void setActiveTrackTarget(int idx);
    // Sonoridad en vivo (LUFS). NaN cuando no hay nada que medir.
    double loudnessLufs() const { return loudnessLufs_; }
    double loudnessIntegrated() const { return loudnessIntegrated_; }
    // Preferencias (QSettings).
    QString language() const;
    void setLanguage(const QString& lang);
    QString exportFolder() const;
    void setExportFolder(const QString& dir);
    int exportQuality() const;
    void setExportQuality(int q);
    bool exportLoudness() const;
    void setExportLoudness(bool on);
    double loudnessTarget() const;
    void setLoudnessTarget(double lufs);
    bool floatWorkspaceDefault() const;
    void setFloatWorkspaceDefault(bool on);
    // La GPU con la que se está dibujando (la elige el motor).
    QString gpuName() const { return gpuName_; }
    QStringList gpus() const { return gpus_; }
    QString preferredGpu() const;
    Q_INVOKABLE void setPreferredGpu(const QString& name);
    // Primera vez que se abre la app (la bienvenida).
    bool firstRun() const;
    Q_INVOKABLE void markWelcomeSeen();
    bool testMode() const { return testMode_; }
    void setTestMode(bool on) { if (testMode_ != on) { testMode_ = on; emit testModeChanged(); } }
    int proxyMode() const { return proxyMode_; }
    QString proxyStatus() const { return proxyStatus_; }
    Q_INVOKABLE void setProxyMode(int mode);
    // ajustes de composición (After Effects): width, height, fps (0 auto), durationUs (0 auto), background ("" = transparente), preview (0 auto…4)
    Q_INVOKABLE void setComposition(const QVariantMap& settings);
    QVariantMap composition() const { return composition_; }
    Q_INVOKABLE QString urlToPath(const QUrl& url) const { return url.isLocalFile() ? url.toLocalFile() : url.toString(); }
    // utilidades
    Q_INVOKABLE void clearError();
    Q_INVOKABLE QString timecode(double us) const;          // HH:MM:SS:FF
    Q_INVOKABLE QVariantMap findClip(int clipId) const;     // {clip, track} o vacío

signals:
    void clipboardChanged();
    // Fin de la exportación a Lottie.
    void lottieDone(bool ok, const QString& path, const QString& message, int layers, const QStringList& warnings);
    // Fin de la exportación a FCPXML.
    void fcpxmlDone(bool ok, const QString& path, const QString& message, int clips, const QStringList& warnings);
    void reqSetClipMuted(quint32 clipId, bool muted);
    void reqCopyClips(const QVariantList& ids);
    void reqPasteClips();
    void reqPasteAttributes(quint32 clipId);
    void reqResetTransform(quint32 clipId);
    void reqAddSourceAsLayer(quint32 sourceId);
    void reqRenameMedia(quint32 sourceId, const QString& name);
    void reqRemoveMedia(quint32 sourceId);
    void reqDeleteMediaFile(quint32 sourceId);
    void reqKeepRanges(quint32 clipId, const QVariantList& r);
    void reqRemoveSilences(quint32 clipId, double minSil, double pad);
    void engineChanged();
    void errorChanged();
    void playingChanged();
    void positionChanged();
    void projectChanged();
    void mediaChanged();
    void frameChanged();
    void clipCreated(int clipId);
    void fenceReached(int seq);
    void frameGrabbed(int seq, const QImage& image);
    void framesGrabbed(int seq, const QImage& sheet, const QVariantList& info);
    void scopesChanged();
    void layerModeChanged();
    void timelineMetaChanged();                    // nuevas imágenes en image://fx/scope_* (scopeRev cambia)
    void textEditingChanged();
    void scopesStats(int seq, const QVariantMap& stats);
    void notice(const QString& text, bool isError);
    void thumbsChanged();
    void exportChanged();
    void fileChanged();
    void compChanged();
    void canvasChanged();
    void floatWorkspaceChanged();
    void duckingChanged();
    void subtitleStyleChanged();
    void transcribeStarted(const QString& lang);
    void transcribeFinished(bool ok, const QString& message);
    void trackingChanged();     // el estado del análisis del tracker (progreso ✓)
    void activeTrackTargetChanged();
    void loudnessChanged();
    void preferencesChanged();
    void firstRunChanged();
    void testModeChanged();
    void proxyChanged();
    void reqSetProxyMode(int mode);
    void compositionChanged();
    void viewerControlsChanged();
    void projectSaved(bool ok, const QString& path, const QString& message);
    void projectOpened(bool ok, const QString& path, const QString& message);
    void recentProjectsChanged();
    void recoveryAvailable(const QString& path, double modifiedMs);
    void exportFinished(bool ok, const QString& path, const QString& message);
    // hacia el hilo del motor
    void reqStart(const QString& video, const QStringList& effects, bool loadDemo);
    void reqStop();
    void reqPlaying(bool playing);
    void reqSeek(qint64 us);
    void reqStep(int frames);
    void reqImport(const QString& path);
    void reqAddSource(quint32 sourceId);
    void reqAddSourceRange(quint32 sourceId, qint64 inUs, qint64 outUs);
    void reqSplit(quint32 clipId);
    void reqRemove(quint32 clipId, bool ripple);
    void reqDuplicate(quint32 clipId);
    void reqAddEffect(quint32 clipId, const QString& name);
    void reqRemoveEffect(quint32 clipId, int index);
    void reqHidden(quint32 clipId, bool hidden);
    void reqSpeed(quint32 clipId, double speed);
    void reqBeginGesture();
    void reqMove(quint32 clipId, qint64 startUs);
    void reqTrim(quint32 clipId, bool leftEdge, qint64 boundaryUs);
    void reqRoll(quint32 leftId, quint32 rightId, qint64 boundaryUs);
    void reqSlide(quint32 clipId, qint64 newStartUs);
    void reqMoveToTrack(quint32 clipId, int track);
    void reqEndGesture(bool commit);
    void reqUndo();
    void reqRedo();
    // El nombre del próximo paso del historial (el título de la orden que se
    // va a ejecutar): va al motor, que es quien guarda la pila.
    void reqPendingUndoLabel(const QString& title);
    void reqSetProperty(quint32 clipId, int fxIndex, const QString& prop, double value);
    void reqToggleKeyframe(quint32 clipId, int fxIndex, const QString& prop);
    void reqToggleKeyframes(quint32 clipId, const QStringList& props, bool adding);
    void reqResetProperty(quint32 clipId, int fxIndex, const QString& prop);
    void reqNudgeClip(quint32 clipId, double dx, double dy, double pixels);
    void reqSelectClip(int clipId);
    void reqFxThumbs(quint32 clipId);
    void reqSetTransition(quint32 aId, quint32 bId, int type, qint64 durUs, int align);
    void reqSetTrackMuted(int index, bool isAudio, bool muted);
    void reqSetTrackLocked(int index, bool isAudio, bool locked);
    void reqSetTrackDucked(int index, bool isAudio, bool ducked);
    void reqSetLayerTransition(int index, bool in, int type, double seconds);
    void reqSetClipSidechain(quint32 clipId, int duckRole, quint32 sourceClipId);
    void reqSetPosterizeFps(quint32 clipId, double fps);
    void reqSetLayer3D(quint32 clipId, bool is3D);
    // El estilo de los subtítulos (el que comparten) ✓.
    void reqSetSubtitleStyle(const QVariantMap& changes);
    void reqApplySubtitleStyleToAll();
    void reqTranscribeMedia(quint32 clipId, const QString& lang);
    void reqDownloadVoiceModel(const QString& lang);
    // El seguimiento (After Effects ✓).
    void reqSetTrackerRegion(quint32 clipId, const QVariantMap& region);
    void reqTrackMotion(quint32 clipId, int kind, bool apply, int maskIndex, bool planar);
    void reqCancelTracking();
    void reqClearTracking(quint32 clipId);
    void reqSetLayerAcceptLights(quint32 clipId, bool accept);
    void reqSetCameraEnabled(bool enabled);
    void reqSetCameraDof(bool enabled, int irisSides);
    void reqSetCameraProperty(const QString& prop, double value);
    void reqSetLightEnabled(bool enabled);
    void reqSetLightProperty(const QString& prop, double value);
    void reqAddLightLayer(const QVariantMap& opts);
    void reqSetLightLayerProperty(quint32 clipId, const QString& prop, double value);
    void reqOrbitCamera(double dYawDeg, double dPitchDeg);
    void reqPanCamera(double dxPx, double dyPx);
    void reqDollyCamera(double dzPx);
    void reqSetLayerProperty(quint32 clipId, const QString& prop, double value);
    void reqSetLayerTransform(quint32 clipId, const QString& prop, double value);
    void reqToggleLayerKeyframe(quint32 clipId, const QString& prop);
    void reqResetLayerProperty(quint32 clipId, const QString& prop);
    void reqClearTransition(quint32 aId, quint32 bId);
    void reqTransitionThumbs(quint32 aId, quint32 bId, qint64 durUs);
    void reqStartExport(const QVariantMap& settings);
    void reqStartLottieExport(const QString& path);
    void reqStartLottieImport(const QString& path);
    void reqStartFcpxmlExport(const QString& path);
    void reqNewProject();
    void reqImportMedia(const QString& path);
    void reqAddText();
    void reqImportSubtitles(const QString& path);
    void reqExportSubtitles(const QString& path);
    void reqSetTextStyle(quint32 clipId, const QVariantMap& changes);
    void reqSetFitMode(quint32 clipId, int mode);
    void reqSetClipAnimation(quint32 clipId, const QVariantMap& changes);
    void reqSetKeyInterp(quint32 clipId, int fxIndex, const QString& prop, int mode, qint64 at);
    void reqMoveKeyframes(quint32 clipId, qint64 fromUs, qint64 toUs);
    void reqPrecompose(const QVariantList& clipIds, const QString& name);
    void reqOpenComp(quint32 sourceId);
    void reqCloseComp(int levels);
    void reqSaveProject(const QString& path);
    void reqOpenProject(const QString& path, bool recovered);
    void reqSetCanvas(int w, int h);
    void reqSetComposition(const QVariantMap& m);
    void reqSetDucking(bool on, double amount);
    void reqCancelExport();
    void reqSetBehaviors(quint32 clipId, const QVariantList& list);
    void reqAddTitle(const QVariantMap& opts);
    void reqAddCamera(const QVariantMap& opts);
    void reqSetKeyAt(quint32 clipId, int fxIndex, const QString& prop, qint64 atUs, double value, int mode);
    void reqStagger(const QVariantList& clipIds, qint64 stepUs);
    void reqMotionTool(const QString& op, const QVariantMap& args);
    void reqFence(int seq);
    void reqGrabFrame(int seq);
    void reqGrabFrames(int seq, const QVariantList& timesUs);
    void reqScopesEnabled(bool on);
    void reqScopes(int seq);
    void reqCurvePoints(quint32 clipId, int fxIndex, int channel, const QVariantList& points);
    void reqLoadLut(quint32 clipId, int fxIndex, const QString& path);
    void reqEnsureColorGrade(quint32 clipId);
    void reqSetClipAudioFlags(quint32 clipId, bool reverb, bool gate);
    void reqLayerMode(bool on);
    void reqSplitTracksToLayers();
    void reqWorkArea(qint64 s, qint64 e);
    void reqMarkers(const QVariantList& m);
    void reqMoveLayer(int fromTrack, int toTrack);
    void reqSolo(const QVariantList& ids);
    void reqEditKey(quint32 clipId, const QString& prop, qint64 fromUs, qint64 toUs, double value, bool remove);
    void reqAddShape(const QVariantMap& opts);
    void reqAddShaderElement(const QString& preset, const QVariantMap& opts);
    void reqAddModel3D(const QString& source, const QVariantMap& opts);
    void reqSetModel3DStyle(quint32 clipId, const QVariantMap& changes);
    void reqAddText3D(const QString& text, const QVariantMap& opts);
    void reqExtrudeClipTo3D(quint32 clipId, double depth);
    void reqAddSolid(const QString& colorHex, qint64 durationUs);
    void reqSetSolidColor(quint32 clipId, const QString& colorHex);
    void reqAddNullLayer(qint64 durationUs);
    void reqAddAdjustmentLayer(qint64 durationUs);
    void reqFreezeFrame(quint32 clipId, qint64 durationUs);
    void reqReverseClip(quint32 clipId);
    void reqDetachAudio(quint32 clipId);
    void reqSetSpeedRamp(quint32 clipId, const QVariantList& keys);
    void reqPackageProject(const QString& destDir);
    void reqSetShapeStyle(quint32 clipId, const QVariantMap& changes);
    void reqAddMask(quint32 clipId);
    void reqAddMaskPath(quint32 clipId, const QVariantList& path);
    void reqSetMask(quint32 clipId, int index, const QVariantMap& changes);
    void reqRemoveMask(quint32 clipId, int index);
    void reqEditMaskPoint(quint32 clipId, int maskIndex, int point, double x, double y);
    void reqEditMaskTangent(quint32 clipId, int maskIndex, int point, bool inTangent, double x, double y, bool symmetric);
    void reqAddMaskPoint(quint32 clipId, int maskIndex, double x, double y);
    void reqRemoveMaskPoint(quint32 clipId, int maskIndex, int point);
    void reqEditShapePoint(quint32 clipId, int point, double x, double y);
    void reqEditShapeTangent(quint32 clipId, int point, bool inTangent, double x, double y, bool symmetric);
    void reqAddShapePoint(quint32 clipId, double x, double y);
    void reqRemoveShapePoint(quint32 clipId, int point);
    void reqEditTextPathPoint(quint32 clipId, int point, double x, double y);
    void reqEditTextPathTangent(quint32 clipId, int point, bool inTangent, double x, double y, bool symmetric);
    void reqAddTextPathPoint(quint32 clipId, double x, double y);
    void reqRemoveTextPathPoint(quint32 clipId, int point);
    void reqSetTrackMatte(quint32 clipId, int mode, quint32 matteClip);
    void reqSetBlendMode(quint32 clipId, int mode);
    void reqSetParentClip(quint32 clipId, quint32 parentId);
    void reqSetMotionBlur(quint32 clipId, bool on);
    void reqActivateComp(const QVariantList& path);

private:
    void setError(const QString& e);
    void recordRecentProject(const QString& path);

    QThread thread_;
    PreviewWorker* worker_ = nullptr;
    mutable QMutex frameMtx_;
public:
    // Lo llama el visor (hilo de dibujo de Qt) cada vez que pone un fotograma nuevo en pantalla.
    void noteShown(qint64 uploadNs) { uiShown_.fetch_add(1, std::memory_order_relaxed); uiUploadNs_.fetch_add(uploadNs, std::memory_order_relaxed); }
private:
    // Fluidez de la interfaz durante la reproducción (se anota al pausar).
    std::atomic<int> uiShown_{0};
    std::atomic<qint64> uiUploadNs_{0};
    int uiGot_ = 0; double uiLatSum_ = 0, uiLatMax_ = 0;
    void logUiStats();
    QImage frame_;
    int w_, h_;
    QVariantMap composition_;
    bool engineReady_ = false, playing_ = false, canUndo_ = false, canRedo_ = false;
    QString engineInfo_, error_;
    qint64 position_ = 0, duration_ = 0;
    // ¿Se está escribiendo? (lo pone Main.qml; lo consultan los atajos.)
    bool textEditing_ = false;
    double fps_ = 30, renderMs_ = 0;
    bool floatWorkspace_ = false;
    bool ducking_ = false;
    double duckingAmount_ = 0.6;
    int activeTrackTarget_ = 0;
    double loudnessLufs_ = std::nan(""), loudnessIntegrated_ = std::nan("");
    QString gpuName_;
    QStringList gpus_;
    bool testMode_ = false;
    int proxyMode_ = 1;
    QString proxyStatus_;
    QVariantList tracks_, media_;
    QStringList effectNames_;
    QVariantMap thumbVersions_;
    int thumbCounter_ = 0;
    bool exporting_ = false;
    // El seguimiento en curso: el estado para la interfaz ✓.
    bool tracking_ = false;
    int trackPercent_ = 0;
    QString trackMessage_;
    QString projectPath_;
    QVariantList compPath_;
    bool modified_ = false;
    qint64 savedAt_ = 0;
    double exportDone_ = 0, exportTotal_ = 0, exportFps_ = 0, exportEta_ = -1, exportBytes_ = 0;
    QString exportEncoder_;
    int fenceSeq_ = 0;
    int scopeRev_ = 0;
    bool layerMode_ = false;
    QVariantMap meta_;
    QVariantMap scopeStats_;
    int clipboardCount_ = 0;
    bool showLayerControls_ = true;
    bool showTransparencyGrid_ = false;
};

} // namespace dcore::studio
