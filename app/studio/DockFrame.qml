import QtQuick
import QtQuick.Controls.Basic
import DeathcoreStudio

// Marco del muelle derecho para los espacios de trabajo (Color, Audio,
// Subtítulos): el mismo fondo, borde y márgenes que el inspector, y
// desplazamiento vertical cuando el contenido no cabe. Sin esto los paneles
// tocaban el borde, se salían por la derecha (ruedas, valores) y se cortaban
// por abajo (curvas) sin forma de llegar a ellos.
Rectangle {
    id: df
    property Component panel
    property bool scrollable: true        // false: el panel ocupa el alto (listas con su propio scroll)
    readonly property Item item: loader.item

    color: Theme.surface0
    Rectangle { anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

    Flickable {
        id: flick
        anchors { fill: parent; leftMargin: 16; rightMargin: 12; topMargin: 14; bottomMargin: 8 }
        clip: true
        contentWidth: width
        contentHeight: df.scrollable ? loader.implicitHeight + 16 : height
        interactive: df.scrollable && contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: flick.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
        Loader {
            id: loader
            width: flick.width - (flick.interactive ? 8 : 0)   // hueco para la barra de desplazamiento
            height: df.scrollable ? implicitHeight : flick.height
            sourceComponent: df.panel
        }
    }
}
