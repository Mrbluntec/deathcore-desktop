// ESCRITORIO · Estudio: llaves de API guardadas por el sistema, nunca en el
// proyecto ni en texto plano: Llavero en macOS, Administrador de
// credenciales en Windows. (En otros sistemas, QSettings como último recurso.)
#pragma once
#include <QString>

namespace dcore::studio::secrets {

bool store(const QString& account, const QString& secret);   // sustituye si ya existe
QString load(const QString& account);                         // vacío si no hay
bool remove(const QString& account);

} // namespace dcore::studio::secrets
