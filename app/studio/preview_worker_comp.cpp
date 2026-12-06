// ESCRITORIO · Estudio: ajustes de la composición (como «Ajustes de
// composición» de After Effects): tamaño en píxeles, fotogramas por segundo,
// duración fija o automática, color de fondo y resolución de la vista previa.
//
// El tamaño de la composición es el de verdad (px de las propiedades, de las
// expresiones y de la exportación por defecto). La vista previa se dibuja a una
// fracción de él (Auto: lado largo ≤ 1280) para ir fluida; la proporción es la misma.
#include "preview_worker.h"
#include "live_audio.h"
#include "app_log.h"
#include "expressions.h"
#include <QColor>
#include <algorithm>
#include <cmath>

using namespace dcore;
using namespace dcore::studio;

namespace {
void logAt(AppLog::Level lv, const char* cat, const QString& text) { AppLog::post(lv, QString::fromUtf8(cat), text); }
int even(double v) { return std::max(16, int(std::lround(v / 2.0)) * 2); }
QVariantMap describeCompProp(const Property<float>& p) {
    QVariantList keys;
    for (const auto& k : p.keys()) keys << QVariant(QVariantList{double(k.t), double(k.value), int(k.mode)});
    return QVariantMap{{"def", double(p.defaultValue())}, {"keys", keys}};
}
}

QVariantMap PreviewWorker::compositionInfo() const {
    QVariantMap cam;
    QVariantMap lt;
    if (session_) {
        const auto snap = session_->snapshot();
        // Fase B1: lo que el panel de cámara muestra y edita es la cámara
        // ACTIVA: la capa de cámara si el proyecto la tiene (la que cubre el
        // cabezal, o la capa elegida si no cubre), y la de la línea de
        // tiempo en los proyectos sin capas de cámara (igual que siempre ✓).
        ClipId camClip = 0;
        const Camera3DData* cp = editingCameraData(*snap, position_, &camClip);
        const Camera3DData& c = cp ? *cp : snap->camera;
        cam = QVariantMap{
            {"layer", cp && camClip != 0},
            {"camClip", camClip},
            {"enabled", c.enabled},
            {"pos_x", double(c.posX.evaluate(position_))},
            {"pos_y", double(c.posY.evaluate(position_))},
            {"pos_z", double(c.posZ.evaluate(position_))},
            {"poi_x", double(c.poiX.evaluate(position_))},
            {"poi_y", double(c.poiY.evaluate(position_))},
            {"poi_z", double(c.poiZ.evaluate(position_))},
            {"rot_x", double(c.rotX.evaluate(position_))},
            {"rot_y", double(c.rotY.evaluate(position_))},
            {"rot_z", double(c.rotZ.evaluate(position_))},
            {"fov",   double(c.fov.evaluate(position_))},
            {"dof", c.dofEnabled},
            {"iris_sides", c.irisSides},
            {"dof_focus", double(c.dofFocus.evaluate(position_))},
            {"dof_aperture", double(c.dofAperture.evaluate(position_))},
            {"dof_blur", double(c.dofBlur.evaluate(position_))},
            {"iris_rotation", double(c.irisRotation.evaluate(position_))},
            {"props", QVariantMap{
                {"pos_x", describeCompProp(c.posX)},
                {"pos_y", describeCompProp(c.posY)},
                {"pos_z", describeCompProp(c.posZ)},
                {"poi_x", describeCompProp(c.poiX)},
                {"poi_y", describeCompProp(c.poiY)},
                {"poi_z", describeCompProp(c.poiZ)},
                {"rot_x", describeCompProp(c.rotX)},
                {"rot_y", describeCompProp(c.rotY)},
                {"rot_z", describeCompProp(c.rotZ)},
                {"fov",   describeCompProp(c.fov)},
                {"dof_focus", describeCompProp(c.dofFocus)},
                {"dof_aperture", describeCompProp(c.dofAperture)},
                {"dof_blur", describeCompProp(c.dofBlur)},
                {"iris_rotation", describeCompProp(c.irisRotation)}
            }}
        };
        // La cámara de capa nunca lleva "enabled" en falso (su actividad es
        // cubrir el instante sin estar oculta): el informe la refleja.
        if (camClip) cam["enabled"] = true;
        const Light3DData& l = snap->light;
        lt = QVariantMap{
            {"enabled", l.enabled},
            {"pos_x", double(l.posX.evaluate(position_))},
            {"pos_y", double(l.posY.evaluate(position_))},
            {"pos_z", double(l.posZ.evaluate(position_))},
            {"intensity", double(l.intensity.evaluate(position_))},
            {"ambient",   double(l.ambient.evaluate(position_))},
            {"specular",  double(l.specular.evaluate(position_))},
            {"shininess", double(l.shininess.evaluate(position_))},
            {"light_type", int(std::lround(l.lightType.evaluate(position_)))},
            {"cone_angle", double(l.coneAngle.evaluate(position_))},
            {"cone_feather", double(l.coneFeather.evaluate(position_))},
            {"fill_intensity", double(l.fillIntensity.evaluate(position_))},
            {"color_r", double(l.colorR.evaluate(position_))},
            {"color_g", double(l.colorG.evaluate(position_))},
            {"color_b", double(l.colorB.evaluate(position_))},
            {"poi_x", double(l.poiX.evaluate(position_))},
            {"poi_y", double(l.poiY.evaluate(position_))},
            {"poi_z", double(l.poiZ.evaluate(position_))},
            {"casts_shadows", l.castsShadows.evaluate(position_) >= 0.5f},
            {"shadow_darkness", double(l.shadowDarkness.evaluate(position_))},
            {"props", QVariantMap{
                {"pos_x",     describeCompProp(l.posX)},
                {"pos_y",     describeCompProp(l.posY)},
                {"pos_z",     describeCompProp(l.posZ)},
                {"poi_x",     describeCompProp(l.poiX)},
                {"poi_y",     describeCompProp(l.poiY)},
                {"poi_z",     describeCompProp(l.poiZ)},
                {"intensity", describeCompProp(l.intensity)},
                {"ambient",   describeCompProp(l.ambient)},
                {"specular",  describeCompProp(l.specular)},
                {"shininess", describeCompProp(l.shininess)},
                {"light_type", describeCompProp(l.lightType)},
                {"cone_angle", describeCompProp(l.coneAngle)},
                {"cone_feather", describeCompProp(l.coneFeather)},
                {"fill_intensity", describeCompProp(l.fillIntensity)},
                {"color_r",   describeCompProp(l.colorR)},
                {"color_g",   describeCompProp(l.colorG)},
                {"color_b",   describeCompProp(l.colorB)},
                {"casts_shadows", describeCompProp(l.castsShadows)},
                {"shadow_darkness", describeCompProp(l.shadowDarkness)}
            }}
        };
    }
    return QVariantMap{{"width", compW_}, {"height", compH_}, {"fps", fixedFps_}, {"detectedFps", fps_},
                       {"durationUs", double(fixedDurUs_)}, {"contentUs", double(contentDurUs_)},
                       {"background", bgColor_.alpha() == 0 ? QString() : bgColor_.name(QColor::HexArgb)},
                       {"preview", previewRes_}, {"previewWidth", int(w_)}, {"previewHeight", int(h_)},
                       {"floatWorkspace", floatWorkspace_}, {"camera", cam}, {"light", lt}};
}

// Proporción elegida en la barra superior / por la IA: la composición pasa a
// esa proporción con el lado corto en 1080 (1920×1080, 1080×1920, 1080×1080…).
void PreviewWorker::setCanvas(int w, int h) {
    if (w <= 0 || h <= 0) return;
    const double a = double(w) / double(h);
    QVariantMap m;
    if (a >= 1) { m["width"] = even(1080 * a); m["height"] = 1080; }
    else { m["width"] = 1080; m["height"] = even(1080 / a); }
    setComposition(m);
}

// El espacio de trabajo flotante (RGBA16F). Cambia el FORMATO de las
// imágenes del compositor, así que hay que rehacer el dibujante.
void PreviewWorker::setFloatWorkspace(bool on) {
    if (floatWorkspace_ == on) return;
    floatWorkspace_ = on;
    if (renderer_) renderer_->setFloatWorkspace(on);
    settingsDirty_ = true; settingsAutosaved_ = false;
    logAt(AppLog::Info, "Proyecto", QStringLiteral("Espacio de trabajo: %1").arg(on ? QStringLiteral("flotante (RGBA16F, HDR con margen)")
                                                                                  : QStringLiteral("8 bits")));
}

// ── ducking del proyecto ────────────────────────────────────────────────
// La música baja sola cuando hay voz (AudioMixer::setDucking). Es un ajuste
// del proyecto, no de un clip: se guarda con él y lo usan el visor y la
// exportación (los dos mezclan con un AudioMixer del núcleo).
void PreviewWorker::setDucking(bool on, double amount) {
    const double amt = std::clamp(amount, 0.0, 1.0);
    if (ducking_ == on && std::abs(duckingAmount_ - amt) < 1e-6) return;
    ducking_ = on;
    duckingAmount_ = amt;
    if (audio_) audio_->setDucking(ducking_, float(duckingAmount_));
    settingsDirty_ = true; settingsAutosaved_ = false;
    emit duckingChanged(ducking_, duckingAmount_);
    emitFileState();
    logAt(AppLog::Info, "Audio", ducking_
        ? QStringLiteral("Ducking activado: la música baja un %1 % mientras hay voz").arg(int(duckingAmount_ * 100))
        : QStringLiteral("Ducking desactivado"));
}

void PreviewWorker::setComposition(const QVariantMap& m) {
    const int W = m.contains("width") ? std::clamp(m.value("width").toInt(), 16, 8192) & ~1 : compW_;
    const int H = m.contains("height") ? std::clamp(m.value("height").toInt(), 16, 8192) & ~1 : compH_;
    if (m.contains("fps")) fixedFps_ = std::clamp(m.value("fps").toDouble(), 0.0, 240.0);
    if (m.contains("durationUs")) fixedDurUs_ = std::clamp<qint64>(m.value("durationUs").toLongLong(), 0, qint64(24) * 3600 * 1'000'000);
    if (m.contains("background")) {
        const QString c = m.value("background").toString();
        bgColor_ = c.isEmpty() ? QColor(0, 0, 0, 0) : QColor(c);
        if (!bgColor_.isValid()) bgColor_ = QColor(0, 0, 0, 0);
    }
    if (m.contains("preview")) previewRes_ = std::clamp(m.value("preview").toInt(), 0, 4);
    // El espacio de trabajo flotante (RGBA16F): cambia el formato de las
    // imágenes del compositor, así que el dibujante se rehace.
    if (m.contains("floatWorkspace")) setFloatWorkspace(m.value("floatWorkspace").toBool());
    compW_ = W; compH_ = H;
    setExpressionCanvas(compW_, compH_);
    applyBackground();
    applyPreviewSize();
    settingsDirty_ = true; settingsAutosaved_ = false;
    logAt(AppLog::Info, "Proyecto", QStringLiteral("Composición: %1×%2 · %3 · %4%5")
              .arg(compW_).arg(compH_)
              .arg(fixedFps_ > 0 ? QStringLiteral("%1 fps").arg(fixedFps_, 0, 'g', 5) : QStringLiteral("fps del video"))
              .arg(fixedDurUs_ > 0 ? QStringLiteral("%1 s").arg(double(fixedDurUs_) / 1e6, 0, 'f', 2) : QStringLiteral("duración automática"))
              .arg(bgColor_.alpha() ? QStringLiteral(" · fondo %1").arg(bgColor_.name()) : QString()));
    publish();
    emit compositionChanged(compositionInfo());
    emitFileState();
}

void PreviewWorker::applyBackground() {
    const float a = float(bgColor_.alphaF());
    if (renderer_) renderer_->setBackground(float(bgColor_.redF()), float(bgColor_.greenF()), float(bgColor_.blueF()), a);
    // El trabajo de exportación lleva SU foto del fondo (la del momento en que
    // se preparó): cambiar el fondo con una exportación en marcha no la
    // altera a mitad ✓ (igual que el resto del proyecto).
    dirty_ = true;
}

// Vista previa: Auto (lado largo ≤ 1280), Completa, Mitad, Tercio o Cuarto.
void PreviewWorker::applyPreviewSize() {
    double s = 1.0;
    if (previewRes_ == 0) s = std::min(1.0, 1280.0 / double(std::max(compW_, compH_)));
    else s = 1.0 / double(previewRes_);
    s *= adaptiveScale_;   // el ajuste automático va por encima del que eligió la persona
    resizePreview(even(compW_ * s), even(compH_ * s));
    emit canvasChanged(compW_, compH_, int(w_), int(h_));
}
