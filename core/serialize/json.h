#pragma once
#include <string>
#include <vector>
#include <utility>
#include <stdexcept>
#include <limits>

namespace dcore::json {

// DOM mínimo, suficiente para el schema de proyecto (sin unicode/escapes
// exóticos, sin comentarios). No pretende ser un parser JSON general.
struct Value {
    enum class Type { Null, Bool, Num, Str, Arr, Obj } type = Type::Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj;

    // ESCRITORIO: constructor declarado a mano (no "= default"). Con el
    // implícito, saber si Value es construible exige instanciar
    // pair<string, Value>, que a su vez pregunta si Value es construible: un
    // ciclo que libc++ (Android, macOS) tolera pero clang con libstdc++ y otros
    // compiladores rechazan. Los valores iniciales de arriba se siguen aplicando.
    Value() {}

    static Value makeNum(double v) { Value j; j.type = Type::Num; j.num = v; return j; }
    static Value makeStr(std::string v) { Value j; j.type = Type::Str; j.str = std::move(v); return j; }
    static Value makeArr() { Value j; j.type = Type::Arr; return j; }
    static Value makeObj() { Value j; j.type = Type::Obj; return j; }

    // Si la clave ya existe, se REEMPLAZA su valor (último gana, como en
    // serde_json y en la mayoría de parsers). Antes se acumulaban duplicados
    // y find() devolvía el primero, así que un archivo con {"k":1,"k":2} leía
    // 1 y perdía el 2 sin avisar.
    void set(std::string key, Value v) {
        for (auto& kv : obj) {
            if (kv.first == key) { kv.second = std::move(v); return; }
        }
        obj.emplace_back(std::move(key), std::move(v));
    }

    void push(Value v) { arr.push_back(std::move(v)); }

    // nullptr si no existe u objeto no es Obj
    const Value* find(const char* key) const {
        if (type != Type::Obj) return nullptr;
        for (auto& kv : obj) if (kv.first == key) return &kv.second;
        return nullptr;
    }
    // Un booleano también se lee como número (true = 1, false = 0): en
    // Lottie hay campos que valen 0 o 1 según el archivo.
    double asNum(double def = 0) const {
        if (type == Type::Num) return num;
        if (type == Type::Bool) return b ? 1.0 : 0.0;
        return def;
    }
    // Entero de un archivo que no es de fiar: fuera de rango se queda en el
    // límite del tipo (convertir un double así es comportamiento indefinido).
    template <class I>
    I asInt(I def = 0) const {
        if (type != Type::Num && type != Type::Bool) return def;
        const double v = asNum();
        if (!(v == v)) return def;
        if (v <= static_cast<double>(std::numeric_limits<I>::min())) return std::numeric_limits<I>::min();
        if (v >= static_cast<double>(std::numeric_limits<I>::max())) return std::numeric_limits<I>::max();
        return static_cast<I>(v);
    }
    const std::string& asStr() const { return str; }
};

// Lanza std::runtime_error en JSON malformado.
Value parse(const std::string& text);
std::string dump(const Value& v, bool pretty = true);

} // namespace dcore::json
