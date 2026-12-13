import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts
import QtMultimedia

ColumnLayout {
    id: preview
    required property var colorSet
    MediaDevices { id: devices }
    CaptureSession {
        camera: Camera {
            id: camera
            cameraDevice: devicePicker.currentIndex >= 0 ? devices.videoInputs[devicePicker.currentIndex] : devices.defaultVideoInput
            active: preview.visible && devices.videoInputs.length > 0
        }
        videoOutput: output
    }
    Controls.ComboBox {
        id: devicePicker
        visible: devices.videoInputs.length > 1
        Layout.fillWidth: true
        model: devices.videoInputs
        textRole: "description"
        Accessible.name: qsTr("Camera")
    }
    Item {
        Layout.fillHeight: true
        Layout.fillWidth: true
        VideoOutput { id: output; anchors.fill: parent; mirrored: true; fillMode: VideoOutput.PreserveAspectFit }
        Controls.Label {
            anchors.centerIn: parent
            width: Math.max(1, parent.width - 20)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            visible: !!text
            text: devices.videoInputs.length === 0 ? qsTr("No camera is available.") : camera.errorString
            color: preview.colorSet.text
        }
    }
}
