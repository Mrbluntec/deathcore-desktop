#include "expressions.h"
#include "app_log.h"
#include "../../core/timeline/behavior.h"
#include <QHash>
#include <QJSEngine>
#include <QMutex>
#include <QSet>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace dcore::studio {

namespace {
std::atomic<int> g_w{1280}, g_h{720};
constexpr double kPi = 3.14159265358979323846;

// ── Presupuesto de evaluación ──────────────────────────────────────────────
// Auditoría 2026-10-20: las expresiones se evaluaban sin ningún límite. Una
// expresión como «while(true){}» congelaba la interfaz (checkExpression se
// llama en el hilo de la GUI) y, si llegaba al hilo del motor, mataba la
// reproducción. La IA podía alcanzarla con set_expression.
//
// Ahora cada evaluación tiene: un plazo (reloj monotónico), un tope de
// operaciones y un tope de anidamiento. Tras un aborto el motor se destruye:
// el estado de la VM puede quedar corrupto al interrumpirla (mismo motivo por
// el que crates/expr de EffectCraft reemplaza el contexto tras un timeout).

constexpr int kMaxNesting = 32;          // niveles de anidamiento de llaves
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
constexpr int kMaxOps = 2'000'000;       // operaciones de script por evaluación
#endif
constexpr int kCheckTimeoutMs = 1500;    // comprobación en la GUI
constexpr int kFrameTimeoutMs = 250;     // por fotograma en el motor

// Estimador de anidamiento: el parser de JavaScript de Qt recursiona por
// nivel y con 2 MiB de pila aborta la aplicación alrededor de 75 niveles
// (medido en crates/expr de EffectCraft, MAX_NESTING=32). Se rechaza antes
// de compilar.
int estimateNesting(const QString& code) {
    int depth = 0, max = 0;
    bool inStr = false, inLineComment = false, inBlockComment = false;
    QChar quote;
    for (int i = 0; i < code.size(); ++i) {
        const QChar c = code[i];
        const QChar n = (i + 1 < code.size()) ? code[i + 1] : QChar();
        if (inLineComment) { if (c == QLatin1Char('\n')) inLineComment = false; continue; }
        if (inBlockComment) { if (c == QLatin1Char('*') && n == QLatin1Char('/')) { inBlockComment = false; ++i; } continue; }
        if (inStr) {
            if (c == QLatin1Char('\\')) { ++i; continue; }
            if (c == quote) inStr = false;
            continue;
        }
        if (c == QLatin1Char('/') && n == QLatin1Char('/')) { inLineComment = true; ++i; continue; }
        if (c == QLatin1Char('/') && n == QLatin1Char('*')) { inBlockComment = true; ++i; continue; }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'') || c == QLatin1Char('`')) { inStr = true; quote = c; continue; }
        if (c == QLatin1Char('(') || c == QLatin1Char('[') || c == QLatin1Char('{')) {
            if (++depth > max) max = depth;
            if (depth > kMaxNesting) return depth;
            continue;
        }
        if (c == QLatin1Char(')') || c == QLatin1Char(']') || c == QLatin1Char('}')) { if (depth > 0) --depth; }
    }
    return max;
}

// Funciones que ve el código (deterministas: ruido con semilla).
const char* kPrelude = R"JS(
var __h = function(n){ n = Math.sin(n * 12.9898 + 78.233) * 43758.5453; return n - Math.floor(n); };
var noise = function(x){ var i = Math.floor(x), f = x - i; var u = f*f*(3-2*f); return (__h(i)*(1-u) + __h(i+1)*u) * 2 - 1; };
var __wig = function(t, f, a, s){ var x = t * f; var o = s * 17.31; return a * (noise(x + o) * 0.7 + noise(x * 2.03 + o + 5.1) * 0.3); };
var clamp = function(v, a, b){ return Math.min(Math.max(v, Math.min(a, b)), Math.max(a, b)); };
var linear = function(t, t0, t1, v0, v1){ if (v0 === undefined) { v1 = t1; v0 = t0; t0 = 0; t1 = 1; } var u = t1 === t0 ? 1 : clamp((t - t0) / (t1 - t0), 0, 1); return v0 + (v1 - v0) * u; };
var ease = function(t, t0, t1, v0, v1){ if (v0 === undefined) { v1 = t1; v0 = t0; t0 = 0; t1 = 1; } var u = t1 === t0 ? 1 : clamp((t - t0) / (t1 - t0), 0, 1); u = u*u*(3-2*u); return v0 + (v1 - v0) * u; };
var easeIn = function(t, t0, t1, v0, v1){ if (v0 === undefined) { v1 = t1; v0 = t0; t0 = 0; t1 = 1; } var u = t1 === t0 ? 1 : clamp((t - t0) / (t1 - t0), 0, 1); u = u*u*u; return v0 + (v1 - v0) * u; };
var easeOut = function(t, t0, t1, v0, v1){ if (v0 === undefined) { v1 = t1; v0 = t0; t0 = 0; t1 = 1; } var u = t1 === t0 ? 1 : clamp((t - t0) / (t1 - t0), 0, 1); u = 1 - Math.pow(1-u, 3); return v0 + (v1 - v0) * u; };
var degreesToRadians = function(d){ return d * Math.PI / 180; };
var radiansToDegrees = function(r){ return r * 180 / Math.PI; };
)JS";

// Código del usuario → cuerpo de función con "return" en la última sentencia.
QString bodyFor(const QString& code) {
    const QString c = code.trimmed();
    if (c.contains(QLatin1String("return "))) return c;
    QStringList lines = c.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
    if (lines.isEmpty()) return QStringLiteral("return value;");
    // última sentencia: tras el último ';' de la última línea con contenido
    QString& last = lines.last();
    QString t = last.trimmed();
    if (t.endsWith(QLatin1Char(';'))) t.chop(1);
    const int semi = t.lastIndexOf(QLatin1Char(';'));
    const QString before = semi >= 0 ? t.left(semi + 1) : QString();
    const QString expr = semi >= 0 ? t.mid(semi + 1) : t;
    last = before + QStringLiteral(" return (") + expr + QStringLiteral(");");
    return lines.join(QLatin1Char('\n'));
}

QString wrap(const QString& code) {
    return QStringLiteral("(function(time, value, dur, __seed){ "
                          "var t = time; var thisLayer = {}; var thisComp = { duration: dur }; "
                          "var wiggle = function(f, a){ return value + __wig(time, f, a, __seed); }; "
                          "var __r = __seed; var random = function(a, b){ __r = (__r * 16807) % 2147483647; var u = __r / 2147483647; if (a === undefined) return u; if (b === undefined) return u * a; return a + (b - a) * u; }; "
                          "var loopOut = function(){ return value; }; var loopIn = loopOut; "
                          "\n") + bodyFor(code) + QStringLiteral("\n})");
}

// Un motor por hilo. Se destruye entero tras un aborto.
//
// El vigilante (Qt ≥ 6.9) es UN hilo por motor que vive lo mismo que él. Antes
// se creaba y se unía un std::thread en CADA evaluación: con expresiones en
// varias capas eran cientos de hilos por segundo en el bucle de dibujo.
class Ctx {
public:
    Ctx() {
        install();
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        watchdog_ = std::thread([this] { watch(); });
#endif
    }
    ~Ctx() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        {
            std::lock_guard lk(wMtx_);
            quit_ = true;
        }
        wCv_.notify_all();
        watchdog_.join();
#endif
    }
    Ctx(const Ctx&) = delete;
    Ctx& operator=(const Ctx&) = delete;

    std::shared_ptr<QJSEngine> engine;
    QHash<QString, QJSValue> fns;

    // Prepara el presupuesto y arma el vigilante para una evaluación.
    void arm(int timeoutMs) {
        ops_ = 0;
        aborted_ = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
        deadline_ = deadline;
#else
        {
            std::lock_guard lk(wMtx_);   // el vigilante lee el plazo con este cerrojo
            deadline_ = deadline;
            armed_ = true;
            ++gen_;
        }
        wCv_.notify_all();
#endif
    }

    // Desarma el vigilante. Al volver, ya no puede interrumpir esta
    // evaluación (la interrupción se hace con el mismo cerrojo tomado).
    void disarm() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        std::lock_guard lk(wMtx_);
        armed_ = false;
#endif
    }

    // El motor queda inservible tras una interrupción: se reconstruye entero.
    void recycle() {
        disarm();
        fns.clear();
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        std::lock_guard lk(wMtx_);   // el vigilante lee `engine` con este cerrojo
#endif
        install();
    }

    bool aborted() const { return aborted_; }
    int ops() const { return ops_; }

private:
    void install() {
        engine = std::make_shared<QJSEngine>();
        engine->installExtensions(QJSEngine::ConsoleExtension);
        engine->evaluate(QString::fromUtf8(kPrelude));
        // Se quitan las construcciones que permiten crear código dinámico:
        // eval y el constructor Function. La interrupción ya está cubierta por
        // el vigilante, pero quitarlas reduce la superficie.
        engine->globalObject().setProperty(QStringLiteral("eval"), QJSValue(QJSValue::UndefinedValue));
        engine->globalObject().setProperty(QStringLiteral("Function"), QJSValue(QJSValue::UndefinedValue));
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
        // En Qt < 6.9 la vía de interrupción es el manejador, que se llama
        // periódicamente desde el intérprete.
        engine->setInterruptHandler([this](QJSValue::ExceptionType&) {
            ++ops_;
            if (ops_ > kMaxOps || std::chrono::steady_clock::now() > deadline_) {
                aborted_ = true;
                throw std::runtime_error("expresión abortada");
            }
        });
#endif
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    void watch() {
        std::unique_lock lk(wMtx_);
        for (;;) {
            wCv_.wait(lk, [this] { return quit_ || armed_; });
            if (quit_) return;
            const uint64_t gen = gen_;
            const auto deadline = deadline_;
            // Espera al plazo, salvo que se desarme, se rearme o se cierre.
            if (wCv_.wait_until(lk, deadline, [&] { return quit_ || !armed_ || gen_ != gen; }))
                continue;
            aborted_ = true;
            armed_ = false;
            engine->setInterrupted(true);   // el intérprete comprueba la bandera en su bucle
        }
    }
#endif

    std::chrono::steady_clock::time_point deadline_;
    int ops_ = 0;
    std::atomic<bool> aborted_{false};
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    std::mutex wMtx_;
    std::condition_variable wCv_;
    bool armed_ = false;
    bool quit_ = false;
    uint64_t gen_ = 0;
    std::thread watchdog_;   // el último miembro: arranca con todo lo demás ya construido
#endif
};

QMutex g_errMtx;
QSet<QString> g_reported;
void reportOnce(const QString& code, const QString& err) {
    QMutexLocker l(&g_errMtx);
    if (g_reported.contains(code) || g_reported.size() > 200) return;
    g_reported.insert(code);
    AppLog::post(AppLog::Warning, QStringLiteral("Expresión"), QObject::tr("Error en «%1»: %2").arg(code.left(80), err));
}

// unidades internas ↔ interfaz
double toUi(std::string_view target, double v) {
    if (target == "pos_x") return v * g_w.load() / 2.0;
    if (target == "pos_y") return v * g_h.load() / 2.0;
    if (target == "rotation") return v * 180.0 / kPi;
    if (target == "scale" || target == "opacity") return v * 100.0;
    return v;
}
double fromUi(std::string_view target, double v) {
    if (target == "pos_x") return v * 2.0 / std::max(1, g_w.load());
    if (target == "pos_y") return v * 2.0 / std::max(1, g_h.load());
    if (target == "rotation") return v * kPi / 180.0;
    if (target == "scale" || target == "opacity") return v / 100.0;
    return v;
}

bool hook(const Behavior& b, std::string_view target, double tl, double span, float value, float* out) {
    // Uno por hilo; se destruye (y une su vigilante) cuando el hilo termina,
    // así un hilo de exportación no deja un motor y un hilo huérfanos.
    thread_local std::unique_ptr<Ctx> ctxOwner = std::make_unique<Ctx>();
    Ctx* ctx = ctxOwner.get();
    const QString code = QString::fromStdString(b.expr);
    if (estimateNesting(code) > kMaxNesting) { reportOnce(code, QObject::tr("expresión demasiado anidada")); return false; }
    ctx->arm(kFrameTimeoutMs);
    QJSValue f;
    auto it = ctx->fns.find(code);
    if (it == ctx->fns.end()) {
        f = ctx->engine->evaluate(wrap(code));
        if (ctx->aborted()) {
            ctx->recycle();
            reportOnce(code, QObject::tr("la expresión tardó demasiado y se abortó"));
            return false;
        }
        if (f.isError() || !f.isCallable()) { reportOnce(code, f.toString()); f = QJSValue(); }
        if (ctx->fns.size() > 500) ctx->fns.clear();
        it = ctx->fns.insert(code, f);
    }
    if (!it->isCallable()) { ctx->disarm(); return false; }
    const QJSValue r = it->call({QJSValue(tl), QJSValue(toUi(target, value)), QJSValue(span), QJSValue(double(b.seed % 100000 + 1))});
    const bool aborted = ctx->aborted();
    ctx->disarm();
    if (aborted) {
        ctx->recycle();
        reportOnce(code, QObject::tr("la expresión tardó demasiado y se abortó"));
        return false;
    }
    if (r.isError()) { reportOnce(code, r.toString()); return false; }
    const double v = r.isArray() ? r.property(target == "pos_y" ? 1 : 0).toNumber() : r.toNumber();
    if (!std::isfinite(v)) return false;
    *out = float(fromUi(target, v));
    return true;
}
} // namespace

void installExpressions() {
    static bool done = false;
    if (done) return;
    done = true;
    registerBehaviorType({"expression", "Expresión",
                          "Código estilo After Effects: value, time, wiggle(frec, amp), linear(), ease(), Math.sin()…; la última línea es el resultado.",
                          "pos_y", 1.f, [](const Behavior&, double, double, float) { return 0.f; }});
    setExpressionHook(&hook);
}

void setExpressionCanvas(int w, int h) { if (w > 0 && h > 0) { g_w = w; g_h = h; } }

QString checkExpression(const QString& code) {
    if (estimateNesting(code) > kMaxNesting)
        return QObject::tr("la expresión está demasiado anidada (máximo %1 niveles)").arg(kMaxNesting);
    Ctx ctx;
    ctx.arm(kCheckTimeoutMs);
    QJSValue f = ctx.engine->evaluate(wrap(code));
    if (ctx.aborted()) { ctx.disarm(); return QObject::tr("la expresión tardó demasiado y se abortó"); }
    if (f.isError()) { ctx.disarm(); return f.toString(); }
    if (!f.isCallable()) { ctx.disarm(); return QObject::tr("no es una expresión válida"); }
    const QJSValue r = f.call({QJSValue(0.5), QJSValue(0.0), QJSValue(3.0), QJSValue(1.0)});
    const bool aborted = ctx.aborted();
    ctx.disarm();
    if (aborted) return QObject::tr("la expresión tardó demasiado y se abortó");
    if (r.isError()) return r.toString();
    if (!r.isNumber() && !r.isArray()) return QObject::tr("la última línea debe dar un número (dio %1)").arg(r.toString().left(40));
    return {};
}

} // namespace dcore::studio
