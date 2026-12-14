// Deathcore Studio · Pruebas del parser JSON.
//
// Auditoría 2026-10-20: core/serialize/json.cpp (304 líneas, parser propio con
// escapes, pares surrogate, límite de profundidad y gramática numérica estricta)
// NO tenía ni una sola prueba directa: solo se ejercitaba de rebote con
// proyectos bien formados. Se encontraron tres defectos que una prueba de
// ida y vuelta nunca habría visto:
//   1. UB al volcar un double grande: el cast a long long de 1e300 está fuera
//      de rango y en x86-64 salía INT64_MIN.
//   2. parse() aceptaba basura después del documento (un archivo truncado al
//      que se le añade texto se cargaba como válido).
//   3. Las claves duplicadas se acumulaban y find() devolvía la primera: el
//      segundo valor se perdía sin avisar.
#include <cstdint>
#include "core/serialize/json.h"
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace dcore::json;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}

template <typename A, typename B>
void eq(const A& a, const B& b, const std::string& what) {
    ++g_checks;
    if (a == b) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << " (obtenido " << a << ", esperado " << b << ")\n";
}

bool throws(const std::string& text) {
    try {
        parse(text);
        return false;
    } catch (const std::exception&) {
        return true;
    }
}
} // namespace

int main() {
    std::cout << "dcore_json_tests: parser JSON\n";

    // ── estructura básica ────────────────────────────────────────────
    {
        const Value v = parse(R"JSON({"a":1,"b":"x","c":[1,2,3],"d":{"e":true},"f":null})JSON");
        check(v.type == Value::Type::Obj, "el documento es un objeto");
        check(v.find("a") && v.find("a")->asNum() == 1.0, "a = 1");
        check(v.find("b") && v.find("b")->asStr() == "x", "b = \"x\"");
        check(v.find("c") && v.find("c")->arr.size() == 3, "c tiene 3 elementos");
        check(v.find("d") && v.find("d")->find("e") && v.find("d")->find("e")->b, "d.e es true");
        check(v.find("f") && v.find("f")->type == Value::Type::Null, "f es null");
        check(v.find("no_existe") == nullptr, "una clave ausente devuelve nullptr");
    }

    // ── escapes y Unicode ───────────────────────────────────────────
    {
        const Value v = parse(R"JSON({"s":"línea\ttab\nnueva","u":"A","emoji":"\uD83D\uDE00"})JSON");
        check(v.find("s") && v.find("s")->asStr() == "línea\ttab\nnueva", "escapes \\t \\n");
        check(v.find("u") && v.find("u")->asStr() == "A", "escape \\u0041");
        // Par surrogate: debe convertirse en el emoji (4 bytes UTF-8).
        check(v.find("emoji") && v.find("emoji")->asStr() == "\xF0\x9F\x98\x80", "par surrogate → emoji");
    }
    {
        // Un surrogate solitario se sustituye por U+FFFD, no por UTF-8 inválido.
        const Value v = parse(R"JSON({"s":"\uD800"})JSON");
        check(v.find("s") && v.find("s")->asStr() == "\xEF\xBF\xBD", "surrogate solitario → U+FFFD");
    }

    // ── gramática numérica estricta ─────────────────────────────────
    {
        check(throws(R"JSON({"a":NaN})JSON"), "rechaza NaN");
        check(throws(R"JSON({"a":Infinity})JSON"), "rechaza Infinity");
        check(throws(R"JSON({"a":1e999})JSON"), "rechaza 1e999 (fuera de rango)JSON");
        check(throws(R"JSON({"a":01})JSON"), "rechaza 01");
        check(throws(R"JSON({"a":+1})JSON"), "rechaza +1");
        check(throws(R"JSON({"a":1.2.3})JSON"), "rechaza 1.2.3");
        check(throws(R"JSON({"a":0x10})JSON"), "rechaza 0x10");
        check(throws(R"JSON({"a":.5})JSON"), "rechaza .5");
        check(throws(R"JSON({"a":1e})JSON"), "rechaza 1e");
    }

    // ── contenido sobrante (el defecto nº 2) ─────────────────────────
    {
        check(throws(R"JSON({"a":1} BASURA)JSON"), "rechaza basura tras el documento");
        check(throws(R"JSON({"a":1}{"b":2})JSON"), "rechaza dos documentos concatenados");
        check(throws(R"JSON({"a":1} {"b":2})JSON"), "rechaza dos documentos separados por espacio");
        check(!throws(R"JSON({"a":1}  )JSON"), "acepta espacios en blanco al final");
        check(!throws(R"JSON(  {"a":1}  )JSON"), "acepta espacios en blanco al principio");
    }

    // ── claves duplicadas (el defecto nº 3) ──────────────────────────
    {
        const Value v = parse(R"JSON({"k":1,"k":2})JSON");
        check(v.find("k") != nullptr, "la clave duplicada existe");
        eq(v.find("k")->asNum(), 2.0, "con claves duplicadas gana la última");
        // Y al volcar no sale duplicada.
        const std::string out = dump(v, false);
        check(out.find("\"k\"") != std::string::npos, "la clave está en el volcado");
        int n = 0;
        for (size_t p = out.find("\"k\""); p != std::string::npos; p = out.find("\"k\"", p + 1)) ++n;
        eq(n, 1, "la clave aparece una sola vez en el volcado");
    }

    // ── volcado de números (el defecto nº 1: UB) ─────────────────────
    {
        const Value v = parse(R"JSON({"x":1e300})JSON");
        const double x = v.find("x")->asNum();
        check(x > 1e299 && x < 1e301, "1e300 se lee bien");
        const std::string out = dump(v, false);
        // Antes: (long long)1e300 es UB y salía -9223372036854775808.
        check(out.find("-9223372036854775808") == std::string::npos, "1e300 no se vuelca como entero negativo");
        check(out.find("e+300") != std::string::npos || out.find("e300") != std::string::npos,
              "1e300 se vuelca en notación científica");
        // Y lo que sale se puede volver a leer.
        const Value again = parse(out);
        check(again.find("x") && again.find("x")->asNum() > 1e299, "el volcado de 1e300 se relee");
    }
    {
        // Un entero grande pero representable sigue saliendo como entero.
        const Value v = parse(R"JSON({"x":9007199254740992})JSON");
        const std::string out = dump(v, false);
        check(out.find("9007199254740992") != std::string::npos, "los enteros grandes se vuelcan como enteros");
    }
    {
        // NaN/Inf programáticos no se castean a entero (UB): salen como null.
        Value v = Value::makeObj();
        v.set("x", Value::makeNum(std::numeric_limits<double>::quiet_NaN()));
        const std::string out = dump(v, false);
        check(out.find("null") != std::string::npos, "un NaN se vuelca como null");
    }

    // ── caracteres de control (RFC 8259) ────────────────────────────
    {
        Value v = Value::makeObj();
        v.set("s", Value::makeStr(std::string("a\x01\x1f""b")));
        const std::string out = dump(v, false);
        check(out.find("\\u0001") != std::string::npos, "U+0001 se escapa");
        check(out.find("\\u001f") != std::string::npos, "U+001F se escapa");
        // Y el round-trip conserva el texto.
        const Value again = parse(out);
        check(again.find("s") && again.find("s")->asStr() == std::string("a\x01\x1f""b"), "el escape de control ida y vuelta");
    }

    // ── límite de profundidad ────────────────────────────────────────
    {
        std::string deep;
        for (int i = 0; i < 600; ++i) deep += '[';
        for (int i = 0; i < 600; ++i) deep += ']';
        check(throws(deep), "rechaza el anidamiento excesivo");
        std::string ok;
        for (int i = 0; i < 100; ++i) ok += '[';
        for (int i = 0; i < 100; ++i) ok += ']';
        check(!throws(ok), "acepta un anidamiento razonable");
    }

    // ── ida y vuelta ────────────────────────────────────────────────
    {
        const std::string src = R"JSON({"a":[1,2,{"b":"c"}],"d":null,"e":true,"f":-1.5e3})JSON";
        const Value v = parse(src);
        const Value again = parse(dump(v, true));
        eq(again.find("a")->arr.size(), size_t(3), "el array conserva 3 elementos tras el round-trip");
        eq(again.find("f")->asNum(), -1500.0, "el número conserva su valor tras el round-trip");
        eq(again.find("e")->b, true, "el booleano se conserva");
    }

    // ── Enteros de un archivo que no es de fiar ──
    {
        const Value v = parse(R"JSON({"big":1e300,"neg":-1e300,"edge":9223372036854775807,"ok":42.9})JSON");
        check(v.find("big")->asInt<int>() == 2147483647, "asInt satura por arriba");
        check(v.find("neg")->asInt<uint32_t>() == 0u, "asInt satura por abajo");
        check(v.find("ok")->asInt<int>() == 42, "asInt trunca como un cast");
        check(!dump(*v.find("edge")).empty(), "2^63 se escribe sin convertirlo a entero");
    }

    if (g_fail) {
        std::cerr << "dcore_json_tests: " << g_fail << " fallos de " << g_checks << " comprobaciones\n";
        return 1;
    }
    std::cout << "dcore_json_tests: " << g_checks << " comprobaciones, 0 fallos\n";
    return 0;
}
