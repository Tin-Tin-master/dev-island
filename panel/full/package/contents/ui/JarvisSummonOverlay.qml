import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

Item {
    id: hud
    required property var controller
    property bool active: false
    property bool animationsEnabled: true
    property color accentColor: "#76dce6"
    property color foregroundColor: "#edf7f8"
    property color mutedColor: "#9aafb4"
    property color backgroundColor: "#101a1e"
    readonly property bool listening: !!controller && controller.enabled && !!controller.listening
    readonly property bool thinking: !!controller && controller.enabled && !!controller.busy
    readonly property bool speaking: !!controller && controller.enabled && !!controller.speaking
    readonly property bool engaged: listening || thinking || speaking
    readonly property string phase: {
        if(!controller || !controller.enabled)return "Disabled";
        if(!controller.running)return "Offline";
        if(controller.microphoneTestActive===true)return "Checking microphone";
        if(controller.desktopActionPhase==="executing")return "Executing desktop action";
        if(speaking)return "Speaking";
        if(thinking)return "Thinking";
        const phases={waiting_wake:"Waiting for ‘Jarvis’",listening_command:"Ready for command",hearing:"Hearing speech",transcribing:"Recognizing speech",checking:"Checking microphone",no_audio:"No audio detected",no_speech:"No speech detected",suppressed:"Microphone paused while speaking",error:"Microphone error",starting:"Preparing microphone"};
        return phases[controller.microphonePhase || ""] || (listening ? "Listening" : "Ready");
    }
    readonly property bool animationRunning: orbit.running || entrance.running
    property bool componentReady: false
    property bool motionResetting: false
    property real reveal: 0
    property real angle: 0
    implicitHeight: 116
    implicitWidth: 360
    visible: active || reveal > 0
    opacity: reveal
    clip: true
    function setRevealImmediately(value) {
        // A Behavior owns its animation; bypassing the property write cancels
        // that job without calling stop() on a non-root animation node.
        motionResetting = true;
        reveal = value;
        motionResetting = false;
    }
    function summon() {
        if (!active) return;
        setRevealImmediately(animationsEnabled ? 0 : 1);
        if (animationsEnabled) Qt.callLater(() => {if (active) reveal = 1;});
    }
    onActiveChanged: if (componentReady) {if (active) summon();else if (!visible) setRevealImmediately(0);else reveal = 0;}
    onVisibleChanged: if (componentReady && !visible) setRevealImmediately(active ? 1 : 0);
    onAnimationsEnabledChanged: if (componentReady && !animationsEnabled) {
        setRevealImmediately(active ? 1 : 0);
    }
    Component.onCompleted: {componentReady = true;if (active) summon();}

    Behavior on reveal {
        enabled: hud.animationsEnabled && hud.visible && !hud.motionResetting
        NumberAnimation { id: entrance; duration: 260; easing.type: Easing.OutCubic }
    }
    NumberAnimation on angle {
        id: orbit
        from: 0; to: 360; duration: hud.thinking ? 3600 : 6400
        loops: Animation.Infinite
        running: hud.active && hud.visible && hud.engaged && hud.animationsEnabled
    }
    onAngleChanged: rings.requestPaint()
    onAccentColorChanged: rings.requestPaint()
    onEngagedChanged: rings.requestPaint()

    Rectangle {
        id: surface
        x: 0; y: (1 - hud.reveal) * -hud.height * 0.28
        width: parent.width; height: parent.height
        radius: 16
        color: hud.backgroundColor
        border.color: Qt.rgba(hud.accentColor.r, hud.accentColor.g, hud.accentColor.b, 0.23)
        border.width: 1
        Rectangle {
            anchors.top: parent.top; anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(108, parent.width * 0.32); height: 2; radius: 1
            color: hud.accentColor; opacity: 0.7
        }
        Canvas {
            id: rings
            objectName: "jarvisHudRings"
            x: 18; y: Math.max(10, (parent.height - height) / 2)
            width: Math.min(84, Math.max(40, Math.min(parent.width * 0.2, parent.height - 20))); height: width
            antialiasing: true
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d");
                ctx.reset();
                const center = width / 2;
                const radius = width * 0.43;
                const rad = Math.PI / 180;
                const a = hud.angle * rad;
                const color = hud.accentColor;
                const ink = alpha => Qt.rgba(color.r, color.g, color.b, alpha);
                ctx.translate(center, center);
                ctx.lineCap = "round";
                ctx.strokeStyle = ink(0.15); ctx.lineWidth = 1;
                ctx.beginPath(); ctx.arc(0, 0, radius, 0, 2 * Math.PI); ctx.stroke();
                for (let i = 0; i < 32; ++i) {
                    const tick = i * 2 * Math.PI / 32;
                    const inner = radius - (i % 4 === 0 ? 5 : 2.5);
                    ctx.strokeStyle = ink(i % 4 === 0 ? 0.6 : 0.22);
                    ctx.beginPath(); ctx.moveTo(Math.cos(tick) * inner, Math.sin(tick) * inner);
                    ctx.lineTo(Math.cos(tick) * radius, Math.sin(tick) * radius); ctx.stroke();
                }
                ctx.lineWidth = 2;
                ctx.strokeStyle = ink(hud.engaged ? 0.9 : 0.55);
                for (let i = 0; i < 3; ++i) {
                    const begin = a + i * 2 * Math.PI / 3;
                    ctx.beginPath(); ctx.arc(0, 0, radius * 0.75, begin, begin + Math.PI * 0.4); ctx.stroke();
                }
                ctx.strokeStyle = ink(0.4); ctx.lineWidth = 1;
                ctx.beginPath(); ctx.arc(0, 0, radius * 0.57, -a * 0.6, -a * 0.6 + Math.PI * 1.55); ctx.stroke();
                ctx.fillStyle = ink(0.08);
                ctx.beginPath(); ctx.arc(0, 0, radius * 0.4, 0, Math.PI * 2); ctx.fill();
                ctx.fillStyle = ink(hud.engaged ? 0.95 : 0.55);
                ctx.beginPath(); ctx.arc(0, 0, 3, 0, Math.PI * 2); ctx.fill();
            }
        }
        ColumnLayout {
            anchors.left: rings.right; anchors.leftMargin: 18
            anchors.right: parent.right; anchors.rightMargin: 18
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5
            QQC2.Label {
                text: "J A R V I S"; color: hud.foregroundColor
                font.pixelSize: 17; font.weight: Font.DemiBold
                Layout.fillWidth: true; elide: Text.ElideRight
            }
            RowLayout {
                spacing: 7
                Rectangle {implicitWidth: 5; implicitHeight: 5; radius: 2.5; color: hud.accentColor; opacity: hud.engaged ? 1 : 0.45}
                QQC2.Label {
                    objectName: "jarvisHudPhase"
                    text: hud.phase; color: hud.accentColor; font.pixelSize: 11
                }
                Item {Layout.fillWidth: true}
            }
            QQC2.Label {
                objectName: "jarvisHudTranscript"
                text: hud.controller && hud.controller.transcript ? hud.controller.transcript : "Voice · Telegram · Text"
                textFormat: Text.PlainText; color: hud.mutedColor; font.pixelSize: 11
                Layout.fillWidth: true; maximumLineCount: 2; wrapMode: Text.Wrap; elide: Text.ElideRight
            }
        }
    }
}
