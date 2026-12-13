import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id:pane
    required property var controller
    required property string sectionId
    property var colorSet:null
    readonly property var section:controller.sections.find(s=>s.id===sectionId)||({})
    readonly property var chat:controller.chatFor(sectionId)
    readonly property bool focused:prompt.activeFocus || apiKey.activeFocus || folder.activeFocus || cardArea.activeFocus
    readonly property bool interacting:visible && (focused || chat.busy)
    readonly property bool popupOpen:folderDialog.visible || details.visible || chat.requests.length>0
    signal activationRequested()
    spacing:8
    Binding {target:pane.chat;property:"viewActive";value:pane.visible;restoreMode:Binding.RestoreBindingOrValue}
    AssistantModeBar {controller:pane.controller;sectionId:pane.sectionId;locked:pane.chat.busy;Layout.fillWidth:true}
    RowLayout {
        Layout.fillWidth:true
        QQC2.Label {text:pane.section.title||"Assistant";font.bold:true;Layout.fillWidth:true}
        QQC2.Label {objectName:"agentState";text:pane.chat.state;font.pixelSize:11;color:pane.chat.state==="error"?"#ff8b83":pane.chat.state==="waiting"?"#e9ca78":"#9bc9b3"}
        IslandButton {text:pane.chat.needsKey?"Load models":"Connect";enabled:!pane.chat.busy;onClicked:pane.chat.connectService()}
        IslandButton {text:"New";enabled:!pane.chat.busy;onClicked:pane.chat.newConversation()}
        IslandButton {text:"Stop";enabled:pane.chat.busy;onClicked:pane.chat.stop()}
        IslandToolButton {text:"•••";onClicked:details.open()}
        QQC2.Popup {
            id:details;popupType:QQC2.Popup.Item;focus:true;modal:true;closePolicy:QQC2.Popup.CloseOnEscape|QQC2.Popup.CloseOnPressOutside
            width:Math.min(650,pane.width-24);height:Math.min(320,pane.height-30)
            background:Rectangle {color:pane.palette.window;radius:12;border.color:pane.palette.mid}
            contentItem:QQC2.ScrollView {clip:true;contentWidth:availableWidth;QQC2.TextArea {readOnly:true;selectByMouse:true;text:pane.chat.diagnostics||"CLI diagnostics appear here. Island keeps your CLI sign-in, MCP servers and managed settings.";textFormat:Text.PlainText;wrapMode:TextEdit.Wrap}}
        }
    }
    RowLayout {
        visible:pane.chat.requests.length===0;Layout.fillWidth:true
        IslandComboBox {id:model;objectName:"chatModel";Layout.fillWidth:true;enabled:!pane.chat.busy;model:pane.chat.models;textRole:"title";valueRole:"id";currentIndex:pane.chat.models.findIndex(m=>m.id===pane.chat.model);displayText:currentIndex<0?(pane.sectionId==="assistant-claude-code"?"CLI configured model":"Choose a model…"):currentText;onActivated:pane.chat.model=currentValue}
        QQC2.Label {text:pane.chat.needsKey?"API · session key":"CLI · your sign-in";font.pixelSize:10;color:pane.palette.placeholderText}
    }
    RowLayout {
        visible:pane.chat.needsKey&&pane.chat.requests.length===0;Layout.fillWidth:true
        IslandTextField {id:apiKey;objectName:"chatApiKey";Layout.fillWidth:true;echoMode:TextInput.Password;placeholderText:pane.chat.hasKey?"Session key is set":"OpenRouter API key · kept in memory";enabled:!pane.chat.busy;onActiveFocusChanged:if(activeFocus)pane.activationRequested()}
        IslandButton {text:"Set key";enabled:!!apiKey.text&&!pane.chat.busy;onClicked:{pane.chat.setApiKey(apiKey.text);apiKey.clear();}}
        IslandButton {text:"Forget";enabled:pane.chat.hasKey&&!pane.chat.busy;onClicked:pane.chat.setApiKey("")}
    }
    RowLayout {
        visible:!pane.chat.needsKey&&pane.chat.requests.length===0;Layout.fillWidth:true
        IslandTextField {id:folder;objectName:"chatProjectFolder";Layout.fillWidth:true;text:pane.section.directory||"";placeholderText:"Optional project folder · Chat starts in a temporary folder otherwise";enabled:!pane.chat.busy;onEditingFinished:if(text&&text!==pane.section.directory)pane.controller.setDirectory(pane.sectionId,text);onActiveFocusChanged:if(activeFocus)pane.activationRequested()}
        IslandButton {text:"Browse…";enabled:!pane.chat.busy;onClicked:folderDialog.open()}
    }
    IslandFolderPicker {id:folderDialog;colorSet:pane.colorSet;initialDirectory:pane.section.directory||"";onActivationRequested:pane.activationRequested();onChosen:directory=>pane.controller.setDirectory(pane.sectionId,directory)}
    QQC2.Label {visible:pane.chat.requests.length===0;Layout.fillWidth:true;text:pane.chat.needsKey?"API Chat uses your OpenRouter credit. Messages stay in this Island session.":pane.sectionId==="assistant-claude-code"?"Chat replies without tools. Use Terminal for project editing and interactive approvals.":"Project Chat starts with a read-only sandbox. Review any additional command or file request below.";font.pixelSize:10;color:pane.palette.placeholderText;wrapMode:Text.Wrap}
    ListView {
        id:conversation;objectName:"nativeChatMessages";visible:pane.chat.requests.length===0;Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:70
        property bool follow:true
        model:pane.chat.messages;spacing:10;clip:true;boundsBehavior:Flickable.StopAtBounds
        QQC2.ScrollBar.vertical:QQC2.ScrollBar {}
        delegate:QQC2.Control {
            required property string speaker
            required property string body
            width:conversation.width-12;padding:12
            background:Rectangle {color:speaker==="user"?Qt.rgba(pane.palette.highlight.r,pane.palette.highlight.g,pane.palette.highlight.b,0.14):"#181b1e";radius:12}
            contentItem:ColumnLayout {
                QQC2.Label {text:speaker==="user"?"You":pane.section.title||"Assistant";font.bold:true;font.pixelSize:11;color:pane.palette.placeholderText}
                QQC2.TextArea {Layout.fillWidth:true;readOnly:true;selectByMouse:true;padding:0;wrapMode:TextEdit.Wrap;text:body;textFormat:Text.PlainText;background:null}
            }
        }
        QQC2.Label {anchors.centerIn:parent;visible:conversation.count===0;text:"A conversation inside Island";color:pane.palette.placeholderText}
        Timer {id:scrollToEnd;interval:0;onTriggered:conversation.positionViewAtEnd()}
        onCountChanged:if(follow)scrollToEnd.restart()
        onContentHeightChanged:if(follow)scrollToEnd.restart()
        onMovementStarted:follow=false
    }
    QQC2.ScrollView {
        id:cardArea;objectName:"agentRequestCards";visible:pane.chat.requests.length>0
        Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:80;clip:true;contentWidth:availableWidth
        ColumnLayout {
            width:cardArea.availableWidth
            Repeater {
                model:pane.chat.requests
                QQC2.Control {
                    id:card;required property var modelData
                    objectName:"agentRequest-"+modelData.token
                    property var answers:({})
                    Layout.fillWidth:true;padding:12
                    Timer {interval:0;running:card.visible&&pane.visible&&!card.modelData.presented;onTriggered:if(card.visible&&pane.visible)pane.chat.acknowledge(card.modelData.token)}
                    background:Rectangle {radius:12;color:"#28251d";border.color:"#a88a40"}
                    contentItem:ColumnLayout {
                        QQC2.Label {text:card.modelData.questionRequest?"Your answer":card.modelData.title;font.bold:true}
                        QQC2.TextArea {visible:!card.modelData.questionRequest;Layout.fillWidth:true;text:card.modelData.summary||"";textFormat:Text.PlainText;readOnly:true;selectByMouse:true;wrapMode:TextEdit.Wrap}
                        Repeater {
                            model:card.modelData.questionRequest?card.modelData.questions:[]
                            ColumnLayout {
                                id:question;required property var modelData
                                Layout.fillWidth:true
                                QQC2.Label {Layout.fillWidth:true;text:question.modelData.question;textFormat:Text.PlainText;wrapMode:Text.Wrap}
                                QQC2.Label {visible:!!question.modelData.options;Layout.fillWidth:true;text:(question.modelData.options||[]).map(o=>o.label+" · "+o.description).join("\n");textFormat:Text.PlainText;wrapMode:Text.Wrap;font.pixelSize:11}
                                IslandTextField {objectName:"agentAnswer";Layout.fillWidth:true;placeholderText:"Type your answer";echoMode:question.modelData.isSecret?TextInput.Password:TextInput.Normal;onTextEdited:card.answers[question.modelData.id]=text;onActiveFocusChanged:if(activeFocus)pane.activationRequested()}
                            }
                        }
                        QQC2.Label {visible:!card.modelData.questionRequest&&!card.modelData.reviewable;Layout.fillWidth:true;text:"This request needs more context or session-wide access. Decline here and continue in Terminal.";wrapMode:Text.Wrap;font.pixelSize:11}
                        RowLayout {
                            IslandButton {text:card.modelData.questionRequest?"Send answer":"Approve once";enabled:card.modelData.questionRequest || card.modelData.reviewable;onClicked:card.modelData.questionRequest?pane.chat.answer(card.modelData.token,card.answers):pane.chat.decide(card.modelData.token,true)}
                            IslandButton {text:card.modelData.questionRequest?"Cancel turn":"Decline";onClicked:card.modelData.questionRequest?pane.chat.stop():pane.chat.decide(card.modelData.token,false)}
                        }
                    }
                }
            }
        }
    }
    QQC2.ScrollView {
        visible:pane.chat.requests.length===0;Layout.fillWidth:true;Layout.preferredHeight:85;clip:true;contentWidth:availableWidth
        QQC2.TextArea {id:prompt;objectName:"nativeChatInput";placeholderText:"Message… · Ctrl+Enter to send";textFormat:Text.PlainText;wrapMode:TextEdit.Wrap;selectByMouse:true;enabled:!pane.chat.busy;onActiveFocusChanged:if(activeFocus)pane.activationRequested();Keys.onPressed:event=>{if(event.key===Qt.Key_Return&&(event.modifiers&Qt.ControlModifier)){sendButton.clicked();event.accepted=true;}}}
    }
    RowLayout {
        Layout.fillWidth:true
        QQC2.Label {text:pane.chat.status||pane.controller.status;textFormat:Text.PlainText;wrapMode:Text.Wrap;Layout.fillWidth:true;maximumLineCount:3;elide:Text.ElideRight;font.pixelSize:11;color:pane.palette.placeholderText}
        IslandButton {visible:!conversation.follow;text:"↓ Latest";onClicked:{conversation.follow=true;conversation.positionViewAtEnd();}}
        IslandButton {id:sendButton;visible:pane.chat.requests.length===0;objectName:"sendNativeChat";text:"Send";enabled:!pane.chat.busy&&!!prompt.text.trim();onClicked:if(pane.chat.send(prompt.text)){prompt.clear();conversation.follow=true;pane.activationRequested();}}
    }
}
