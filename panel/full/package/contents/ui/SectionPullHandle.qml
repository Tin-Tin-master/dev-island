import QtQuick
import QtQuick.Window
import QtQuick.Controls.Basic as QQC2

IslandToolButton {
    id:handle
    objectName:"openOutsideHandle"
    text:"↗"
    implicitWidth:30;implicitHeight:30
    Accessible.name:"Open outside Island"
    QQC2.ToolTip.text:"Click to open a separate app · or drag this handle outside Island"
    QQC2.ToolTip.visible:hovered
    signal requested()
    onClicked:requested()
    readonly property bool dragging:pull.active
    property point lastPosition:Qt.point(0,0)
    DragHandler {id:pull
        target:null;acceptedButtons:Qt.LeftButton
        onCentroidChanged:if(active)handle.lastPosition=centroid.scenePosition
        onActiveChanged:{
            if(active)handle.lastPosition=centroid.scenePosition;
            else if(handle.Window.window){
                const p=handle.lastPosition,w=handle.Window.window;
                if(p.x<0 || p.y<0 || p.x>=w.width || p.y>=w.height)handle.requested();
            }
        }
    }
}
