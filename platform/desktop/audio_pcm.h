#pragma once
// ESCRITORIO · El audio de un archivo como PCM de 16 kHz mono.
//
// Es lo que espera un reconocedor de voz (Vosk ✓ y sus modelos ✓): el audio
// crudo, a 16 bits, MONO y a 16 kHz (la tasa de los modelos ✓). El
// decodificador del núcleo entrega el audio a la tasa nativa del archivo ✓
// (con sus canales ✓); aquí se mezcla a mono y se remuestrea a 16 kHz ✓.
//
// Vive en la plataforma (no en el núcleo ✓) porque usa FFmpeg ✓.
#include <cstdint>
#include <string>
#include <vector>

namespace dcore::desktop {

// El audio del archivo como PCM 16 bits mono a 16 kHz. Vacío si el archivo no
// abre, no tiene pista de audio o se falla la decodificación ✓ (el motivo en
// `error` ✓).
std::vector<int16_t> decodePcm16kMono(const std::string& path, std::string* error);

} // namespace dcore::desktop
