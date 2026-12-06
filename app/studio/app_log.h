// ESCRITORIO · Estudio: registro (log) de todo lo que pasa en la aplicación.
// Recoge cuatro fuentes en un solo lugar, desde cualquier hilo:
//   · el motor (__android_log_print del núcleo, vía el sustituto de log.h),
//   · Qt y QML (qDebug/qWarning, console.log, errores de enlaces),
//   · FFmpeg (avisos y errores del decodificador),
//   · la propia aplicación (cada edición, medio, reproducción, aviso).
// Lo guarda en un archivo por sesión y lo expone a QML como `AppLog`, un
// modelo de lista con filtro por nivel y texto para la ventana Log.
#pragma once
#include <QAbstractListModel>
#include <QFile>
#include <QMutex>
#include <QQmlEngine>
#include <QtQml/qqmlregistration.h>
#include <deque>
#include <vector>

namespace dcore::studio {

class AppLog : public QAbstractListModel {
    Q_OBJECT
    QML_NAMED_ELEMENT(AppLog)
    QML_SINGLETON
    Q_PROPERTY(int total READ total NOTIFY countsChanged)
    Q_PROPERTY(int visibleCount READ visibleCount NOTIFY countsChanged)
    Q_PROPERTY(int warnings READ warnings NOTIFY countsChanged)
    Q_PROPERTY(int errors READ errors NOTIFY countsChanged)
    Q_PROPERTY(int unseenProblems READ unseenProblems NOTIFY countsChanged)
    Q_PROPERTY(int minLevel READ minLevel WRITE setMinLevel NOTIFY filterChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(QString filePath READ filePath CONSTANT)

public:
    enum Level { Debug = 0, Info = 1, Warning = 2, Error = 3 };
    Q_ENUM(Level)
    enum Role { TimeRole = Qt::UserRole + 1, LevelRole, CategoryRole, MessageRole, SeqRole };

    // Crea el registro, abre el archivo de la sesión y engancha Qt, el motor
    // y FFmpeg. Llamar una vez, justo después de crear QGuiApplication.
    static void install();
    static AppLog* instance();
    static AppLog* create(QQmlEngine*, QJSEngine*) {
        QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
        return instance();
    }
    // Desde cualquier hilo. Nunca llama a qDebug (no hay recursión).
    static void post(Level level, const QString& category, const QString& text);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int total() const { return int(all_.size()); }
    int visibleCount() const { return int(visible_.size()); }
    int warnings() const { return warnings_; }
    int errors() const { return errors_; }
    int unseenProblems() const { return unseen_; }
    int minLevel() const { return minLevel_; }
    void setMinLevel(int level);
    QString filter() const { return filter_; }
    void setFilter(const QString& f);
    QString filePath() const { return filePath_; }

    Q_INVOKABLE void note(int level, const QString& category, const QString& text) { post(Level(level), category, text); }
    Q_INVOKABLE void clear();
    Q_INVOKABLE void markSeen();
    Q_INVOKABLE void copyVisible() const;                // lo que se ve con el filtro actual
    Q_INVOKABLE void copyRow(int row) const;
    Q_INVOKABLE void revealFile() const;                 // Finder / Explorador
    Q_INVOKABLE QString lineAt(int row) const;

signals:
    void countsChanged();
    void filterChanged();

private:
    struct Entry { qint64 seq; qint64 ms; Level level; QString category, text; };
    explicit AppLog(QObject* parent = nullptr);
    void openFile();
    void flush();                                        // hilo de la interfaz
    bool passes(const Entry& e) const;
    void rebuild();
    const Entry& entry(qint64 seq) const { return all_[size_t(seq - firstSeq_)]; }
    static QString format(const Entry& e, bool withDate);

    static constexpr size_t kMaxEntries = 20000;

    // pendiente de pasar al modelo (lo llenan otros hilos)
    QMutex mtx_;
    std::vector<Entry> pending_;
    qint64 nextSeq_ = 0;
    QFile file_;

    // modelo (solo hilo de la interfaz)
    std::deque<Entry> all_;
    std::deque<qint64> visible_;
    qint64 firstSeq_ = 0;
    int warnings_ = 0, errors_ = 0, unseen_ = 0, minLevel_ = Debug;
    QString filter_, filePath_;
};

// Atajo de registro con la categoría como literal.
inline void logAt(AppLog::Level lv, const char* cat, const QString& text) {
    AppLog::post(lv, QString::fromUtf8(cat), text);
}

} // namespace dcore::studio
