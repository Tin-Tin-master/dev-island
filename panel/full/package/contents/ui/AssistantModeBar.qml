import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
RowLayout {
    id:bar
    required property var controller
    required property string sectionId
    property bool locked:false
    readonly property var section:(controller?controller.sections:[]).find(s=>s.id===sectionId)||({})
    readonly property var values:controller&&controller.supportsTerminal(sectionId)?["chat","terminal","web"]:["chat","web"]
    spacing:4
    Repeater {
        model:bar.values
        IslandButton {
            required property string modelData
            text:modelData==="chat"?"Chat":modelData==="terminal"?"Terminal":"Web"
            enabled:!bar.locked
            checkable:true;checked:!!bar.controller&&bar.controller.resolvedMode(bar.sectionId)===modelData
            onClicked:{bar.controller.setMode(bar.sectionId,modelData);checked=Qt.binding(()=>bar.controller.resolvedMode(bar.sectionId)===modelData);}
        }
    }
    Item {Layout.fillWidth:true}
    QQC2.Label {visible:bar.section.mode==="auto";text:"Auto";font.pixelSize:10;color:"#a8abb0"}
}
