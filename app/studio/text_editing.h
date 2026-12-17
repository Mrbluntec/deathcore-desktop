// ESCRITORIO · Estudio: ¿se está escribiendo en un campo de texto?
//
// Los atajos de la línea de tiempo (I, O, Ctrl+Shift+I…) NO deben dispararse
// mientras la persona escribe: con «Ctrl+Shift+I» el área de trabajo se
// limpiaba en silencio desde el Inspector o desde un renombrado en línea.
//
// La detección es la misma que usa el Main.qml (el objeto con el foco del
// teclado), pero en C++: así el estado es UNO solo y se puede probar.
#pragma once
#include <QObject>

namespace dcore::studio {

// ¿El objeto con el foco del teclado es un campo de texto? En QML son
// TextInput, TextEdit y TextField (en Qt: QQuickTextInput, QQuickTextEdit y
// QQuickTextField). Se mira la clase y sus clases base: un control de Qt Quick
// hereda del tipo de texto que usa por dentro.
bool isTextEditingClass(const char* className);

// Lo mismo, sobre un objeto con el foco.
bool isTextEditingObject(const QObject* obj);

} // namespace dcore::studio
