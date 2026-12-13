import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import DevIslandFeaturesV0350 1.0

// Basic Popup stays in this QQuickWindow's overlay. Never opens a portal,
// Dolphin or another window behind a layer-shell/native panel.
QQC2.Popup {
    id: picker
    objectName: "islandFilePicker"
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
    signal chosen(var files)
    property string title: "Choose files"
    property var nameFilters: []
    property bool multiple: false
    property var selection: []
    function pick(file){const canonical=browser.chosenFile(file);if(!canonical)return;const next=multiple?selection.slice():[];const i=next.indexOf(canonical);if(i>=0)next.splice(i,1);else next.push(canonical);selection=next;}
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
    onOpened: {selection=[];picker.activationRequested();path.text=initialDirectory || browser.homeDirectory;browser.navigate(path.text);Qt.callLater(()=>path.forceActiveFocus());}
    FolderBrowser { id: browser;includeFiles:true;nameFilters:picker.nameFilters }
    background: Rectangle {radius:16;color:picker.palette.window;border.color:picker.palette.mid}
    contentItem: ColumnLayout {
        spacing: 10
        RowLayout {
            Layout.fillWidth:true
            QQC2.Label {text:picker.title;font.bold:true;Layout.fillWidth:true}
            IslandToolButton {objectName:"cancelFilePicker";text:"×";onClicked:picker.close();Accessible.name:"Cancel file selection"}
        }
        RowLayout {
            Layout.fillWidth:true
            IslandButton {text:"Home";onClicked:browser.navigate(browser.homeDirectory)}
            IslandButton {objectName:"filePickerUp";text:"↑ Up";enabled:!browser.busy && !!browser.directory && browser.parentDirectory!==browser.directory;onClicked:browser.navigate(browser.parentDirectory)}
            IslandTextField {id:path;objectName:"filePickerPath";Layout.fillWidth:true;selectByMouse:true;placeholderText:"/home/you/Projects";onAccepted:{const f=browser.chosenFile(text);if(f)picker.pick(f);else browser.navigate(text);}}
            IslandButton {objectName:"filePickerGo";text:"Go";enabled:!!path.text.trim();onClicked:{const f=browser.chosenFile(path.text);if(f)picker.pick(f);else browser.navigate(path.text);}}
        }
        Connections {target:browser;function onChanged(){if(!browser.busy && browser.directory && picker.synchronizedPath!==browser.directory){picker.synchronizedPath=browser.directory;path.text=browser.directory;}}}
        QQC2.CheckBox {objectName:"filePickerHidden";text:"Show hidden files";checked:browser.showHidden;onToggled:browser.showHidden=checked}
        ListView {
            id: folders
            objectName:"filePickerList"
            Layout.fillWidth:true;Layout.fillHeight:true;clip:true
            model: browser
            enabled: !browser.busy
            spacing: 4
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
            delegate: IslandButton {
                required property string folderName
                required property string folderPath
                required property bool isDirectory
                objectName:"file-picker-entry-"+folderName
                width: folders.width
                text:(isDirectory?"▸  ":picker.selection.includes(folderPath)?"✓  ":"     ")+folderName
                highlighted:picker.selection.includes(folderPath)
                onClicked:if(isDirectory)browser.navigate(folderPath);else picker.pick(folderPath)
                Accessible.name:(isDirectory?"Open folder ":"Select file ")+folderName
            }
            QQC2.Label {anchors.centerIn:parent;visible:!browser.busy && folders.count===0;text:browser.directory?"No matching files":"Enter a folder path above";color:picker.palette.placeholderText}
            QQC2.BusyIndicator {anchors.centerIn:parent;running:browser.busy;visible:running}
        }
        QQC2.Label {Layout.fillWidth:true;visible:!!browser.status;text:browser.status;wrapMode:Text.Wrap;color:picker.palette.placeholderText}
        RowLayout {
            Layout.fillWidth:true
            QQC2.Label {Layout.fillWidth:true;Layout.minimumWidth:0;text:picker.selection.length?picker.selection.length+" selected":browser.directory;elide:Text.ElideMiddle;color:picker.palette.placeholderText}
            IslandButton {objectName:"filePickerCancel";text:"Cancel";onClicked:picker.close()}
            IslandButton {objectName:"chooseFilesPicker";text:"Choose";enabled:!browser.busy && picker.selection.length>0;onClicked:{const files=picker.selection.map(p=>browser.chosenFile(p)).filter(p=>p);if(files.length===picker.selection.length){picker.chosen(files);picker.close();}}}
        }
    }
}
