// ESCRITORIO · Estudio: la detección del campo de texto con el foco.
#include "text_editing.h"
#include <QByteArray>
#include <QMetaObject>

namespace dcore::studio {

bool isTextEditingClass(const char* className) {
    if (!className) return false;
    const QByteArray n(className);
    return n.contains("TextInput") || n.contains("TextEdit") || n.contains("TextField");
}

bool isTextEditingObject(const QObject* obj) {
    if (!obj) return false;
    for (const QMetaObject* m = obj->metaObject(); m; m = m->superClass())
        if (isTextEditingClass(m->className())) return true;
    return false;
}

} // namespace dcore::studio
