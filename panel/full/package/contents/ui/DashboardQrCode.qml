import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts
import org.kde.prison as Prison

ColumnLayout {
    id: root
    required property var colorSet
    property string payload: ""

    RowLayout {
        Layout.fillWidth: true
        IslandTextField {
            id: input
            objectName: "qrInput"
            placeholderText: qsTr("Enter text or a URL")
            Accessible.name: placeholderText
            maximumLength: 512
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            onAccepted: root.payload = text
        }
        IslandButton {
            objectName: "qrGenerate"
            text: qsTr("Generate")
            enabled: input.text.length > 0
            onClicked: root.payload = input.text
        }
    }
    Item {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width, parent.height)
            height: width
            visible: root.payload.length > 0
            color: "white"
            Prison.Barcode {
                id: code
                objectName: "qrImage"
                anchors.fill: parent
                anchors.margins: 10
                barcodeType: Prison.Barcode.QRCode
                foregroundColor: "black"
                backgroundColor: "white"
                content: root.payload
            }
        }
    }
}
