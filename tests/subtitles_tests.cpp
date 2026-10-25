// Subtítulos: el analizador de SRT/WebVTT y el escritor de SRT.
//
// Es el formato de intercambio con reproductores y editores; un fallo aquí no
// rompe el proyecto, pero entrega subtítulos corridos o vacíos sin avisar.
#include "core/interchange/subtitles.h"
#include <iostream>
#include <string>
#include <vector>

using namespace dcore;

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

void parseOk(const std::string& text, std::vector<SubtitleCue>* cues) {
    std::string error;
    if (!parseSubtitles(text, cues, &error)) {
        ++g_checks;
        ++g_fail;
        std::cerr << "[FALLO] no se pudo analizar: " << error << "\n";
    }
}

void parseFails(const std::string& text, const std::string& what) {
    std::vector<SubtitleCue> cues;
    std::string error;
    check(!parseSubtitles(text, &cues, &error), what + " (debería fallar)");
    check(!error.empty(), what + " (sin mensaje de error)");
}

} // namespace

int main() {
    // ── SRT básico ─────────────────────────────────────────────────────
    {
        std::vector<SubtitleCue> cues;
        parseOk("1\n00:00:01,000 --> 00:00:02,500\nHola\n\n"
                "2\n00:00:03,000 --> 00:00:04,000\nMundo\n", &cues);
        eq(cues.size(), size_t(2), "SRT: dos subtítulos");
        if (cues.size() == 2) {
            eq(cues[0].startUs, TimeUs(1'000'000), "SRT: inicio");
            eq(cues[0].endUs, TimeUs(2'500'000), "SRT: fin");
            eq(cues[0].text, std::string("Hola"), "SRT: texto");
            eq(cues[1].startUs, TimeUs(3'000'000), "SRT: segundo inicio");
        }
    }
    // ── BOM, CRLF y horas ──────────────────────────────────────────────
    {
        std::vector<SubtitleCue> cues;
        parseOk("\xEF\xBB\xBF" "1\r\n01:02:03,004 --> 01:02:04,005\r\nA\r\nB\r\n\r\n", &cues);
        eq(cues.size(), size_t(1), "BOM+CRLF: un subtítulo");
        if (cues.size() == 1) {
            const int64_t sec = int64_t(1 * 3600 + 2 * 60 + 3);
            eq(cues[0].startUs, TimeUs(sec * 1'000'000 + 4'000), "BOM+CRLF: inicio");
            eq(cues[0].text, std::string("A\nB"), "BOM+CRLF: dos líneas");
        }
    }
    // ── milisegundos con punto y sin índice ──────────────────────────
    {
        std::vector<SubtitleCue> cues;
        parseOk("00:00:00.250 --> 00:00:01.750\nUna línea\n\n", &cues);
        eq(cues.size(), size_t(1), "punto: un subtítulo");
        if (cues.size() == 1) {
            eq(cues[0].startUs, TimeUs(250'000), "punto: inicio");
            eq(cues[0].endUs, TimeUs(1'750'000), "punto: fin");
        }
    }
    // ── WebVTT: cabecera, NOTE, etiquetas y entidades ─────────────────
    {
        std::vector<SubtitleCue> cues;
        parseOk("WEBVTT\nKind: captions\nLanguage: es\n\n"
                "NOTE esto es un comentario\n\n"
                "00:01.000 --> 00:02.000 align:start\n<i>Hola</i> &amp; <b>adiós</b>\n\n"
                "STYLE\n::cue { color: red }\n\n", &cues);
        eq(cues.size(), size_t(1), "VTT: solo el subtítulo real");
        if (cues.size() == 1) {
            eq(cues[0].startUs, TimeUs(1'000'000), "VTT: mm:ss con punto");
            eq(cues[0].text, std::string("Hola & adiós"), "VTT: etiquetas y entidades fuera");
        }
    }
    // ── duración cero y espacios sobrantes ────────────────────────────
    {
        std::vector<SubtitleCue> cues;
        parseOk("1\n00:00:05,000 --> 00:00:05,000\n   \n\n"
                "2\n00:00:06,000 --> 00:00:07,000\nTexto   \n\n", &cues);
        eq(cues.size(), size_t(1), "duración cero: el bloque vacío se descarta");
        if (cues.size() == 1) eq(cues[0].text, std::string("Texto   "), "texto: se conserva tal cual");
    }
    // ── errores ────────────────────────────────────────────────────────
    parseFails("", "archivo vacío");
    parseFails("1\n00:00:01,000 --> 00:00:02,000\n\n\n", "solo bloques vacíos");
    parseFails("1\n00:00:01,000 --> 00:00:00,500\nAl revés\n", "fin antes que inicio");
    parseFails("1\nno es una hora --> 00:00:02,000\nTexto\n", "tiempo ilegible");
    parseFails("1\n00:00:01,000 00:00:02,000\nTexto\n", "sin flecha");
    {
        std::vector<SubtitleCue> cues;
        std::string error;
        parseSubtitles("basura", &cues, &error);
        check(!error.empty() && error != "El archivo no tiene ningún subtítulo.", "mensaje concreto para un bloque roto");
    }

    // ── escritura SRT ──────────────────────────────────────────────────
    {
        std::vector<SubtitleCue> cues{{0, 1'250'000, "Hola"}, {3'000'000, 4'000'000, "Dos\nlíneas"}};
        const std::string srt = writeSrt(cues);
        check(srt.rfind("1\r\n00:00:00,000 --> 00:00:01,250\r\nHola\r\n\r\n", 0) == 0, "escritura: primer bloque");
        check(srt.find("2\r\n00:00:03,000 --> 00:00:04,000\r\nDos\nlíneas\r\n\r\n") != std::string::npos,
              "escritura: segundo bloque");
        std::vector<SubtitleCue> back;
        parseOk(srt, &back);
        eq(back.size(), size_t(2), "ida y vuelta: dos subtítulos");
        if (back.size() == 2) {
            eq(back[0].startUs, TimeUs(0), "ida y vuelta: inicio 0");
            eq(back[1].text, std::string("Dos\nlíneas"), "ida y vuelta: texto");
        }
    }
    // ── escritura: líneas vacías internas y fin inválido ──────────────
    {
        std::vector<SubtitleCue> cues{{-5, -5, "A\n\nB"}};
        const std::string srt = writeSrt(cues);
        std::vector<SubtitleCue> back;
        parseOk(srt, &back);
        eq(back.size(), size_t(1), "escritura: un bloque");
        if (back.size() == 1) {
            eq(back[0].startUs, TimeUs(0), "escritura: tiempo negativo a 0");
            check(back[0].endUs > back[0].startUs, "escritura: fin > inicio");
            eq(back[0].text, std::string("A\nB"), "escritura: línea vacía interna fuera");
        }
    }

    std::cout << (g_fail == 0 ? "OK" : "FALLOS") << ": " << g_checks << " comprobaciones, "
              << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
