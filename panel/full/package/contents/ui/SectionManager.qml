import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
QQC2.Popup {
    id:sectionManager
    required property var controller
    property var applicationSections: []
    readonly property var sectionList:controller?controller.sections:[]
    readonly property var providerList:controller?controller.providers:[]
    readonly property var modeNames:["Auto · detect CLI","Chat","Web","Terminal"]
    readonly property var modeValues:["auto","chat","web","terminal"]
    readonly property bool addingTerminal:!!(providerList[provider.currentIndex] && providerList[provider.currentIndex].kind==="terminal")
    modal:true;focus:true;padding:16
    closePolicy:QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside
    signal pageRequested(string page)
    signal addApplicationRequested()
    signal editApplicationRequested(var entry)
    onOpened:if(controller)controller.refreshExecutables()
    background:Rectangle {radius:16;color:sectionManager.palette.window;border.color:sectionManager.palette.mid}
    contentItem:ColumnLayout {
        spacing:10
        RowLayout {
            QQC2.Label {text:"Your sections";font.bold:true;Layout.fillWidth:true}
            IslandButton {objectName:"rescanAssistants";text:"Find installed tools";onClicked:sectionManager.controller.refreshExecutables()}
            IslandToolButton {text:"×";onClicked:sectionManager.close()}
        }
        IslandButton {
            objectName: "addEmbeddedApplication"
            text: "Add installed application…"
            Layout.fillWidth: true
            onClicked: { sectionManager.close(); sectionManager.addApplicationRequested(); }
        }
        IslandComboBox {id:provider;objectName:"sectionProvider";Layout.fillWidth:true;model:sectionManager.providerList;textRole:"title";valueRole:"id"}
        QQC2.Label {text:sectionManager.providerList[provider.currentIndex]?sectionManager.providerList[provider.currentIndex].description:"";wrapMode:Text.Wrap;Layout.fillWidth:true;color:sectionManager.palette.placeholderText}
        IslandComboBox {id:mode;objectName:"newSectionMode";Layout.fillWidth:true;model:sectionManager.addingTerminal?sectionManager.modeNames:["Chat","Web"];currentIndex:0}
        RowLayout {
            Layout.fillWidth:true
            IslandTextField {id:title;objectName:"sectionTitle";Layout.fillWidth:true;placeholderText:"Section name (optional)";maximumLength:40}
            IslandButton {objectName:"addSectionButton";text:"+ Add";enabled:!!sectionManager.controller && sectionManager.controller.canEdit;onClicked:if(sectionManager.controller.add(provider.currentValue,title.text,sectionManager.addingTerminal?sectionManager.modeValues[mode.currentIndex]:["chat","web"][mode.currentIndex]))title.clear()}
        }
        QQC2.ScrollView {
            id:scroll
            Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:100;contentWidth:availableWidth;clip:true
            ColumnLayout {
                width:scroll.availableWidth;spacing:10
                Repeater {
                    model:sectionManager.sectionList
                    ColumnLayout {
                        id:row
                        required property var modelData
                        required property int index
                        readonly property string executable:{const revision=sectionManager.controller.discoveryRevision;return sectionManager.controller.executableFor(modelData.id);}
                        Layout.fillWidth:true;spacing:4
                        RowLayout {
                            Layout.fillWidth:true
                            IslandButton {text:row.modelData.title;Layout.fillWidth:true;onClicked:{sectionManager.pageRequested(row.modelData.id);sectionManager.close();}}
                            IslandToolButton {text:"↑";enabled:row.index>0;onClicked:sectionManager.controller.move(row.modelData.id,-1)}
                            IslandToolButton {text:"↓";enabled:row.index<sectionManager.sectionList.length-1;onClicked:sectionManager.controller.move(row.modelData.id,1)}
                            IslandToolButton {objectName:"removeSection-"+row.modelData.id;text:"×";Accessible.name:"Remove section and stop its session";onClicked:sectionManager.controller.remove(row.modelData.id)}
                        }
                        RowLayout {
                            visible:true
                            Layout.fillWidth:true
                            IslandComboBox {objectName:"sectionMode-"+row.modelData.id;property var values:sectionManager.controller.supportsTerminal(row.modelData.id)?sectionManager.modeValues:["chat","web"];model:sectionManager.controller.supportsTerminal(row.modelData.id)?sectionManager.modeNames:["Chat","Web"];Layout.preferredWidth:165;currentIndex:values.indexOf(row.modelData.mode);onActivated:index=>{if(!sectionManager.controller.setMode(row.modelData.id,values[index]))currentIndex=Qt.binding(()=>values.indexOf(row.modelData.mode));}}
                            QQC2.Label {text:row.executable?"Found: "+row.executable:"CLI not found · Auto uses Web";Layout.fillWidth:true;Layout.minimumWidth:0;elide:Text.ElideMiddle;font.pixelSize:10;color:sectionManager.palette.placeholderText}
                        }
                    }
                }
                Repeater {
                    model: sectionManager.applicationSections
                    RowLayout {
                        id: applicationRow
                        required property var modelData
                        Layout.fillWidth: true
                        IslandButton {
                            objectName: "openAppSection-" + applicationRow.modelData.id
                            Layout.fillWidth: true
                            text: applicationRow.modelData.label
                            icon.name: applicationRow.modelData.iconName || ""
                            icon.source: applicationRow.modelData.iconSource || ""
                            icon.color: "transparent"
                            icon.width: 16; icon.height: 16
                            onClicked: { sectionManager.close(); sectionManager.pageRequested("app-" + applicationRow.modelData.id); }
                        }
                        IslandToolButton {
                            objectName: "editAppSection-" + applicationRow.modelData.id
                            text: "Edit"
                            Accessible.name: "Edit " + applicationRow.modelData.label
                            onClicked: { sectionManager.close(); sectionManager.editApplicationRequested(applicationRow.modelData); }
                        }
                    }
                }
                QQC2.Label {visible:sectionManager.sectionList.length===0 && sectionManager.applicationSections.length===0;text:"No added sections yet.";color:sectionManager.palette.placeholderText}
            }
        }
        QQC2.Label {text:sectionManager.controller?sectionManager.controller.status:"";visible:!!text;wrapMode:Text.Wrap;Layout.fillWidth:true;color:sectionManager.palette.placeholderText}
    }
}
