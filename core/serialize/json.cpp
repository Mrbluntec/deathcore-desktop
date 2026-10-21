#include "json.h"
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace dcore::json {

namespace {

// Parser recursivo-descendente sobre std::string. Sin streaming: los
// proyectos son KB-MB, no vale la pena la complejidad de un parser SAX.
class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    // Un documento JSON es exactamente un valor. parse() llama a este método
    // y luego exige que no quede texto: sin esa comprobación, un archivo
    // truncado al que se le añade basura ("{...} BASURA") o dos documentos
    // concatenados se cargaban como si fueran válidos y la cola se perdía.
    Value parseDocument() {
        Value v = parseValue();
        skipWs();
        if (pos_ < s_.size())
            throw std::runtime_error("json: contenido sobrante tras el documento");
        return v;
    }

    Value parseValue() {
        skipWs();
        if (pos_ >= s_.size()) throw std::runtime_error("json: fin inesperado");
        char c = s_[pos_];
        if (c == '{') return parseObj();
        if (c == '[') return parseArr();
        if (c == '"') return Value::makeStr(parseString());
        if (c == 't' || c == 'f') return parseBool();
        if (c == 'n') { expectLit("null"); return Value{}; }
        return parseNum();
    }

private:
    const std::string& s_;
    size_t pos_ = 0;
    size_t depth_ = 0;
    static constexpr size_t kMaxDepth = 512;

    // RAII: limita la profundidad de anidamiento para evitar stack overflow
    // con JSON malicioso ([[[[...]]]]). Lanza al exceder kMaxDepth.
    struct DepthGuard {
        size_t& d;
        explicit DepthGuard(size_t& depth) : d(depth) {
            if (++d > kMaxDepth) throw std::runtime_error("json: anidamiento excesivo");
        }
        ~DepthGuard() { --d; }
    };

    void skipWs() { while (pos_ < s_.size() && std::isspace((unsigned char)s_[pos_])) ++pos_; }

    char peek() { skipWs(); return pos_ < s_.size() ? s_[pos_] : '\0'; }

    void expect(char c) {
        skipWs();
        if (pos_ >= s_.size() || s_[pos_] != c)
            throw std::runtime_error(std::string("json: se esperaba '") + c + "'");
        ++pos_;
    }

    void expectLit(const char* lit) {
        size_t n = std::strlen(lit);
        if (s_.compare(pos_, n, lit) != 0) throw std::runtime_error("json: literal inválido");
        pos_ += n;
    }

    Value parseObj() {
        DepthGuard guard(depth_);
        Value v = Value::makeObj();
        expect('{');
        if (peek() == '}') { ++pos_; return v; }
        for (;;) {
            skipWs();
            std::string key = parseString();
            expect(':');
            v.set(std::move(key), parseValue());
            skipWs();
            if (peek() == ',') { ++pos_; continue; }
            expect('}');
            break;
        }
        return v;
    }

    Value parseArr() {
        DepthGuard guard(depth_);
        Value v = Value::makeArr();
        expect('[');
        if (peek() == ']') { ++pos_; return v; }
        for (;;) {
            v.push(parseValue());
            skipWs();
            if (peek() == ',') { ++pos_; continue; }
            expect(']');
            break;
        }
        return v;
    }

    // Lee 4 hex digits de un escape \uXXXX (pos_ ya apunta justo después de
    // la 'u'). Usado tanto para el code point directo como para el segundo
    // half de un par surrogate \uD800-\uDBFF \uDC00-\uDFFF.
    unsigned readHex4() {
        if (pos_ + 4 > s_.size()) throw std::runtime_error("json: \\u incompleto");
        unsigned cp = 0;
        for (int i = 0; i < 4; ++i) {
            char h = s_[pos_++];
            cp <<= 4;
            if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
            else throw std::runtime_error("json: dígito hex inválido en \\u");
        }
        return cp;
    }

    // Codifica un code point Unicode como UTF-8 y lo apila en out.
    static void appendUtf8(std::string& out, unsigned cp) {
        if (cp <= 0x7F) {
            out += (char)cp;
        } else if (cp <= 0x7FF) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        } else if (cp <= 0xFFFF) {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        } else {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }

    std::string parseString() {
        expect('"');
        std::string out;
        while (pos_ < s_.size() && s_[pos_] != '"') {
            char c = s_[pos_++];
            if (c == '\\' && pos_ < s_.size()) {
                char e = s_[pos_++];
                switch (e) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'u': {
                        unsigned cp = readHex4();
                        // Surrogate pair: high (D800-DBFF) seguido de low (DC00-DFFF).
                        if (cp >= 0xD800 && cp <= 0xDBFF &&
                            pos_ + 1 < s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            size_t save = pos_;
                            pos_ += 2;
                            unsigned low = readHex4();
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                            } else {
                                pos_ = save; // no era low surrogate: no consumir
                            }
                        }
                        // Surrogate solitario (D800-DFFF sin par): no es un code
                        // point válido; sustituir por U+FFFD en vez de emitir
                        // UTF-8 inválido.
                        if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
                        appendUtf8(out, cp);
                        break;
                    }
                    default: out += e; break;
                }
            } else out += c;
        }
        expect('"');
        return out;
    }

    Value parseBool() {
        Value v; v.type = Value::Type::Bool;
        if (s_.compare(pos_, 4, "true") == 0) { v.b = true; pos_ += 4; }
        else { expectLit("false"); v.b = false; }
        return v;
    }

    // Gramática JSON estricta: -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
    // Rechaza NaN/Inf/overflow y tokens malformados (1.2.3, 1e, +1, 01, …).
    // strtod por sí solo acepta "nan"/"inf"/"1e999"/hex, que luego se castean
    // a enteros en project_io.cpp con UB — por eso validamos aquí.
    Value parseNum() {
        size_t start = pos_;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        // parte entera
        if (pos_ >= s_.size()) throw std::runtime_error("json: número inválido");
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && std::isdigit((unsigned char)s_[pos_])) ++pos_;
        } else {
            throw std::runtime_error("json: número inválido");
        }
        // fracción
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || !std::isdigit((unsigned char)s_[pos_]))
                throw std::runtime_error("json: número inválido");
            while (pos_ < s_.size() && std::isdigit((unsigned char)s_[pos_])) ++pos_;
        }
        // exponente
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !std::isdigit((unsigned char)s_[pos_]))
                throw std::runtime_error("json: número inválido");
            while (pos_ < s_.size() && std::isdigit((unsigned char)s_[pos_])) ++pos_;
        }
        std::string token = s_.substr(start, pos_ - start);
        char* end = nullptr;
        double v = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size()) throw std::runtime_error("json: número inválido");
        if (!std::isfinite(v)) throw std::runtime_error("json: número fuera de rango");
        return Value::makeNum(v);
    }
};

void escapeInto(std::ostream& os, const std::string& s) {
    os << '"';
    for (char c : s) {
        switch (c) {
            case '"': os << "\\\""; break;
            case '\\': os << "\\\\"; break;
            case '\n': os << "\\n"; break;
            case '\t': os << "\\t"; break;
            // FIX (auditoría 2026-09-06): RFC 8259 prohíbe U+0000..U+001F
            // crudo. Un subtítulo pegado desde Windows trae \r y corrompía
            // el round-trip del .dcproj con herramientas externas.
            default: {
                unsigned char u = (unsigned char)c;
                if (u < 0x20) {
                    static const char* kHex = "0123456789abcdef";
                    os << "\\u00" << kHex[(u >> 4) & 0xF] << kHex[u & 0xF];
                } else {
                    os << c;
                }
                break;
            }
        }
    }
    os << '"';
}

void dumpInto(std::ostream& os, const Value& v, int indent, bool pretty) {
    auto pad = [&](int n) { if (pretty) for (int i = 0; i < n; ++i) os << "  "; };
    switch (v.type) {
        case Value::Type::Null: os << "null"; break;
        case Value::Type::Bool: os << (v.b ? "true" : "false"); break;
        case Value::Type::Num: {
            // Defensivo: un Value con NaN/Inf (p.ej. centinela programático) no
            // debe castearse a entero (UB). Serializar como null.
            if (!std::isfinite(v.num)) { os << "null"; break; }
            // enteros sin ".0" para legibilidad (timestamps, ids).
            // El rango se comprueba ANTES del cast: convertir un double
            // mayor que LLONG_MAX a long long es comportamiento indefinido
            // (UB) y en x86-64 daba INT64_MIN. Un 1e300 se habría escrito
            // como -9223372036854775808.
            constexpr double kMinInt = -9223372036854775808.0; // -2^63
            constexpr double kMaxInt = 9223372036854775807.0;  //  2^63-1
            if (v.num >= kMinInt && v.num <= kMaxInt &&
                v.num == static_cast<double>(static_cast<long long>(v.num))) {
                os << static_cast<long long>(v.num);
            } else {
                os << v.num;
            }
            break;
        }
        case Value::Type::Str: escapeInto(os, v.str); break;
        case Value::Type::Arr: {
            if (v.arr.empty()) { os << "[]"; break; }
            os << "[" << (pretty ? "\n" : "");
            for (size_t i = 0; i < v.arr.size(); ++i) {
                pad(indent + 1);
                dumpInto(os, v.arr[i], indent + 1, pretty);
                if (i + 1 < v.arr.size()) os << ",";
                os << (pretty ? "\n" : "");
            }
            pad(indent); os << "]";
            break;
        }
        case Value::Type::Obj: {
            if (v.obj.empty()) { os << "{}"; break; }
            os << "{" << (pretty ? "\n" : "");
            for (size_t i = 0; i < v.obj.size(); ++i) {
                pad(indent + 1);
                escapeInto(os, v.obj[i].first);
                os << ":" << (pretty ? " " : "");
                dumpInto(os, v.obj[i].second, indent + 1, pretty);
                if (i + 1 < v.obj.size()) os << ",";
                os << (pretty ? "\n" : "");
            }
            pad(indent); os << "}";
            break;
        }
    }
}

} // namespace

Value parse(const std::string& text) { return Parser(text).parseDocument(); }

std::string dump(const Value& v, bool pretty) {
    std::ostringstream os;
    dumpInto(os, v, 0, pretty);
    return os.str();
}

} // namespace dcore::json
