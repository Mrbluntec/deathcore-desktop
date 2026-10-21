// ESCRITORIO · Estudio: el asistente de edición y animación.
//
// La persona describe la idea ("un reel de 15 s para la oferta 2x1 con el
// precio latiendo") y el modelo la ejecuta con las MISMAS órdenes que la
// interfaz (Commands): ve el estado del proyecto, los catálogos y la ayuda
// de cada orden, llama herramientas, recibe el resultado y el proyecto ya
// actualizado, y sigue hasta terminar. Todo lo que hace queda en el historial
// normal y "Deshacer lo de la IA" lo revierte de una vez.
//
// Proveedores: OpenAI, Anthropic (Claude), Google Gemini, Ollama (local) y
// cualquiera compatible con OpenAI (LM Studio, OpenRouter, Groq…). La llave
// se guarda en el Llavero; el proveedor y el modelo, en las preferencias.
#pragma once
#include "llm_client.h"
#include <QJsonArray>
#include <QObject>
#include <QQmlEngine>
#include <QHash>
#include <QTimer>
#include <QVariantList>
#include <functional>
#include <QtQml/qqmlregistration.h>

namespace dcore::studio {

class Assistant : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Assistant)
    QML_SINGLETON
    Q_PROPERTY(QVariantList providers READ providers CONSTANT)
    Q_PROPERTY(QString provider READ provider WRITE setProvider NOTIFY configChanged)
    Q_PROPERTY(QString baseUrl READ baseUrl WRITE setBaseUrl NOTIFY configChanged)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY configChanged)
    Q_PROPERTY(QStringList models READ models NOTIFY modelsChanged)
    Q_PROPERTY(bool hasKey READ hasKey NOTIFY configChanged)
    Q_PROPERTY(bool needsKey READ needsKey NOTIFY configChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY configChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString status READ status NOTIFY busyChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(int lastRunEdits READ lastRunEdits NOTIFY messagesChanged)
    Q_PROPERTY(bool configured READ configured NOTIFY configChanged)      // eligió proveedor
    Q_PROPERTY(bool stream READ stream WRITE setStream NOTIFY configChanged)
    Q_PROPERTY(bool vision READ vision WRITE setVision NOTIFY configChanged)
    Q_PROPERTY(QString streamText READ streamText NOTIFY streamChanged)
    Q_PROPERTY(bool awaitingConfirm READ awaitingConfirm NOTIFY busyChanged)
    Q_PROPERTY(QString confirmText READ confirmText NOTIFY busyChanged)
public:
    static Assistant* instance();
    static Assistant* create(QQmlEngine*, QJSEngine*) {
        QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
        return instance();
    }

    QVariantList providers() const;
    QString provider() const { return provider_; }
    void setProvider(const QString& p);
    QString baseUrl() const { return baseUrl_; }
    void setBaseUrl(const QString& u);
    QString model() const { return model_; }
    void setModel(const QString& m);
    QStringList models() const { return models_; }
    bool hasKey() const { return !key_.isEmpty(); }
    bool needsKey() const;
    bool ready() const { return !model_.isEmpty() && (hasKey() || !needsKey()); }
    bool busy() const { return busy_; }
    QString status() const { return status_; }
    QVariantList messages() const { return display_; }
    int lastRunEdits() const { return lastRunEdits_; }
    bool configured() const { return !provider_.isEmpty(); }
    bool stream() const { return stream_; }
    void setStream(bool on);
    bool vision() const { return vision_; }
    void setVision(bool on);
    QString streamText() const { return streamText_; }
    bool awaitingConfirm() const { return awaitingConfirm_; }
    QString confirmText() const { return confirmText_; }

    Q_INVOKABLE void setApiKey(const QString& key);         // vacío = borrar
    Q_INVOKABLE void refreshModels();
    Q_INVOKABLE void send(const QString& text);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void undoLastRun();                          // deshace lo que hizo la IA en su último encargo
    Q_INVOKABLE QString systemPrompt() const;                // para depurar / ver qué sabe
    Q_INVOKABLE void confirm(bool approve);                  // respuesta a «¿exporto / borro?»

signals:
    void configChanged();
    void modelsChanged();
    void busyChanged();
    void messagesChanged();
    void streamChanged();

private:
    explicit Assistant(QObject* parent = nullptr);
    LlmConfig config() const;
    void loadConfig();
    // Lee la llave del almacén de secretos si aún no llegó (la carga en
    // segundo plano puede no haber terminado).
    void ensureKey();
    void saveConfig() const;
    void ask();                                               // una vuelta al modelo
    void onReply(const LlmReply& r);
    void runTools(const QList<LlmToolCall>& calls);
    void finishTools();
    void say(const QString& role, const QString& text, const QVariantMap& extra = {});
    void setBusy(bool b, const QString& status = {});
    void trimHistory();
    void runApproved(const QList<LlmToolCall>& calls, bool denyDestructive);
    void withFrame(std::function<void(const QString& jpegBase64)> then);   // fotograma del visor

    LlmClient client_;
    QString provider_, baseUrl_, model_, key_;               // provider_ vacío = aún sin elegir
    bool stream_ = true, vision_ = false;
    QString streamText_;
    bool awaitingConfirm_ = false;
    QString confirmText_;
    QList<LlmToolCall> confirmCalls_;
    bool wantLook_ = false;
    int asyncPending_ = 0, runGen_ = 0;
    bool fenceDone_ = false;
    void maybeFinish();
    void startTranscribe(int resultIndex, const LlmToolCall& call);
    void startWatch(int resultIndex, const LlmToolCall& call);
    void startScopes(int resultIndex, const QList<double>& timesS = {});                                  // cifras de los scopes          // ver (hoja de contactos) y escuchar un tramo
    void mergeAsync(int resultIndex, int gen, const QJsonObject& add);  // completa un resultado asíncrono
    QString pendingImage_, pendingCaption_;                             // imagen que acompaña al próximo resultado
    int frameSeq_ = 0;
    QMetaObject::Connection frameConn_;
    QTimer frameTimeout_;
    std::function<void(const QString&)> frameThen_;
    QStringList models_;
    bool busy_ = false;
    QString status_;
    QJsonArray conv_;                                         // conversación neutra
    QVariantList display_;                                    // lo que ve la persona
    int steps_ = 0, lastRunEdits_ = 0;
    // herramientas en curso
    QList<LlmToolCall> pending_;
    QJsonArray results_;
    QVariantList created_;
    int fence_ = 0;
    QTimer fenceTimeout_;
    QTimer asyncTimeout_;                                     // escuchar/ver que no termina: se da por fallido
    QHash<QString, int> callCounts_;
    QHash<QString, int> callEdits_;                           // ediciones hechas cuando se repitió (medir tras cambiar no es bucle)
    double lookAtS_ = -1;                                     // look_at_viewer con time: dónde mirar                          // llamadas idénticas en este encargo (evita bucles)
    QMetaObject::Connection createdConn_, fenceConn_;
};

} // namespace dcore::studio
