#include "expressions.h"
#include "app_log.h"
#include "../../core/timeline/behavior.h"
#include <QHash>
#include <QJSEngine>
#include <QMutex>
#include <QSet>
#include <atomic>
#include <cmath>

namespace dcore::studio {

namespace {
std::atomic<int> g_w{1280}, g_h{720};
constexpr double kPi = 3.14159265358979323846;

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

struct Ctx {
    QJSEngine engine;
    QHash<QString, QJSValue> fns;
    Ctx() { engine.installExtensions(QJSEngine::ConsoleExtension); engine.evaluate(QString::fromUtf8(kPrelude)); }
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
    thread_local Ctx* ctx = new Ctx;                          // uno por hilo (queda vivo con el hilo)
    const QString code = QString::fromStdString(b.expr);
    auto it = ctx->fns.find(code);
    if (it == ctx->fns.end()) {
        QJSValue f = ctx->engine.evaluate(wrap(code));
        if (f.isError() || !f.isCallable()) { reportOnce(code, f.toString()); f = QJSValue(); }
        if (ctx->fns.size() > 500) ctx->fns.clear();
        it = ctx->fns.insert(code, f);
    }
    if (!it->isCallable()) return false;
    const QJSValue r = it->call({QJSValue(tl), QJSValue(toUi(target, value)), QJSValue(span), QJSValue(double(b.seed % 100000 + 1))});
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
    QJSEngine e;
    e.evaluate(QString::fromUtf8(kPrelude));
    QJSValue f = e.evaluate(wrap(code));
    if (f.isError()) return f.toString();
    if (!f.isCallable()) return QObject::tr("no es una expresión válida");
    const QJSValue r = f.call({QJSValue(0.5), QJSValue(0.0), QJSValue(3.0), QJSValue(1.0)});
    if (r.isError()) return r.toString();
    if (!r.isNumber() && !r.isArray()) return QObject::tr("la última línea debe dar un número (dio %1)").arg(r.toString().left(40));
    return {};
}

} // namespace dcore::studio
