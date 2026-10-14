// ESCRITORIO · Estudio: miniaturas de efectos para QML ("image://fx/<efecto>?<versión>").
// Las dibuja el hilo del motor sobre el clip seleccionado; aquí solo se guardan.
#pragma once
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>

namespace dcore::studio {

class FxThumbProvider : public QQuickImageProvider {
public:
    FxThumbProvider() : QQuickImageProvider(QQuickImageProvider::Image) { s_instance = this; }
    ~FxThumbProvider() override { if (s_instance == this) s_instance = nullptr; }
    static FxThumbProvider* instance() { return s_instance; }

    void set(const QString& name, const QImage& img) { QMutexLocker l(&mtx_); images_[name] = img; }

    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override {
        QImage img;
        { QMutexLocker l(&mtx_); img = images_.value(id.section('?', 0, 0)); }
        if (img.isNull()) { img = QImage(16, 9, QImage::Format_RGBA8888); img.fill(Qt::transparent); }
        if (size) *size = img.size();
        if (requested.isValid() && !requested.isEmpty() && requested != img.size())
            img = img.scaled(requested, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        return img;
    }

private:
    inline static FxThumbProvider* s_instance = nullptr;
    QMutex mtx_;
    QHash<QString, QImage> images_;
};

} // namespace dcore::studio
