import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as Controls

Item {
    id: root
    property var desktop: null
    required property var media
    required property var jarvis
    required property var settings
    property font statusFont: Qt.application.font
    required property color textColor
    property bool active: true
    property int activeJobs: 0
    property int jobsPercentage: 0
    property int activeNotifications: 0
    property int systemVolume: -1
    property string fallbackText: "Dev Island"
    readonly property var track: media.track || ({})
    readonly property string microphone: jarvis.microphonePhase || ""
    readonly property string voice: jarvis.voiceState || ""
    readonly property string jarvisText: {
        if (!jarvis.enabled || settings.compactJarvis === false) return ""
        if (jarvis.statusError) return jarvis.status || "Jarvis · սխալ"
        if (microphone === "error" || microphone === "no_audio" || microphone === "no_speech")
            return jarvis.microphoneStatus || "Խոսափողի սխալ"
        if (["error", "quota", "missing-key"].includes(voice)) return jarvis.voiceStatus
        if (microphone === "transcribing") return "Ճանաչում է խոսքը"
        if (["listening_command", "hearing"].includes(microphone) || voice === "listening") return "Լսում է"
        if (jarvis.busy || voice === "processing" || voice === "connecting") return "Սպասում է պատասխանին"
        if (replyTimer.running || jarvis.speaking || voice === "playback") return "Պատասխանը պատրաստ է"
        return ""
    }
    readonly property string eventKind: !active ? "idle" : jarvisText ? "jarvis"
        : hudTimer.running && eventEnabled(hudKind) ? hudKind
        : settings.compactJobs !== false && activeJobs > 0 ? "job"
        : settings.compactNotifications !== false && activeNotifications > 0 ? "notification"
        : settings.compactMusic !== false && track.playing ? "music"
        : settings.mainClockVisible !== false ? "clock" : "idle"
    readonly property string page: eventKind === "jarvis" ? "jarvis" : eventKind === "music" ? "music" : ""
    readonly property string label: {
        switch (eventKind) {
        case "jarvis": return jarvisText
        case "volume": case "power": case "hardware": case "brightness": case "headphones": return hudLabel
        case "job": return "Փոխանցում · " + jobsPercentage + "%"
        case "notification": return "Ծանուցումներ · " + activeNotifications
        case "music": return track.title || media.selected
        case "clock":
            const format = (settings.mainClock24Hour === false ? "h:mm" : "HH:mm")
                + (settings.mainClockSeconds ? ":ss" : "") + (settings.mainClock24Hour === false ? " AP" : "")
            return Qt.formatTime(now, format)
        default: return fallbackText
        }
    }
    readonly property bool animate: active && visible && settings.animationsEnabled !== false
    property date now: new Date()
    property string hudKind: ""
    property string hudLabel: ""
    property bool transportOpen: false
    readonly property bool transportAvailable: active && settings.compactMusic !== false
        && settings.compactTransport !== false && !!track.title && !!(track.canToggle || track.canPrevious || track.canNext)
    readonly property bool showingTransport: transportOpen && transportAvailable
        && (eventKind === "music" || eventKind === "clock" || eventKind === "idle")
    readonly property bool controlsHovered: transportButton.hovered || showingTransport
    onTransportAvailableChanged: if (!transportAvailable) transportOpen = false
    onEventKindChanged: if (eventKind !== "music" && eventKind !== "clock" && eventKind !== "idle") transportOpen = false
    function eventEnabled(kind) {
        switch (kind) {
        case "volume": return settings.compactVolume !== false
        case "power": return settings.compactPower !== false
        case "hardware": return settings.compactHardware !== false
        case "brightness": return settings.compactBrightness !== false
        case "headphones": return settings.compactHeadphones !== false
        default: return false
        }
    }
    function showHud(kind, label) {
        if (!active || !eventEnabled(kind)) return
        hudKind = kind
        hudLabel = label
        hudTimer.interval = kind === "volume" || kind === "brightness" ? 1300 : 3600
        hudTimer.restart()
    }
    property int previousPlayerVolume: -1
    property string previousPlayer: ""
    onSystemVolumeChanged: if (systemVolume >= 0 && active) showVolume(systemVolume)
    function showVolume(value) {
        showHud("volume", "Ձայն · " + value + "%")
    }
    function updatePlayerVolume() {
        const value = track.hasVolume ? Math.round(track.volume * 100) : -1
        if (active && media.selected === previousPlayer && previousPlayerVolume >= 0
                && value >= 0 && value !== previousPlayerVolume) showVolume(value)
        previousPlayerVolume = value
        previousPlayer = media.selected
    }
    onTrackChanged: updatePlayerVolume()
    onActiveChanged: if (!active) { hudTimer.stop(); transportOpen = false }
    Connections {
        target: root.desktop
        function onHardwareEvent(group, label) { root.showHud(group, label) }
    }
    Binding {
        target: root.media
        property: "compactMonitoring"
        value: root.active && (root.settings.compactMusic !== false || root.settings.compactVolume !== false)
        restoreMode: Binding.RestoreBindingOrValue
    }
    Connections {
        target: root.jarvis
        function onReplyReceived() { replyTimer.restart() }
    }
    Timer { id: replyTimer; interval: 3600 }
    Timer { id: hudTimer; interval: 1300 }
    HoverHandler { id: surfaceHover }
    Timer {
        interval: 2500
        running: root.showingTransport && !surfaceHover.hovered && !transport.activeFocus
        onTriggered: root.transportOpen = false
    }
    Timer {
        running: root.eventKind === "clock" && root.visible
        repeat: true
        interval: Math.max(30, (root.settings.mainClockSeconds ? 1000 : 60000 - root.now.getSeconds() * 1000) - root.now.getMilliseconds())
        onRunningChanged: if (running) root.now = new Date()
        onTriggered: root.now = new Date()
    }
    component MediaButton: Controls.ToolButton {
        id: control
        property string actionIcon
        padding: 0
        focusPolicy: Qt.TabFocus
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        icon.name: actionIcon
        icon.width: Math.max(1, Math.min(18, root.height - 2))
        icon.height: Math.max(1, Math.min(18, root.height - 2))
        icon.color: root.textColor
        display: Controls.AbstractButton.IconOnly
        Accessible.name: text
        background: Rectangle {
            radius: 3
            color: control.hovered || control.down ? Qt.alpha(root.textColor, .12) : "transparent"
            border.color: control.activeFocus ? root.textColor : "transparent"
        }
    }
    RowLayout {
        id: transport
        objectName: "compactTransport"
        visible: root.showingTransport
        anchors.fill: parent
        spacing: 0
        MediaButton {
            objectName: "compactPrevious"
            text: "Previous track"; actionIcon: "media-skip-backward"
            Layout.fillWidth: true
            enabled: !!root.track.canPrevious
            onClicked: root.media.command("Previous")
        }
        MediaButton {
            objectName: "compactPlayPause"
            text: root.track.playing ? "Pause" : "Play"
            actionIcon: root.track.playing ? "media-playback-pause" : "media-playback-start"
            Layout.fillWidth: true
            enabled: !!root.track.canToggle
            onClicked: root.media.command("PlayPause")
        }
        MediaButton {
            objectName: "compactNext"
            text: "Next track"; actionIcon: "media-skip-forward"
            Layout.fillWidth: true
            enabled: !!root.track.canNext
            onClicked: root.media.command("Next")
        }
        MediaButton {
            objectName: "compactDismissTransport"
            text: "Return to status"; actionIcon: "go-previous"
            Layout.fillWidth: true
            onClicked: root.transportOpen = false
        }
    }
    RowLayout {
        visible: !root.showingTransport
        anchors.fill: parent
        anchors.leftMargin: 4
        anchors.rightMargin: 4
        spacing: 5
        Item {
            visible: root.eventKind === "music" && (root.transportAvailable || artwork.status === Image.Ready)
            Layout.preferredWidth: Math.min(26, root.height)
            Layout.fillHeight: true
            MediaButton {
                id: transportButton
                objectName: "compactMusicControls"
                anchors.fill: parent
                visible: root.transportAvailable
                text: "Playback controls"
                actionIcon: "media-playback-start"
                onClicked: root.transportOpen = true
            }
            Image {
                id: artwork
                anchors.centerIn: parent
                width: Math.max(1, Math.min(parent.width, parent.height) - 2)
                height: width
                visible: status === Image.Ready && !transportButton.hovered && !transportButton.activeFocus
                source: root.eventKind === "music" ? root.track.artUrl || "" : ""
                sourceSize: Qt.size(48, 48)
                asynchronous: true
                retainWhileLoading: true
                fillMode: Image.PreserveAspectCrop
                Behavior on source {
                    enabled: root.animate && root.eventKind === "music"
                    SequentialAnimation {
                        NumberAnimation { target: artwork; property: "opacity"; to: 0; duration: 75 }
                        PropertyAction {}
                        NumberAnimation { target: artwork; property: "opacity"; to: 1; duration: 120 }
                    }
                }
            }
        }
        Controls.Label {
            id: title
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            font: root.statusFont
            color: root.textColor
            text: root.label
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            Behavior on text {
                enabled: root.animate && root.eventKind === "music"
                SequentialAnimation {
                    NumberAnimation { target: title; property: "opacity"; to: 0; duration: 75 }
                    PropertyAction {}
                    NumberAnimation { target: title; property: "opacity"; to: 1; duration: 120 }
                }
            }
        }
    }
}
