#pragma once
// Subtítulos: leer y escribir el formato SRT (SubRip) y leer WebVTT.
//
// No es un formato del proyecto: es el que usan los reproductores, YouTube y
// los editores para intercambiar subtítulos. El editor los convierte en clips
// de texto (así se corrigen y se estilan como cualquier título) y los puede
// volver a escribir para entregarlos junto al video.
//
// El analizador es del núcleo: solo texto UTF-8, sin Qt ni plataforma, para
// poder probarlo con casos raros (BOM, CRLF, milisegundos con punto, bloques
// NOTE/STYLE de WebVTT, tiempos desordenados…).
#include "../time/time.h"
#include <string>
#include <vector>

namespace dcore {

struct SubtitleCue {
    TimeUs startUs = 0;
    TimeUs endUs = 0;
    std::string text;   // UTF-8, sin etiquetas HTML de presentación
};

// Acepta SRT y WebVTT. Devuelve false y explica el problema en `error` si el
// archivo no tiene ni un subtítulo válido. Los subtítulos se devuelven en el
// orden del archivo (el editor los ordena al crear los clips).
bool parseSubtitles(const std::string& utf8, std::vector<SubtitleCue>* out, std::string* error);

// SRT con numeración desde 1 y saltos de línea CRLF (lo que espera la mayoría
// de reproductores). Los subtítulos deben venir ordenados y sin solaparse;
// los tiempos se recortan a 0.
std::string writeSrt(const std::vector<SubtitleCue>& cues);

} // namespace dcore
