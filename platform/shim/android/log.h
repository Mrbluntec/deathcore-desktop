// ESCRITORIO: sustituto de <android/log.h>. Los archivos copiados de
// DeathcoreAndroid siguen diciendo #include <android/log.h> y usando
// __android_log_print; aquí eso escribe en stderr. Así el código del motor
// no cambia y se puede seguir comparando con la versión de Android.
#pragma once
#include <cstdarg>
#include <cstdio>

enum {
    ANDROID_LOG_VERBOSE = 2, ANDROID_LOG_DEBUG, ANDROID_LOG_INFO,
    ANDROID_LOG_WARN, ANDROID_LOG_ERROR, ANDROID_LOG_FATAL
};

// Gancho opcional: la interfaz de escritorio lo usa para llevar los mensajes
// del motor a su ventana Log. Sin gancho, solo stderr (como siempre).
using DcoreLogHook = void (*)(int prio, const char* tag, const char* msg);
inline DcoreLogHook& dcoreLogHook() { static DcoreLogHook hook = nullptr; return hook; }

inline int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    static const char* const kLevel[] = {"?", "?", "V", "D", "I", "W", "E", "F"};
    char msg[2048];
    va_list ap; va_start(ap, fmt);
    const int n = std::vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    std::fprintf(stderr, "[%s/%s] %s\n", kLevel[(prio >= 0 && prio <= 7) ? prio : 0], tag ? tag : "", msg);
    if (DcoreLogHook hook = dcoreLogHook()) hook(prio, tag ? tag : "", msg);
    return n;
}
