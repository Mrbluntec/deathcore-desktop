// ESCRITORIO · Estudio: cliente de modelos de lenguaje con herramientas.
//
// Una conversación NEUTRA (independiente del proveedor) y dos adaptadores:
//   · "openai": la API de Chat Completions, que hablan OpenAI, Gemini (su
//     punto compatible), Ollama, LM Studio, OpenRouter, Groq…
//   · "anthropic": la API de Messages de Claude.
// Añadir un proveedor con otra API = otro adaptador aquí; el asistente no cambia.
//
// Mensajes neutros (QJsonObject):
//   {role:"user", content}
//   {role:"assistant", content, tool_calls:[{id, name, arguments:{…}}]}
//   {role:"tool", tool_call_id, name, content}          (content = JSON en texto)
//   cualquiera de user/tool puede llevar image: JPEG en base64 (visión)
// Con stream=true las respuestas llegan por SSE: partial() va dando el texto
// mientras se escribe y replied() entrega lo mismo que sin streaming.
// Herramientas neutras: [{name, description, parameters (esquema JSON)}]
#pragma once
#include <QJsonArray>
#include <QMap>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QStringList>

class QNetworkReply;

namespace dcore::studio {

struct LlmConfig {
    QString api = "openai";      // openai · anthropic
    QString baseUrl;             // sin barra final, p. ej. https://api.openai.com/v1
    QString model;
    QString apiKey;              // vacío = sin cabecera (Ollama local)
    bool stream = true;          // respuestas en tiempo real (SSE)
};

struct LlmToolCall { QString id, name; QJsonObject arguments; };
struct LlmReply {
    bool ok = false;
    QString error;
    QString text;
    QList<LlmToolCall> toolCalls;
    QJsonObject usage;
};

class LlmClient : public QObject {
    Q_OBJECT
public:
    explicit LlmClient(QObject* parent = nullptr);
    void chat(const LlmConfig& cfg, const QString& system, const QJsonArray& messages, const QJsonArray& tools);
    void listModels(const LlmConfig& cfg, bool nativeTags = false);   // nativeTags: /api/tags de Ollama
    void abort();
    bool busy() const { return !reply_.isNull(); }

signals:
    void replied(const LlmReply& reply);
    void modelsListed(bool ok, const QStringList& models, const QString& error);
    void partial(const QString& textSoFar);

private:
    QNetworkRequest request(const LlmConfig& cfg, const QString& path) const;
    QJsonObject openaiBody(const LlmConfig& cfg, const QString& system, const QJsonArray& messages, const QJsonArray& tools) const;
    QJsonObject anthropicBody(const LlmConfig& cfg, const QString& system, const QJsonArray& messages, const QJsonArray& tools) const;
    static LlmReply parseOpenai(const QJsonObject& o);
    static LlmReply parseAnthropic(const QJsonObject& o);
    static QString errorText(QNetworkReply* r, const QByteArray& body);
    // ── streaming ──
    struct Stream {
        bool anthropic = false, events = false;
        QByteArray buf, raw;
        QString text, error;
        struct Call { QString id, name, args; QJsonObject obj; };
        QMap<int, Call> calls;
        QJsonObject usage;
    } st_;
    void feed(const QByteArray& chunk);
    void onEvent(const QJsonObject& e);
    LlmReply finishStream() const;

    QNetworkAccessManager net_;
    QPointer<QNetworkReply> reply_;
};

} // namespace dcore::studio
