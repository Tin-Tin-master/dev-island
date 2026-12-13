pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

QQC2.Control {
    id: pane
    required property var controller
    property var resourceSettings: ({})
    property color foregroundColor: "#edf7f8"
    property color backgroundColor: "#0e1215"
    property color mutedColor: "#9aafb4"
    property color accentColor: "#76dce6"
    readonly property bool compact: height < 520
    readonly property bool shortLayout: height < 520
    readonly property bool focused: composer.activeFocus
    readonly property bool liveProvider: controller.voiceProvider === "gemini-live"
    readonly property bool useHermes: controller.assistantEngine === "hermes"
    readonly property bool canSteer: fastConversation && !useHermes
    readonly property bool fastConversation: !liveProvider && controller.fastConversation === true
    readonly property bool tightLiveLayout: liveProvider && height < 240
    readonly property bool liveConversationActive: controller.conversationActive === true
    readonly property bool microphoneTestActive: controller.microphoneTestActive === true
    readonly property bool timedTextTurn: controller.busy && (!liveProvider || (useHermes && !liveConversationActive))
    readonly property bool showTurnStatus: timedTextTurn || controller.statusError === true
    readonly property string microphonePhase: controller.microphonePhase || (controller.speaking && controller.listening ? "suppressed" : controller.listening ? "waiting_wake" : "off")
    readonly property string microphonePhaseText: {
        const labels = {waiting_wake:"Waiting for ‘Jarvis’",listening_command:"Ready for command",hearing:"Hearing speech",transcribing:"Recognizing speech",checking:"Checking microphone",no_speech:"No speech detected",no_audio:"No audio detected",suppressed:"Microphone paused while speaking",error:"Microphone error",off:"Microphone off",idle:"Microphone off",starting:"Preparing microphone"};
        return labels[microphonePhase] || (microphoneTestActive ? "Checking microphone" : pane.controller.microphoneStatus || "Microphone off");
    }
    readonly property real microphoneLevel: Math.max(0,Math.min(1,Number(controller.microphoneLevel) || 0))
    readonly property real microphonePeak: Math.max(0,Math.min(1,Number(controller.microphonePeak) || 0))
    readonly property string actionPhaseText: {
        const phase = controller.desktopActionPhase || "";
        const labels = {heard:"Heard command",selected:"Selected action",matched:"Selected action",executing:"Running action",requested:"Request sent",requesting:"Request sent",running:"Running action",success:"Completed",completed:"Completed",result:"Action result",error:"Action failed",failed:"Action failed",timeout:"Action timed out",cancelled:"Action cancelled",unavailable:"Desktop actions unavailable"};
        return labels[phase] || phase;
    }
    property string compactView: "auto"
    readonly property bool compactHistory: height < 320 && !liveProvider
        && (compactView === "history" || (compactView === "auto" && history.count > 0))
    readonly property bool interacting: visible && (focused || controller.busy || controller.listening || controller.speaking || liveConversationActive || microphoneTestActive)
    readonly property bool popupOpen: false
    signal activationRequested()
    Timer {
        id: turnTimer
        property int seconds: 0
        interval: 1000; repeat: true
        running: pane.visible && pane.timedTextTurn
        onRunningChanged: seconds = running ? pane.controller.busySeconds() : 0
        onTriggered: seconds = pane.controller.busySeconds()
    }
    Connections {
        target: pane.controller
        ignoreUnknownSignals: true
        function onWakeRequested() {statusHud.summon();}
    }
    padding: 0
    function requestInputFocus() {composer.forceActiveFocus();activationRequested();}
    function showLatestReply() {
        compactView = "history"
        history.followTail = true
        Qt.callLater(history.revealTail)
    }
    function send() {
        const text = composer.text.trim();
        if (!text || !controller.enabled || !controller.running || (controller.busy && !canSteer && controller.desktopActionsAvailable !== true)) return;
        if (controller.sendText(text) !== false) {
            composer.clear();
            history.followTail = true;
            Qt.callLater(history.revealTail);
        }
        requestInputFocus();
    }
    background: Rectangle {color: pane.backgroundColor; radius: 14}
    contentItem: ColumnLayout {
        spacing: pane.shortLayout ? 3 : pane.compact ? 6 : 10
        JarvisSummonOverlay {
            id: statusHud
            objectName: "jarvisPageHud"
            controller: pane.controller; active: pane.visible
            animationsEnabled: pane.resourceSettings.animationsEnabled !== false
            foregroundColor: pane.foregroundColor; mutedColor: pane.mutedColor; accentColor: pane.accentColor
            visible: pane.height >= 280 && !pane.compactHistory
            Layout.fillWidth: true; Layout.preferredHeight: pane.shortLayout ? 64 : pane.compact ? 84 : 112
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 8
            QQC2.Label {
                visible: !pane.shortLayout || pane.liveProvider
                objectName: "jarvisActiveEngine"
                text: (pane.liveProvider ? (pane.useHermes ? "HERMES AGENT · GEMINI LIVE VOICE" : "GEMINI LIVE")
                                         : pane.useHermes ? "HERMES AGENT" : "CODEX CLI")
                      + (pane.controller.accessMode === "danger-full-access" ? " · FULL USER ACCESS" : pane.controller.accessMode === "read-only" ? " · READ ONLY" : " · SELECTED FOLDER")
                color: pane.mutedColor; font.pixelSize: 9
                Layout.fillWidth: true; Layout.minimumWidth: 0; elide: Text.ElideRight
            }
            IslandButton {
                objectName:"jarvisCompactHistoryButton";visible:pane.height<320 && !pane.liveProvider
                text:pane.compactHistory ? "Voice details" : "History";checkable:true;checked:pane.compactHistory
                onClicked:{pane.compactView=pane.compactHistory ? "voice" : "history";pane.activationRequested();}
            }
            IslandButton {
                objectName: "jarvisTalkButton"
                text: pane.controller.speaking ? "Interrupt / Talk" : "Talk"
                visible: !pane.liveProvider && (pane.useHermes || pane.fastConversation)
                enabled: pane.controller.enabled && pane.controller.running && pane.controller.ready === true
                         && !(pane.useHermes && pane.controller.busy)
                onClicked: {pane.controller.talk();pane.activationRequested();}
            }
            IslandButton {
                objectName: "jarvisTestSpeechButton"
                text: "Test voice"; visible: !pane.liveProvider && !pane.controller.speechActive && !pane.controller.speaking
                enabled: pane.controller.enabled && pane.controller.running && pane.controller.ready === true && !pane.controller.busy && pane.controller.speechEnabled === true
                onClicked: {pane.controller.testSpeech();pane.activationRequested();}
            }
            IslandButton {
                objectName: "jarvisStartButton"
                text: "Start"; visible: !pane.controller.running
                enabled: pane.controller.enabled
                onClicked: pane.controller.start()
            }
            IslandButton {
                objectName: "jarvisStopButton"
                text: "Stop"; visible: pane.controller.running
                onClicked: pane.controller.stop()
            }
        }
        QQC2.Label {
            objectName: "jarvisServiceStatus"
            visible: !pane.shortLayout || pane.showTurnStatus
            text: (turnTimer.running ? turnTimer.seconds+" s · " : "") + pane.controller.status
            textFormat: Text.PlainText; color: pane.controller.statusError === true ? "#f4aaa4" : pane.mutedColor
            font.pixelSize: 11; wrapMode: Text.Wrap; maximumLineCount: pane.compact ? 1 : 3; elide: Text.ElideRight
            Layout.fillWidth: true; Layout.minimumWidth: 0
            Accessible.name: text
            HoverHandler { id: statusHover }
            QQC2.ToolTip.visible: statusHover.hovered && truncated
            QQC2.ToolTip.text: text
        }
        RowLayout {
            visible:pane.liveProvider;Layout.fillWidth:true;spacing:8
            QQC2.Label {
                objectName:"jarvisVoiceStatus";text:pane.controller.voiceStatus || "Live voice is not connected."
                textFormat:Text.PlainText;color:pane.mutedColor;font.pixelSize:11
                Layout.fillWidth:true;wrapMode:Text.Wrap;maximumLineCount:pane.compact?1:2;elide:Text.ElideRight
            }
            IslandButton {
                objectName:"jarvisVoiceStartButton";text:pane.useHermes ? "Start Gemini voice" : "Start voice";visible:!pane.liveConversationActive
                enabled:pane.controller.enabled && pane.controller.running && pane.controller.ready===true && !pane.controller.busy
                onClicked:{pane.controller.startVoiceConversation();pane.activationRequested();}
            }
            IslandButton {
                objectName:"jarvisVoiceStopButton";text:"Stop voice";visible:pane.liveConversationActive
                enabled:pane.controller.running
                onClicked:pane.controller.stopVoiceConversation()
            }
        }
        QQC2.Label {
            objectName:"jarvisLiveTextCommandTrace"
            visible:pane.liveProvider && pane.useHermes && !pane.shortLayout && !!pane.controller.commandTrace
            text:pane.controller.commandTrace || ""; textFormat:Text.PlainText; color:pane.mutedColor; font.pixelSize:10
            Layout.fillWidth:true; wrapMode:Text.Wrap
        }
        QQC2.Label {
            objectName:"jarvisVoiceLatency";visible:pane.liveProvider && !pane.shortLayout && pane.controller.voiceLatencyMs>=0
            text:"First response · "+(pane.controller.voiceLatencyMs>=0?pane.controller.voiceLatencyMs:0)+" ms"
            color:pane.mutedColor;font.pixelSize:10;Layout.fillWidth:true
        }
        Rectangle {
            objectName:"jarvisMicrophoneDiagnostics";visible:!pane.liveProvider
            Layout.fillWidth:true;Layout.minimumHeight:pane.compactHistory?16:pane.shortLayout?40:diagnosticBody.implicitHeight+16
            Layout.preferredHeight:pane.compactHistory?16:pane.shortLayout?56:Math.min(180,diagnosticBody.implicitHeight+16)
            Layout.maximumHeight:pane.compactHistory?16:pane.shortLayout?56:180
            radius:10;color:Qt.rgba(pane.accentColor.r,pane.accentColor.g,pane.accentColor.b,0.035);clip:true
            ColumnLayout {
                id:diagnosticBody;anchors.fill:parent;anchors.margins:pane.shortLayout?0:8;spacing:pane.shortLayout?2:4
                RowLayout {
                    visible:!pane.compactHistory
                    Layout.fillWidth:true;spacing:8
                    QQC2.Label {
                        objectName:"jarvisMicrophonePhase";text:pane.microphonePhaseText;textFormat:Text.PlainText
                        color:pane.microphonePhase==="error"?"#f4aaa4":pane.foregroundColor;font.pixelSize:10;font.weight:Font.DemiBold
                        Layout.fillWidth:true;Layout.minimumWidth:0;wrapMode:Text.Wrap
                    }
                    Rectangle {
                        objectName:"jarvisMicrophoneLevel";Layout.preferredWidth:pane.shortLayout?48:88;Layout.preferredHeight:5;radius:2;color:Qt.rgba(1,1,1,0.10)
                        Accessible.name:"Microphone sound level";Accessible.description:Math.round(pane.microphoneLevel*100)+" percent"
                        Rectangle {objectName:"jarvisMicrophoneLevelFill";height:parent.height;width:parent.width*pane.microphoneLevel;radius:2;color:pane.controller.microphoneSpeech===true?pane.accentColor:pane.mutedColor}
                        Rectangle {width:1;height:parent.height+2;y:-1;x:Math.max(0,Math.min(parent.width-1,parent.width*pane.microphonePeak));color:pane.foregroundColor;visible:pane.microphonePeak>0}
                    }
                }
                QQC2.ScrollView {
                    objectName:"jarvisTranscriptViewport";Layout.fillWidth:true;Layout.minimumHeight:12
                    Layout.preferredHeight:pane.shortLayout?12:Math.min(44,recognizedText.implicitHeight);Layout.maximumHeight:pane.shortLayout?12:44
                    contentWidth:availableWidth;clip:true;QQC2.ScrollBar.horizontal.policy:QQC2.ScrollBar.AlwaysOff
                    QQC2.TextArea {
                        id:recognizedText;objectName:"jarvisRecognizedText";readOnly:true;selectByMouse:true;wrapMode:TextEdit.Wrap;textFormat:TextEdit.PlainText
                        text:pane.controller.transcript ? "Heard · "+pane.controller.transcript : "Heard · No recognized speech yet"
                        color:pane.foregroundColor;font.pixelSize:10;padding:0;background:null
                        onActiveFocusChanged:if(activeFocus)pane.activationRequested()
                    }
                }
                QQC2.ScrollView {
                    objectName:"jarvisDiagnosticDetails";visible:!pane.compactHistory;Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:12
                    Layout.preferredHeight:Math.min(pane.shortLayout?24:88,diagnosticDetails.implicitHeight)
                    contentWidth:availableWidth;clip:true;QQC2.ScrollBar.horizontal.policy:QQC2.ScrollBar.AlwaysOff
                    ColumnLayout {
                        id:diagnosticDetails;width:parent.width;spacing:3
                        QQC2.Label {
                            objectName:"jarvisRecognitionTrace";text:pane.controller.recognitionTrace || "";visible:text.length>0
                            textFormat:Text.PlainText;color:pane.foregroundColor;font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap
                            Accessible.name:"Last speech recognition";Accessible.description:text
                        }
                        QQC2.Label {
                            objectName:"jarvisCommandTrace";text:pane.controller.commandTrace || "";visible:text.length>0
                            textFormat:Text.PlainText;color:pane.foregroundColor;font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap
                            Accessible.name:"Last command";Accessible.description:text
                        }
                        QQC2.Label {
                            objectName:"jarvisMicrophoneTestStatus";visible:!!pane.controller.microphoneTestStatus
                            text:"Mic test · "+(pane.controller.microphoneTestStatus || "")
                            textFormat:Text.PlainText;color:pane.foregroundColor;font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap
                            Accessible.name:"Last microphone test";Accessible.description:pane.controller.microphoneTestStatus || ""
                        }
                        QQC2.Label {
                            objectName:"jarvisDesktopActionStatus";visible:!!pane.controller.desktopActionStatus
                            text:(pane.actionPhaseText ? pane.actionPhaseText+" · " : "")+(pane.controller.desktopActionStatus || "")
                            textFormat:Text.PlainText;color:pane.foregroundColor;font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap
                        }
                        QQC2.Label {
                            objectName:"jarvisMicrophoneStatus";text:"Microphone · "+pane.controller.microphoneStatus
                            textFormat:Text.PlainText;color:pane.mutedColor;font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap
                        }
                        QQC2.Label {
                            objectName:"jarvisMicrophoneDevice";visible:!!pane.controller.microphoneDevice
                            text:"Input · "+(pane.controller.microphoneDevice || "");textFormat:Text.PlainText;color:pane.mutedColor;font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap
                        }
                    }
                }
            }
        }
        Rectangle {
            objectName:"jarvisHistoryViewport";visible:pane.liveProvider || !pane.shortLayout || pane.height>=320 || pane.compactHistory
            Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: pane.shortLayout ? pane.liveProvider?40:12 : pane.compact ? 60 : 100
            radius: 12; color: Qt.rgba(1, 1, 1, 0.025)
            border.color: Qt.rgba(pane.accentColor.r, pane.accentColor.g, pane.accentColor.b, 0.09)
            QQC2.ScrollView {
                anchors.fill: parent; anchors.margins: pane.shortLayout?4:10
                clip: true
                contentWidth: availableWidth
                QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff
                ListView {
                    id: history
                    objectName: "jarvisMessageList"
                    model: pane.controller.messages
                    spacing: 10
                    boundsBehavior: Flickable.StopAtBounds
                    property bool followTail: true
                    onMovementStarted: followTail = false
                    onMovementEnded: followTail = atYEnd
                    function revealTail() {
                        if (!visible || !followTail || !count) return
                        forceLayout()
                        positionViewAtEnd()
                    }
                    onModelChanged: Qt.callLater(revealTail)
                    onVisibleChanged: if (visible) Qt.callLater(revealTail)
                    onHeightChanged: Qt.callLater(revealTail)
                    onContentHeightChanged: if (followTail) Qt.callLater(revealTail)
                    delegate: Item {
                        id: message
                        required property var modelData
                        readonly property bool userMessage: modelData.role === "user"
                        width: history.width
                        implicitHeight: bubble.implicitHeight
                        Rectangle {
                            id: bubble
                            x: message.userMessage ? Math.min(20, parent.width * 0.06) : 0
                            width: parent.width - Math.min(20, parent.width * 0.06)
                            implicitHeight: messageBody.implicitHeight + (pane.compactHistory ? 6 : 22)
                            radius: 10
                            color: message.userMessage ? Qt.rgba(pane.accentColor.r, pane.accentColor.g, pane.accentColor.b, 0.09) : "transparent"
                            ColumnLayout {
                                id: messageBody
                                anchors.left: parent.left; anchors.right: parent.right
                                anchors.top: parent.top; anchors.margins: pane.compactHistory ? 3 : 11
                                spacing: 5
                                RowLayout {
                                    Layout.fillWidth: true
                                    QQC2.Label {
                                        text: message.userMessage ? "YOU" : message.modelData.role === "error" ? "NOTICE" : "JARVIS"
                                        color: pane.accentColor; font.pixelSize: 9; font.weight: Font.DemiBold
                                    }
                                    Item {Layout.fillWidth: true}
                                    QQC2.Label {
                                        text: message.modelData.source || "text"
                                        color: pane.mutedColor; font.pixelSize: 9
                                    }
                                }
                                QQC2.TextArea {
                                    objectName: "jarvisMessageText"
                                    Layout.fillWidth: true
                                    text: message.modelData.text || ""; textFormat: TextEdit.PlainText
                                    readOnly: true; selectByMouse: true; wrapMode: TextEdit.Wrap
                                    color: pane.foregroundColor; font.pixelSize: 12
                                    padding: 0; background: null
                                    onActiveFocusChanged: if (activeFocus) pane.activationRequested()
                                }
                            }
                        }
                    }
                }
            }
            QQC2.Label {
                objectName: "jarvisEmptyMessage"
                anchors.centerIn: parent; width: Math.min(parent.width - 36, 460)
                visible: history.count === 0
                text: "Your assistant, in one place.\nType below, use the microphone, or message your Telegram bot."
                textFormat: Text.PlainText; color: pane.mutedColor; font.pixelSize: 12
                wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter
            }
        }
        QQC2.Label {
            objectName: "jarvisLocalSpeechStatus"
            visible: !pane.liveProvider && !!pane.controller.speechStatus && !(pane.shortLayout && pane.showTurnStatus && !pane.controller.speechActive)
            text: pane.controller.speechStatus || ""
            textFormat: Text.PlainText; color: pane.mutedColor; font.pixelSize: 10
            Layout.fillWidth: true; Layout.minimumWidth: 0; maximumLineCount: 1; elide: Text.ElideRight
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 8
            QQC2.Label {
                objectName: "jarvisLiveMicrophoneStatus";visible:pane.liveProvider
                text: "Microphone · " + pane.controller.microphoneStatus
                textFormat: Text.PlainText; color: pane.mutedColor; font.pixelSize: 10
                Layout.fillWidth: true; Layout.minimumWidth: 0; elide: Text.ElideRight
            }
            IslandButton {
                objectName:"jarvisTestMicrophoneButton";visible:!pane.liveProvider
                text:pane.microphoneTestActive?"Stop mic test":"Test microphone"
                enabled:pane.controller.enabled && pane.controller.running && pane.controller.ready===true && (pane.microphoneTestActive || (!pane.controller.busy && !pane.controller.speaking))
                Accessible.name:pane.microphoneTestActive?"Stop microphone test":"Test microphone without running commands"
                QQC2.ToolTip.visible:hovered;QQC2.ToolTip.text:"An eight-second microphone check. Recognized words are shown; no command is executed."
                onClicked:{if(pane.microphoneTestActive)pane.controller.stopMicrophoneTest();else pane.controller.testMicrophone();pane.activationRequested();}
            }
            IslandButton {
                objectName: "jarvisReadReplyButton"
                text: "Read last reply"; visible: !pane.liveProvider && !pane.controller.speechActive && !pane.controller.speaking
                enabled: pane.controller.enabled && pane.controller.running && pane.controller.ready === true && !pane.controller.busy && pane.controller.speechEnabled === true && pane.controller.hasAssistantReply === true
                onClicked: {pane.controller.speakLastReply();pane.activationRequested();}
            }
            IslandButton {
                objectName: "jarvisStopSpeechButton"
                text: "Stop reading"; visible: !pane.liveProvider && (pane.controller.speechActive === true || pane.controller.speaking)
                enabled: pane.controller.running && pane.controller.ready === true
                onClicked: pane.controller.stopSpeech()
            }
            IslandButton {
                objectName: "jarvisMicrophoneButton"
                visible:!pane.liveConversationActive
                text: pane.controller.listening ? "Mic on" : "Microphone"
                checkable: true; checked: pane.controller.listening
                enabled: pane.controller.enabled && pane.controller.running
                onClicked: {pane.controller.setListening(!pane.controller.listening);pane.activationRequested();}
            }
        }
        QQC2.Label {
            objectName: "jarvisTelegramStatus"
            visible: !pane.shortLayout
            text: "Telegram · " + pane.controller.telegramStatus
            textFormat: Text.PlainText; color: pane.mutedColor; font.pixelSize: 10
            Layout.fillWidth: true; elide: Text.ElideRight
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 8
            QQC2.ScrollView {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.minimumHeight: pane.shortLayout ? 40 : 68
                Layout.preferredHeight: pane.shortLayout?40:Math.min(132,Math.max(68,composer.implicitHeight))
                QQC2.TextArea {
                    id: composer
                    objectName: "jarvisComposer"
                    placeholderText: pane.controller.running ? "Ask Jarvis…  Ctrl+Enter to send" : "Start Jarvis to write a message"
                    enabled: pane.controller.enabled && pane.controller.running
                    selectByMouse: true; wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText
                    color: pane.foregroundColor; placeholderTextColor: pane.mutedColor; font.pixelSize: 12
                    padding: 12
                    background: Rectangle {radius: 10;color: Qt.rgba(1,1,1,0.035);border.width: composer.activeFocus ? 2 : 1;border.color: composer.activeFocus ? pane.accentColor : Qt.rgba(pane.accentColor.r,pane.accentColor.g,pane.accentColor.b,0.16)}
                    onActiveFocusChanged: if (activeFocus) pane.activationRequested()
                    Keys.onPressed: event => {
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                            pane.send(); event.accepted = true;
                        }
                    }
                }
            }
            GridLayout {
                Layout.alignment: Qt.AlignBottom
                columns: pane.shortLayout ? 2 : 1
                columnSpacing: 6; rowSpacing: 6
                IslandButton {
                    objectName: "jarvisSendButton"
                    text: "Send"; highlighted: true
                    enabled: pane.controller.enabled && pane.controller.running && (!pane.controller.busy || pane.canSteer || pane.controller.desktopActionsAvailable===true) && !!composer.text.trim()
                    onClicked: pane.send()
                }
                IslandButton {objectName: "jarvisCancelButton";text: "Cancel";visible: pane.controller.busy || pane.controller.speaking || pane.liveConversationActive;onClicked: pane.controller.cancel()}
            }
        }
    }
}
