import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

QQC2.Control {
    id: clock
    objectName: "dashboardClock"
    required property var appearance
    required property var colorSet
    property bool active: true
    property date now: new Date()
    readonly property string clockStyle: appearance.mainClockStyle || "digital"
    readonly property bool showSeconds: appearance.mainClockSeconds === true
    readonly property bool showDate: appearance.mainClockDate !== false
    readonly property bool use24Hour: appearance.mainClock24Hour !== false
    readonly property string timeText: Qt.formatDateTime(now,
        (use24Hour ? "HH:mm" : "h:mm") + (showSeconds ? ":ss" : "") + (use24Hour ? "" : " AP"))
    readonly property string dateText: showDate ? Qt.formatDateTime(now, "ddd, d MMM yyyy") : ""
    readonly property bool ticking: ticker.running
    readonly property int tickInterval: ticker.interval
    implicitWidth: clockStyle === "compact" ? 196 : 260
    implicitHeight: clockStyle === "compact" ? 62 : 98
    padding: clockStyle === "compact" ? 10 : 14
    visible: appearance.mainClockVisible !== false
    signal calendarRequested()
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.onPressAction: calendarRequested()
    Keys.onReturnPressed: calendarRequested()
    Keys.onSpacePressed: calendarRequested()
    TapHandler {onTapped: clock.calendarRequested()}
    Accessible.name: timeText + (showDate ? ", " + dateText : "")
    background: Rectangle {
        radius: 14
        color: clock.colorSet.base
        border.color: clock.colorSet.mid
        Rectangle {
            x: 1; y: 14; width: 2; height: Math.max(10, parent.height - 28)
            radius: 1; color: clock.colorSet.highlight; opacity: 0.8
        }
    }
    onNowChanged: dial.requestPaint()
    onColorSetChanged: dial.requestPaint()
    onShowSecondsChanged: { now = new Date(); dial.requestPaint(); }
    onClockStyleChanged: dial.requestPaint()
    Timer {
        id: ticker
        objectName: "dashboardClockTimer"
        interval: Math.max(50, clock.showSeconds ? 1000 - clock.now.getMilliseconds()
            : 60000 - clock.now.getSeconds() * 1000 - clock.now.getMilliseconds())
        repeat: true
        running: clock.active && clock.visible
        onTriggered: clock.now = new Date()
        onRunningChanged: if (running) clock.now = new Date()
    }
    contentItem: RowLayout {
        spacing: 14
        Canvas {
            id: dial
            objectName: "dashboardClockDial"
            visible: clock.clockStyle === "analog"
            Layout.preferredWidth: 70; Layout.preferredHeight: 70
            Layout.alignment: Qt.AlignVCenter
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const c = getContext("2d");
                c.reset(); c.clearRect(0, 0, width, height);
                const cx = width / 2, cy = height / 2, r = Math.min(cx, cy) - 2;
                c.strokeStyle = clock.colorSet.mid; c.lineWidth = 1;
                c.beginPath(); c.arc(cx, cy, r, 0, Math.PI * 2); c.stroke();
                c.strokeStyle = clock.colorSet.placeholderText;
                for (let i = 0; i < 12; ++i) {
                    const angle = i * Math.PI / 6 - Math.PI / 2;
                    const inner = r - (i % 3 === 0 ? 6 : 3);
                    c.lineWidth = i % 3 === 0 ? 2 : 1;
                    c.beginPath(); c.moveTo(cx + Math.cos(angle) * inner, cy + Math.sin(angle) * inner);
                    c.lineTo(cx + Math.cos(angle) * (r - 1), cy + Math.sin(angle) * (r - 1)); c.stroke();
                }
                function hand(value, divisions, length, thickness, color) {
                    const angle = value * Math.PI * 2 / divisions - Math.PI / 2;
                    c.strokeStyle = color; c.lineWidth = thickness; c.lineCap = "round";
                    c.beginPath(); c.moveTo(cx, cy); c.lineTo(cx + Math.cos(angle) * length, cy + Math.sin(angle) * length); c.stroke();
                }
                hand(clock.now.getHours() % 12 + clock.now.getMinutes() / 60, 12, r * 0.48, 3, clock.colorSet.text);
                hand(clock.now.getMinutes(), 60, r * 0.72, 2, clock.colorSet.text);
                if (clock.showSeconds) hand(clock.now.getSeconds(), 60, r * 0.8, 1, clock.colorSet.highlight);
                c.fillStyle = clock.colorSet.highlight; c.beginPath(); c.arc(cx, cy, 2.5, 0, Math.PI * 2); c.fill();
            }
        }
        ColumnLayout {
            Layout.fillWidth: true; Layout.minimumWidth: 0
            spacing: clock.clockStyle === "compact" ? 2 : 4
            QQC2.Label {
                visible: clock.clockStyle === "digital"
                text: "LOCAL TIME"; font.pixelSize: 9; font.letterSpacing: 1.2
                color: clock.colorSet.placeholderText
                Accessible.ignored: true
            }
            QQC2.Label {
                objectName: "dashboardClockTime"
                Layout.fillWidth: true
                text: clock.timeText
                font.pixelSize: clock.clockStyle === "digital" ? (clock.showSeconds ? 28 : 34) : clock.clockStyle === "compact" ? 23 : 20
                font.weight: Font.Medium
                font.letterSpacing: clock.clockStyle === "digital" ? 0.7 : 0
                color: clock.colorSet.text
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 14
                elide: Text.ElideRight
                Accessible.ignored: true
            }
            QQC2.Label {
                objectName: "dashboardClockDate"
                Layout.fillWidth: true
                visible: clock.showDate
                text: clock.dateText; font.pixelSize: 10
                color: clock.colorSet.placeholderText
                elide: Text.ElideRight
                Accessible.ignored: true
            }
        }
    }
}
