// ESCRITORIO · Estudio: el registro ÚNICO de órdenes del editor.
//
// Cada cosa que el editor sabe hacer (añadir un título, animar, escalonar,
// cambiar el lienzo…) se declara UNA vez aquí, con nombre, descripción en
// español y parámetros tipados. De ese mismo registro beben:
//   · la paleta ⌘K (lo busca y lo ejecuta con el clip seleccionado),
//   · el servidor MCP (cada orden es una "herramienta" con esquema JSON),
//   · las pruebas por línea de órdenes (--action cmd:nombre:{json}).
// Así un agente nunca puede hacer algo que la interfaz no pueda, y una función
// nueva aparece en los tres sitios a la vez. Las órdenes son modulares: se
// registran por grupos (commands_builtin.cpp) y un módulo nuevo añade las
// suyas sin tocar este archivo.
//
// Unidades hacia fuera (paleta y agentes), las de un editor y no las del motor:
// tiempo en SEGUNDOS, posición en el lienzo de −1 a 1 (0 = centro, y hacia
// abajo positivo), escala como factor (1 = 100 %), giro en GRADOS,
// opacidad de 0 a 1.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <cstdint>
#include <functional>

namespace dcore::studio {

class StudioController;

struct CommandParam {
    QString name;
    QString type;                 // number · integer · string · boolean · array · object
    QString description;
    bool required = false;
    QStringList choices;          // enum
    QJsonObject schema;           // esquema completo (para array / object); si vacío, se deduce
};

// Los parámetros que repiten casi todas las órdenes de clip.
inline CommandParam clipP() {
    return {QStringLiteral("clip"), QStringLiteral("integer"),
            QStringLiteral("id del clip (ver tracks en el estado del proyecto)"), true, {}, {}};
}
inline CommandParam clipsP() {
    return {QStringLiteral("clips"), QStringLiteral("array"), QStringLiteral("ids de clips"), true, {}, {}};
}

// Rasgos de una orden. Antes eran cuatro booleanos posicionales
// (`{}, false, true, false, false,`): con 99 órdenes expuestas por MCP, un
// booleano en el sitio equivocado convertía una orden destructiva en "solo
// lectura" sin que nada avisara. Ahora cada rasgo se nombra.
enum class CmdTraits : uint8_t {
    None       = 0,
    Mutating   = 1 << 0,   // cambia el proyecto (cuenta para el historial de deshacer)
    Agent         = 1 << 1,   // disponible para los agentes (el servidor MCP)
    Palette    = 1 << 2,   // aparece en ⌘K
    NeedsClip  = 1 << 3,   // en ⌘K, usa el clip seleccionado como "clip"
    // La orden lee un archivo de una ruta que da quien la llama. Para un agente
    // esto es una vía de exfiltración: import_media con una ruta absoluta
    // seguido de watch_clip manda los fotogramas de ese archivo a un modelo
    // remoto. Las órdenes con este rasgo requieren confirmación humana
    // explícita y su ruta se valida contra la biblioteca del proyecto.
    FileAccess = 1 << 4,
};
constexpr CmdTraits operator|(CmdTraits a, CmdTraits b) { return CmdTraits(uint8_t(a) | uint8_t(b)); }
constexpr bool hasTrait(CmdTraits set, CmdTraits t) { return (uint8_t(set) & uint8_t(t)) != 0; }

struct Command {
    QString name;                 // snake_case, en inglés (lo que ve la IA)
    QString title;                // lo que ve la persona en ⌘K
    QString category;             // Títulos, Animación, Línea de tiempo, Efectos, Proyecto…
    QString description;          // para la IA y como ayuda en ⌘K
    QList<CommandParam> params;
    CmdTraits traits = CmdTraits::Mutating | CmdTraits::Agent | CmdTraits::Palette;
    std::function<QVariantMap(const QVariantMap&)> run;

    bool mutating() const   { return hasTrait(traits, CmdTraits::Mutating); }
    bool agent() const      { return hasTrait(traits, CmdTraits::Agent); }
    bool palette() const    { return hasTrait(traits, CmdTraits::Palette); }
    bool needsClip() const  { return hasTrait(traits, CmdTraits::NeedsClip); }
    bool fileAccess() const { return hasTrait(traits, CmdTraits::FileAccess); }
};

// Puente con el historial de deshacer.
//
// El registro de órdenes sabe el TÍTULO de cada orden (Command::title) y ese
// título es el nombre del paso de deshacer: sin él, la persona y el agente saben
// que hay algo que deshacer pero no QUÉ. El puente lleva ese nombre hasta el
// motor —que es quien guarda la pila— y trae de vuelta los nombres de lo que
// se puede deshacer y rehacer.
//
// Lo implementa el controlador del estudio. Una sola conexión:
//     Commands::instance()->setHistoryBridge(this);
// El controlador lo enlaza con su worker (que vive en otro hilo) y con la
// sesión de edición que guarda la pila.
class HistoryBridge {
public:
    virtual ~HistoryBridge() = default;
    // La orden «title» (identificador «name») se va a ejecutar: avisa al motor
    // para que el próximo paso del historial se llame así. Un título VACÍO
    // significa «borra el nombre pendiente» (la orden falló y no dejó paso:
    // así el nombre no se cuelga en una edición posterior que no tiene que ver
    // con ella).
    virtual void onAction(const QString& title, const QString& name) = 0;
    // El motor publica los nombres de lo que se va a deshacer y a rehacer.
    virtual void onLabels(const QString& undoLabel, const QString& redoLabel) = 0;
};

class Commands : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Commands)
    QML_SINGLETON
    // selección de la interfaz: valores por defecto de "clip" y "clips"
    Q_PROPERTY(int currentClip READ currentClip WRITE setCurrentClip NOTIFY selectionChanged)
    Q_PROPERTY(QVariantList selection READ selection WRITE setSelection NOTIFY selectionChanged)
    // El nombre de la acción que se va a deshacer ("" si no hay nada) y el de
    // la que se va a rehacer: el historial guarda el nombre de cada paso.
    Q_PROPERTY(QString undoLabel READ undoLabel NOTIFY historyLabelsChanged)
    Q_PROPERTY(QString redoLabel READ redoLabel NOTIFY historyLabelsChanged)
public:
    static Commands* instance();
    static Commands* create(QQmlEngine*, QJSEngine*) {
        QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
        return instance();
    }

    // Registrar (o sustituir) una orden. Devuelve la orden guardada, para poder
    // marcarla (p.ej. fileAccess) sin buscarla otra vez.
    Command* add(Command c);
    const QList<Command>& all() const { return list_; }
    const Command* find(const QString& name) const;

    // Ejecuta una orden. Devuelve {ok, error?, …resultado}. Nunca lanza.
    Q_INVOKABLE QVariantMap run(const QString& name, const QVariantMap& args);
    // Entradas para ⌘K: [{name, title, category, description, needsClip, enabled}]
    Q_INVOKABLE QVariantList paletteItems() const;

    // Para la IA: herramientas en formato neutro [{name, description, parameters}]
    QJsonArray toolSchemas() const;
    // Estado del proyecto en las unidades de fuera, compacto.
    QJsonObject projectState() const;
    // Catálogos (efectos, presets, comportamientos, transiciones, curvas…)
    QJsonObject catalog() const;

    int currentClip() const { return current_; }
    void setCurrentClip(int id) { if (id != current_) { current_ = id; emit selectionChanged(); } }
    QVariantList selection() const { return selection_; }
    void setSelection(const QVariantList& s) { selection_ = s; emit selectionChanged(); }

    // Ayudas para los módulos de órdenes
    static QVariantMap ok(const QVariantMap& extra = {});
    static QVariantMap fail(const QString& why);
    QVariantMap findClipState(int clipId) const;          // del último proyecto publicado (unidades del motor)

    // ── historial con nombre ────────────────────────────────────────────
    // El puente con el motor del historial (ver HistoryBridge). Lo instala el
    // controlador del estudio; mientras no haya puente, el registro funciona
    // igual: sólo pierde los nombres.
    void setHistoryBridge(HistoryBridge* bridge) { bridge_ = bridge; }
    // El nombre de lo que se va a deshacer y de lo que se va a rehacer.
    QString undoLabel() const { return undoLabel_; }
    QString redoLabel() const { return redoLabel_; }
    // Lo llama el puente cuando el motor publica los nombres nuevos.
    void setHistoryLabels(const QString& undoLabel, const QString& redoLabel);

signals:
    void selectionChanged();
    void executed(const QString& name, const QVariantMap& args, const QVariantMap& result);
    void historyLabelsChanged();

private:
    explicit Commands(QObject* parent = nullptr);
    QList<Command> list_;
    int current_ = 0;
    QVariantList selection_;
    HistoryBridge* bridge_ = nullptr;
    QString undoLabel_, redoLabel_;
};

// Registra las órdenes de fábrica (commands_builtin.cpp).
void registerBuiltinCommands(Commands& reg, StudioController& studio);

// Los dominios que crecen rápido registran sus órdenes en su propio
// fichero: el registro único llegó a 109 órdenes en 1583 líneas y ya no se
// leía. Estos tres ficheros siguen la misma forma (Commands&, StudioController&)
// y se invocan desde registerBuiltinCommands.
void registerMediaCommands(Commands& reg, StudioController& studio);        // commands_media.cpp
void registerAutoEditCommands(Commands& reg, StudioController& studio);    // commands_autoedit.cpp
void registerInterchangeCommands(Commands& reg, StudioController& studio); // commands_interchange.cpp
void registerRotoCommands(Commands& reg, StudioController& studio);        // commands_roto.cpp
void registerHistoryCommands(Commands& reg, StudioController& studio);     // commands_history.cpp
void registerWorkspaceCommands(Commands& reg, StudioController& studio);   // commands_workspace.cpp
QJsonArray transitionCatalog();

} // namespace dcore::studio
