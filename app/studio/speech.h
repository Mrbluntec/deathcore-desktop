// ESCRITORIO · Estudio: escuchar el audio de un clip.
//
//   · detectSpeech(): dónde se habla y dónde hay silencio (energía por tramos
//     de 20 ms con umbral adaptativo al ruido de fondo). Rápido, sin modelos:
//     sirve para quitar silencios y hacer cortes al ritmo de la voz.
//   · transcribe(): qué se dice y cuándo, con whisper.cpp (whisper-cli) y un
//     modelo ggml en la carpeta de modelos. Corre fuera del hilo de la interfaz.
//
// Todos los tiempos son de la FUENTE, en µs. Quien llama los pasa a la línea
// de tiempo con el inicio, el punto de entrada y la velocidad del clip.
#pragma once
#include <QString>
#include <QStringList>
#include <cstdint>
#include <vector>

namespace dcore::studio {

struct SpeechRange { int64_t a = 0, b = 0; };                 // µs de la fuente
struct SpeechText { int64_t a = 0, b = 0; QString text; };    // µs de la fuente

// Tramos con voz entre inUs y outUs. minSilenceUs: silencios más cortos se
// consideran parte de la frase; padUs: margen que se deja antes y después.
std::vector<SpeechRange> detectSpeech(const QString& path, int64_t inUs, int64_t outUs,
                                      int64_t minSilenceUs = 350'000, int64_t padUs = 120'000, QString* error = nullptr);

// Carpeta de modelos de whisper (la misma para todos los perfiles).
QString whisperModelsDir();
// Programa y modelo disponibles (vacío si falta alguno; *why explica qué falta).
QString whisperProgram();
QString whisperModel();
bool whisperReady(QString* why = nullptr);

// Transcripción PALABRA a palabra (bloquea: llamar desde un hilo de trabajo).
// language: "es", "en"… o "auto".
std::vector<SpeechText> transcribe(const QString& path, int64_t inUs, int64_t outUs,
                                   const QString& language = QStringLiteral("auto"), QString* error = nullptr);

// Agrupa palabras en frases cortas: corta en puntuación, en pausas de más de
// maxGapUs y como mucho cada maxWords palabras. Son las unidades de corte.
std::vector<SpeechText> groupPhrases(const std::vector<SpeechText>& words, int64_t maxGapUs = 300'000, int maxWords = 9);

} // namespace dcore::studio
