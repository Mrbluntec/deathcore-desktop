// ESCRITORIO · Controlador Magic (conexión en 1 clic a Claude, Claude Code,
// ChatGPT/Codex y Antigravity + ejecución en vivo + presencia del asistente).
#pragma once
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <QtQml/QJSEngine>
#include <QtQml/QQmlEngine>

namespace dcore::studio {

class McpServer;

class MagicController : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Magic)
    QML_SINGLETON

    Q_PROPERTY(bool serverEnabled READ serverEnabled WRITE setServerEnabled NOTIFY serverChanged)
    Q_PROPERTY(bool serverRunning READ serverRunning NOTIFY serverChanged)
    Q_PROPERTY(QString serverEndpoint READ serverEndpoint NOTIFY serverChanged)
    Q_PROPERTY(QString serverError READ serverError NOTIFY serverChanged)

    Q_PROPERTY(bool showLiveWork READ showLiveWork WRITE setShowLiveWork NOTIFY settingsChanged)
    Q_PROPERTY(bool allowLiveImport READ allowLiveImport WRITE setAllowLiveImport NOTIFY settingsChanged)
    Q_PROPERTY(QString activeTab READ activeTab WRITE setActiveTab NOTIFY settingsChanged)
    Q_PROPERTY(QString prompt READ prompt WRITE setPrompt NOTIFY promptChanged)

    Q_PROPERTY(bool running READ running NOTIFY runChanged)
    Q_PROPERTY(QString runningAgent READ runningAgent NOTIFY runChanged)

    Q_PROPERTY(bool liveActive READ liveActive NOTIFY liveChanged)
    Q_PROPERTY(bool liveBusy READ liveBusy NOTIFY liveChanged)
    Q_PROPERTY(QString liveAgent READ liveAgent NOTIFY liveChanged)
    Q_PROPERTY(QString liveColor READ liveColor NOTIFY liveChanged)
    Q_PROPERTY(QString liveStatus READ liveStatus NOTIFY liveChanged)
    Q_PROPERTY(QString liveArea READ liveArea NOTIFY liveChanged)
    Q_PROPERTY(int liveClipId READ liveClipId NOTIFY liveChanged)
    Q_PROPERTY(int liveStepCount READ liveStepCount NOTIFY liveChanged)
    Q_PROPERTY(QVariantList liveActivity READ liveActivity NOTIFY liveChanged)

    Q_PROPERTY(QString lastNote READ lastNote NOTIFY noteChanged)
    Q_PROPERTY(QString lastNoteAgent READ lastNoteAgent NOTIFY noteChanged)
    Q_PROPERTY(bool lastNoteChanged READ lastNoteChanged NOTIFY noteChanged)

    Q_PROPERTY(QVariantMap clients READ clients NOTIFY clientsChanged)
    Q_PROPERTY(QVariantMap serviceModels READ serviceModels NOTIFY modelsChanged)
    Q_PROPERTY(int connectedCount READ connectedCount NOTIFY clientsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY clientsChanged)

public:
    static MagicController* instance();
    static MagicController* create(QQmlEngine*, QJSEngine*) {
        QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
        return instance();
    }

    // Conecta el servidor MCP HTTP vivo creado en main.cpp.
    void attachServer(McpServer* server);

    bool serverEnabled() const { return serverEnabled_; }
    void setServerEnabled(bool on);
    bool serverRunning() const;
    QString serverEndpoint() const;
    QString serverError() const;

    bool showLiveWork() const { return showLiveWork_; }
    void setShowLiveWork(bool on);
    bool allowLiveImport() const { return allowLiveImport_; }
    void setAllowLiveImport(bool on);
    QString activeTab() const { return activeTab_; }
    void setActiveTab(const QString& tab);
    QString prompt() const { return prompt_; }
    void setPrompt(const QString& text);

    bool running() const { return running_; }
    QString runningAgent() const { return runningAgent_; }

    bool liveActive() const { return liveActive_; }
    bool liveBusy() const { return liveBusy_; }
    QString liveAgent() const { return liveAgent_; }
    QString liveColor() const { return liveColor_; }
    QString liveStatus() const { return liveStatus_; }
    QString liveArea() const { return liveArea_; }
    int liveClipId() const { return liveClipId_; }
    int liveStepCount() const { return liveStepCount_; }
    QVariantList liveActivity() const { return liveActivity_; }

    QString lastNote() const { return lastNote_; }
    QString lastNoteAgent() const { return lastNoteAgent_; }
    bool lastNoteChanged() const { return lastNoteChanged_; }

    QVariantMap clients() const { return clients_; }
    QVariantMap serviceModels() const { return serviceModels_; }
    int connectedCount() const;
    QString lastError() const { return lastError_; }

    Q_INVOKABLE void refreshClients();
    Q_INVOKABLE void refreshModels();
    Q_INVOKABLE void setSelectedModel(const QString& tab, const QString& modelId);
    Q_INVOKABLE void setSelectedEffort(const QString& tab, const QString& effort);
    Q_INVOKABLE void connectClient(const QString& id);
    Q_INVOKABLE void disconnectClient(const QString& id);
    Q_INVOKABLE void startMagic(const QString& tab, const QString& promptText);
    Q_INVOKABLE void stopMagic();
    Q_INVOKABLE void clearNote();
    Q_INVOKABLE void clearActivity();
    Q_INVOKABLE void openDownload(const QString& id);

signals:
    void serverChanged();
    void settingsChanged();
    void promptChanged();
    void runChanged();
    void liveChanged();
    void noteChanged();
    void clientsChanged();
    void modelsChanged();

private:
    explicit MagicController(QObject* parent = nullptr);

    static QString agentColorFor(const QString& name);
    QString findBinary(const QStringList& names) const;
    QString buildBrief(const QString& userRequest) const;
    void onMcpActivity(const QString& agentName, const QString& toolName,
                       const QString& commandName, const QString& label,
                       const QString& targetArea, int clipId,
                       bool mutating, bool finished, bool ok);
    void onProcessStdout();
    void onProcessFinished(int exitCode, QProcess::ExitStatus status);
    void parseStreamLine(const QByteArray& line);

    bool connectClaudeDesktop();
    bool disconnectClaudeDesktop();
    bool connectCodex();
    bool disconnectCodex();
    bool connectAntigravity();
    bool disconnectAntigravity();
    void runClaudeCodeMcp(const QStringList& args);

    QPointer<McpServer> server_;
    bool serverEnabled_ = true;
    bool showLiveWork_ = true;
    bool allowLiveImport_ = true;
    QString activeTab_ = QStringLiteral("claude");
    QString prompt_;

    bool running_ = false;
    QString runningAgent_;
    QString runningKind_;
    QPointer<QProcess> proc_;
    QByteArray stdoutBuf_;
    QByteArray stderrBuf_;
    QString lastStreamText_;
    int streamStepIndex_ = -1;
    bool runMutated_ = false;

    bool liveActive_ = false;
    bool liveBusy_ = false;
    QString liveAgent_;
    QString liveColor_ = QStringLiteral("#8B5CF6");
    QString liveStatus_;
    QString liveArea_ = QStringLiteral("timeline");
    int liveClipId_ = 0;
    int liveStepCount_ = 0;
    QVariantList liveActivity_;
    QTimer lingerTimer_;

    QString lastNote_;
    QString lastNoteAgent_;
    bool lastNoteChanged_ = false;

    QVariantMap clients_;
    QVariantMap serviceModels_;
    QString lastError_;
};

} // namespace dcore::studio
