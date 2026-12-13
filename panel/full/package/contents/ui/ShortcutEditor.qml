import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id: editor
    required property var backend
    property var colorSet: null
    property var original: ({})
    property string selectedDesktopId: ""
    property string selectedAppName: ""
    property bool choosingApplication: false
    property bool sectionEditor: false
    property string existingSectionPage: ""
    readonly property bool showName: !sectionEditor || (!!selectedDesktopId && !existingSectionPage && !choosingApplication)
    property var groupChoices: ["General", "Development", "Study", "Personal"]
    readonly property bool popupOpen: folderDialog.visible || kindField.popup.visible || groupField.popup.visible
    readonly property bool installedKind: kindField.currentIndex === 2 || kindField.currentIndex === 4
    readonly property bool canSave: !!existingSectionPage || (backend.canEdit && labelField.text.trim().length > 0
        && (installedKind ? selectedDesktopId.length > 0 : targetField.text.trim().length > 0))
    signal saved(string groupName, string embeddedId)
    signal openExisting(string page)
    signal activationRequested()
    signal cancelled()
    spacing: 8

    function begin(entry, defaultGroup = "General") {
        sectionEditor = false;
        original = entry ? JSON.parse(JSON.stringify(entry)) : {};
        labelField.text = entry ? entry.label : "";
        targetField.text = entry ? entry.target : "";
        const choices = ["General", "Development", "Study", "Personal"];
        for (const name of backend.groups) if (!choices.includes(name)) choices.push(name);
        groupChoices = choices;
        const group = entry ? (entry.group || "General") : defaultGroup;
        groupField.currentIndex = choices.indexOf(group);
        groupField.editText = group;
        selectedDesktopId = entry && ["desktop", "embedded"].includes(entry.kind) ? entry.target : "";
        selectedAppName = entry && ["desktop", "embedded"].includes(entry.kind) ? entry.label : "";
        choosingApplication = false;
        kindField.currentIndex = entry ? (entry.kind === "embedded" ? 4 : entry.kind === "project" ? 3 : entry.kind === "desktop" ? 2 : entry.kind === "command" ? 1 : 0) : 0;
        projectFields.begin(entry && entry.kind === "project" ? entry.project : null);
        argumentModel.clear();
        if (entry && entry.arguments)
            for (let i = 0; i < entry.arguments.length; ++i)
                argumentModel.append({argument: entry.arguments[i]});
        labelField.forceActiveFocus();
    }
    function chooseApplications(embedded = false) {
        kindField.currentIndex = embedded ? 4 : 2;
        choosingApplication = true;
        backend.refreshApplications();
    }
    function chooseProject() { kindField.currentIndex = 3; }
    function selectApplication(app) {
        if (!labelField.text.trim() || labelField.text === selectedAppName) labelField.text = app.name;
        selectedDesktopId = app.desktopId;
        selectedAppName = app.name;
        choosingApplication = false;
    }
    function save() {
        if (existingSectionPage) { openExisting(existingSectionPage); return; }
        const args = [];
        if (kindField.currentIndex === 1 || kindField.currentIndex === 3)
            for (let i = 0; i < argumentModel.count; ++i) args.push(argumentModel.get(i).argument);
        const draft = {id: original.id || "", label: labelField.text,
                             kind: kindField.currentIndex === 4 ? "embedded" : kindField.currentIndex === 3 ? "project" : kindField.currentIndex === 2 ? "desktop" : kindField.currentIndex === 0 ? "url" : "command",
                             target: installedKind ? selectedDesktopId : targetField.text,
                             group: groupField.editText, arguments: args};
        if (kindField.currentIndex === 3) draft.project = projectFields.values();
        if (backend.saveItem(draft, original)) {
            const id = draft.id || backend.entries[backend.entries.length - 1].id;
            saved(groupField.editText.trim() || "General", draft.kind === "embedded" ? id : "");
        }
    }
    ListModel { id: argumentModel }
    QQC2.Label { text: editor.sectionEditor ? (editor.original.id ? "Edit application section" : "Add application section") : editor.original.id ? "Edit shortcut" : "New shortcut"; font.bold: true; color: palette.text }
    QQC2.Label { visible: editor.showName; text: editor.sectionEditor ? "Tab name" : "Name"; color: palette.placeholderText }
    IslandTextField {
        id: labelField
        objectName: "shortcutNameField"
        visible: editor.showName
        Layout.fillWidth: true
        placeholderText: editor.sectionEditor ? editor.selectedAppName : "My project"
        maximumLength: 128
        selectByMouse: true
        Accessible.name: editor.sectionEditor ? "Tab name" : "Shortcut name"
    }
    QQC2.Label { visible: !editor.sectionEditor; text: "Group — choose or type a name"; color: palette.placeholderText }
    IslandComboBox {
        id: groupField
        objectName: "shortcutGroupField"
        visible: !editor.sectionEditor
        Layout.fillWidth: true
        model: editor.groupChoices
        editable: true
        popup.height: Math.min(180, popup.contentItem.implicitHeight)
        Accessible.name: "Shortcut group; choose or type a new name"
    }
    IslandComboBox {
        id: kindField
        objectName: "shortcutKindField"
        visible: !editor.sectionEditor
        Layout.fillWidth: true
        model: ["Website", "Application / command", "Installed application", "Project", "Application inside Island"]
        Accessible.name: "Shortcut type"
        onActivated: if (editor.installedKind) editor.chooseApplications(currentIndex === 4)
    }
    IslandButton {
        objectName: "chooseInstalledApplicationButton"
        visible: editor.installedKind && (!editor.sectionEditor || !editor.choosingApplication)
        Layout.fillWidth: true
        text: editor.selectedAppName ? "Application: " + editor.selectedAppName : "Choose installed application…"
        onClicked: editor.chooseApplications(kindField.currentIndex === 4)
    }
    Loader {
        Layout.fillWidth: true
        active: editor.installedKind && editor.choosingApplication
        visible: active
        sourceComponent: Component {
            ApplicationPicker { Component.onCompleted: if (editor.sectionEditor) focusSearch(); backend: editor.backend; onSelected: app => editor.selectApplication(app) }
        }
    }
    QQC2.Label { visible: !editor.installedKind; text: kindField.currentIndex === 3 ? "Project folder" : kindField.currentIndex === 0 ? "Website address" : "Executable"; color: palette.placeholderText }
    RowLayout {
        Layout.fillWidth: true
        visible: !editor.installedKind
        IslandTextField {
            id: targetField
            objectName: "shortcutTargetField"
            Layout.fillWidth: true
            selectByMouse: true
            placeholderText: kindField.currentIndex === 3 ? "~/Projects/my-project" : kindField.currentIndex === 0 ? "https://github.com/owner/project" : "konsole"
            Accessible.name: kindField.currentIndex === 3 ? "Project folder" : "Website or executable"
        }
        IslandButton {
            objectName: "browseProjectFolderButton"
            visible: kindField.currentIndex === 3
            text: "Browse…"
            onClicked: folderDialog.open()
        }
    }
    IslandFolderPicker {
        id:folderDialog
        colorSet:editor.colorSet
        onActivationRequested:editor.activationRequested()
        initialDirectory:targetField.text
        onChosen:directory=>{targetField.text=directory;targetField.forceActiveFocus();}
    }

    ProjectFields {
        id: projectFields
        Layout.fillWidth: true
        visible: kindField.currentIndex === 3
    }
    QQC2.Label {
        visible: kindField.currentIndex === 1 || kindField.currentIndex === 3
        text: kindField.currentIndex === 3 ? "IDE arguments (optional). The project folder is appended automatically."
            : "Arguments — one field per argument. Spaces stay inside that argument."
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: palette.placeholderText
    }
    Repeater {
        model: argumentModel
        delegate: RowLayout {
            id: argumentRow
            required property string argument
            required property int index
            visible: kindField.currentIndex === 1 || kindField.currentIndex === 3
            Layout.fillWidth: true
            IslandTextField {
                objectName: "shortcutArgument-" + argumentRow.index
                Layout.fillWidth: true
                text: argumentRow.argument
                selectByMouse: true
                Accessible.name: "Argument " + (argumentRow.index + 1)
                onTextEdited: argumentModel.setProperty(argumentRow.index, "argument", text)
            }
            IslandToolButton {
                text: "×"
                Accessible.name: "Remove argument " + (argumentRow.index + 1)
                onClicked: argumentModel.remove(argumentRow.index)
            }
        }
    }
    IslandButton {
        objectName: "addArgumentButton"
        visible: kindField.currentIndex === 1 || kindField.currentIndex === 3
        text: "+ Argument"
        onClicked: argumentModel.append({argument: ""})
    }
}
