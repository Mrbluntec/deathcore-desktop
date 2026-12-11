#include "magic_controller.h"
#include "app_log.h"
#include "commands.h"
#include "mcp_server.h"
#include "studio_controller.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QVersionNumber>

namespace dcore::studio {

namespace {

constexpr int kLingerMs = 10000;
constexpr int kMaxActivityItems = 14;

QString claudeDesktopConfigPath() {
#ifdef Q_OS_MAC
    return QDir::homePath() + QStringLiteral("/Library/Application Support/Claude/claude_desktop_config.json");
#elif defined(Q_OS_WIN)
    // AppDataLocation cuelga de Roaming\Deathcore\Deathcore Studio, así que "/.." no llega
    // a Roaming\Claude: se parte de %APPDATA% directamente.
    const QString roaming = qEnvironmentVariable("APPDATA");
    return (roaming.isEmpty() ? QDir::homePath() + QStringLiteral("/AppData/Roaming")
                              : QDir::fromNativeSeparators(roaming)) +
           QStringLiteral("/Claude/claude_desktop_config.json");
#else
    return QDir::homePath() + QStringLiteral("/.config/Claude/claude_desktop_config.json");
#endif
}

QString claudeCodeConfigPath() {
    return QDir::homePath() + QStringLiteral("/.claude.json");
}

QString codexConfigPath() {
    return QDir::homePath() + QStringLiteral("/.codex/config.toml");
}

QString claudeSettingsPath() {
    return QDir::homePath() + QStringLiteral("/.claude/settings.json");
}

QString codexModelsCachePath() {
    return QDir::homePath() + QStringLiteral("/.codex/models_cache.json");
}

QString geminiSettingsPath() {
    return QDir::homePath() + QStringLiteral("/.gemini/settings.json");
}

QString antigravityStatePath() {
    return QDir::homePath() + QStringLiteral("/.gemini/antigravity/antigravity_state.pbtxt");
}

QString readTomlString(const QString& text, const QString& key) {
    // Lee clave de nivel raíz: key = "valor"
    const QRegularExpression re(QStringLiteral("^\\s*%1\\s*=\\s*\"([^\"]+)\"").arg(QRegularExpression::escape(key)),
                                QRegularExpression::MultilineOption);
    const QRegularExpressionMatch m = re.match(text);
    return m.hasMatch() ? m.captured(1).trimmed() : QString();
}

QString prettyModelName(const QString& id) {
    if (id.isEmpty() || id == QLatin1String("auto")) return QStringLiteral("Actual vigente");
    if (id.contains(QLatin1String("opus-5-5"))) return QStringLiteral("Opus 5.5");
    if (id.contains(QLatin1String("sonnet-5-5"))) return QStringLiteral("Sonnet 5.5");
    if (id.contains(QLatin1String("haiku-5-5"))) return QStringLiteral("Haiku 5.5");
    if (id.contains(QLatin1String("fable-5-2"))) return QStringLiteral("Fable 5.2");
    return id;
}

QString antigravityConfigPath() {
    return QDir::homePath() + QStringLiteral("/.gemini/antigravity/mcp_config.json");
}

QProcessEnvironment enrichedEnv() {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString home = QDir::homePath();
#ifdef Q_OS_WIN
    const QString appData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("APPDATA"));
    const QString localAppData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LOCALAPPDATA"));
    QStringList extraParts{
        home + QStringLiteral("\\.local\\bin"),
        home + QStringLiteral("\\AppData\\Roaming\\npm"),
    };
    if (!appData.isEmpty()) extraParts << (appData + QStringLiteral("\\npm"));
    if (!localAppData.isEmpty()) extraParts << (localAppData + QStringLiteral("\\Programs\\Antigravity"));
    const QString extra = extraParts.join(QDir::listSeparator());
#else
    const QString extra = home + QStringLiteral("/.local/bin:/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin");
#endif
    const QString cur = env.value(QStringLiteral("PATH"));
    env.insert(QStringLiteral("PATH"), cur.isEmpty() ? extra : (extra + QDir::listSeparator() + cur));
    // Evita que un proxy del sistema intercepte 127.0.0.1 / localhost al hablar con el servidor MCP en vivo.
    auto addNoProxy = [&](const QString& key) {
        const QString prev = env.value(key);
        const QString base = QStringLiteral("127.0.0.1,localhost,::1");
        env.insert(key, prev.isEmpty() ? base : (base + QLatin1Char(',') + prev));
    };
    addNoProxy(QStringLiteral("NO_PROXY"));
    addNoProxy(QStringLiteral("no_proxy"));
    return env;
}

QJsonObject readJsonFile(const QString& path, bool* exists = nullptr) {
    QFile f(path);
    if (exists) *exists = f.exists();
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isObject() ? doc.object() : QJsonObject{};
}

bool writeJsonFileAtomic(const QString& path, const QJsonObject& obj, QString* errOut) {
    const QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errOut) *errOut = f.errorString();
        return false;
    }
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (errOut) *errOut = f.errorString();
        return false;
    }
    return true;
}

bool appBundleExists(const QStringList& names) {
#ifdef Q_OS_MAC
    for (const QString& n : names) {
        if (QFileInfo::exists(QStringLiteral("/Applications/") + n) ||
            QFileInfo::exists(QDir::homePath() + QStringLiteral("/Applications/") + n))
            return true;
    }
#elif defined(Q_OS_WIN)
    // En Windows no hay .app: se buscan los ejecutables de cada aplicación de escritorio.
    const QString local = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    for (const QString& n : names) {
        QStringList candidates;
        if (n == QLatin1String("Claude.app"))
            candidates << local + QStringLiteral("/AnthropicClaude/claude.exe")
                       << local + QStringLiteral("/Programs/Claude/Claude.exe");
        else if (n == QLatin1String("Antigravity.app"))
            candidates << local + QStringLiteral("/Programs/antigravity/Antigravity.exe")
                       << local + QStringLiteral("/Programs/Antigravity/Antigravity.exe");
        for (const QString& c : candidates)
            if (QFileInfo::exists(c)) return true;
    }
#else
    Q_UNUSED(names)
#endif
    return false;
}

#ifdef Q_OS_WIN
// Claude Code que trae Claude Desktop: %APPDATA%\Claude\claude-code\<versión>\<hash>\claude.exe
// (no está en el PATH). Gana la versión más alta.
QString bundledClaudeCodeWin() {
    const QString roaming = QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA"));
    if (roaming.isEmpty()) return {};
    const QDir root(roaming + QStringLiteral("/Claude/claude-code"));
    QVersionNumber best;
    QString bestPath;
    for (const QString& ver : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QVersionNumber v = QVersionNumber::fromString(ver);
        if (v.isNull() || (!best.isNull() && v <= best)) continue;
        const QDir vdir(root.filePath(ver));
        for (const QString& sub : vdir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString exe = vdir.filePath(sub + QStringLiteral("/claude.exe"));
            if (QFileInfo::exists(exe)) { best = v; bestPath = exe; break; }
        }
    }
    return bestPath;
}
#endif

// Quita quirúrgicamente solo la sección [mcp_servers.deathcore] de config.toml
// sin tocar otras tablas ni comentarios (respeta context-mode y el resto).
QString removeTomlSection(const QString& text, const QString& sectionHeader) {
    const QStringList lines = text.split(QLatin1Char('\n'));
    QStringList out;
    bool skipping = false;
    const QRegularExpression anySection(QStringLiteral("^\\s*\\[.+\\]"));
    for (const QString& line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed == sectionHeader || trimmed.startsWith(sectionHeader + QLatin1Char(' ')) ||
            trimmed.startsWith(sectionHeader + QLatin1Char('#'))) {
            skipping = true;
            continue;
        }
        if (skipping && anySection.match(line).hasMatch()) {
            skipping = false;
        }
        if (!skipping) out.append(line);
    }
    while (!out.isEmpty() && out.last().trimmed().isEmpty()) out.removeLast();
    return out.isEmpty() ? QString() : (out.join(QLatin1Char('\n')) + QLatin1Char('\n'));
}

bool hasTomlSection(const QString& text, const QString& sectionHeader) {
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        const QString t = line.trimmed();
        if (t == sectionHeader || t.startsWith(sectionHeader + QLatin1Char(' ')) ||
            t.startsWith(sectionHeader + QLatin1Char('#')))
            return true;
    }
    return false;
}

} // namespace

MagicController* MagicController::instance() {
    static MagicController inst;
    return &inst;
}

MagicController::MagicController(QObject* parent) : QObject(parent) {
    QSettings s;
    serverEnabled_ = s.value(QStringLiteral("magic/serverEnabled"), true).toBool();
    showLiveWork_ = s.value(QStringLiteral("magic/showLiveWork"), true).toBool();
    allowLiveImport_ = s.value(QStringLiteral("magic/allowLiveImport"), true).toBool();
    activeTab_ = s.value(QStringLiteral("magic/tab"), QStringLiteral("claude")).toString();

    lingerTimer_.setSingleShot(true);
    lingerTimer_.setInterval(kLingerMs);
    connect(&lingerTimer_, &QTimer::timeout, this, [this] {
        if (running_) return;
        liveActive_ = false;
        liveBusy_ = false;
        emit liveChanged();
    });

    refreshClients();
}

void MagicController::attachServer(McpServer* server) {
    if (server_ == server) return;
    server_ = server;
    if (!server_) return;

    connect(server_, &McpServer::httpStateChanged, this, &MagicController::serverChanged);
    connect(server_, &McpServer::activityEvent, this, &MagicController::onMcpActivity);
    connect(server_, &McpServer::clientConnected, this, [this](const QString&, const QString& agentName) {
        liveAgent_ = agentName;
        liveColor_ = agentColorFor(agentName);
        liveStatus_ = tr("%1 conectado").arg(agentName);
        liveActive_ = true;
        liveBusy_ = false;
        lingerTimer_.start();
        emit liveChanged();
    });

    if (serverEnabled_ && !server_->httpRunning()) {
        server_->startHttp(McpServer::kDefaultHttpPort);
    }
    server_->setAllowLiveImport(allowLiveImport_);
    emit serverChanged();
}

void MagicController::setServerEnabled(bool on) {
    if (serverEnabled_ == on) return;
    serverEnabled_ = on;
    QSettings().setValue(QStringLiteral("magic/serverEnabled"), on);
    if (server_) {
        if (on) server_->startHttp(McpServer::kDefaultHttpPort);
        else server_->stopHttp();
    }
    emit serverChanged();
}

bool MagicController::serverRunning() const {
    return server_ && server_->httpRunning();
}

QString MagicController::serverEndpoint() const {
    return server_ ? server_->httpEndpoint()
                   : QStringLiteral("http://127.0.0.1:%1/mcp").arg(McpServer::kDefaultHttpPort);
}

QString MagicController::serverError() const {
    return server_ ? server_->httpError() : QString();
}

void MagicController::setShowLiveWork(bool on) {
    if (showLiveWork_ == on) return;
    showLiveWork_ = on;
    QSettings().setValue(QStringLiteral("magic/showLiveWork"), on);
    emit settingsChanged();
}

void MagicController::setAllowLiveImport(bool on) {
    if (allowLiveImport_ == on) return;
    allowLiveImport_ = on;
    QSettings().setValue(QStringLiteral("magic/allowLiveImport"), on);
    if (server_) server_->setAllowLiveImport(on);
    emit settingsChanged();
}

void MagicController::setActiveTab(const QString& tab) {
    if (activeTab_ == tab) return;
    activeTab_ = tab;
    QSettings().setValue(QStringLiteral("magic/tab"), tab);
    emit settingsChanged();
}

void MagicController::setPrompt(const QString& text) {
    if (prompt_ == text) return;
    prompt_ = text;
    emit promptChanged();
}

int MagicController::connectedCount() const {
    int n = 0;
    for (auto it = clients_.begin(); it != clients_.end(); ++it) {
        if (it.value().toMap().value(QStringLiteral("connected")).toBool()) ++n;
    }
    return n;
}

QString MagicController::agentColorFor(const QString& name) {
    const QString s = name.toLower();
    if (s.contains(QLatin1String("claude"))) return QStringLiteral("#D97757");
    if (s.contains(QLatin1String("codex")) || s.contains(QLatin1String("chatgpt"))) return QStringLiteral("#10A37F");
    if (s.contains(QLatin1String("antigravity")) || s.contains(QLatin1String("gemini"))) return QStringLiteral("#8B5CF6");
    if (s.contains(QLatin1String("local"))) return QStringLiteral("#06D6A0");
    return QStringLiteral("#38BDF8");
}

QString MagicController::findBinary(const QStringList& names) const {
    const QString home = QDir::homePath();
#ifdef Q_OS_WIN
    const QString appData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("APPDATA"));
    QStringList searchDirs{
        home + QStringLiteral("/.local/bin"),
        home + QStringLiteral("/AppData/Roaming/npm"),
    };
    if (!appData.isEmpty()) searchDirs << (appData + QStringLiteral("/npm"));
    const QStringList exts{QString(), QStringLiteral(".exe"), QStringLiteral(".cmd"), QStringLiteral(".bat")};
    for (const QString& name : names) {
        for (const QString& dir : searchDirs) {
            for (const QString& ext : exts) {
                const QString cand = dir + QLatin1Char('/') + name + ext;
                const QFileInfo fi(cand);
                if (fi.exists() && fi.isFile()) return QDir::toNativeSeparators(cand);
            }
        }
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty()) return found;
        if (name == QLatin1String("claude")) {
            const QString bundled = bundledClaudeCodeWin();
            if (!bundled.isEmpty()) return QDir::toNativeSeparators(bundled);
        }
    }
#else
    const QStringList searchDirs{
        home + QStringLiteral("/.local/bin"),
        QStringLiteral("/opt/homebrew/bin"),
        QStringLiteral("/usr/local/bin"),
        QStringLiteral("/usr/bin"),
    };
    for (const QString& name : names) {
        for (const QString& dir : searchDirs) {
            const QString cand = dir + QLatin1Char('/') + name;
            const QFileInfo fi(cand);
            if (fi.exists() && fi.isExecutable()) return cand;
        }
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty()) return found;
    }
#endif
    return {};
}

void MagicController::refreshClients() {
    QVariantMap next;

    // 1. Claude Desktop
    {
        bool cfgExists = false;
        const QJsonObject cfg = readJsonFile(claudeDesktopConfigPath(), &cfgExists);
        const bool connected = cfg.value(QStringLiteral("mcpServers")).toObject().contains(QStringLiteral("deathcore"));
        const bool installed = connected || cfgExists || appBundleExists({QStringLiteral("Claude.app")});
        next[QStringLiteral("claudeDesktop")] = QVariantMap{
            {"id", QStringLiteral("claudeDesktop")},
            {"title", QStringLiteral("Claude Desktop")},
            {"installed", installed},
            {"connected", connected},
            {"runnable", false},
            {"status", connected ? tr("Conectado") : (installed ? tr("Listo") : tr("No instalado"))},
        };
    }

    // 2. Claude Code CLI
    {
        const QString bin = findBinary({QStringLiteral("claude")});
        const QJsonObject cfg = readJsonFile(claudeCodeConfigPath());
        const bool connected = cfg.value(QStringLiteral("mcpServers")).toObject().contains(QStringLiteral("deathcore"));
        const bool installed = !bin.isEmpty();
        next[QStringLiteral("claudeCode")] = QVariantMap{
            {"id", QStringLiteral("claudeCode")},
            {"title", QStringLiteral("Claude Code")},
            {"installed", installed},
            {"connected", connected},
            {"runnable", installed},
            {"binary", bin},
            {"status", connected ? tr("Conectado") : (installed ? tr("Listo") : tr("No instalado"))},
        };
    }

    // 3. ChatGPT / Codex
    {
        const QString bin = findBinary({QStringLiteral("codex")});
        QFile f(codexConfigPath());
        QString toml;
        if (f.open(QIODevice::ReadOnly)) toml = QString::fromUtf8(f.readAll());
        const bool connected = hasTomlSection(toml, QStringLiteral("[mcp_servers.deathcore]"));
        const bool installed = !bin.isEmpty() || f.exists() ||
                               appBundleExists({QStringLiteral("ChatGPT.app"), QStringLiteral("Codex.app")});
        next[QStringLiteral("codex")] = QVariantMap{
            {"id", QStringLiteral("codex")},
            {"title", QStringLiteral("ChatGPT / Codex")},
            {"installed", installed},
            {"connected", connected},
            {"runnable", !bin.isEmpty()},
            {"binary", bin},
            {"status", connected ? tr("Conectado") : (installed ? tr("Listo") : tr("No instalado"))},
        };
    }

    // 4. Antigravity
    {
        const QString bin = findBinary({QStringLiteral("agy")});
        bool cfgExists = false;
        const QJsonObject cfg = readJsonFile(antigravityConfigPath(), &cfgExists);
        const bool connected = cfg.value(QStringLiteral("mcpServers")).toObject().contains(QStringLiteral("deathcore"));
        const bool installed = !bin.isEmpty() || cfgExists || appBundleExists({QStringLiteral("Antigravity.app")});
        next[QStringLiteral("antigravity")] = QVariantMap{
            {"id", QStringLiteral("antigravity")},
            {"title", QStringLiteral("Antigravity")},
            {"installed", installed},
            {"connected", connected},
            {"runnable", !bin.isEmpty()},
            {"binary", bin},
            {"status", connected ? tr("Conectado") : (installed ? tr("Listo") : tr("No instalado"))},
        };
    }

    clients_ = next;
    emit clientsChanged();
    refreshModels();
}

void MagicController::refreshModels() {
    QSettings qs;
    QVariantMap out;

    // ── 1. Claude / Claude Code ─────────────────────────────────────────
    {
        const QJsonObject settings = readJsonFile(claudeSettingsPath());
        const QJsonObject claudeCfg = readJsonFile(claudeCodeConfigPath());

        QString detected = settings.value(QStringLiteral("model")).toString().trimmed();
        if (detected.isEmpty()) {
            const QJsonValue orgDef = claudeCfg.value(QStringLiteral("orgModelDefaultCache"));
            if (orgDef.isString()) detected = orgDef.toString().trimmed();
        }
        if (detected.isEmpty()) {
            const QJsonObject ms = settings.value(QStringLiteral("modelSettings")).toObject();
            if (!ms.isEmpty()) detected = ms.keys().first();
        }

        QVariantList options;
        QStringList seen;
        auto addOpt = [&](const QString& id, const QString& label) {
            if (seen.contains(id)) return;
            seen.append(id);
            options.append(QVariantMap{{"id", id}, {"label", label}});
        };

        const QString autoLabel = detected.isEmpty()
            ? tr("Actual vigente (Claude)")
            : tr("Actual vigente (%1)").arg(prettyModelName(detected));
        addOpt(QStringLiteral("auto"), autoLabel);

        // Modelos adicionales cacheados por Claude Code en este Mac (p.ej. Fable 5.2)
        const QJsonArray extra = claudeCfg.value(QStringLiteral("additionalModelOptionsCache")).toArray();
        for (const QJsonValue& v : extra) {
            const QJsonObject o = v.toObject();
            const QString val = o.value(QStringLiteral("value")).toString().trimmed();
            const QString lbl = o.value(QStringLiteral("label")).toString().trimmed();
            if (!val.isEmpty()) addOpt(val, lbl.isEmpty() ? prettyModelName(val) : lbl);
        }
        if (!detected.isEmpty()) addOpt(detected, prettyModelName(detected));
        addOpt(QStringLiteral("claude-opus-5-5"), QStringLiteral("Opus 5.5"));
        addOpt(QStringLiteral("claude-sonnet-5-5"), QStringLiteral("Sonnet 5.5"));
        addOpt(QStringLiteral("claude-haiku-5-5"), QStringLiteral("Haiku 5.5"));

        const QString selected = qs.value(QStringLiteral("magic/model/claude"), QStringLiteral("auto")).toString();
        const QString effort = qs.value(QStringLiteral("magic/effort/claude"), QStringLiteral("auto")).toString();
        out[QStringLiteral("claude")] = QVariantMap{
            {"current", detected.isEmpty() ? tr("Último vigente") : prettyModelName(detected)},
            {"selected", seen.contains(selected) ? selected : QStringLiteral("auto")},
            {"effort", effort},
            {"efforts", QStringList{QStringLiteral("auto"), QStringLiteral("low"), QStringLiteral("medium"), QStringLiteral("high"), QStringLiteral("xhigh"), QStringLiteral("max")}},
            {"options", options},
        };
    }

    // ── 2. ChatGPT / Codex ──────────────────────────────────────────────
    {
        QString toml;
        {
            QFile f(codexConfigPath());
            if (f.open(QIODevice::ReadOnly)) toml = QString::fromUtf8(f.readAll());
        }
        const QString activeSlug = readTomlString(toml, QStringLiteral("model"));
        const QString activeEffort = readTomlString(toml, QStringLiteral("model_reasoning_effort"));

        const QJsonObject cache = readJsonFile(codexModelsCachePath());
        const QJsonArray cachedModels = cache.value(QStringLiteral("models")).toArray();

        QHash<QString, QString> displayNames;
        QVariantList liveModels;
        for (const QJsonValue& v : cachedModels) {
            const QJsonObject m = v.toObject();
            const QString slug = m.value(QStringLiteral("slug")).toString().trimmed();
            if (slug.isEmpty()) continue;
            const QString disp = m.value(QStringLiteral("display_name")).toString().trimmed();
            const QString label = disp.isEmpty() ? slug : disp;
            displayNames.insert(slug, label);
            liveModels.append(QVariantMap{{"id", slug}, {"label", label}});
        }

        const QString currentLabel = !activeSlug.isEmpty()
            ? displayNames.value(activeSlug, activeSlug)
            : (!liveModels.isEmpty() ? liveModels.first().toMap().value(QStringLiteral("label")).toString()
                                     : tr("Último vigente"));

        QVariantList options;
        QStringList seen;
        auto addOpt = [&](const QString& id, const QString& label) {
            if (seen.contains(id)) return;
            seen.append(id);
            options.append(QVariantMap{{"id", id}, {"label", label}});
        };
        addOpt(QStringLiteral("auto"), tr("Actual vigente (%1)").arg(currentLabel));
        for (const QVariant& item : liveModels) {
            const QVariantMap m = item.toMap();
            addOpt(m.value(QStringLiteral("id")).toString(), m.value(QStringLiteral("label")).toString());
        }
        if (!activeSlug.isEmpty()) addOpt(activeSlug, currentLabel);

        const QString selected = qs.value(QStringLiteral("magic/model/codex"), QStringLiteral("auto")).toString();
        const QString effort = qs.value(QStringLiteral("magic/effort/codex"),
                                        activeEffort.isEmpty() ? QStringLiteral("auto") : activeEffort).toString();
        out[QStringLiteral("codex")] = QVariantMap{
            {"current", currentLabel},
            {"selected", seen.contains(selected) ? selected : QStringLiteral("auto")},
            {"effort", effort},
            {"efforts", QStringList{QStringLiteral("auto"), QStringLiteral("low"), QStringLiteral("medium"), QStringLiteral("high"), QStringLiteral("xhigh")}},
            {"options", options},
        };
    }

    // ── 3. Antigravity (agy) ────────────────────────────────────────────
    {
        const QJsonObject gSettings = readJsonFile(geminiSettingsPath());
        QString detected = gSettings.value(QStringLiteral("model")).toString().trimmed();
        if (detected.isEmpty()) {
            QFile sf(antigravityStatePath());
            if (sf.open(QIODevice::ReadOnly)) {
                const QString txt = QString::fromUtf8(sf.readAll());
                const QRegularExpression re(QStringLiteral("last_selected_agent_model:\\s*(\\S+)"));
                const QRegularExpressionMatch m = re.match(txt);
                if (m.hasMatch()) detected = m.captured(1).trimmed();
            }
        }
        const QString currentLabel = (detected.isEmpty() || detected.startsWith(QLatin1String("MODEL_PLACEHOLDER_")))
            ? tr("Último vigente de Antigravity")
            : detected;

        QVariantList options;
        options.append(QVariantMap{{"id", QStringLiteral("auto")}, {"label", tr("Actual vigente (Antigravity)")}});
        if (!detected.isEmpty() && !detected.startsWith(QLatin1String("MODEL_PLACEHOLDER_")))
            options.append(QVariantMap{{"id", detected}, {"label", detected}});

        const QString selected = qs.value(QStringLiteral("magic/model/antigravity"), QStringLiteral("auto")).toString();
        const QString effort = qs.value(QStringLiteral("magic/effort/antigravity"), QStringLiteral("auto")).toString();
        out[QStringLiteral("antigravity")] = QVariantMap{
            {"current", currentLabel},
            {"selected", selected},
            {"effort", effort},
            {"efforts", QStringList{QStringLiteral("auto"), QStringLiteral("low"), QStringLiteral("medium"), QStringLiteral("high"), QStringLiteral("xhigh"), QStringLiteral("max")}},
            {"options", options},
        };
    }

    serviceModels_ = out;
    emit modelsChanged();
}

void MagicController::setSelectedModel(const QString& tab, const QString& modelId) {
    QSettings().setValue(QStringLiteral("magic/model/") + tab, modelId);
    refreshModels();
}

void MagicController::setSelectedEffort(const QString& tab, const QString& effort) {
    QSettings().setValue(QStringLiteral("magic/effort/") + tab, effort);
    refreshModels();
}

bool MagicController::connectClaudeDesktop() {
    QJsonObject cfg = readJsonFile(claudeDesktopConfigPath());
    QJsonObject servers = cfg.value(QStringLiteral("mcpServers")).toObject();
    servers.insert(QStringLiteral("deathcore"), QJsonObject{
        {"command", QCoreApplication::applicationFilePath()},
        {"args", QJsonArray{QStringLiteral("--mcp"), QStringLiteral("--bridge"),
                            QStringLiteral("--from"), QStringLiteral("claude-app")}},
    });
    cfg.insert(QStringLiteral("mcpServers"), servers);
    return writeJsonFileAtomic(claudeDesktopConfigPath(), cfg, &lastError_);
}

bool MagicController::disconnectClaudeDesktop() {
    QJsonObject cfg = readJsonFile(claudeDesktopConfigPath());
    QJsonObject servers = cfg.value(QStringLiteral("mcpServers")).toObject();
    servers.remove(QStringLiteral("deathcore"));
    cfg.insert(QStringLiteral("mcpServers"), servers);
    return writeJsonFileAtomic(claudeDesktopConfigPath(), cfg, &lastError_);
}

bool MagicController::connectCodex() {
    const QString path = codexConfigPath();
    QString content;
    {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) content = QString::fromUtf8(f.readAll());
    }
    content = removeTomlSection(content, QStringLiteral("[mcp_servers.deathcore]"));
    if (!content.isEmpty() && !content.endsWith(QLatin1Char('\n'))) content += QLatin1Char('\n');
    if (!content.isEmpty()) content += QLatin1Char('\n');
    content += QStringLiteral("[mcp_servers.deathcore]\nurl = \"%1\"\ntool_timeout_sec = 300\n").arg(serverEndpoint());

    const QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        lastError_ = f.errorString();
        return false;
    }
    f.write(content.toUtf8());
    if (!f.commit()) {
        lastError_ = f.errorString();
        return false;
    }
    return true;
}

bool MagicController::disconnectCodex() {
    const QString path = codexConfigPath();
    QFile in(path);
    if (!in.exists()) return true;
    if (!in.open(QIODevice::ReadOnly)) {
        lastError_ = in.errorString();
        return false;
    }
    const QString updated = removeTomlSection(QString::fromUtf8(in.readAll()), QStringLiteral("[mcp_servers.deathcore]"));
    in.close();
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        lastError_ = out.errorString();
        return false;
    }
    out.write(updated.toUtf8());
    if (!out.commit()) {
        lastError_ = out.errorString();
        return false;
    }
    return true;
}

bool MagicController::connectAntigravity() {
    // 1) Antigravity App: ~/.gemini/antigravity/mcp_config.json ("serverUrl")
    QJsonObject cfg = readJsonFile(antigravityConfigPath());
    QJsonObject servers = cfg.value(QStringLiteral("mcpServers")).toObject();
    servers.insert(QStringLiteral("deathcore"), QJsonObject{
        {"serverUrl", serverEndpoint()},
    });
    cfg.insert(QStringLiteral("mcpServers"), servers);
    if (!writeJsonFileAtomic(antigravityConfigPath(), cfg, &lastError_)) return false;

    // 2) Antigravity / Gemini CLI (agy): ~/.gemini/settings.json ("httpUrl")
    QJsonObject gcfg = readJsonFile(geminiSettingsPath());
    QJsonObject gservers = gcfg.value(QStringLiteral("mcpServers")).toObject();
    gservers.insert(QStringLiteral("deathcore"), QJsonObject{
        {"httpUrl", serverEndpoint()},
    });
    gcfg.insert(QStringLiteral("mcpServers"), gservers);
    return writeJsonFileAtomic(geminiSettingsPath(), gcfg, &lastError_);
}

bool MagicController::disconnectAntigravity() {
    QJsonObject cfg = readJsonFile(antigravityConfigPath());
    QJsonObject servers = cfg.value(QStringLiteral("mcpServers")).toObject();
    servers.remove(QStringLiteral("deathcore"));
    cfg.insert(QStringLiteral("mcpServers"), servers);
    if (!writeJsonFileAtomic(antigravityConfigPath(), cfg, &lastError_)) return false;

    bool exists = false;
    QJsonObject gcfg = readJsonFile(geminiSettingsPath(), &exists);
    if (exists) {
        QJsonObject gservers = gcfg.value(QStringLiteral("mcpServers")).toObject();
        gservers.remove(QStringLiteral("deathcore"));
        gcfg.insert(QStringLiteral("mcpServers"), gservers);
        return writeJsonFileAtomic(geminiSettingsPath(), gcfg, &lastError_);
    }
    return true;
}

void MagicController::runClaudeCodeMcp(const QStringList& args) {
    const QString bin = findBinary({QStringLiteral("claude")});
    if (bin.isEmpty()) {
        lastError_ = tr("No se encontró el binario de Claude Code en este Mac.");
        emit clientsChanged();
        return;
    }
    auto* p = new QProcess(this);
    p->setProcessEnvironment(enrichedEnv());
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus) {
        if (code != 0) {
            const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
            lastError_ = err.isEmpty() ? tr("Claude Code devolvió error (%1)").arg(code) : err;
        } else {
            lastError_.clear();
        }
        p->deleteLater();
        refreshClients();
    });
    p->start(bin, args);
}

void MagicController::connectClient(const QString& id) {
    lastError_.clear();
    if (!serverEnabled_) setServerEnabled(true);

    if (id == QLatin1String("claudeDesktop")) {
        connectClaudeDesktop();
        refreshClients();
    } else if (id == QLatin1String("claudeCode")) {
        runClaudeCodeMcp({QStringLiteral("mcp"), QStringLiteral("add"), QStringLiteral("--scope"),
                          QStringLiteral("user"), QStringLiteral("--transport"), QStringLiteral("http"),
                          QStringLiteral("deathcore"), serverEndpoint()});
    } else if (id == QLatin1String("codex")) {
        connectCodex();
        refreshClients();
    } else if (id == QLatin1String("antigravity")) {
        connectAntigravity();
        refreshClients();
    }
}

void MagicController::disconnectClient(const QString& id) {
    lastError_.clear();
    if (id == QLatin1String("claudeDesktop")) {
        disconnectClaudeDesktop();
        refreshClients();
    } else if (id == QLatin1String("claudeCode")) {
        runClaudeCodeMcp({QStringLiteral("mcp"), QStringLiteral("remove"), QStringLiteral("--scope"),
                          QStringLiteral("user"), QStringLiteral("deathcore")});
    } else if (id == QLatin1String("codex")) {
        disconnectCodex();
        refreshClients();
    } else if (id == QLatin1String("antigravity")) {
        disconnectAntigravity();
        refreshClients();
    }
}

void MagicController::openDownload(const QString& id) {
    if (id == QLatin1String("claudeDesktop") || id == QLatin1String("claudeCode"))
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://claude.ai/download")));
    else if (id == QLatin1String("codex"))
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://chatgpt.com/download")));
    else if (id == QLatin1String("antigravity"))
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://antigravity.google")));
}

QString MagicController::buildBrief(const QString& userRequest) const {
    const QJsonObject state = Commands::instance()->projectState();
    const QString stateJson = QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Compact));
    return QStringLiteral(
        "Eres el asistente Magic dentro de Deathcore Studio (editor de video y composición).\n"
        "Estás conectado EN VIVO al editor abierto mediante el servidor MCP «deathcore».\n"
        "Cada orden que ejecutes con `execute_command` se verá en tiempo real en la pantalla del usuario.\n"
        "Reglas:\n"
        "1. Usa `list_commands` (con `schemas: true` o `filter`) si necesitas ver los parámetros exactos de una orden.\n"
        "2. Ejecuta los cambios directamente con `execute_command` sobre el proyecto abierto; no exportes ni guardes salvo que el usuario lo pida.\n"
        "3. Al terminar, responde en español en 1 o 2 frases claras resumiendo lo que editaste.\n\n"
        "Estado actual del proyecto:\n%1\n\n"
        "Petición del usuario:\n%2\n")
        .arg(stateJson.left(6000), userRequest);
}

void MagicController::startMagic(const QString& tab, const QString& promptText) {
    if (running_) return;
    lastError_.clear();
    const QString trimmed = promptText.trimmed();

    // Modo Local: auto-edición determinista integrada en Deathcore Studio (sin IA externa).
    if (tab == QLatin1String("local")) {
        liveAgent_ = QStringLiteral("Magic Local");
        liveColor_ = agentColorFor(QStringLiteral("local"));
        liveStatus_ = tr("Aplicando auto-edición local…");
        liveArea_ = QStringLiteral("timeline");
        liveActive_ = true;
        liveBusy_ = true;
        emit liveChanged();

        const QVariantMap res = Commands::instance()->run(QStringLiteral("auto_edit"),
                                                          QVariantMap{{QStringLiteral("mode"), QStringLiteral("apply")}});
        liveBusy_ = false;
        const bool ok = res.value(QStringLiteral("ok")).toBool();
        liveStatus_ = ok ? tr("Auto-edición completada") : res.value(QStringLiteral("error")).toString();
        lingerTimer_.start();
        emit liveChanged();

        lastNoteAgent_ = QStringLiteral("Magic Local");
        lastNoteChanged_ = ok;
        lastNote_ = ok ? tr("Auto-edición aplicada sobre la línea de tiempo (puedes deshacer con ⌘Z).")
                       : tr("No se pudo aplicar la auto-edición: %1").arg(res.value(QStringLiteral("error")).toString());
        emit noteChanged();
        return;
    }

    if (trimmed.isEmpty()) {
        lastError_ = tr("Escribe qué quieres que edite el asistente.");
        emit clientsChanged();
        return;
    }

    // Asegurar que el servidor MCP HTTP en vivo esté escuchando.
    if (!serverRunning()) {
        setServerEnabled(true);
        if (!serverRunning()) {
            lastError_ = tr("No se pudo iniciar el servidor MCP en vivo.");
            emit clientsChanged();
            return;
        }
    }

    QString bin;
    QStringList args;
    QString agentLabel;
    const QString endpoint = serverEndpoint();

    const QString workDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/Magic");
    QDir().mkpath(workDir);

    const QVariantMap svcModel = serviceModels_.value(tab).toMap();
    const QString chosenModel = svcModel.value(QStringLiteral("selected")).toString();
    const QString chosenEffort = svcModel.value(QStringLiteral("effort")).toString();
    const QString briefText = buildBrief(trimmed);
    bool passBriefViaStdin = true;

    if (tab == QLatin1String("claude")) {
        bin = findBinary({QStringLiteral("claude")});
        agentLabel = QStringLiteral("Claude Code");
        if (bin.isEmpty()) {
            lastError_ = tr("Claude Code no está instalado en este Mac.");
            emit clientsChanged();
            return;
        }
        const QString mcpCfg = QStringLiteral(R"({"mcpServers":{"deathcore":{"type":"http","url":"%1"}}})").arg(endpoint);
        args = {
            QStringLiteral("-p"),
            QStringLiteral("--output-format"), QStringLiteral("stream-json"),
            QStringLiteral("--verbose"),
            QStringLiteral("--no-session-persistence"),
            QStringLiteral("--mcp-config"), mcpCfg,
            QStringLiteral("--strict-mcp-config"),
            QStringLiteral("--permission-mode"), QStringLiteral("dontAsk"),
            QStringLiteral("--allowedTools"), QStringLiteral("mcp__deathcore"),
        };
        if (!chosenModel.isEmpty() && chosenModel != QLatin1String("auto"))
            args << QStringLiteral("--model") << chosenModel;
        if (!chosenEffort.isEmpty() && chosenEffort != QLatin1String("auto"))
            args << QStringLiteral("--effort") << chosenEffort;
    } else if (tab == QLatin1String("codex")) {
        bin = findBinary({QStringLiteral("codex")});
        agentLabel = QStringLiteral("Codex");
        if (bin.isEmpty()) {
            lastError_ = tr("Codex no está instalado en este Mac.");
            emit clientsChanged();
            return;
        }
        args = {
            QStringLiteral("exec"), QStringLiteral("--json"), QStringLiteral("--ephemeral"),
            QStringLiteral("--skip-git-repo-check"), QStringLiteral("-s"), QStringLiteral("read-only"),
            QStringLiteral("-C"), workDir,
            QStringLiteral("-c"), QStringLiteral("mcp_servers.deathcore.url=\"%1\"").arg(endpoint),
            QStringLiteral("-c"), QStringLiteral("mcp_servers.deathcore.tool_timeout_sec=300"),
            QStringLiteral("-c"), QStringLiteral("approval_policy=\"never\""),
        };
        if (!chosenModel.isEmpty() && chosenModel != QLatin1String("auto"))
            args << QStringLiteral("-m") << chosenModel;
        if (!chosenEffort.isEmpty() && chosenEffort != QLatin1String("auto"))
            args << QStringLiteral("-c") << QStringLiteral("model_reasoning_effort=\"%1\"").arg(chosenEffort);
        args << QStringLiteral("-");
    } else if (tab == QLatin1String("antigravity")) {
        bin = findBinary({QStringLiteral("agy")});
        agentLabel = QStringLiteral("Antigravity");
        if (bin.isEmpty()) {
            lastError_ = tr("Antigravity CLI (agy) no está instalado en este Mac.");
            emit clientsChanged();
            return;
        }
        // Asegura que Antigravity apunte exactamente al servidor HTTP en vivo actual.
        const QJsonObject gcfg = readJsonFile(geminiSettingsPath());
        const QString curUrl = gcfg.value(QStringLiteral("mcpServers")).toObject()
                                   .value(QStringLiteral("deathcore")).toObject()
                                   .value(QStringLiteral("httpUrl")).toString();
        if (!clients_.value(QStringLiteral("antigravity")).toMap().value(QStringLiteral("connected")).toBool() ||
            curUrl != endpoint) {
            connectAntigravity();
            refreshClients();
        }
        // En agy, -p/--print espera el prompt como valor (--print=...), NO por stdin.
        passBriefViaStdin = false;
        args = {
            QStringLiteral("--print=") + briefText,
            QStringLiteral("--output-format"), QStringLiteral("stream-json"),
            QStringLiteral("--dangerously-skip-permissions"),
            QStringLiteral("--disable-slash-commands"),
        };
        if (!chosenModel.isEmpty() && chosenModel != QLatin1String("auto"))
            args << QStringLiteral("--model") << chosenModel;
        if (!chosenEffort.isEmpty() && chosenEffort != QLatin1String("auto"))
            args << QStringLiteral("--effort") << chosenEffort;
    } else {
        return;
    }

    auto* p = new QProcess(this);
    p->setWorkingDirectory(workDir);
    p->setProcessEnvironment(enrichedEnv());
    connect(p, &QProcess::readyReadStandardOutput, this, &MagicController::onProcessStdout);
    connect(p, &QProcess::readyReadStandardError, this, [this, p] {
        if (stderrBuf_.size() < 20000) stderrBuf_.append(p->readAllStandardError());
    });
    connect(p, &QProcess::finished, this, &MagicController::onProcessFinished);

    proc_ = p;
    stdoutBuf_.clear();
    stderrBuf_.clear();
    lastStreamText_.clear();
    streamStepIndex_ = -1;
    runMutated_ = false;
    running_ = true;
    runningAgent_ = agentLabel;
    runningKind_ = tab;
    liveStepCount_ = 0;

    liveAgent_ = agentLabel;
    liveColor_ = agentColorFor(agentLabel);
    liveStatus_ = tr("%1 está pensando…").arg(agentLabel);
    liveArea_ = QStringLiteral("viewer");
    liveActive_ = true;
    liveBusy_ = true;
    lingerTimer_.stop();

    emit runChanged();
    emit liveChanged();

    AppLog::post(AppLog::Info, QStringLiteral("Magic"),
                 QStringLiteral("Iniciando Magic con %1: %2").arg(agentLabel, trimmed.left(120)));

    p->start(bin, args);
    if (!p->waitForStarted(3000)) {
        lastError_ = tr("No se pudo iniciar %1: %2").arg(agentLabel, p->errorString());
        running_ = false;
        liveBusy_ = false;
        lingerTimer_.start();
        p->deleteLater();
        proc_ = nullptr;
        emit runChanged();
        emit liveChanged();
        emit clientsChanged();
        return;
    }

    if (passBriefViaStdin) p->write(briefText.toUtf8());
    p->closeWriteChannel();
}

void MagicController::stopMagic() {
    if (!proc_) return;
    AppLog::post(AppLog::Info, QStringLiteral("Magic"), QStringLiteral("Deteniendo Magic (%1).").arg(runningAgent_));
    proc_->terminate();
    QTimer::singleShot(1500, proc_, [p = proc_] {
        if (p && p->state() != QProcess::NotRunning) p->kill();
    });
}

void MagicController::clearNote() {
    lastNote_.clear();
    lastNoteAgent_.clear();
    lastNoteChanged_ = false;
    emit noteChanged();
}

void MagicController::clearActivity() {
    liveActivity_.clear();
    liveStepCount_ = 0;
    emit liveChanged();
}

void MagicController::onMcpActivity(const QString& agentName, const QString& toolName,
                                    const QString& commandName, const QString& label,
                                    const QString& targetArea, int clipId,
                                    bool mutating, bool finished, bool ok) {
    const QString effectiveAgent = running_ && !runningAgent_.isEmpty() ? runningAgent_ : agentName;
    liveAgent_ = effectiveAgent;
    liveColor_ = agentColorFor(effectiveAgent);
    liveArea_ = targetArea;
    if (clipId > 0) liveClipId_ = clipId;
    liveActive_ = true;
    liveBusy_ = !finished;

    if (!finished) {
        liveStatus_ = label + QStringLiteral("…");
        lingerTimer_.stop();
    } else {
        ++liveStepCount_;
        if (mutating && ok) runMutated_ = true;
        liveStatus_ = ok ? label : tr("Error en %1").arg(label);
        QVariantMap item{
            {"agent", effectiveAgent},
            {"color", liveColor_},
            {"label", label},
            {"command", commandName.isEmpty() ? toolName : commandName},
            {"mutating", mutating},
            {"ok", ok},
            {"time", QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))},
        };
        liveActivity_.prepend(item);
        while (liveActivity_.size() > kMaxActivityItems) liveActivity_.removeLast();
        if (!running_) lingerTimer_.start();
    }
    emit liveChanged();
}

void MagicController::onProcessStdout() {
    if (!proc_) return;
    stdoutBuf_.append(proc_->readAllStandardOutput());
    int nl = -1;
    while ((nl = stdoutBuf_.indexOf('\n')) >= 0) {
        const QByteArray line = stdoutBuf_.left(nl).trimmed();
        stdoutBuf_.remove(0, nl + 1);
        if (!line.isEmpty()) parseStreamLine(line);
    }
}

void MagicController::parseStreamLine(const QByteArray& line) {
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) return;
    const QJsonObject obj = doc.object();
    const QString type = obj.value(QStringLiteral("type")).toString();
    const QString event = obj.value(QStringLiteral("event")).toString();

    // Claude stream-json
    if (type == QLatin1String("result")) {
        const QString res = obj.value(QStringLiteral("result")).toString().trimmed();
        if (!res.isEmpty()) lastStreamText_ = res;
    } else if (type == QLatin1String("assistant")) {
        const QJsonArray content = obj.value(QStringLiteral("message")).toObject()
                                       .value(QStringLiteral("content")).toArray();
        for (const QJsonValue& v : content) {
            const QJsonObject c = v.toObject();
            if (c.value(QStringLiteral("type")).toString() == QLatin1String("text")) {
                const QString t = c.value(QStringLiteral("text")).toString().trimmed();
                if (!t.isEmpty()) lastStreamText_ = t;
            }
        }
    }
    // Antigravity (agy) --output-format stream-json
    if (event == QLatin1String("step_update")) {
        const QJsonObject su = obj.value(QStringLiteral("step_update")).toObject();
        if (su.value(QStringLiteral("step_type")).toString() == QLatin1String("agent_response")) {
            const QString delta = su.value(QStringLiteral("text_delta")).toString();
            const int stepIdx = su.value(QStringLiteral("step_index")).toInt(-1);
            if (!delta.isEmpty()) {
                if (stepIdx != streamStepIndex_) {
                    streamStepIndex_ = stepIdx;
                    lastStreamText_.clear();
                }
                lastStreamText_.append(delta);
            }
        }
    } else if (event == QLatin1String("result")) {
        const QJsonObject resObj = obj.value(QStringLiteral("result")).toObject();
        const QString res = resObj.value(QStringLiteral("response")).toString().trimmed();
        if (!res.isEmpty()) lastStreamText_ = res;
    }
    // Codex --json
    if (type == QLatin1String("item.completed")) {
        const QJsonObject item = obj.value(QStringLiteral("item")).toObject();
        const QString t = item.value(QStringLiteral("text")).toString().trimmed();
        if (!t.isEmpty()) lastStreamText_ = t;
    }
}

void MagicController::onProcessFinished(int exitCode, QProcess::ExitStatus status) {
    if (proc_) {
        onProcessStdout();
        proc_->deleteLater();
        proc_ = nullptr;
    }
    const QString agent = runningAgent_;
    running_ = false;
    liveBusy_ = false;
    lingerTimer_.start();

    if (status == QProcess::CrashExit || exitCode != 0) {
        const QString err = QString::fromUtf8(stderrBuf_).trimmed();
        lastNoteAgent_ = agent;
        lastNoteChanged_ = runMutated_;
        lastNote_ = !lastStreamText_.isEmpty()
                        ? lastStreamText_
                        : (err.isEmpty() ? tr("%1 se detuvo (código %2).").arg(agent).arg(exitCode) : err.left(240));
    } else {
        lastNoteAgent_ = agent;
        lastNoteChanged_ = runMutated_;
        lastNote_ = !lastStreamText_.isEmpty()
                        ? lastStreamText_
                        : (runMutated_ ? tr("%1 terminó de editar la línea de tiempo.").arg(agent)
                                       : tr("%1 terminó sin cambios.").arg(agent));
    }
    liveStatus_ = tr("%1 terminó").arg(agent);
    emit runChanged();
    emit liveChanged();
    emit noteChanged();
}

} // namespace dcore::studio
