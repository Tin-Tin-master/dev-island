import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id: fields
    property string terminalCommand: "konsole"
    spacing: 6
    function begin(settings) {
        ide.text = settings && settings.ide !== undefined ? settings.ide : "clion";
        terminalCommand = settings && settings.terminal !== undefined ? settings.terminal : "konsole";
        terminalEnabled.checked = terminalCommand.length > 0;
        repository.text = settings ? settings.repositoryUrl || "" : "";
        notes.text = settings ? settings.notesUrl || "" : "";
    }
    function values() {
        return {ide: ide.text, terminal: terminalEnabled.checked ? terminalCommand || "konsole" : "", repositoryUrl: repository.text, notesUrl: notes.text};
    }
    QQC2.Label { text: "IDE executable — leave empty to disable"; color: palette.placeholderText }
    IslandTextField {
        id: ide
        objectName: "projectIdeField"
        Layout.fillWidth: true
        placeholderText: "clion or code"
        selectByMouse: true
        Accessible.name: "Project IDE executable"
    }
    QQC2.CheckBox { id: terminalEnabled; objectName: "projectTerminalEnabled"; text: "Enable embedded terminal action" }
    QQC2.Label { text: "Repository link (optional)"; color: palette.placeholderText }
    IslandTextField {
        id: repository
        objectName: "projectRepositoryField"
        Layout.fillWidth: true
        placeholderText: "https://github.com/owner/project"
        selectByMouse: true
        Accessible.name: "Project repository link"
    }
    QQC2.Label { text: "Notes / Notion link (optional)"; color: palette.placeholderText }
    IslandTextField {
        id: notes
        objectName: "projectNotesField"
        Layout.fillWidth: true
        placeholderText: "https://www.notion.so/your-page"
        selectByMouse: true
        Accessible.name: "Project notes link"
    }
}
