#pragma once
#include <atomic>
#include <string>

namespace dcore::desktop {

// Genera el proxy de un video: una copia ligera a 1/4 de línea, en H.264 del
// sistema (macOS: VideoToolbox; Windows: Media Foundation; otros: mpeg4 del
// propio FFmpeg) o en el contenedor que admita ese codificador.
//
// Reglas (por qué importan):
//  · Se decodifica con el MISMO lector que usa el visor (con hardware si se
//    puede) y se escala YUV→YUV: sin conversión de color ni ida y vuelta a
//    la CPU en RGBA.
//  · Se conservan la cadencia exacta (30000/1001 y compañía), el giro (la
//    matriz de visualización del original, copiada tal cual) y la
//    colorimetría: el proxy se lee EXACTAMENTE igual que el original.
//  · El proxy NO lleva audio: la mezcla del proyecto lee siempre el original.
//  · La escritura es ATÓMICA (temporal + renombrado): un proxy a medias nunca
//    se ve como completo.
//
// `cancel` se consulta entre fotogramas: si se pone a true, se aborta y no
// queda archivo. Devuelve false con el motivo en `error`.
bool generateVideoProxy(const std::string& originalPath, const std::string& targetPath,
                        const std::atomic<bool>* cancel, std::string* error);

} // namespace dcore::desktop
