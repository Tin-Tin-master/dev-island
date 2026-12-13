import QtQuick
import DevIslandEditorTests 1.0
import "../panel/full/package/contents/ui" as Island

Window {
    id: scene
    width: 720
    height: 600
    visible: true
    color: drawer.backgroundColor
    property string initialPage: "shortcuts"
    property alias backendObject: backend
    property alias sessionObject: session
    property alias drawerObject: drawer
    PanelBackend { id: backend }
    Island.DrawerState { id: session; closeDelay: 40; hovered: true; opened: true; selectedTab: scene.initialPage }
    Island.ShortcutDrawer { id: drawer; anchors.fill: parent; anchors.margins: 16; backend: backend; session: session }
}
