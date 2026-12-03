// ESCRITORIO · Percepción: lo que el editor puede MOSTRAR de un material.
//
// Aquí vive lo que hace que un agente pueda ver el video, no solo manejarlo:
// la hoja de contactos con los fotogramas del tramo, la medida de cada
// muestra (brillo, cuanto cambia la imagen) y lo que se dice en frases cortas.
//
// La implementación estaba dentro del asistente (app/studio/ai/assistant.cpp)
// y por eso solo el asistente la alcanzaba: el servidor MCP ejecutaba la
// orden del registro y recibía un "ok" vacío. Aquí vive la implementación y
// las dos puertas (la interfaz y el MCP) la usan.
//
// Hay dos maneras de llamar a lo mismo:
//   · el asistente, que es asíncrono: entra la orden y la respuesta llega
//     cuando el motor termina (su maquinaria: asyncPending_, mergeAsync…);
//   · el servidor MCP, que atiende a un agente por la entrada estándar y no
//     puede esperar sin techo: usa las funciones de aquí, que ESPERAN con
//     tope (Waiter). Ese tope es lo que garantiza que el servidor nunca se
//     queda colgado: si el motor no contesta, la orden falla y se responde.
#pragma once
#include "commands.h"
#include <QEventLoop>
#include <QImage>
#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <utility>

namespace dcore::studio {

class StudioController;

// Una foto con su sitio en la linea de tiempo.
struct PerceptFrame {
    double t = 0;      // segundos en la linea de tiempo
    double luma = 0;   // 0..1: el brillo medio de la muestra
    double motion = 0; // 0..1: cuanto cambia con respecto a la anterior
    bool hasMotion = false;   // la primera muestra no tiene con que compararse
};

// El resultado de mirar un tramo.
struct Perception {
    QVector<PerceptFrame> frames;
    QImage sheet;      // la hoja de contactos: todas las muestras en una imagen
    double from = 0;   // segundos en la linea de tiempo
    double to = 0;
    bool ok = false;
    QString error;
};

// Un clip de la linea de tiempo y de donde sale su imagen.
struct ClipSpan {
    bool ok = false;
    QString path;      // el fichero de origen (vacio si el clip no tiene)
    double speed = 1;
    qint64 start = 0;  // µs: donde empieza el clip en la linea de tiempo
    qint64 dur = 0;    // µs: cuanto dura
    qint64 in = 0;     // µs: el punto de entrada dentro del fichero
};

// ── Espera acotada ────────────────────────────────────────────────────────
// Un bucle de eventos con reloj. El hilo de la interfaz sigue vivo (para que
// lleguen las señales del hilo de render) pero la espera se corta sola: el
// servidor MCP no puede quedarse colgado esperando al motor.
class Waiter {
public:
    explicit Waiter(int timeoutMs);
    ~Waiter();
    Waiter(const Waiter&) = delete;
    Waiter& operator=(const Waiter&) = delete;

    // Escucha una señal: `slot` recibe sus argumentos y devuelve true cuando
    // el resultado es el que se esperaba (y entonces la espera termina) o
    // false si esa señal no era la buscada.
    template <class Sender, class Signal, class Slot>
    void watch(Sender* sender, Signal signal, Slot slot) {
        conn_ = QObject::connect(sender, signal, sender, [this, slot](auto&&... a) {
            if (!slot(std::forward<decltype(a)>(a)...)) return;
            arrived_ = true;
            loop_.quit();
        });
    }
    // Espera. Devuelve true si llego el resultado antes de que se acabara el tiempo.
    bool exec();
    bool arrived() const { return arrived_; }
    void quit() { loop_.quit(); }
private:
    QEventLoop loop_;
    QTimer timer_;
    QMetaObject::Connection conn_;
    bool arrived_ = false;
};

// ── Trabajo bloqueante ────────────────────────────────────────────────────
// Un trabajo que tarda (transcribir) se hace fuera del hilo de la interfaz
// para no congelar la app, y su resultado vuelve aqui. La espera tiene tope.
class Worker {
public:
    // Corre `work` en un hilo de trabajo y espera con tope. Devuelve true si
    // el trabajo termino; entonces `result()` vale lo que devolvio.
    bool run(int timeoutMs, const std::function<QJsonObject()>& work);
    const QJsonObject& result() const { return result_; }
private:
    QJsonObject result_;
};

// ── Medir ─────────────────────────────────────────────────────────────────
// Mide un tramo: N fotogramas de la composicion (lo que se ve) con su brillo
// y cuanto cambia la imagen respecto a la muestra anterior. Espera con tope.
Perception perceiveRange(StudioController& S, const QVariantList& timesUs, int timeoutMs = 20000);

// El fotograma del visor tal como se ve. Espera con tope.
bool grabViewerFrame(StudioController& S, QImage& out, int timeoutMs = 15000);

// Las cifras de color de uno o varios instantes, en el mismo orden en que se
// pidieron. Espera con tope.
QVariantList measureScopes(StudioController& S, const QList<double>& timesS, int timeoutMs = 20000);

// ── Escuchar ──────────────────────────────────────────────────────────────
// El clip de la linea de tiempo y su fichero de origen.
ClipSpan clipSpan(StudioController& S, int clipId);

// Escucha un tramo: que se dice y cuando, en frases cortas (las unidades de
// corte). BLOQUEA: llamar desde un hilo de trabajo. Los tiempos salen en la
// LINEA DE TIEMPO (segundos). Sin whisper: solo donde se habla.
QJsonObject listenSpan(const ClipSpan& c, const QString& lang, bool words, QString* err, int* phrases);

// ── La puerta de las rutas ────────────────────────────────────────────────
// Una orden puede pedir una ruta. Y hay dos riesgos distintos:
//
//   · LEER un archivo de una ruta arbitraria es una via de exfiltracion:
//     import_media con una ruta absoluta y, detras, watch_clip, manda a un
//     modelo remoto los fotogramas de un archivo de cualquier sitio del
//     disco. Solo se permite una ruta que la persona ya importo al proyecto.
//   · ESCRIBIR en una ruta arbitraria puede pisar archivos de la persona:
//     solo se permite dentro de la zona del proyecto (la carpeta de
//     exportacion, la de capturas o la del propio proyecto).
//
// La comprobacion vive aqui, en la capa compartida, para que el asistente y
// el servidor MCP se comporten igual por construccion y ninguna puerta la
// esquive. Se llama ANTES de ejecutar la orden.

// ¿La persona ya importo este archivo al proyecto (biblioteca de medios)?
bool pathInMediaLibrary(const QString& path);

// ¿Esta orden lee un archivo de una ruta que da quien llama? El rasgo
// FileAccess del registro lo declara; ademas, las ordenes que cambian el
// proyecto con una ruta (importar un subtitulo, un Lottie) leen del disco.
bool commandReadsFile(const Command& cmd);

// ¿Se puede escribir aqui? (la zona del proyecto)
bool pathIsWritableArea(const QString& path);

// El veredicto de la puerta para una orden y sus argumentos.
struct PathVerdict {
    bool allowed = true;
    QString reason;
};

// La puerta de LECTURA: la ruta tiene que estar en la biblioteca de medios
// (lo que la persona ya importo) o en la zona del proyecto.
PathVerdict checkReadPath(const QString& path);

// La puerta de ESCRITURA: la ruta tiene que estar en la zona del proyecto.
PathVerdict checkWritePath(const QString& path);

// La puerta completa: mira que hace la orden con la ruta que pide y la
// comprueba. La usa el servidor MCP antes de ejecutar la orden.
PathVerdict checkCommandPath(const Command& cmd, const QVariantMap& args);

} // namespace dcore::studio
