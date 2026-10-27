#include "assistant.h"
#include "secret_store.h"
#include "../commands.h"
#include "../studio_controller.h"
#include "../app_log.h"
#include <QBuffer>
#include <algorithm>
#include <cmath>
#include <memory>
#include <QPointer>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QThreadPool>
#include "../speech.h"
#include <QJsonDocument>
#include <QSettings>

namespace dcore::studio {

namespace {
struct ProviderInfo { const char* id; const char* name; const char* api; const char* base; bool needsKey; const char* keyHelp; };
const ProviderInfo kProviders[] = {
    {"anthropic", "Claude (Anthropic)", "anthropic", "https://api.anthropic.com/v1", true, "console.anthropic.com › API Keys"},
    {"openai", "ChatGPT (OpenAI)", "openai", "https://api.openai.com/v1", true, "platform.openai.com › API keys"},
    {"gemini", "Gemini (Google)", "openai", "https://generativelanguage.googleapis.com/v1beta/openai", true, "aistudio.google.com › Get API key"},
    {"ollama", "Ollama en este equipo", "openai", "http://localhost:11434/v1", false,
     "Usa la app de Ollama: modelos descargados (sin internet) y también los :cloud si inició sesión en Ollama (p. ej. «ollama pull qwen3» o «deepseek-v4-pro:cloud»)."},
    {"ollama_cloud", "Ollama Cloud (sin instalar nada)", "openai", "https://ollama.com/v1", true,
     "Modelos de la nube de Ollama directo por internet. Llave en ollama.com › Settings › Keys."},
    {"custom", "Otro compatible con OpenAI", "openai", "", false, "LM Studio, OpenRouter, Groq… (dirección base terminada en /v1)"},
};
const ProviderInfo* info(const QString& id) {
    for (const auto& p : kProviders) if (id == QLatin1String(p.id)) return &p;
    return nullptr;                                   // sin elegir
}
QString providerName(const QString& id) { const ProviderInfo* p = info(id); return p ? QString::fromUtf8(p->name) : QObject::tr("(sin proveedor)"); }
// Lo que no se deshace o se pierde: la IA pide permiso antes.
bool destructive(const QString& tool) { return tool == QLatin1String("delete_clip") || tool == QLatin1String("export_video"); }

// Las órdenes que leen un archivo de una ruta arbitraria son una vía de
// exfiltración: import_media con una ruta absoluta, seguido de watch_clip,
// manda los fotogramas de ese archivo a un modelo remoto. Solo se permiten
// rutas que la persona ya importó al proyecto (biblioteca de medios), y
// siempre con confirmación humana explícita.
bool needsFilePermission(const QString& tool) {
    const Command* c = Commands::instance()->find(tool);
    return c && c->fileAccess();
}

// ¿La persona ya importó este archivo al proyecto?
bool pathInMediaLibrary(const QString& path) {
    if (path.isEmpty()) return false;
    const QString abs = QFileInfo(path).absoluteFilePath();
    for (const QVariant& mv : StudioController::instance()->media()) {
        const QString p = mv.toMap().value(QStringLiteral("path")).toString();
        if (!p.isEmpty() && QFileInfo(p).absoluteFilePath() == abs) return true;
    }
    return false;
}
constexpr int kMaxSteps = 24;
QString toJsonText(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
}

Assistant* Assistant::instance() {
    static Assistant* self = new Assistant();
    return self;
}

Assistant::Assistant(QObject* parent) : QObject(parent) {
    loadConfig();
    // La llave se lee en segundo plano: el hilo principal no puede quedarse
    // esperando a la llavero del sistema.
    if (!provider_.isEmpty()) {
        QThreadPool::globalInstance()->start([this] {
            const QString k = secrets::load(provider_);
            if (k.isEmpty()) return;
            QMetaObject::invokeMethod(this, [this, k] { key_ = k; }, Qt::QueuedConnection);
        });
    }
    connect(&client_, &LlmClient::replied, this, &Assistant::onReply);
    connect(&client_, &LlmClient::modelsListed, this, [this](bool ok, const QStringList& ids, const QString& err) {
        if (!ok) { say("error", tr("No se pudo leer la lista de modelos: %1").arg(err)); return; }
        models_ = ids; emit modelsChanged();
        if (model_.isEmpty() && !ids.isEmpty()) setModel(ids.first());
        AppLog::post(AppLog::Info, QStringLiteral("IA"), tr("%1 modelos disponibles en %2").arg(ids.size()).arg(providerName(provider_)));
    });
    asyncTimeout_.setSingleShot(true);
    asyncTimeout_.setInterval(150'000);
    connect(&asyncTimeout_, &QTimer::timeout, this, [this] {
        if (asyncPending_ <= 0) return;
        AppLog::post(AppLog::Warning, QStringLiteral("IA"), tr("Ver/escuchar no terminó en 150 s: se continúa sin ese resultado."));
        ++runGen_;                                                // lo que llegue tarde se ignora
        asyncPending_ = 0;
        for (int i = 0; i < results_.size(); ++i) {
            QJsonObject r = results_.at(i).toObject();
            const QString n = r.value("name").toString();
            QJsonObject res = r.value("result").toObject();
            if ((n == QLatin1String("watch_clip") && !res.contains("frames")) || (n == QLatin1String("transcribe_clip") && !res.contains("segments") && res.value("ok").toBool())) {
                res["ok"] = false; res["error"] = QStringLiteral("Tiempo agotado al ver/escuchar ese tramo.");
                r["result"] = res; results_.replace(i, r);
            }
        }
        maybeFinish();
    });
    fenceTimeout_.setSingleShot(true);
    fenceTimeout_.setInterval(8000);
    connect(&fenceTimeout_, &QTimer::timeout, this, [this] { if (fence_) { fence_ = 0; fenceDone_ = true; maybeFinish(); } });
    connect(&client_, &LlmClient::partial, this, [this](const QString& t) { if (busy_) { streamText_ = t; emit streamChanged(); } });
    frameTimeout_.setSingleShot(true);
    frameTimeout_.setInterval(5000);
    connect(&frameTimeout_, &QTimer::timeout, this, [this] {
        if (!frameThen_) return;
        disconnect(frameConn_);
        auto then = std::move(frameThen_); frameThen_ = nullptr;
        then(QString());
    });
}

QVariantList Assistant::providers() const {
    QVariantList out;
    for (const auto& p : kProviders)
        out << QVariantMap{{"id", p.id}, {"name", QString::fromUtf8(p.name)}, {"needsKey", p.needsKey},
                           {"base", p.base}, {"keyHelp", QString::fromUtf8(p.keyHelp)}};
    return out;
}

bool Assistant::needsKey() const { const ProviderInfo* p = info(provider_); return p && p->needsKey; }

void Assistant::loadConfig() {
    QSettings st;
    stream_ = st.value("ai/stream", true).toBool();
    vision_ = st.value("ai/vision", false).toBool();
    provider_ = st.value("ai/provider").toString();          // de fábrica: ninguno, la persona elige
    const ProviderInfo* p = info(provider_);
    if (!p) { provider_.clear(); baseUrl_.clear(); model_.clear(); key_.clear(); return; }
    baseUrl_ = st.value("ai/" + provider_ + "/base", QString::fromLatin1(p->base)).toString();
    model_ = st.value("ai/" + provider_ + "/model").toString();
    // La llave NO se lee aquí: la llamada a la llavero de macOS puede
    // BLOQUEAR el proceso (espera al servicio securityd, que puede pedir
    // permiso). Leerla al arrancar colgaba la aplicación entera en el
    // arranque (y hacía fallar las pruebas sin interfaz). Se lee en segundo
    // plano y, si hace falta, bajo demanda (ver ensureKey()).
    key_ = {};
}
// Si la llave todavía no llegó (la carga en segundo plano no ha terminado),
// se lee ahora: la sesión de seguridad ya está caliente y no bloquea.
void Assistant::ensureKey() {
    if (!provider_.isEmpty() && key_.isEmpty()) key_ = secrets::load(provider_);
}

void Assistant::saveConfig() const {
    QSettings st;
    st.setValue("ai/stream", stream_);
    st.setValue("ai/vision", vision_);
    if (provider_.isEmpty()) return;
    st.setValue("ai/provider", provider_);
    st.setValue("ai/" + provider_ + "/base", baseUrl_);
    st.setValue("ai/" + provider_ + "/model", model_);
}

void Assistant::setStream(bool on) { if (on == stream_) return; stream_ = on; saveConfig(); emit configChanged(); }
void Assistant::setVision(bool on) { if (on == vision_) return; vision_ = on; saveConfig(); emit configChanged(); }

void Assistant::setProvider(const QString& p) {
    if (p == provider_ || !info(p)) return;
    saveConfig();
    QSettings().setValue("ai/provider", p);
    loadConfig();
    models_.clear(); emit modelsChanged();
    emit configChanged();
    if (ready() || (!needsKey() && !baseUrl_.isEmpty())) refreshModels();
}
void Assistant::setBaseUrl(const QString& u) { if (u == baseUrl_) return; baseUrl_ = u.trimmed(); saveConfig(); emit configChanged(); }
void Assistant::setModel(const QString& m) { if (m == model_) return; model_ = m.trimmed(); saveConfig(); emit configChanged(); }

void Assistant::setApiKey(const QString& key) {
    if (provider_.isEmpty()) return;
    const QString k = key.trimmed();
    if (k.isEmpty()) secrets::remove(provider_); else secrets::store(provider_, k);
    key_ = k;
    emit configChanged();
    AppLog::post(AppLog::Info, QStringLiteral("IA"), k.isEmpty() ? tr("Llave de %1 borrada del Llavero.").arg(providerName(provider_))
                                                                 : tr("Llave de %1 guardada en el Llavero.").arg(providerName(provider_)));
    if (!k.isEmpty()) refreshModels();
}

LlmConfig Assistant::config() const {
    const ProviderInfo* p = info(provider_);
    LlmConfig c{p ? QString::fromLatin1(p->api) : QStringLiteral("openai"), baseUrl_, model_, key_};
    c.stream = stream_;
    return c;
}

void Assistant::refreshModels() {
    if (baseUrl_.isEmpty() || provider_.isEmpty()) return;
    client_.listModels(config());
}

// ── lo que el modelo sabe del programa ───────────────────────────────
QString Assistant::systemPrompt() const {
    auto* C = Commands::instance();
    QString p = QStringLiteral(
        "Eres el asistente de edición y animación integrado en Deathcore Studio, un editor de video de escritorio "
        "(comerciales 16:9, redes verticales 9:16, clips generados con IA). La persona te cuenta una idea y tú la haces "
        "realidad DENTRO del programa usando las herramientas; cada herramienta es una orden del editor.\n\n"
        "CÓMO TRABAJAR\n"
        "1. Lee el ESTADO DEL PROYECTO (abajo). Usa siempre los ids reales de clips y medios que aparecen ahí; tras cada "
        "tanda de herramientas recibes el proyecto actualizado (project_after) y los ids creados (created_clips).\n"
        "2. Planifica en silencio y ejecuta en pocas tandas: puedes llamar varias herramientas a la vez cuando no dependen "
        "entre sí. No preguntes lo que puedas decidir con buen criterio; pregunta solo si falta algo imprescindible "
        "(p. ej. no hay ningún video y la idea lo necesita).\n"
        "3. Prefiere lo que da resultado profesional con poco: estilos de animación (apply_animation_style), presets "
        "(set_animation) y comportamientos (add_behavior) antes que keyframes sueltos. Usa add_keyframe para movimientos "
        "concretos (y al menos dos claves por propiedad).\n"
        "4. Criterio de agencia: titulares cortos con gancho (máx. 6-7 palabras por línea), jerarquía clara (titular grande, "
        "detalle más pequeño), entradas más largas que las salidas, no más de 2-3 cosas moviéndose a la vez, "
        "contraste legible (contorno o sombra sobre video), márgenes seguros (x e y entre −0.8 y 0.8). En vertical 9:16, "
        "el texto importante en el tercio central.\n"
        "5. No borres, no exportes ni cambies el formato del lienzo salvo que la persona lo pida o la idea lo exija "
        "claramente (p. ej. 'un reel' = 9:16). Borrar y exportar piden confirmación a la persona: si la niega, no insistas.\n"
        "5b. MEDIOS: solo puedes usar archivos que la persona ya importó al proyecto (los que aparecen en media_library). "
        "Para poner uno en la línea de tiempo usa add_media con su id (source). No uses import_media ni load_lut con rutas "
        "absolutas: solo funcionan con archivos ya en la biblioteca y siempre piden confirmación.\n"
        "6. VIDEO vs GRÁFICOS: los estilos de animación (apply_animation_style, set_animation con pop/stamp/elastic, loops pulse/wiggle/float) son para títulos, formas y logos. NO los apliques a clips de video de la historia salvo que la persona lo pida: en video usa cortes, transiciones (set_transition, por defecto fade) y, solo si se pide, un kenburns muy suave. Un clip puede moverse por DOS vías: animation.loop (pulse, float, wiggle, kenburns…) y behaviors; si piden que algo quede quieto/estático o «sin temblor», pon set_animation con in none, out none y loop none, y además clear_behaviors.\n"
        "7. EDITAR UN VIDEO POR SU CONTENIDO (cortes dinámicos, resumir, quitar relleno): primero watch_clip sobre el clip — ves fotogramas del tramo (hoja de contactos con tiempos, o solo datos de cambio de imagen si la visión está apagada) y oyes lo que se dice (frases cortas con inicio y fin). Decide con ambas cosas: conserva las frases con contenido, quita muletillas (eh, este, o sea, ¿no?), repeticiones, arranques fallidos y pausas muertas; respeta el sentido. Corta SIEMPRE en límites de frase y deja ~0.1 s de aire. Luego keep_ranges con TODOS los tramos a conservar del clip en UNA llamada. Para palabra a palabra: transcribe_clip con words=true. Para solo quitar pausas: remove_silences. Tras cortar, el clip queda en VARIOS trozos con ids y tiempos nuevos (src_in/src_out dicen qué parte del archivo muestra cada trozo): para retocar un montaje ya cortado (duración total, que termine en el cierre, reordenar) mira la secuencia con watch_clip SIN clip y trabaja trozo a trozo (trim_clip, delete_clip con close_gap); no repitas keep_ranges con los tiempos del archivo original. Si una herramienta falla, lee el error y cambia de enfoque; nunca digas que hiciste algo que falló.\n"
        "COLOR: para corregir o dar un look, mide con read_scopes, corrige con set_color_wheels (primero balance: quita la dominante; luego contraste con set_curve) y vuelve a medir. Valores pequeños; no recortes negros ni blancos (>2 %). Un look con LUT: load_lut si la persona da un archivo .cube. Para IGUALAR varios planos mide todos de una vez con read_scopes times=[centro de cada clip], ajusta cada clip hacia la media y vuelve a medir; un etalonaje base no lleva claves (no animes saturación ni ruedas salvo que te lo pidan).\n"
        "8. Al terminar, responde en 1-4 frases qué hiciste (con los tiempos clave), en el idioma de la persona, sin "
        "listar ids ni nombres de herramientas. Si algo falló, dilo y propone la alternativa.\n\n"
        "UNIDADES: tiempo en segundos de la línea de tiempo; x e y de −1 a 1 (0 = centro, y positivo = abajo); escala como "
        "factor (1 = 100 %); rotación en grados; opacidad 0-1. Pistas: V1 es la principal (video base), V2+ son capas encima; "
        "A1 es música y voz. Un clip de título tiene kind 'text'.\n\n");
    if (vision_)
        p += QStringLiteral("VISIÓN: puedes ver el visor. Si el mensaje trae una imagen, es el fotograma actual. "
                            "Usa look_at_viewer tras cambios visuales importantes para comprobar legibilidad, encuadre y color, "
                            "y watch_clip para ver un tramo entero de video (hoja de contactos) antes de cortarlo, "
                            "y corrige si algo se ve mal (sin abusar: cada imagen cuesta).\n\n");
    QJsonObject cat = C->catalog();
    p += QStringLiteral("CATÁLOGOS\n") + QString::fromUtf8(QJsonDocument(cat).toJson(QJsonDocument::Compact)) + QStringLiteral("\n\n");
    p += QStringLiteral("ESTADO DEL PROYECTO\n") + QString::fromUtf8(QJsonDocument(C->projectState()).toJson(QJsonDocument::Compact));
    return p;
}

// ── la conversación ──────────────────────────────────────────────────
void Assistant::say(const QString& role, const QString& text, const QVariantMap& extra) {
    QVariantMap m = extra;
    m["role"] = role; m["text"] = text;
    display_ << m;
    emit messagesChanged();
}

void Assistant::setBusy(bool b, const QString& status) {
    busy_ = b; status_ = status;
    emit busyChanged();
}

void Assistant::send(const QString& text) {
    const QString t = text.trimmed();
    if (t.isEmpty() || busy_) return;
    ensureKey();
    if (!ready()) { say("error", tr("Configure primero el proveedor, la llave y el modelo (botón ⚙︎ del asistente).")); return; }
    // Si el encargo anterior se detuvo a mitad, sus herramientas quedan sin
    // resultado y la API rechazaría la conversación: se cierran como canceladas.
    if (!conv_.isEmpty()) {
        const QJsonObject last = conv_.last().toObject();
        if (last.value("role").toString() == QLatin1String("assistant"))
            for (const QJsonValue& c : last.value("tool_calls").toArray())
                conv_.append(QJsonObject{{"role", "tool"}, {"tool_call_id", c.toObject().value("id")}, {"name", c.toObject().value("name")},
                                         {"content", QStringLiteral("{\"ok\":false,\"error\":\"Detenido por la persona.\"}")}});
    }
    say("user", t, vision_ ? QVariantMap{{"vision", true}} : QVariantMap{});
    conv_.append(QJsonObject{{"role", "user"}, {"content", t}});
    steps_ = 0; lastRunEdits_ = 0; asyncPending_ = 0;
    callCounts_.clear(); callEdits_.clear();
    AppLog::post(AppLog::Info, QStringLiteral("IA"), tr("Encargo: %1").arg(t.left(200)));
    if (!vision_) { ask(); return; }
    setBusy(true, tr("Mirando el visor…"));
    withFrame([this](const QString& jpg) {
        if (!busy_) return;
        if (!jpg.isEmpty() && !conv_.isEmpty()) { QJsonObject m = conv_.last().toObject(); m["image"] = jpg; conv_.replace(conv_.size() - 1, m); }
        ask();
    });
}

void Assistant::trimHistory() {
    // El estado completo solo hace falta en el último resultado: en los
    // anteriores se sustituye por una nota (ahorra contexto y dinero).
    int lastTool = -1;
    for (int i = conv_.size() - 1; i >= 0; --i) if (conv_.at(i).toObject().value("role").toString() == "tool") { lastTool = i; break; }
    for (int i = 0; i < conv_.size(); ++i) {
        QJsonObject m = conv_.at(i).toObject();
        if (i == lastTool || m.value("role").toString() != "tool") continue;
        QJsonObject c = QJsonDocument::fromJson(m.value("content").toString().toUtf8()).object();
        if (!c.contains("project_after")) continue;
        c.remove("project_after");
        c["project_after"] = QStringLiteral("(omitido: ver el estado más reciente)");
        m["content"] = toJsonText(c);
        conv_.replace(i, m);
    }
    // Imágenes: solo la más reciente viaja (cada una cuesta cientos de tokens).
    int lastImg = -1;
    for (int i = conv_.size() - 1; i >= 0; --i) if (conv_.at(i).toObject().contains("image")) { lastImg = i; break; }
    for (int i = 0; i < conv_.size(); ++i)
        if (i != lastImg && conv_.at(i).toObject().contains("image")) { QJsonObject m = conv_.at(i).toObject(); m.remove("image"); conv_.replace(i, m); }
    while (conv_.size() > 80) conv_.removeFirst();          // conversaciones muy largas
    while (!conv_.isEmpty() && conv_.first().toObject().value("role").toString() != "user") conv_.removeFirst();
}

void Assistant::ask() {
    if (++steps_ > kMaxSteps) {
        say("error", tr("Me detuve tras %1 pasos para no gastar de más. Pida «sigue» si quiere que continúe.").arg(kMaxSteps));
        setBusy(false);
        return;
    }
    trimHistory();
    setBusy(true, steps_ == 1 ? tr("Pensando…") : tr("Revisando el resultado…"));
    streamText_.clear(); emit streamChanged();
    QJsonArray tools;
    for (const QJsonValue& t : Commands::instance()->toolSchemas())
        if (vision_ || t.toObject().value("name").toString() != QLatin1String("look_at_viewer")) tools.append(t);
    client_.chat(config(), systemPrompt(), conv_, tools);
}

void Assistant::onReply(const LlmReply& r) {
    if (!busy_) return;                                           // detenido entretanto
    streamText_.clear(); emit streamChanged();
    if (!r.ok) { say("error", r.error); setBusy(false); AppLog::post(AppLog::Warning, QStringLiteral("IA"), r.error); return; }
    QJsonObject a{{"role", "assistant"}, {"content", r.text}};
    if (!r.toolCalls.isEmpty()) {
        QJsonArray calls;
        for (const auto& c : r.toolCalls) calls.append(QJsonObject{{"id", c.id}, {"name", c.name}, {"arguments", c.arguments}});
        a["tool_calls"] = calls;
    }
    conv_.append(a);
    if (!r.text.trimmed().isEmpty()) say("assistant", r.text.trimmed());
    if (r.toolCalls.isEmpty()) {
        setBusy(false);
        AppLog::post(AppLog::Info, QStringLiteral("IA"), tr("Respuesta: %1").arg(r.text.trimmed().left(400)));
        if (lastRunEdits_ > 0) AppLog::post(AppLog::Info, QStringLiteral("IA"), tr("Encargo terminado: %1 cambios en el proyecto.").arg(lastRunEdits_));
        emit messagesChanged();
        return;
    }
    runTools(r.toolCalls);
}

void Assistant::runTools(const QList<LlmToolCall>& calls) {
    QStringList risky;
    for (const auto& c : calls) {
        const QString path = c.arguments.value("path").toString();
        if (needsFilePermission(c.name)) {
            // Leer un archivo que la persona no ha importado al proyecto.
            risky << tr("leer el archivo «%1»").arg(QFileInfo(path).fileName());
            continue;
        }
        if (!destructive(c.name)) continue;
        if (c.name == QLatin1String("export_video")) risky << tr("exportar el video%1").arg(path.isEmpty() ? QString() : QStringLiteral(" a «%1»").arg(path));
        else {
            // el nombre que la persona ve en la línea de tiempo
            const int id = c.arguments.value("clip").toInt();
            QString name;
            const QJsonObject st = Commands::instance()->projectState();
            for (const QJsonValue& t : st.value("tracks_top_to_bottom").toArray())
                for (const QJsonValue& k : t.toObject().value("clips").toArray())
                    if (k.toObject().value("id").toInt() == id) name = k.toObject().value("name").toString();
            risky << (name.isEmpty() ? tr("borrar el clip %1").arg(id) : tr("borrar «%1»").arg(name));
        }
    }
    if (risky.isEmpty()) { runApproved(calls, false); return; }
    confirmCalls_ = calls;
    awaitingConfirm_ = true;
    confirmText_ = tr("La IA quiere %1.").arg(risky.join(tr(" y ")));
    say("confirm", confirmText_);
    setBusy(true, tr("Esperando su confirmación…"));
}

void Assistant::confirm(bool approve) {
    if (!awaitingConfirm_) return;
    awaitingConfirm_ = false;
    const auto calls = confirmCalls_;
    confirmCalls_.clear();
    say("action", approve ? tr("Autorizado") : tr("No autorizado"), {{"ok", approve}});
    AppLog::post(AppLog::Info, QStringLiteral("IA"), approve ? tr("La persona autorizó: %1").arg(confirmText_) : tr("La persona no autorizó: %1").arg(confirmText_));
    runApproved(calls, !approve);
}

void Assistant::runApproved(const QList<LlmToolCall>& calls, bool denyDestructive) {
    auto* C = Commands::instance();
    auto* S = StudioController::instance();
    pending_ = calls;
    wantLook_ = false;
    results_ = {};
    created_.clear();
    createdConn_ = connect(S, &StudioController::clipCreated, this, [this](int id) { created_ << id; });
    setBusy(true, tr("Editando…"));
    for (const auto& call : calls) {
        const Command* cmd = C->find(call.name);
        QVariantMap res;
        const QString sig = call.name + QLatin1Char(' ') + QString::fromUtf8(QJsonDocument(call.arguments).toJson(QJsonDocument::Compact));
        // repetir una medición después de haber cambiado algo no es un bucle
        if (callEdits_.value(sig, -1) != lastRunEdits_) callCounts_[sig] = 0;
        callEdits_[sig] = lastRunEdits_;
        const int repeats = ++callCounts_[sig];
        if (!cmd || !cmd->ai()) res = Commands::fail(tr("Herramienta desconocida: %1").arg(call.name));
        else if (repeats > 2)
            res = Commands::fail(QStringLiteral("Ya hiciste esta MISMA llamada %1 veces en este encargo y no cambió nada. No la repitas: revisa project_after "
                                                "(ids y tiempos actuales), cambia de enfoque o explícale a la persona qué no pudiste hacer.").arg(repeats - 1));
        else if (denyDestructive && (destructive(call.name) || cmd->fileAccess())) res = Commands::fail(QStringLiteral("La persona no lo autorizó. No lo intentes de nuevo salvo que lo pida."));
        else if (cmd->fileAccess()) {
            // Solo se permite un archivo que la persona ya importó al proyecto.
            // Si no, la IA podría leer cualquier archivo del disco y mandar su
            // contenido a un modelo remoto.
            const QString path = call.arguments.value("path").toString();
            if (!pathInMediaLibrary(path))
                res = Commands::fail(QStringLiteral("El archivo «%1» no está en la biblioteca del proyecto. "
                                                   "Pídele a la persona que lo importe, o usa add_media con el id de un medio ya importado.")
                                         .arg(QFileInfo(path).fileName()));
            else res = C->run(call.name, call.arguments.toVariantMap());
        }
        else if (call.name == QLatin1String("transcribe_clip")) {
            res = Commands::ok();                                 // se completa al terminar de escuchar
            startTranscribe(results_.size(), call);
        }
        else if (call.name == QLatin1String("read_scopes")) {
            res = Commands::ok();
            QList<double> times;
            const QJsonObject a = call.arguments;
            if (a.contains("time")) times << a.value("time").toDouble();
            for (const QJsonValue& v : a.value("times").toArray()) if (times.size() < 12) times << v.toDouble();
            startScopes(results_.size(), times);
        }
        else if (call.name == QLatin1String("watch_clip")) {
            res = Commands::ok();
            startWatch(results_.size(), call);
        }
        else if (call.name == QLatin1String("look_at_viewer")) {
            if (vision_) {
                wantLook_ = true;
                lookAtS_ = call.arguments.contains("time") ? call.arguments.value("time").toDouble() : -1;
                res = Commands::ok({{"note", QStringLiteral("El fotograma va adjunto.")}});
            }
            else res = Commands::fail(QStringLiteral("La visión está desactivada."));
        }
        else res = C->run(call.name, call.arguments.toVariantMap());
        const bool ok = res.value("ok").toBool();
        if (ok && cmd && cmd->mutating()) ++lastRunEdits_;
        results_.append(QJsonObject{{"id", call.id}, {"name", call.name}, {"result", QJsonObject::fromVariantMap(res)}});
        if (cmd && (cmd->mutating() || call.name == QLatin1String("export_video")))
            say("action", cmd->title, {{"ok", ok}, {"detail", ok ? QString() : res.value("error").toString()}});
        AppLog::post(ok ? AppLog::Debug : AppLog::Warning, QStringLiteral("IA"),
                     QStringLiteral("%1 %2 → %3").arg(call.name, toJsonText(call.arguments).left(300), ok ? QStringLiteral("ok") : res.value("error").toString()));
    }
    // Esperar a que el motor termine y publique antes de contarle el resultado.
    fenceDone_ = false;
    fence_ = S->requestFence();
    fenceConn_ = connect(S, &StudioController::fenceReached, this, [this](int n) { if (n == fence_) { fence_ = 0; fenceDone_ = true; maybeFinish(); } });
    fenceTimeout_.start();
    if (asyncPending_ > 0) asyncTimeout_.start();
}

void Assistant::maybeFinish() {
    if (!fenceDone_ || asyncPending_ > 0) return;
    asyncTimeout_.stop();
    finishTools();
}

namespace {
// Lo que hace falta para escuchar o ver un clip (tiempos en µs).
struct ClipSpan { bool ok = false; QString path; double speed = 1; qint64 start = 0, dur = 0, in = 0; };
ClipSpan clipSpan(int clipId) {
    auto* S = StudioController::instance();
    ClipSpan r;
    const QVariantMap c = S->findClip(clipId).value("clip").toMap();
    if (c.isEmpty()) return r;
    for (const QVariant& m : S->media()) if (m.toMap().value("id").toInt() == c.value("source").toInt()) r.path = m.toMap().value("path").toString();
    r.speed = std::max(0.01, c.value("speed", 1.0).toDouble());
    r.start = qint64(c.value("start").toDouble()); r.dur = qint64(c.value("duration").toDouble()); r.in = qint64(c.value("in").toDouble());
    r.ok = true;
    return r;
}

double r2(double v) { return std::round(v * 100) / 100; }

// Escuchar (bloquea; en un hilo de trabajo): frases cortas con tiempos de la
// LÍNEA DE TIEMPO y, si se pide, cada palabra. Sin whisper: dónde se habla.
QJsonObject listen(const ClipSpan& c, const QString& lang, bool words, QString* err, int* phrases) {
    auto tl = [&](qint64 srcUs) { return r2((double(c.start) + double(srcUs - c.in) / c.speed) / 1e6); };
    const qint64 srcEnd = c.in + qint64(double(c.dur) * c.speed);
    QString why;
    if (!whisperReady(&why)) {
        const auto sp = detectSpeech(c.path, c.in, srcEnd, 350'000, 80'000, err);
        QJsonArray arr;
        for (const auto& x : sp) arr.append(QJsonArray{tl(x.a), tl(x.b)});
        if (phrases) *phrases = int(arr.size());
        return QJsonObject{{"speech", arr}, {"listen_note", QStringLiteral("Sin transcripción (%1): solo los tramos donde se habla.").arg(why)}};
    }
    const auto w = transcribe(c.path, c.in, srcEnd, lang.isEmpty() ? QStringLiteral("auto") : lang, err);
    if (w.empty()) return {};
    const auto ph = groupPhrases(w);
    QJsonArray pa;
    for (const auto& s : ph) pa.append(QJsonObject{{"start", tl(s.a)}, {"end", tl(s.b)}, {"text", s.text}});
    QJsonObject o{{"segments", pa}};
    if (words) {
        QJsonArray wa;
        for (const auto& s : w) wa.append(QJsonArray{tl(s.a), tl(s.b), s.text});
        o["words"] = wa;
    }
    if (phrases) *phrases = int(pa.size());
    return o;
}
} // namespace

void Assistant::mergeAsync(int idx, int gen, const QJsonObject& add) {
    if (gen != runGen_ || idx >= results_.size()) return;
    QJsonObject r = results_.at(idx).toObject();
    QJsonObject res = r.value("result").toObject();
    for (auto it = add.begin(); it != add.end(); ++it) res[it.key()] = it.value();
    r["result"] = res;
    results_.replace(idx, r);
    --asyncPending_;
    maybeFinish();
}

// Escuchar un clip (whisper.cpp) fuera del hilo de la interfaz; el resultado
// va en tiempo de la LÍNEA DE TIEMPO para que la IA corte con keep_ranges.
void Assistant::startTranscribe(int idx, const LlmToolCall& call) {
    const int clipId = call.arguments.value("clip").toInt();
    const ClipSpan c = clipSpan(clipId);
    const int gen = runGen_;
    ++asyncPending_;
    auto failLater = [this, idx, gen](const QString& why) {
        QMetaObject::invokeMethod(this, [this, idx, gen, why] { mergeAsync(idx, gen, QJsonObject{{"ok", false}, {"error", why}}); }, Qt::QueuedConnection);
    };
    if (!c.ok) { failLater(QStringLiteral("No existe el clip %1.").arg(clipId)); return; }
    if (c.path.isEmpty()) { failLater(QStringLiteral("Ese clip no tiene un archivo con audio.")); return; }
    QString why;
    if (!whisperReady(&why)) { failLater(QStringLiteral("No puedo escuchar el audio: %1. Alternativa: remove_silences corta por pausas sin entender las palabras.").arg(why)); return; }
    const QString lang = call.arguments.value("language").toString();
    const bool words = call.arguments.value("words").toBool();
    setBusy(true, tr("Escuchando el audio…"));
    AppLog::post(AppLog::Info, QStringLiteral("IA"), tr("Transcribiendo «%1» (%2 s) con whisper…").arg(QFileInfo(c.path).fileName()).arg(double(c.dur) / 1e6, 0, 'f', 1));
    QPointer<Assistant> self(this);
    QThreadPool::globalInstance()->start([self, idx, gen, c, lang, words] {
        QElapsedTimer t; t.start();
        QString err; int n = 0;
        QJsonObject o = listen(c, lang, words, &err, &n);
        const qint64 ms = t.elapsed();
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, idx, gen, o, err, n, ms] {
            if (!self) return;
            const bool ok = o.contains("segments");
            AppLog::post(ok ? AppLog::Info : AppLog::Warning, QStringLiteral("IA"),
                         ok ? QObject::tr("Transcripción: %1 frases en %2 s").arg(n).arg(double(ms) / 1000.0, 0, 'f', 1)
                            : QObject::tr("Transcripción fallida: %1").arg(err));
            QJsonObject add = o;
            if (ok) add["note"] = QStringLiteral("Frases cortas (unidades de corte) con tiempos en segundos de la línea de tiempo.");
            else { add["ok"] = false; add["error"] = err.isEmpty() ? QStringLiteral("No se entendió voz en el clip.") : err; }
            self->mergeAsync(idx, gen, add);
        }, Qt::QueuedConnection);
    });
}

// Ver y escuchar un tramo: hoja de contactos (si la visión está activa), datos
// de imagen por muestra y, en paralelo, lo que se dice.
void Assistant::startWatch(int idx, const LlmToolCall& call) {
    auto* S = StudioController::instance();
    const int clipId = call.arguments.value("clip").toInt();
    const int gen = runGen_;
    auto failLater = [this, idx, gen](const QString& why) {
        ++asyncPending_;
        QMetaObject::invokeMethod(this, [this, idx, gen, why] { mergeAsync(idx, gen, QJsonObject{{"ok", false}, {"error", why}}); }, Qt::QueuedConnection);
    };
    // Sin clip: la SECUENCIA entera (o start/end) tal como se ve; solo imagen.
    ClipSpan c;
    if (clipId > 0) {
        c = clipSpan(clipId);
        if (!c.ok) { failLater(QStringLiteral("No existe el clip %1 (tras cortar, los trozos tienen ids nuevos: mira el estado del proyecto). Sin clip, watch_clip mira la secuencia completa.").arg(clipId)); return; }
    } else {
        c.start = 0; c.dur = qint64(S->duration());
    }
    const double cs = double(c.start) / 1e6, ce = double(c.start + c.dur) / 1e6;
    const double ra = call.arguments.value("start").toDouble(cs), rb = call.arguments.value("end").toDouble(ce);
    if (ra >= ce - 0.05 || rb <= cs + 0.05) {
        failLater(QStringLiteral("El tramo pedido (%1–%2 s) cae fuera de %3, que va de %4 s a %5 s de la línea de tiempo.")
                      .arg(ra, 0, 'f', 2).arg(rb, 0, 'f', 2).arg(clipId > 0 ? QStringLiteral("el clip %1").arg(clipId) : QStringLiteral("la secuencia"))
                      .arg(cs, 0, 'f', 2).arg(ce, 0, 'f', 2));
        return;
    }
    const double a = std::clamp(ra, cs, ce), b = std::clamp(rb, a, ce);
    if (b - a < 0.3) { failLater(QStringLiteral("Tramo demasiado corto (%1 s): pide al menos 0.3 s.").arg(b - a, 0, 'f', 2)); return; }
    const int n = std::clamp(call.arguments.value("frames").toInt(12), 4, 16);
    QVariantList times;
    for (int i = 0; i < n; ++i) times << qint64((a + (b - a) * (i + 0.5) / n) * 1e6);
    setBusy(true, tr("Viendo el video…"));
    AppLog::post(AppLog::Info, QStringLiteral("IA"), tr("Viendo %1 fotogramas de %2 s a %3 s").arg(n).arg(a, 0, 'f', 1).arg(b, 0, 'f', 1));
    // ver
    ++asyncPending_;
    auto conn = std::make_shared<QMetaObject::Connection>();
    const int seq = S->requestFrames(times);
    *conn = connect(S, &StudioController::framesGrabbed, this, [this, conn, seq, idx, gen](int s, const QImage& sheet, const QVariantList& info) {
        if (s != seq) return;
        disconnect(*conn);
        QJsonObject add{{"frames", QJsonArray::fromVariantList(info)}};
        if (vision_ && !sheet.isNull()) {
            const QImage img = sheet.width() > 1440 ? sheet.scaledToWidth(1440, Qt::SmoothTransformation) : sheet;
            QByteArray jpg; QBuffer buf(&jpg); buf.open(QIODevice::WriteOnly);
            img.save(&buf, "JPEG", 80);
            if (gen == runGen_) {
                pendingImage_ = QString::fromLatin1(jpg.toBase64());
                pendingCaption_ = QStringLiteral("Hoja de contactos de watch_clip: fotogramas en orden de lectura (izquierda a derecha, arriba a abajo), cada uno con su tiempo en la línea de tiempo.");
            }
            add["note"] = QStringLiteral("La hoja de contactos va adjunta. change: cuánto cambia la imagen respecto a la muestra anterior (0-1; alto = otro plano o movimiento fuerte).");
            AppLog::post(AppLog::Debug, QStringLiteral("IA"), tr("Hoja de contactos para la IA: %1×%2, %3 KB").arg(img.width()).arg(img.height()).arg(jpg.size() / 1024));
        } else {
            add["note"] = QStringLiteral("Visión desactivada: solo datos (brightness, change). Pide a la persona activar el ojo si necesitas ver la imagen.");
        }
        mergeAsync(idx, gen, add);
    });
    // escuchar
    if (clipId > 0 && call.arguments.value("listen").toBool(true) && !c.path.isEmpty()) {
        ++asyncPending_;
        ClipSpan part = c;                                       // solo el tramo pedido
        part.in = c.in + qint64((a - cs) * 1e6 * c.speed);
        part.start = qint64(a * 1e6);
        part.dur = qint64((b - a) * 1e6);
        const QString lang = call.arguments.value("language").toString();
        QPointer<Assistant> self(this);
        QThreadPool::globalInstance()->start([self, idx, gen, part, lang] {
            QString err; int nph = 0;
            QJsonObject o = listen(part, lang, false, &err, &nph);
            if (!self) return;
            QMetaObject::invokeMethod(self, [self, idx, gen, o, err, nph] {
                if (!self) return;
                QJsonObject add = o;
                if (o.isEmpty()) add["listen_note"] = err.isEmpty() ? QStringLiteral("No se oye voz en este tramo.") : err;
                AppLog::post(AppLog::Info, QStringLiteral("IA"), QObject::tr("Escuchado: %1 frases").arg(nph));
                self->mergeAsync(idx, gen, add);
            }, Qt::QueuedConnection);
        });
    }
}

// Sin tiempos: el fotograma del cabezal. Con tiempos (p. ej. uno por clip para
// igualar el color entre planos): mide cada instante en orden y devuelve la
// lista; el cabezal vuelve a donde estaba. Las peticiones van en cola al hilo
// del motor, así que cada medición ve el fotograma de su instante.
void Assistant::startScopes(int idx, const QList<double>& timesS) {
    auto* S = StudioController::instance();
    const int gen = runGen_;
    ++asyncPending_;
    if (timesS.isEmpty()) {
        auto conn = std::make_shared<QMetaObject::Connection>();
        const int seq = S->requestScopes();
        *conn = connect(S, &StudioController::scopesStats, this, [this, conn, seq, idx, gen](int n, const QVariantMap& st) {
            if (n != seq) return;
            disconnect(*conn);
            QJsonObject add = QJsonObject::fromVariantMap(st);
            add["at"] = std::round(StudioController::instance()->position() / 1e4) / 100;
            mergeAsync(idx, gen, add);
        });
        return;
    }
    const double back = S->position();
    auto seqs = std::make_shared<QList<int>>();
    auto out = std::make_shared<QJsonArray>();
    for (double t : timesS) { S->seek(std::max(0.0, t) * 1e6); *seqs << S->requestScopes(); }
    S->seek(back);
    for (int i = 0; i < timesS.size(); ++i) out->append(QJsonValue());
    auto left = std::make_shared<int>(int(timesS.size()));
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(S, &StudioController::scopesStats, this, [this, conn, seqs, out, left, timesS, idx, gen](int n, const QVariantMap& st) {
        const int i = int(seqs->indexOf(n));
        if (i < 0) return;
        QJsonObject m = QJsonObject::fromVariantMap(st);
        m["at"] = std::round(timesS[i] * 100) / 100;
        out->replace(i, m);
        if (--*left > 0) return;
        disconnect(*conn);
        mergeAsync(idx, gen, QJsonObject{{"measurements", *out}});
    });
}

void Assistant::finishTools() {
    fenceTimeout_.stop();
    disconnect(createdConn_);
    disconnect(fenceConn_);
    if (!busy_) return;
    const QJsonObject state = Commands::instance()->projectState();
    for (int i = 0; i < results_.size(); ++i) {
        const QJsonObject r = results_.at(i).toObject();
        QJsonObject content = r.value("result").toObject();
        if (i == results_.size() - 1) {
            if (!created_.isEmpty()) content["created_clips"] = QJsonArray::fromVariantList(created_);
            content["project_after"] = state;
        }
        conv_.append(QJsonObject{{"role", "tool"}, {"tool_call_id", r.value("id")}, {"name", r.value("name")}, {"content", toJsonText(content)}});
    }
    pending_.clear();
    if (!pendingImage_.isEmpty() && !conv_.isEmpty()) {
        QJsonObject m = conv_.last().toObject();
        m["image"] = pendingImage_; m["imageCaption"] = pendingCaption_;
        conv_.replace(conv_.size() - 1, m);
    }
    pendingImage_.clear(); pendingCaption_.clear();
    if (!wantLook_) { ask(); return; }
    wantLook_ = false;
    setBusy(true, tr("Mirando el resultado…"));
    if (lookAtS_ >= 0) { StudioController::instance()->seek(lookAtS_ * 1e6); lookAtS_ = -1; }
    withFrame([this](const QString& jpg) {
        if (!busy_) return;
        if (!jpg.isEmpty() && !conv_.isEmpty()) { QJsonObject m = conv_.last().toObject(); m["image"] = jpg; m.remove("imageCaption"); conv_.replace(conv_.size() - 1, m); }
        ask();
    });
}

void Assistant::withFrame(std::function<void(const QString&)> then) {
    auto* S = StudioController::instance();
    frameThen_ = std::move(then);
    frameSeq_ = S->requestFrame();
    frameConn_ = connect(S, &StudioController::frameGrabbed, this, [this](int seq, const QImage& img) {
        if (seq != frameSeq_ || !frameThen_) return;
        frameTimeout_.stop();
        disconnect(frameConn_);
        QString b64;
        if (!img.isNull()) {
            const QImage small = img.width() > 1024 || img.height() > 1024 ? img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation) : img;
            QByteArray jpg; QBuffer b(&jpg); b.open(QIODevice::WriteOnly);
            small.save(&b, "JPEG", 82);
            b64 = QString::fromLatin1(jpg.toBase64());
            AppLog::post(AppLog::Debug, QStringLiteral("IA"), tr("Fotograma para la IA: %1×%2, %3 KB").arg(small.width()).arg(small.height()).arg(jpg.size() / 1024));
        }
        auto then = std::move(frameThen_); frameThen_ = nullptr;
        then(b64);
    });
    frameTimeout_.start();
}

void Assistant::stop() {
    if (!busy_) return;
    ++runGen_; asyncPending_ = 0; asyncTimeout_.stop();
    pendingImage_.clear(); pendingCaption_.clear();
    client_.abort();
    fence_ = 0; fenceTimeout_.stop();
    frameThen_ = nullptr; frameTimeout_.stop(); disconnect(frameConn_);
    if (awaitingConfirm_) { awaitingConfirm_ = false; confirmCalls_.clear(); }
    streamText_.clear(); emit streamChanged();
    setBusy(false);
    say("error", tr("Detenido."));
}

void Assistant::clear() {
    if (busy_) stop();
    conv_ = {}; display_.clear(); lastRunEdits_ = 0;
    emit messagesChanged();
}

void Assistant::undoLastRun() {
    if (busy_ || lastRunEdits_ <= 0) return;
    auto* S = StudioController::instance();
    for (int i = 0; i < lastRunEdits_; ++i) S->undo();
    say("action", tr("Deshecho lo que hizo la IA (%1 pasos)").arg(lastRunEdits_), {{"ok", true}});
    conv_.append(QJsonObject{{"role", "user"}, {"content", QStringLiteral("(La persona deshizo todos los cambios de tu último encargo.)")}});
    conv_.append(QJsonObject{{"role", "assistant"}, {"content", QStringLiteral("Entendido.")}});
    lastRunEdits_ = 0;
    emit messagesChanged();
}

} // namespace dcore::studio
