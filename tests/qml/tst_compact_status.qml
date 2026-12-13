import QtQuick
import QtTest
import "../../panel/full/package/contents/ui" as Island

TestCase {
    name: "CompactStatus"
    id: scene
    visible: true
    when: windowShown
    width: 210; height: 36
    QtObject {
        id: player
        property var track: ({playing: true, title: "One track", volume: 0.5, hasVolume: true})
        property string selected: "org.mpris.MediaPlayer2.test"
        property bool compactMonitoring: false
        property var commands: []
        function command(action) {
            commands = commands.concat([selected + ":" + action])
            if (action === "PlayPause") track = Object.assign({}, track, {playing: !track.playing})
        }
    }
    QtObject {
        id: worker
        property bool enabled: true
        property bool busy: false
        property bool statusError: false
        property string status: ""
        property string microphonePhase: "waiting_wake"
        property string voiceState: "stopped"
        property bool speaking: false
        signal replyReceived()
    }
    QtObject { id: desktopActivity; signal hardwareEvent(string group, string label) }
    Component {
        id: component
        Island.CompactStatus {
            anchors.fill: parent
            settings: ({animationsEnabled: false})
            desktop: desktopActivity; media: player; jarvis: worker; textColor: "white"
        }
    }
    function test_hardwareSignalsUseOneSlotAndRespectEventSettings() {
        const status = createTemporaryObject(component, scene)
        desktopActivity.hardwareEvent("brightness", "Էկրան · 45%")
        compare(status.eventKind, "brightness")
        compare(status.label, "Էկրան · 45%")
        compare(status.page, "")
        status.settings = {compactPower: false}
        desktopActivity.hardwareEvent("power", "Լիցքավորվում է · 85%")
        compare(status.eventKind, "brightness")
        tryCompare(status, "eventKind", "music", 2000)
        desktopActivity.hardwareEvent("headphones", "Headphones · 10%")
        compare(status.eventKind, "headphones")
        worker.busy = true
        compare(status.eventKind, "jarvis")
        worker.busy = false
        desktopActivity.hardwareEvent("hardware", "Touchpad off")
        compare(status.eventKind, "hardware")
        status.active = false
        desktopActivity.hardwareEvent("brightness", "Էկրան · 60%")
        status.active = true
        compare(status.eventKind, "music")
    }
    function test_selectedPlayerTransportKeepsFootprintAndDoesNotTakeClickFocus() {
        const original = player.track
        player.track = Object.assign({}, original, {canToggle: true, canPrevious: true, canNext: true})
        const status = createTemporaryObject(component, scene)
        const width = status.width
        const cover = findChild(status, "compactMusicControls")
        const play = findChild(status, "compactPlayPause")
        tryVerify(() => cover.visible && cover.width > 1 && cover.height > 1)
        mouseClick(cover)
        verify(status.showingTransport)
        tryVerify(() => play.visible && play.width > 1 && play.height > 1)
        mouseClick(findChild(status, "compactPrevious"))
        mouseClick(play)
        verify(status.showingTransport)
        verify(!play.activeFocus)
        verify(!player.track.playing)
        mouseClick(play)
        mouseClick(findChild(status, "compactNext"))
        compare(player.commands.join("|"), ["Previous","PlayPause","PlayPause","Next"]
                .map(action => player.selected + ":" + action).join("|"))
        compare(status.width, width)
        mouseClick(findChild(status, "compactDismissTransport"))
        verify(!status.showingTransport)
        tryVerify(() => cover.visible && cover.width > 1 && cover.height > 1)
        mouseClick(cover)
        worker.busy = true
        verify(!status.showingTransport)
        compare(status.eventKind, "jarvis")
        worker.busy = false
        compare(status.label, original.title)
        status.settings = {compactTransport: false}
        verify(!cover.visible)
        player.track = original
    }
    function test_serviceEventsAndUninterruptedTrack() {
        const status = createTemporaryObject(component, scene)
        compare(status.eventKind, "music")
        compare(status.page, "music")
        verify(player.compactMonitoring)
        worker.microphonePhase = "listening_command"
        compare(status.label, "Լսում է")
        compare(status.page, "jarvis")
        worker.microphonePhase = "transcribing"
        compare(status.label, "Ճանաչում է խոսքը")
        worker.microphonePhase = "waiting_wake"
        worker.busy = true
        compare(status.label, "Սպասում է պատասխանին")
        worker.replyReceived()
        worker.busy = false
        compare(status.label, "Պատասխանը պատրաստ է")
        tryCompare(status, "eventKind", "music", 5000)
        compare(status.label, "One track")
        worker.status = "Hermes timed out"
        worker.statusError = true
        compare(status.label, worker.status)
        worker.statusError = false
        status.active = false
        verify(!player.compactMonitoring)
    }
    function test_volumeIsTransientAndRespectsFilters() {
        const status = createTemporaryObject(component, scene)
        status.systemVolume = 48
        compare(status.label, "Ձայն · 48%")
        status.systemVolume = 61
        compare(status.label, "Ձայն · 61%")
        tryCompare(status, "eventKind", "music", 2000)
        status.activeNotifications = 2
        compare(status.eventKind, "notification")
        status.activeJobs = 1
        status.jobsPercentage = 42
        compare(status.label, "Փոխանցում · 42%")
        status.settings = {compactJobs: false, compactNotifications: false, compactVolume: false}
        compare(status.eventKind, "music")
        status.settings = {compactJobs: false, compactNotifications: false, compactVolume: false, compactMusic: false}
        compare(status.eventKind, "clock")
        verify(!player.compactMonitoring)
    }
}
