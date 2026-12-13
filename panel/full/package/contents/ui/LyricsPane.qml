import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import QtQuick.Dialogs

QQC2.Control {
    id: pane
    implicitWidth: 360
    required property var controller
    property bool canSeek: false
    property bool animationsEnabled: true
    property color surfaceColor: "#3b3e43"
    readonly property bool popupOpen: importDialog.visible
    readonly property bool interacting: timed.dragging || timed.flicking || plainArea.activeFocus
    property bool follow: true
    property bool followScheduled: false
    signal seekRequested(real seconds)
    function scheduleFollow() {
        if(followScheduled)return;
        followScheduled=true;
        Qt.callLater(()=>{
            followScheduled=false;
            if(!follow || !timed.visible || controller.currentLine<0 || timed.height<=0)return;
            scrollMotion.stop();
            timed.forceLayout();
            const before=timed.contentY;
            timed.positionViewAtIndex(controller.currentLine,ListView.Center);
            const destination=timed.contentY;
            if(animationsEnabled && Math.abs(before-destination)>1){timed.contentY=before;scrollMotion.from=before;scrollMotion.to=destination;scrollMotion.restart();}
        });
    }
    onFollowChanged: if(follow)scheduleFollow();else scrollMotion.stop()
    Component.onCompleted: scheduleFollow()
    Connections {target:pane.controller;function onCurrentLineChanged(){pane.scheduleFollow();}}
    padding: width>=380 ? 22 : 14
    background: Rectangle {
        radius: 12
        gradient: Gradient {GradientStop{position:0;color:Qt.lighter(pane.surfaceColor,1.08)}GradientStop{position:1;color:Qt.darker(pane.surfaceColor,1.16)}}
    }
    contentItem: ColumnLayout {
        spacing: 9
        RowLayout {
            Layout.fillWidth: true
            QQC2.Label {text:"LYRICS";font.bold:true;font.pixelSize:11;font.letterSpacing:1.8;color:"#f3dce8";Layout.fillWidth:true}
            IslandToolButton {
                objectName: "lyricsOnlineButton"
                text: pane.controller.onlineEnabled ? "Online" : "Offline"
                checkable: true
                checked: pane.controller.onlineEnabled
                onClicked: {pane.controller.onlineEnabled=checked;if(checked)pane.controller.requestLyrics();}
                implicitHeight: 28
                palette.buttonText: "#f3dce8"
            }
            IslandToolButton {objectName:"lyricsImportButton";text:"Import";implicitHeight:28;palette.buttonText:"#f3dce8";onClicked:importDialog.open()}
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 70
            ListView {
                id: timed
                objectName: "timedLyricsList"
                anchors.fill: parent
                clip: true
                visible: pane.controller.lines.length>0
                model: pane.controller.lines
                spacing: 20
                topMargin: height*0.3
                bottomMargin: height*0.4
                currentIndex: pane.controller.currentLine
                keyNavigationEnabled: false
                highlightRangeMode: ListView.NoHighlightRange
                onModelChanged: pane.scheduleFollow()
                onHeightChanged: pane.scheduleFollow()
                onWidthChanged: pane.scheduleFollow()
                onCountChanged: pane.scheduleFollow()
                onVisibleChanged: if(visible)pane.scheduleFollow()
                onDraggingChanged: if(dragging)pane.follow=false
                NumberAnimation {id:scrollMotion;target:timed;property:"contentY";duration:280;easing.type:Easing.OutCubic}
                WheelHandler {target:null;onWheel:event=>{pane.follow=false;event.accepted=false;}}
                delegate: Item {
                    id: line
                    required property var modelData
                    required property int index
                    objectName: "lyricLine-"+index
                    width: timed.width-8
                    implicitHeight: lineLabel.implicitHeight+4
                    activeFocusOnTab: pane.canSeek
                    Accessible.name: lineLabel.text
                    Keys.onReturnPressed: if(pane.canSeek)pane.seekRequested(modelData.time)
                    QQC2.Label {
                        id: lineLabel
                        width: parent.width
                        text: line.modelData.text || "♪"
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: line.index===pane.controller.currentLine ? "#ffffff" : line.index<pane.controller.currentLine ? "#d1d8d4" : "#bdc6c1"
                        font.pixelSize: pane.width>=420 ? 30 : pane.width>=300 ? 25 : 21
                        font.bold: true
                        opacity: line.index===pane.controller.currentLine ? 1 : 0.9
                        Behavior on color {enabled:pane.animationsEnabled;ColorAnimation{duration:180}}
                        Behavior on opacity {enabled:pane.animationsEnabled;NumberAnimation{duration:180}}
                    }
                    HoverHandler {cursorShape:pane.canSeek?Qt.PointingHandCursor:Qt.ArrowCursor}
                    TapHandler {enabled:pane.canSeek;onTapped:pane.seekRequested(line.modelData.time)}
                }
                QQC2.ScrollBar.vertical: QQC2.ScrollBar {onPressedChanged:if(pressed)pane.follow=false}
            }
            QQC2.ScrollView {
                anchors.fill: parent
                visible: !timed.visible
                clip: true
                contentWidth: availableWidth
                QQC2.TextArea {
                    id: plainArea
                    objectName: "plainLyricsText"
                    width: parent.width
                    text: pane.controller.plainText || "Your song, line by line.\n\nTimed lyrics will appear here when available. You can also import an LRC file."
                    textFormat: TextEdit.PlainText
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    color: pane.controller.plainText ? "#f3e1eb" : "#d2afc3"
                    font.pixelSize: pane.controller.plainText ? (pane.width>=380?25:20) : 16
                    font.bold: !!pane.controller.plainText
                    background: null
                }
            }
            IslandButton {
                objectName: "lyricsFollowButton"
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                text: "Follow song"
                visible: !pane.follow && timed.visible
                onClicked: {pane.follow=true;pane.scheduleFollow();}
            }
            QQC2.BusyIndicator {anchors.centerIn:parent;running:pane.controller.busy;visible:running;implicitWidth:30;implicitHeight:30}
        }
        QQC2.Label {
            objectName: "lyricsStatus"
            Layout.fillWidth: true
            text: pane.controller.status
            font.pixelSize: 10
            color: "#e4c3d6"
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            textFormat: Text.PlainText
        }
    }
    FileDialog {id:importDialog;title:"Lyrics for the current track";nameFilters:["Lyrics (*.lrc *.txt)"];onAccepted:{pane.controller.importFile(selectedFile);pane.follow=true;}}
}
