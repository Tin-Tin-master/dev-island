import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import DevIslandFeaturesV0350 1.0

// Basic Popup stays in this QQuickWindow's overlay. Never opens a portal,
// Dolphin or another window behind a layer-shell/native panel.
QQC2.Popup {
    id: picker
    objectName: "islandFolderPicker"
    property string initialDirectory: ""
    property var colorSet: null
    palette.window:colorSet?colorSet.window:"#161b24"
    palette.windowText:colorSet?colorSet.windowText:"#eeeeee"
    palette.text:colorSet?colorSet.text:"#eeeeee"
    palette.base:colorSet?colorSet.base:"#11151d"
    palette.button:colorSet?colorSet.button:"#252d3b"
    palette.buttonText:colorSet?colorSet.buttonText:"#eeeeee"
    palette.placeholderText:colorSet?colorSet.placeholderText:"#aaaaaa"
    palette.mid:colorSet?colorSet.mid:"#49556a"
    palette.highlight:colorSet?colorSet.highlight:"#7460a7"
    palette.highlightedText:colorSet?colorSet.highlightedText:"#ffffff"
    property string synchronizedPath: ""
    readonly property var browserObject: browser
    signal chosen(string directory)
    signal activationRequested()
    parent: QQC2.Overlay.overlay
    Component.onCompleted:if("popupType" in picker)picker.popupType=QQC2.Popup.Item
    modal: true
    focus: true
    padding: 16
    width: Math.max(260,Math.min(620,parent ? parent.width-24 : 560))
    height: Math.max(260,Math.min(520,parent ? parent.height-24 : 480))
    x: parent ? Math.max(0,(parent.width-width)/2) : 0
    y: parent ? Math.max(0,(parent.height-height)/2) : 0
    closePolicy: QQC2.Popup.CloseOnEscape
    onOpened: {picker.activationRequested();path.text=initialDirectory || browser.homeDirectory;browser.navigate(path.text);Qt.callLater(()=>path.forceActiveFocus());}
    FolderBrowser { id: browser }
    background: Rectangle {radius:16;color:picker.palette.window;border.color:picker.palette.mid}
    contentItem: ColumnLayout {
        spacing: 10
        RowLayout {
            Layout.fillWidth:true
            QQC2.Label {text:"Choose project folder";font.bold:true;Layout.fillWidth:true}
            IslandToolButton {objectName:"cancelFolderPicker";text:"×";onClicked:picker.close();Accessible.name:"Cancel folder selection"}
        }
        RowLayout {
            Layout.fillWidth:true
            IslandButton {text:"Home";onClicked:browser.navigate(browser.homeDirectory)}
            IslandButton {objectName:"folderPickerUp";text:"↑ Up";enabled:!browser.busy && !!browser.directory && browser.parentDirectory!==browser.directory;onClicked:browser.navigate(browser.parentDirectory)}
            IslandTextField {id:path;objectName:"folderPickerPath";Layout.fillWidth:true;selectByMouse:true;placeholderText:"/home/you/Projects";onAccepted:browser.navigate(text)}
            IslandButton {objectName:"folderPickerGo";text:"Go";enabled:!!path.text.trim();onClicked:browser.navigate(path.text)}
        }
        Connections {target:browser;function onChanged(){if(!browser.busy && browser.directory && picker.synchronizedPath!==browser.directory){picker.synchronizedPath=browser.directory;path.text=browser.directory;}}}
        QQC2.CheckBox {objectName:"folderPickerHidden";text:"Show hidden folders";checked:browser.showHidden;onToggled:browser.showHidden=checked}
        ListView {
            id: folders
            objectName:"folderPickerList"
            Layout.fillWidth:true;Layout.fillHeight:true;clip:true
            model: browser
            enabled: !browser.busy
            spacing: 4
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
            delegate: IslandButton {
                required property string folderName
                required property string folderPath
                width: folders.width
                text:"▸  "+folderName
                onClicked:browser.navigate(folderPath)
                Accessible.name:"Open folder "+folderName
            }
            QQC2.Label {anchors.centerIn:parent;visible:!browser.busy && folders.count===0;text:browser.directory?"No subfolders · choose this folder below":"Enter a folder path above";color:picker.palette.placeholderText}
            QQC2.BusyIndicator {anchors.centerIn:parent;running:browser.busy;visible:running}
        }
        QQC2.Label {Layout.fillWidth:true;visible:!!browser.status;text:browser.status;wrapMode:Text.Wrap;color:picker.palette.placeholderText}
        RowLayout {
            Layout.fillWidth:true
            QQC2.Label {Layout.fillWidth:true;Layout.minimumWidth:0;text:browser.directory;elide:Text.ElideMiddle;color:picker.palette.placeholderText}
            IslandButton {objectName:"folderPickerCancel";text:"Cancel";onClicked:picker.close()}
            IslandButton {objectName:"chooseFolderPicker";text:"Choose this folder";enabled:browser.canChoose;onClicked:{const directory=browser.chosenDirectory();if(directory){picker.chosen(directory);picker.close();}}}
        }
    }
}
