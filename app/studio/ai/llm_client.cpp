#include "llm_client.h"
#include "../app_log.h"
#include <QJsonParseError>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QUrl>

namespace dcore::studio {

LlmClient::LlmClient(QObject* parent) : QObject(parent) {}

QNetworkRequest LlmClient::request(const LlmConfig& cfg, const QString& path) const {
    QString base = cfg.baseUrl.trimmed();
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    QNetworkRequest rq(QUrl(base + path));
    rq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    rq.setTransferTimeout(180'000);
    if (cfg.api == QLatin1String("anthropic")) {
        rq.setRawHeader("x-api-key", cfg.apiKey.toUtf8());
        rq.setRawHeader("anthropic-version", "2023-06-01");
    } else if (!cfg.apiKey.isEmpty()) {
        rq.setRawHeader("Authorization", "Bearer " + cfg.apiKey.toUtf8());
    }
    return rq;
}

// ── OpenAI Chat Completions (y compatibles) ─────────────────────────
QJsonObject LlmClient::openaiBody(const LlmConfig& cfg, const QString& system, const QJsonArray& messages, const QJsonArray& tools) const {
    QJsonArray msgs{QJsonObject{{"role", "system"}, {"content", system}}};
    for (const QJsonValue& v : messages) {
        const QJsonObject m = v.toObject();
        const QString role = m.value("role").toString();
        if (role == QLatin1String("assistant")) {
            QJsonObject a{{"role", "assistant"}, {"content", m.value("content").toString()}};
            const QJsonArray calls = m.value("tool_calls").toArray();
            if (!calls.isEmpty()) {
                QJsonArray tc;
                for (const QJsonValue& c : calls) {
                    const QJsonObject co = c.toObject();
                    tc.append(QJsonObject{{"id", co.value("id")}, {"type", "function"},
                                          {"function", QJsonObject{{"name", co.value("name")},
                                                                   {"arguments", QString::fromUtf8(QJsonDocument(co.value("arguments").toObject()).toJson(QJsonDocument::Compact))}}}});
                }
                a["tool_calls"] = tc;
            }
            msgs.append(a);
        } else if (role == QLatin1String("tool")) {
            msgs.append(QJsonObject{{"role", "tool"}, {"tool_call_id", m.value("tool_call_id")}, {"content", m.value("content").toString()}});
            if (m.contains("image"))   // la API no admite imágenes en un resultado: va como mensaje aparte
                msgs.append(QJsonObject{{"role", "user"}, {"content", QJsonArray{
                    QJsonObject{{"type", "text"}, {"text", m.contains("imageCaption") ? m.value("imageCaption").toString() : QStringLiteral("Fotograma actual del visor (resultado de look_at_viewer).")}},
                    QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", "data:image/jpeg;base64," + m.value("image").toString()}}}}}}});
        } else if (m.contains("image")) {
            msgs.append(QJsonObject{{"role", "user"}, {"content", QJsonArray{
                QJsonObject{{"type", "text"}, {"text", m.value("content").toString()}},
                QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", "data:image/jpeg;base64," + m.value("image").toString()}}}}}}});
        } else {
            msgs.append(QJsonObject{{"role", "user"}, {"content", m.value("content").toString()}});
        }
    }
    QJsonArray tl;
    for (const QJsonValue& t : tools) {
        const QJsonObject to = t.toObject();
        tl.append(QJsonObject{{"type", "function"}, {"function", QJsonObject{{"name", to.value("name")}, {"description", to.value("description")},
                                                                              {"parameters", to.value("parameters")}}}});
    }
    QJsonObject body{{"model", cfg.model}, {"messages", msgs}};
    if (!tl.isEmpty()) { body["tools"] = tl; body["tool_choice"] = "auto"; }
    if (cfg.stream) body["stream"] = true;
    return body;
}

LlmReply LlmClient::parseOpenai(const QJsonObject& o) {
    LlmReply r;
    const QJsonObject msg = o.value("choices").toArray().at(0).toObject().value("message").toObject();
    if (msg.isEmpty()) { r.error = QObject::tr("Respuesta vacía del modelo."); return r; }
    r.ok = true;
    r.text = msg.value("content").toString();
    for (const QJsonValue& c : msg.value("tool_calls").toArray()) {
        const QJsonObject co = c.toObject(), fn = co.value("function").toObject();
        LlmToolCall tc;
        tc.id = co.value("id").toString();
        tc.name = fn.value("name").toString();
        const QJsonValue args = fn.value("arguments");
        tc.arguments = args.isObject() ? args.toObject()                      // Ollama a veces manda el objeto tal cual
                                       : QJsonDocument::fromJson(args.toString().toUtf8()).object();
        if (tc.id.isEmpty()) tc.id = QStringLiteral("call_%1").arg(r.toolCalls.size() + 1);
        r.toolCalls << tc;
    }
    r.usage = o.value("usage").toObject();
    return r;
}

// ── Anthropic Messages ──────────────────────────────────────────────
QJsonObject LlmClient::anthropicBody(const LlmConfig& cfg, const QString& system, const QJsonArray& messages, const QJsonArray& tools) const {
    // Claude exige alternar usuario/asistente: los resultados de herramientas
    // van en un mensaje de usuario, y mensajes seguidos del mismo papel se unen.
    QJsonArray out;
    auto push = [&](const QString& role, const QJsonArray& blocks) {
        if (!out.isEmpty() && out.last().toObject().value("role").toString() == role) {
            QJsonObject last = out.last().toObject();
            QJsonArray c = last.value("content").toArray();
            for (const QJsonValue& b : blocks) c.append(b);
            last["content"] = c;
            out.replace(out.size() - 1, last);
        } else out.append(QJsonObject{{"role", role}, {"content", blocks}});
    };
    for (const QJsonValue& v : messages) {
        const QJsonObject m = v.toObject();
        const QString role = m.value("role").toString();
        if (role == QLatin1String("assistant")) {
            QJsonArray blocks;
            if (!m.value("content").toString().isEmpty()) blocks.append(QJsonObject{{"type", "text"}, {"text", m.value("content").toString()}});
            for (const QJsonValue& c : m.value("tool_calls").toArray()) {
                const QJsonObject co = c.toObject();
                blocks.append(QJsonObject{{"type", "tool_use"}, {"id", co.value("id")}, {"name", co.value("name")}, {"input", co.value("arguments").toObject()}});
            }
            if (!blocks.isEmpty()) push("assistant", blocks);
        } else if (role == QLatin1String("tool")) {
            QJsonValue content = m.value("content").toString();
            if (m.contains("image"))
                content = QJsonArray{QJsonObject{{"type", "text"}, {"text", m.value("content").toString()}},
                                     QJsonObject{{"type", "image"}, {"source", QJsonObject{{"type", "base64"}, {"media_type", "image/jpeg"}, {"data", m.value("image")}}}}};
            push("user", QJsonArray{QJsonObject{{"type", "tool_result"}, {"tool_use_id", m.value("tool_call_id")}, {"content", content}}});
        } else {
            QJsonArray blocks;
            if (m.contains("image"))
                blocks.append(QJsonObject{{"type", "image"}, {"source", QJsonObject{{"type", "base64"}, {"media_type", "image/jpeg"}, {"data", m.value("image")}}}});
            blocks.append(QJsonObject{{"type", "text"}, {"text", m.value("content").toString()}});
            push("user", blocks);
        }
    }
    QJsonArray tl;
    for (const QJsonValue& t : tools) {
        const QJsonObject to = t.toObject();
        tl.append(QJsonObject{{"name", to.value("name")}, {"description", to.value("description")}, {"input_schema", to.value("parameters")}});
    }
    QJsonObject body{{"model", cfg.model}, {"max_tokens", 8192}, {"system", system}, {"messages", out}};
    if (!tl.isEmpty()) body["tools"] = tl;
    if (cfg.stream) body["stream"] = true;
    return body;
}

LlmReply LlmClient::parseAnthropic(const QJsonObject& o) {
    LlmReply r;
    const QJsonArray content = o.value("content").toArray();
    if (content.isEmpty() && o.value("stop_reason").toString().isEmpty()) { r.error = QObject::tr("Respuesta vacía del modelo."); return r; }
    r.ok = true;
    QStringList texts;
    for (const QJsonValue& b : content) {
        const QJsonObject bo = b.toObject();
        const QString type = bo.value("type").toString();
        if (type == QLatin1String("text")) texts << bo.value("text").toString();
        else if (type == QLatin1String("tool_use"))
            r.toolCalls << LlmToolCall{bo.value("id").toString(), bo.value("name").toString(), bo.value("input").toObject()};
    }
    r.text = texts.join(QStringLiteral("\n"));
    r.usage = o.value("usage").toObject();
    return r;
}

QString LlmClient::errorText(QNetworkReply* r, const QByteArray& body) {
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    QString msg = o.value("error").toObject().value("message").toString();
    if (msg.isEmpty()) msg = o.value("error").toString();
    if (msg.isEmpty()) msg = o.value("message").toString();
    const int http = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (msg.isEmpty()) msg = r->errorString();
    if (http == 401 || http == 403) return QObject::tr("La llave no es válida o no tiene permiso (%1): %2").arg(http).arg(msg);
    if (http == 404) return QObject::tr("No se encontró el modelo o la dirección (%1): %2").arg(http).arg(msg);
    if (http == 429) return QObject::tr("Límite de uso alcanzado (429): %1").arg(msg);
    return http ? QStringLiteral("HTTP %1: %2").arg(http).arg(msg) : msg;
}

void LlmClient::chat(const LlmConfig& cfg, const QString& system, const QJsonArray& messages, const QJsonArray& tools) {
    abort();
    const bool anthropic = cfg.api == QLatin1String("anthropic");
    const QJsonObject body = anthropic ? anthropicBody(cfg, system, messages, tools) : openaiBody(cfg, system, messages, tools);
    QNetworkReply* r = net_.post(request(cfg, anthropic ? QStringLiteral("/messages") : QStringLiteral("/chat/completions")),
                                 QJsonDocument(body).toJson(QJsonDocument::Compact));
    reply_ = r;
    st_ = Stream{};
    st_.anthropic = anthropic;
    if (cfg.stream)
        connect(r, &QNetworkReply::readyRead, this, [this, r] {
            if (reply_ != r || r->error() != QNetworkReply::NoError) return;
            const int http = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray chunk = r->readAll();
            st_.raw += chunk;
            if (http >= 200 && http < 300) feed(chunk);
        });
    connect(r, &QNetworkReply::finished, this, [this, r, anthropic] {
        r->deleteLater();
        if (reply_ == r) reply_ = nullptr;
        const QByteArray data = st_.raw + r->readAll();
        LlmReply out;
        if (r->error() == QNetworkReply::OperationCanceledError) { out.error = tr("Cancelado."); emit replied(out); return; }
        if (r->error() != QNetworkReply::NoError) { out.error = errorText(r, data); emit replied(out); return; }
        if (!st_.buf.isEmpty()) feed("\n");   // última línea sin salto
        if (st_.events) { emit replied(finishStream()); return; }
        // Sin eventos: el servidor ignoró stream y mandó la respuesta entera.
        QJsonParseError perr;
        const QJsonDocument doc = QJsonDocument::fromJson(data, &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
            // Un proxy, una página de error HTML con 200 o una respuesta
            // cortada: antes salía una respuesta VACÍA sin error (la IA
            // "no decía nada"). Ahora se dice qué pasó.
            out.error = tr("Respuesta no válida del servidor (%1).").arg(perr.errorString());
            AppLog::post(AppLog::Warning, QStringLiteral("IA"),
                         QStringLiteral("Respuesta no JSON: %1").arg(QString::fromUtf8(data.left(200))));
            emit replied(out);
            return;
        }
        out = anthropic ? parseAnthropic(doc.object()) : parseOpenai(doc.object());
        emit replied(out);
    });
}

// ── SSE: líneas «data: {...}» separadas por línea en blanco ─────────
void LlmClient::feed(const QByteArray& chunk) {
    st_.buf += chunk;
    int nl;
    bool grew = false;
    while ((nl = st_.buf.indexOf('\n')) >= 0) {
        QByteArray line = st_.buf.left(nl).trimmed();
        st_.buf.remove(0, nl + 1);
        if (!line.startsWith("data:")) continue;
        line = line.mid(5).trimmed();
        st_.events = true;
        if (line == "[DONE]") continue;
        const QString before = st_.text;
        QJsonParseError perr;
        const QJsonDocument ev = QJsonDocument::fromJson(line, &perr);
        if (perr.error != QJsonParseError::NoError || !ev.isObject()) {
            // Un evento SSE ilegible no se ignora en silencio: queda en el
            // registro (el resto del flujo sigue; un evento roto suele ser
            // un keep-alive o un comentario del servidor).
            AppLog::post(AppLog::Debug, QStringLiteral("IA"),
                         QStringLiteral("Evento SSE no JSON: %1").arg(QString::fromUtf8(line.left(120))));
            continue;
        }
        onEvent(ev.object());
        grew |= st_.text != before;
    }
    if (grew) emit partial(st_.text);
}

void LlmClient::onEvent(const QJsonObject& e) {
    if (st_.anthropic) {
        const QString type = e.value("type").toString();
        const int idx = e.value("index").toInt();
        if (type == QLatin1String("content_block_start")) {
            const QJsonObject b = e.value("content_block").toObject();
            if (b.value("type").toString() == QLatin1String("tool_use")) st_.calls[idx] = {b.value("id").toString(), b.value("name").toString(), {}, {}};
        } else if (type == QLatin1String("content_block_delta")) {
            const QJsonObject d = e.value("delta").toObject();
            if (d.value("type").toString() == QLatin1String("text_delta")) st_.text += d.value("text").toString();
            else if (d.value("type").toString() == QLatin1String("input_json_delta") && st_.calls.contains(idx)) st_.calls[idx].args += d.value("partial_json").toString();
        } else if (type == QLatin1String("message_start")) {
            st_.usage = e.value("message").toObject().value("usage").toObject();
        } else if (type == QLatin1String("message_delta")) {
            const QJsonObject u = e.value("usage").toObject();
            for (auto it = u.begin(); it != u.end(); ++it) st_.usage[it.key()] = it.value();
        } else if (type == QLatin1String("error")) {
            st_.error = e.value("error").toObject().value("message").toString();
        }
        return;
    }
    if (e.contains("error")) {
        const QJsonValue er = e.value("error");
        st_.error = er.isObject() ? er.toObject().value("message").toString() : er.toString();
        return;
    }
    if (e.contains("usage") && e.value("usage").isObject()) st_.usage = e.value("usage").toObject();
    const QJsonObject delta = e.value("choices").toArray().at(0).toObject().value("delta").toObject();
    st_.text += delta.value("content").toString();
    for (const QJsonValue& c : delta.value("tool_calls").toArray()) {
        const QJsonObject co = c.toObject(), fn = co.value("function").toObject();
        const int idx = co.contains("index") ? co.value("index").toInt() : st_.calls.size();
        Stream::Call& k = st_.calls[idx];
        if (!co.value("id").toString().isEmpty()) k.id = co.value("id").toString();
        if (!fn.value("name").toString().isEmpty()) k.name = fn.value("name").toString();
        const QJsonValue a = fn.value("arguments");
        if (a.isObject()) k.obj = a.toObject();             // Ollama: el objeto tal cual
        else k.args += a.toString();
    }
}

LlmReply LlmClient::finishStream() const {
    LlmReply r;
    if (!st_.error.isEmpty()) { r.error = st_.error; return r; }
    r.ok = true;
    r.text = st_.text;
    r.usage = st_.usage;
    for (auto it = st_.calls.begin(); it != st_.calls.end(); ++it) {
        LlmToolCall tc;
        tc.id = it->id.isEmpty() ? QStringLiteral("call_%1").arg(it.key() + 1) : it->id;
        tc.name = it->name;
        tc.arguments = !it->obj.isEmpty() ? it->obj : QJsonDocument::fromJson(it->args.toUtf8()).object();
        if (!tc.name.isEmpty()) r.toolCalls << tc;
    }
    return r;
}

void LlmClient::listModels(const LlmConfig& cfg, bool nativeTags) {
    // Ollama (local o nube) también lista por su API propia, /api/tags, si /v1/models no responde.
    LlmConfig c = cfg;
    if (nativeTags && c.baseUrl.endsWith(QLatin1String("/v1"))) c.baseUrl.chop(3);
    QNetworkReply* r = net_.get(request(c, nativeTags ? QStringLiteral("/api/tags") : QStringLiteral("/models")));
    const bool canRetry = !nativeTags && (cfg.baseUrl.contains(QLatin1String("ollama.com")) || cfg.baseUrl.contains(QLatin1String(":11434")));
    connect(r, &QNetworkReply::finished, this, [this, r, cfg, canRetry] {
        r->deleteLater();
        const QByteArray data = r->readAll();
        if (r->error() != QNetworkReply::NoError) {
            if (canRetry) { listModels(cfg, true); return; }
            emit modelsListed(false, {}, errorText(r, data)); return;
        }
        QStringList ids;
        const QJsonObject o = QJsonDocument::fromJson(data).object();
        for (const QJsonValue& v : o.value("data").toArray()) {
            QString id = v.toObject().value("id").toString();
            if (id.startsWith(QLatin1String("models/"))) id = id.mid(7);          // Gemini
            if (!id.isEmpty()) ids << id;
        }
        for (const QJsonValue& v : o.value("models").toArray()) {              // por si acaso (formato nativo)
            QString id = v.toObject().value("name").toString();
            if (id.startsWith(QLatin1String("models/"))) id = id.mid(7);
            if (!id.isEmpty() && !ids.contains(id)) ids << id;
        }
        if (ids.isEmpty() && canRetry) { listModels(cfg, true); return; }
        ids.sort(Qt::CaseInsensitive);
        emit modelsListed(true, ids, {});
    });
}

void LlmClient::abort() {
    if (reply_) { QNetworkReply* r = reply_; reply_ = nullptr; r->abort(); }
}

} // namespace dcore::studio
