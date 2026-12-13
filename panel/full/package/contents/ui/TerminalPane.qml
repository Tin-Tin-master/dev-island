import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Controls.Basic as QQC2
import DevIslandTerminalV0350 1.0

ColumnLayout {
    id: pane
    required property var terminal
    property color foregroundColor: "#e4e7ef"
    property color backgroundColor: "#11151e"
    property bool pageActive: true
    property bool ready: false
    readonly property bool focused: pageActive && surface.activeFocus
    property bool confirmingStop: false
    signal activationRequested()
    function focusTerminal() { if(pageActive)surface.requestInputFocus(); }
    function activatePage() {
        if(!ready || !visible || !enabled || !pageActive)return;
        if(!terminal.initialized)terminal.start();
        Qt.callLater(focusTerminal);
    }
    spacing: 6
    Component.onCompleted: {ready=true;activatePage();}
    onVisibleChanged: activatePage()
    onPageActiveChanged: activatePage()
    onEnabledChanged: if(enabled)activatePage()
    RowLayout {
        Layout.fillWidth: true
        IslandTextField {
            id: folder; objectName: "embeddedTerminalFolder"
            Layout.fillWidth: true
            enabled: !pane.terminal.running
            placeholderText: "Working folder (empty = home)"
            text: pane.terminal.directory
            selectByMouse: true
            Accessible.name: "Terminal working folder"
        }
        IslandButton {
            objectName: "embeddedTerminalStart"
            text: pane.terminal.running ? "Stop…" : "Start shell"
            enabled: pane.terminal.running || pane.terminal.available
            onClicked: if(pane.terminal.running)pane.confirmingStop=true;else {pane.terminal.start(folder.text);pane.focusTerminal();}
        }
        IslandButton { objectName: "embeddedTerminalFocus"; text: "Focus"; enabled: pane.terminal.running; onClicked: pane.focusTerminal(); Accessible.name: "Focus terminal keyboard" }
        IslandButton { text: "Paste"; enabled: pane.terminal.running; onClicked: {surface.pasteClipboard();pane.focusTerminal();} }
    }
    RowLayout {
        visible: pane.confirmingStop
        Layout.fillWidth: true
        QQC2.Label { text: "Stop this shell and its foreground job?"; wrapMode: Text.Wrap; Layout.fillWidth: true }
        IslandButton { text: "Cancel"; onClicked: pane.confirmingStop=false }
        IslandButton { objectName: "embeddedTerminalConfirmStop"; text: "Stop"; onClicked: {pane.confirmingStop=false;pane.terminal.stop();} }
    }
    Item {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 70
        TerminalView {
            id: surface; objectName: "embeddedTerminalSurface"
            anchors.fill: parent
            anchors.rightMargin: 10
            session: pane.terminal
            foreground: pane.foregroundColor
            background: pane.backgroundColor
            onActivationRequested: pane.activationRequested()
            Accessible.role: Accessible.EditableText
            Accessible.name: "Embedded terminal"
        }
        QQC2.ScrollBar {
            orientation: Qt.Vertical
            anchors.right: parent.right
            height: parent.height
            visible: pane.terminal.historyLines>0
            size: pane.terminal.screenRows / Math.max(1,pane.terminal.screenRows+pane.terminal.historyLines)
            position: (pane.terminal.historyLines-surface.scrollOffset) / Math.max(1,pane.terminal.screenRows+pane.terminal.historyLines)
            onPositionChanged: if(pressed)surface.scrollOffset=Math.round(pane.terminal.historyLines-position*(pane.terminal.screenRows+pane.terminal.historyLines))
        }
    }
    QQC2.Label { objectName: "terminalKeyboardHint"; text: surface.activeFocus && (!pane.Window.window || pane.Window.window.active) ? "Keyboard connected · " + pane.terminal.status : "Click the terminal or Focus to type · " + pane.terminal.status; Layout.fillWidth: true; color: palette.placeholderText; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
    QQC2.Label { text: "Collapse keeps the shell running. Ctrl+Shift+C/V: copy selection / paste. Shift+PgUp/PgDn: history."; Layout.fillWidth: true; color: palette.placeholderText; wrapMode: Text.Wrap }
}
