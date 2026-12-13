import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import DevIslandTerminalV0350 1.0

ColumnLayout {
    id:pane
    required property var controller
    property var colorSet: null
    required property string sectionId
    property color foregroundColor:"#eeeeee"
    property color backgroundColor:"#0b0d0f"
    property color mutedColor:"#aaaaaa"
    readonly property var section:controller.sections.find(s=>s.id===sectionId) || ({})
    readonly property var terminal:controller.terminalFor(sectionId)
    readonly property var chat:controller.chatFor(sectionId)
    readonly property string detectedProgram:{const revision=controller.discoveryRevision;return controller.executableFor(sectionId);}
    readonly property bool focused:visible && terminalView.activeFocus
    readonly property bool interacting:visible && terminal && terminal.running
    readonly property bool popupOpen:folderDialog.visible
    signal activationRequested()
    spacing:8
    AssistantModeBar {controller:pane.controller;sectionId:pane.sectionId;locked:pane.chat.busy || (!!pane.terminal && pane.terminal.running);Layout.fillWidth:true}
    RowLayout {
        visible:pane.sectionId==="assistant-codex";Layout.fillWidth:true
        IslandComboBox {objectName:"terminalCodexModel";Layout.fillWidth:true;model:pane.chat.models;textRole:"title";valueRole:"id";currentIndex:pane.chat.models.findIndex(m=>m.id===pane.chat.model);displayText:currentIndex<0?"Load and choose a supported Codex model…":currentText;enabled:!pane.chat.busy&&(!pane.terminal||!pane.terminal.running);onActivated:pane.chat.model=currentValue}
        IslandButton {text:pane.chat.busy?"Loading…":"Load models";enabled:!pane.chat.busy&&(!pane.terminal||!pane.terminal.running);onClicked:pane.chat.connectService()}
    }
    QQC2.Label {visible:pane.sectionId==="assistant-codex";Layout.fillWidth:true;text:pane.chat.status;textFormat:Text.PlainText;wrapMode:Text.Wrap;font.pixelSize:10;color:pane.mutedColor}
    onVisibleChanged:if(visible && terminal && terminal.running)Qt.callLater(()=>terminalView.requestInputFocus())
    RowLayout {
        Layout.fillWidth:true
        QQC2.Label {text:pane.section.title || "Assistant";font.bold:true;Layout.fillWidth:true}
        IslandButton {objectName:"startAssistantButton";text:pane.terminal && pane.terminal.running?"Running":pane.chat.busy?"Loading…":"Start";enabled:!pane.chat.busy && !!pane.terminal && pane.terminal.available && !pane.terminal.running && !!pane.detectedProgram;onClicked:if(pane.controller.start(pane.sectionId)){terminalView.requestInputFocus();pane.activationRequested();}}
        IslandButton {text:"Stop";enabled:!!pane.terminal && pane.terminal.running;onClicked:pane.terminal.stop()}
    }
    QQC2.Label {text:pane.detectedProgram?"Installed: "+pane.detectedProgram:"CLI not found. Use Find installed tools, or choose Web.";font.pixelSize:10;color:pane.mutedColor;Layout.fillWidth:true;elide:Text.ElideMiddle}
    RowLayout {
        Layout.fillWidth:true
        IslandTextField {id:folder;objectName:"assistantFolder";Layout.fillWidth:true;placeholderText:"Choose a project folder";text:pane.section.directory || "";enabled:!pane.terminal || !pane.terminal.running;selectByMouse:true;onEditingFinished:if(text && text!==pane.section.directory)pane.controller.setDirectory(pane.sectionId,text)}
        IslandButton {objectName:"browseAssistantFolderButton";text:"Browse…";enabled:!pane.terminal || !pane.terminal.running;onClicked:folderDialog.open()}
    }
    IslandFolderPicker {id:folderDialog;colorSet:pane.colorSet;onActivationRequested:pane.activationRequested();initialDirectory:pane.section.directory || "";onChosen:directory=>{if(pane.controller.setDirectory(pane.sectionId,directory)){folder.text=directory;terminalView.requestInputFocus();pane.activationRequested();}}}
    Item {
        Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:100
        TerminalView {
            id:terminalView;objectName:"assistantTerminalView";anchors.fill:parent
            session:pane.terminal;foreground:pane.foregroundColor;background:pane.backgroundColor
            onActivationRequested:pane.activationRequested()
            Accessible.name:(pane.section.title || "Assistant")+" embedded terminal"
        }
        QQC2.Label {anchors.centerIn:parent;width:Math.min(parent.width-32,540);visible:!pane.terminal || !pane.terminal.running;text:"Choose a project folder, then Start.\nSign in inside the installed tool when asked.\nThe assistant keeps its own permission and approval prompts.";horizontalAlignment:Text.AlignHCenter;wrapMode:Text.Wrap;color:pane.mutedColor}
    }
    QQC2.Label {text:pane.controller.status || (pane.terminal?pane.terminal.status:"");textFormat:Text.PlainText;Layout.fillWidth:true;wrapMode:Text.Wrap;maximumLineCount:2;elide:Text.ElideRight;color:pane.mutedColor}
}
