import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts

Controls.ScrollView {
    id: root
    required property var controls
    required property var colorSet
    clip: true
    contentWidth: availableWidth
    Component.onCompleted: controls.refresh()
    // Changes from hardware buttons or another settings app appear while this view is open.
    Timer { interval: 4000; repeat: true; running: root.visible; onTriggered: if (!volume.pressed && !brightness.pressed) root.controls.refresh() }

    ColumnLayout {
        width: root.availableWidth
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            Controls.Label { Layout.fillWidth: true; text: qsTr("Output volume"); font.bold: true }
            IslandButton {
                text: root.controls.muted ? qsTr("Unmute") : qsTr("Mute")
                icon.name: root.controls.muted ? "audio-volume-muted" : "audio-volume-high"
                enabled: root.controls.volume >= 0
                onClicked: root.controls.toggleMute()
            }
        }
        RowLayout {
            Controls.Slider {
                id: volume
                objectName: "quickVolumeSlider"
                Accessible.name: qsTr("Output volume")
                Layout.fillWidth: true
                from: 0; to: 100; stepSize: 1
                enabled: root.controls.volume >= 0
                value: Math.min(100, Math.max(0, root.controls.volume))
                onPressedChanged: if (!pressed && enabled) root.controls.setVolume(Math.round(value))
                Keys.onReleased: event => { if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down].includes(event.key)) root.controls.setVolume(Math.round(value)) }
            }
            Controls.Label { text: root.controls.volume < 0 ? qsTr("Unavailable") : Math.round(volume.pressed ? volume.value : root.controls.volume) + "%" }
        }
        Controls.Label { text: qsTr("Screen brightness"); font.bold: true }
        RowLayout {
            Controls.Slider {
                id: brightness
                Accessible.name: qsTr("Screen brightness")
                Layout.fillWidth: true
                from: 1; to: 100; stepSize: 1
                enabled: root.controls.brightness >= 0
                value: Math.max(1, root.controls.brightness)
                onPressedChanged: if (!pressed && enabled) root.controls.setBrightness(Math.round(value))
                Keys.onReleased: event => { if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down].includes(event.key)) root.controls.setBrightness(Math.round(value)) }
            }
            Controls.Label { text: root.controls.brightness < 0 ? qsTr("Unavailable") : Math.round(brightness.pressed ? brightness.value : root.controls.brightness) + "%" }
        }
        IslandSwitch {
            objectName: "quickWifiSwitch"
            text: root.controls.wifi < 0 ? qsTr("Wi-Fi unavailable") : qsTr("Wi-Fi")
            checked: root.controls.wifi === 1
            enabled: root.controls.wifi >= 0
            onToggled: root.controls.setWifi(checked)
        }
        IslandSwitch {
            text: root.controls.bluetooth < 0 ? qsTr("Bluetooth unavailable") : qsTr("Bluetooth")
            checked: root.controls.bluetooth === 1
            enabled: root.controls.bluetooth >= 0
            onToggled: root.controls.setBluetooth(checked)
        }
        Controls.Label { visible: !!text; text: root.controls.status; wrapMode: Text.Wrap; Layout.fillWidth: true }
    }
}
