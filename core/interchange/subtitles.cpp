#include "subtitles.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace dcore {

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> lines;
    size_t from = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '\n') {
            lines.push_back(s.substr(from, i - from));
            from = i + 1;
        }
    }
    return lines;
}

// Un tiempo de subtítulo: [hh:]mm:ss[,.]mmm. Devuelve false si no encaja.
bool parseTime(const std::string& raw, TimeUs* out) {
    const std::string s = trim(raw);
    if (s.empty()) return false;
    std::vector<int> parts;
    size_t i = 0;
    for (;;) {
        if (i >= s.size() || !std::isdigit(static_cast<unsigned char>(s[i]))) return false;
        int v = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            v = v * 10 + (s[i] - '0');
            ++i;
            if (v > 100000) return false;
        }
        parts.push_back(v);
        if (i < s.size() && s[i] == ':') { ++i; continue; }
        break;
    }
    if (parts.size() < 1 || parts.size() > 3) return false;
    int ms = 0;
    if (i < s.size() && (s[i] == ',' || s[i] == '.')) {
        ++i;
        int digits = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && digits < 3) {
            ms = ms * 10 + (s[i] - '0');
            ++i;
            ++digits;
        }
        while (digits < 3) { ms *= 10; ++digits; }
        // Dígitos de sobra (raro): se ignoran.
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    }
    if (!trim(s.substr(i)).empty()) return false;
    int h = 0, m = 0, sec = 0;
    if (parts.size() == 3) { h = parts[0]; m = parts[1]; sec = parts[2]; }
    else if (parts.size() == 2) { m = parts[0]; sec = parts[1]; }
    else { sec = parts[0]; }
    *out = (TimeUs(h) * 3600 + TimeUs(m) * 60 + sec) * 1'000'000 + TimeUs(ms) * 1000;
    return true;
}

// WebVTT admite etiquetas de presentación (<i>, <b>, <c.clase>, <00:01.000>)
// y entidades. En un clip de texto sobrarían: se quitan.
std::string plainText(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '<') {
            const size_t close = s.find('>', i + 1);
            if (close != std::string::npos) { i = close + 1; continue; }
        }
        if (s[i] == '&') {
            struct Ent { const char* name; const char* value; };
            static const Ent ents[] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"},
                                       {"&quot;", "\""}, {"&#39;", "'"}, {"&nbsp;", " "}};
            bool done = false;
            for (const Ent& e : ents) {
                const size_t len = std::char_traits<char>::length(e.name);
                if (s.compare(i, len, e.name) == 0) { out += e.value; i += len; done = true; break; }
            }
            if (done) continue;
        }
        out += s[i++];
    }
    return out;
}

std::string formatTime(TimeUs us) {
    if (us < 0) us = 0;
    const TimeUs totalMs = us / 1000;
    const int ms = int(totalMs % 1000);
    const int64_t totalSec = totalMs / 1000;
    const int sec = int(totalSec % 60);
    const int min = int((totalSec / 60) % 60);
    const int hour = int(totalSec / 3600);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d,%03d", hour, min, sec, ms);
    return buf;
}

} // namespace

bool parseSubtitles(const std::string& utf8, std::vector<SubtitleCue>* out, std::string* error) {
    if (out) out->clear();
    auto fail = [error](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    std::string text = utf8;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);   // BOM de UTF-8 (lo pone el Bloc de notas)
    // CRLF y CR suelto → LF.
    std::string norm;
    norm.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            norm += '\n';
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
        } else {
            norm += text[i];
        }
    }
    const std::vector<std::string> lines = splitLines(norm);
    bool vtt = false;
    for (const std::string& l : lines)
        if (!trim(l).empty()) { vtt = trim(l).rfind("WEBVTT", 0) == 0; break; }

    std::vector<SubtitleCue> cues;
    size_t i = 0;
    if (vtt) {
        // Cabecera WEBVTT y sus metadatos hasta la primera línea en blanco.
        while (i < lines.size() && !trim(lines[i]).empty()) ++i;
    }
    while (i < lines.size()) {
        while (i < lines.size() && trim(lines[i]).empty()) ++i;
        if (i >= lines.size()) break;
        // Bloque hasta la línea en blanco.
        std::vector<std::string> block;
        while (i < lines.size() && !trim(lines[i]).empty()) block.push_back(lines[i++]);
        if (block.empty()) continue;
        const std::string first = trim(block[0]);
        if (first.rfind("NOTE", 0) == 0 || first.rfind("STYLE", 0) == 0 || first.rfind("REGION", 0) == 0)
            continue;
        // La línea de tiempos es la que lleva "-->"; antes puede ir el número.
        size_t timeLine = block.size();
        for (size_t k = 0; k < block.size(); ++k)
            if (block[k].find("-->") != std::string::npos) { timeLine = k; break; }
        if (timeLine == block.size()) {
            if (vtt) continue;   // bloques raros de WebVTT: se ignoran
            return fail("Hay un bloque sin la línea de tiempos «00:00:00,000 --> …».");
        }
        std::string span = block[timeLine];
        const size_t arrow = span.find("-->");
        const std::string fromText = span.substr(0, arrow);
        std::string toText = trim(span.substr(arrow + 3));
        // WebVTT puede añadir ajustes tras el tiempo final (align:start…).
        toText = toText.substr(0, toText.find_first_of(" \t"));
        TimeUs start = 0, end = 0;
        if (!parseTime(fromText, &start) || !parseTime(toText, &end))
            return fail("No se pudo leer un tiempo de subtítulo: «" + trim(span) + "».");
        if (end <= start) {
            if (end < start) return fail("Un subtítulo termina antes de empezar: «" + trim(span) + "».");
            end = start + 500'000;   // duración cero: medio segundo para que se vea
        }
        std::string content;
        for (size_t k = timeLine + 1; k < block.size(); ++k) {
            if (!content.empty()) content += '\n';
            content += plainText(block[k]);
        }
        if (!trim(content).empty()) cues.push_back({start, end, content});
    }
    if (cues.empty()) return fail("El archivo no tiene ningún subtítulo.");
    if (out) *out = std::move(cues);
    if (error) error->clear();
    return true;
}

std::string writeSrt(const std::vector<SubtitleCue>& cues) {
    std::string out;
    int n = 0;
    for (const SubtitleCue& c : cues) {
        const TimeUs start = std::max<TimeUs>(0, c.startUs);
        const TimeUs end = std::max(start + 1000, c.endUs);
        out += std::to_string(++n);
        out += "\r\n";
        out += formatTime(start);
        out += " --> ";
        out += formatTime(end);
        out += "\r\n";
        std::string text = c.text;
        // Un SRT no puede tener una línea en blanco dentro de un subtítulo:
        // separaría bloques. Las líneas vacías internas se quitan.
        std::string cleaned;
        for (const std::string& line : splitLines(text)) {
            if (trim(line).empty()) continue;
            if (!cleaned.empty()) cleaned += '\n';
            cleaned += line;
        }
        out += cleaned.empty() ? std::string(" ") : cleaned;
        out += "\r\n\r\n";
    }
    return out;
}

} // namespace dcore
