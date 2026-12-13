import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id:settings
    property var controller:null
    property string microphoneTargetDraft:""
    readonly property var microphoneInputs:{
        const choices=[{id:"",name:"System default"}];
        const devices=controller && controller.microphoneDevices ? controller.microphoneDevices : [];
        for(const device of devices)if(device.id && !choices.some(item=>item.id===device.id))choices.push({id:device.id,name:device.name || device.id});
        if(microphoneTargetDraft && !choices.some(item=>item.id===microphoneTargetDraft))choices.push({id:microphoneTargetDraft,name:"Saved input · "+microphoneTargetDraft});
        return choices;
    }
    readonly property bool useHermes: assistant.currentIndex === 0
    property bool popupOpen:assistant.popup.visible || access.popup.visible || provider.popup.visible || speechEngine.popup.visible || language.popup.visible || recognitionEngine.popup.visible || microphoneInput.popup.visible
    signal activationRequested()
    spacing:8
    function syncMicrophoneInput(){microphoneInput.currentIndex=Math.max(0,microphoneInputs.findIndex(item=>item.id===microphoneTargetDraft));}
    onMicrophoneInputsChanged:Qt.callLater(syncMicrophoneInput)
    onMicrophoneTargetDraftChanged:Qt.callLater(syncMicrophoneInput)
    function setDraft(v){
        enabledField.checked=v.jarvisEnabled===true;
        telegram.checked=v.jarvisTelegramEnabled!==false;microphone.checked=v.jarvisMicrophoneEnabled===true;speech.checked=v.jarvisSpeechEnabled!==false;
        assistant.currentIndex=v.jarvisAssistantEngine==="codex"?1:0;
        hermesCommand.text=v.jarvisHermesCommand || "";
        envFile.text=v.jarvisEnvFile || "";project.text=v.jarvisProjectDirectory || "";command.text=v.jarvisCommand || "";model.text=v.jarvisModel || "";
        wakeWord.text=v.jarvisWakeWord || "Jarvis";voiceModel.text=v.jarvisVoskModelPath || "";
        access.currentIndex=Math.max(0,["danger-full-access","workspace-write","read-only"].indexOf(v.jarvisAccessMode || "danger-full-access"));
        provider.currentIndex=v.jarvisVoiceProvider==="gemini-live"?1:0;
        speechEngine.currentIndex=Math.max(0,["system","piper-gor","piper-denis"].indexOf(v.jarvisSpeechEngine || "system"));
        language.currentIndex=v.jarvisLanguage==="ru"?1:0;
        fastConversation.checked=v.jarvisFastConversation===true;
        recognitionEngine.currentIndex=Math.max(0,["auto","whisper","vosk"].indexOf(v.jarvisRecognitionEngine || "auto"));
        recognitionPause.value=v.jarvisRecognitionPauseMs===undefined?800:v.jarvisRecognitionPauseMs;
        microphoneTargetDraft=v.jarvisMicrophoneTarget || "";
        readText.checked=v.jarvisReadTextReplies===true;
        liveIdle.value=v.jarvisGeminiIdleSeconds===undefined?25:v.jarvisGeminiIdleSeconds;
    }
    function appendDraft(d){
        d.jarvisEnabled=enabledField.checked;d.jarvisTelegramEnabled=telegram.checked;d.jarvisMicrophoneEnabled=microphone.checked;d.jarvisSpeechEnabled=speech.checked;
        d.jarvisAssistantEngine=useHermes?"hermes":"codex";d.jarvisHermesCommand=hermesCommand.text.trim();
        d.jarvisEnvFile=envFile.text.trim();d.jarvisProjectDirectory=project.text.trim();d.jarvisCommand=command.text.trim();d.jarvisModel=model.text.trim();
        d.jarvisWakeWord=wakeWord.text.trim();d.jarvisVoskModelPath=voiceModel.text.trim();d.jarvisAccessMode=["danger-full-access","workspace-write","read-only"][access.currentIndex];
        d.jarvisVoiceProvider=provider.currentIndex===1?"gemini-live":"offline";
        d.jarvisGeminiModel="gemini-3.8-live";d.jarvisGeminiIdleSeconds=liveIdle.value;
        d.jarvisSpeechEngine=["system","piper-gor","piper-denis"][speechEngine.currentIndex];d.jarvisReadTextReplies=readText.checked;
        d.jarvisLanguage=language.currentIndex===1?"ru":"default";
        d.jarvisFastConversation=fastConversation.checked;
        d.jarvisRecognitionEngine=["auto","whisper","vosk"][recognitionEngine.currentIndex];
        d.jarvisRecognitionPauseMs=recognitionPause.value;
        d.jarvisMicrophoneTarget=microphoneTargetDraft;
    }
    QQC2.Label {text:"Jarvis";font.bold:true;Layout.topMargin:8}
    IslandSwitch {id:enabledField;objectName:"settingsJarvisEnabled";text:"Enable Jarvis"}
    QQC2.Label {text:"Off keeps Jarvis, its microphone and Telegram polling stopped. Apply makes the Jarvis page available in this Island.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
    ColumnLayout {
        Layout.fillWidth:true;enabled:enabledField.checked;spacing:8
        QQC2.Label {text:"Conversation engine";font.bold:true;Layout.fillWidth:true}
        IslandComboBox {
            id:assistant;objectName:"settingsJarvisAssistantEngine";Layout.fillWidth:true
            model:["Hermes Agent","Codex CLI (legacy)"];Accessible.name:"Jarvis conversation engine"
        }
        IslandSwitch {id:telegram;objectName:"settingsJarvisTelegram";text:"Telegram bot"}
        IslandSwitch {id:microphone;objectName:"settingsJarvisMicrophone";text:"Listen for the wake word"}
        QQC2.Label {objectName:"settingsJarvisMicrophoneHelp";text:"Microphone waits for ‘Jarvis’ before accepting a command. Talk listens for one instruction without the name in Hermes or in Codex conversational mode. Test microphone checks input for eight seconds and never runs a command.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
        ColumnLayout {
            visible:settings.controller!==null && settings.controller.microphoneDevices!==undefined
            Layout.fillWidth:true;spacing:6
            QQC2.Label {text:"Microphone input";font.bold:true;Layout.fillWidth:true}
            RowLayout {
                Layout.fillWidth:true
                IslandComboBox {
                    id:microphoneInput;objectName:"settingsJarvisMicrophoneInput";Layout.fillWidth:true;Layout.minimumWidth:0
                    model:settings.microphoneInputs;textRole:"name";valueRole:"id";Accessible.name:"Jarvis microphone input"
                    onActivated:index=>{settings.microphoneTargetDraft=settings.microphoneInputs[index].id;settings.activationRequested();}
                }
                IslandButton {
                    objectName:"settingsJarvisRefreshMicrophones";text:"Refresh"
                    enabled:settings.controller!==null && settings.controller.running && settings.controller.ready===true
                    onClicked:{settings.controller.refreshMicrophoneDevices();settings.activationRequested();}
                }
            }
            QQC2.Label {
                objectName:"settingsJarvisMicrophoneInputsStatus";visible:!!settings.controller && !!settings.controller.microphoneDevicesStatus
                text:settings.controller ? settings.controller.microphoneDevicesStatus || "" : ""
                textFormat:Text.PlainText;Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
            }
            QQC2.Label {objectName:"settingsJarvisMicrophoneInputHelp";text:"System default follows your PipeWire input. Enable Jarvis and Apply once to refresh the available inputs. Refresh keeps your draft selection, including a disconnected saved input. Apply a changed input before using Test microphone on the Jarvis page.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
        }
        IslandSwitch {id:speech;objectName:"settingsJarvisSpeech";text:"Speak replies"}
        QQC2.Label {text:"Voice provider";font.bold:true;Layout.topMargin:4}
        IslandComboBox {id:provider;objectName:"settingsJarvisVoiceProvider";Layout.fillWidth:true;model:["Local speech recognition and playback","Gemini Live · online conversation"];Accessible.name:"Jarvis local conversation provider"}
        ColumnLayout {
            visible:provider.currentIndex===0;Layout.fillWidth:true;spacing:8
            IslandSwitch {id:fastConversation;objectName:"settingsJarvisFastConversation";text:"Conversational mode · stream replies"}
            QQC2.Label {
                objectName:"settingsJarvisFastConversationHelp";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
                text:settings.useHermes
                    ? "Hear available parts of the Hermes reply as they arrive. When listening is enabled, Jarvis waits up to 20 seconds for a follow-up after speaking. Use Cancel to end an unfinished task."
                    : "Keeps the Codex connection open and can speak ready parts while a task continues. You can send a follow-up during a task. Talk stops speech and listens for your next sentence; a completed spoken reply also allows 20 seconds for a follow-up when listening is already enabled. During playback the microphone still ignores sound to prevent feedback. Response speed depends on your Codex model and connection."
            }
            QQC2.Label {text:"Conversation language";font.bold:true;Layout.fillWidth:true}
            IslandComboBox {id:language;objectName:"settingsJarvisLanguage";Layout.fillWidth:true;model:["Existing language and speech model","Русский · Russian recognition and replies"];Accessible.name:"Jarvis local conversation language"}
            QQC2.Label {
                objectName:"settingsJarvisLanguageHelp";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
                text:"Russian asks your assistant for natural Russian replies. Automatic recognition uses the local multilingual model for Russian when no custom Vosk folder is set, so English names can appear in the same sentence. Choose Russian · Denis below for spoken Russian. Chat uses your signed-in account and network connection."
            }
            QQC2.Label {text:"Speech recognition";font.bold:true;Layout.fillWidth:true}
            IslandComboBox {id:recognitionEngine;objectName:"settingsJarvisRecognitionEngine";Layout.fillWidth:true;model:["Automatic","Russian + English · local","Existing Vosk model"];Accessible.name:"Jarvis local speech recognition engine"}
            QQC2.Label {
                objectName:"settingsJarvisRecognitionHelp";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
                text:"Russian + English recognizes speech locally without translation and can handle English names in Russian sentences. Automatic keeps your custom Vosk model, or the existing model for the default language. Models load when voice is used; the multilingual decoder uses more memory than Vosk."
            }
            RowLayout {
                Layout.fillWidth:true
                QQC2.Label {text:"Pause after speech (ms)";Layout.fillWidth:true;wrapMode:Text.Wrap}
                QQC2.SpinBox {id:recognitionPause;objectName:"settingsJarvisRecognitionPause";from:500;to:2000;stepSize:100;editable:true;Accessible.name:"Pause after speech in milliseconds"}
            }
            QQC2.Label {
                objectName:"settingsJarvisRecognitionPauseHelp";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
                text:"For Russian + English recognition, a quiet pause ends your sentence. A shorter pause sends it sooner; a longer pause allows more time between words. "+(settings.useHermes ? "This sets how long Jarvis waits to send a recognized sentence to Hermes." : "This controls speech detection, not Codex response time.")
            }
            QQC2.Label {text:"Local reply voice";font.bold:true;Layout.fillWidth:true}
            IslandComboBox {id:speechEngine;objectName:"settingsJarvisSpeechEngine";Layout.fillWidth:true;enabled:speech.checked;model:["System voice (eSpeak)","Armenian · Gor (Piper)","Russian · Denis (Piper)"];Accessible.name:"Jarvis local reply voice"}
            IslandSwitch {id:readText;objectName:"settingsJarvisReadTextReplies";text:"Read typed replies aloud";enabled:speech.checked}
            QQC2.Label {
                objectName:"settingsJarvisLocalVoiceHelp";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
                text:"Gor reads Armenian; Denis reads Russian. Both run locally without a voice API key. Denis is a separate voice, not the film's Jarvis. Apply, then use Test voice or Read last reply on the Jarvis page."
            }
        }
        QQC2.Label {
            visible:provider.currentIndex===1;Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
            text:"Gemini Live handles local text and live voice using its own spoken audio. Gemini sends typed messages and live microphone audio to Google. Wake-word detection runs on this device."
        }
        QQC2.Label {
            objectName:"settingsJarvisGeminiFreeTier";visible:provider.currentIndex===1;Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
            text:"Model: gemini-3.8-live. For the free tier, use a key from an unbilled Google AI Studio project. Google controls billing and quotas; Island cannot verify project billing. It stops on quota errors and does not choose a paid fallback."
        }
        RowLayout {
            visible:provider.currentIndex===1;Layout.fillWidth:true
            QQC2.Label {text:"Live idle limit (seconds)";Layout.fillWidth:true;wrapMode:Text.Wrap}
            QQC2.SpinBox {id:liveIdle;objectName:"settingsJarvisGeminiIdle";from:10;to:120;stepSize:5;editable:true;Accessible.name:"Gemini Live idle limit in seconds"}
        }
        IslandTextField {id:envFile;objectName:"settingsJarvisEnvFile";Layout.fillWidth:true;placeholderText:"Existing Jarvis .env file (absolute path)";Accessible.name:"Jarvis environment file";onActiveFocusChanged:if(activeFocus)settings.activationRequested()}
        QQC2.Label {text:"Reads BOT_TOKEN and ALLOWED_USER_ID for Telegram, and GEMINI_API_KEY or GOOGLE_API_KEY for Gemini Live, from that local file. Keys are never entered or displayed here. Hermes chat uses a ChatGPT sign-in.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
        IslandComboBox {id:access;objectName:"settingsJarvisAccess";Layout.fillWidth:true;model:["Full computer access · current Linux user","Selected folder · workspace write","Read only"];Accessible.name:"Assistant task access"}
        QQC2.Label {text:settings.useHermes
            ? "Full computer access lets Hermes run terminal and file tools as your Linux user and enables Island desktop actions. With Read only or Selected folder, Hermes handles conversation and Island can perform local lookups. Owner-only Telegram system commands retain your Linux user permissions."
            : "Full access lets the signed-in Codex CLI run commands and edit files with your Linux user's permissions. It does not grant root. Built-in Jarvis desktop actions also require Full computer access; Read only and Selected folder keep requests in the selected Codex sandbox. Your owner-only Telegram system commands retain your Linux user permissions.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
        IslandTextField {id:project;objectName:"settingsJarvisProject";Layout.fillWidth:true;placeholderText:"Working folder · blank uses .env or home";Accessible.name:"Jarvis working folder";onActiveFocusChanged:if(activeFocus)settings.activationRequested()}
        IslandTextField {id:hermesCommand;objectName:"settingsJarvisHermesCommand";visible:settings.useHermes;Layout.fillWidth:true;placeholderText:"Hermes command · automatic when blank";Accessible.name:"Hermes launcher";onActiveFocusChanged:if(activeFocus)settings.activationRequested()}
        IslandTextField {id:command;objectName:"settingsJarvisCommand";visible:!settings.useHermes;Layout.fillWidth:true;placeholderText:"Codex command · blank uses .env or codex";Accessible.name:"Jarvis Codex command";onActiveFocusChanged:if(activeFocus)settings.activationRequested()}
        IslandTextField {id:model;objectName:"settingsJarvisModel";visible:!settings.useHermes;Layout.fillWidth:true;placeholderText:"Codex model · optional";Accessible.name:"Jarvis Codex model";onActiveFocusChanged:if(activeFocus)settings.activationRequested()}
        RowLayout {
            Layout.fillWidth:true
            IslandTextField {id:wakeWord;objectName:"settingsJarvisWakeWord";Layout.fillWidth:true;placeholderText:"Wake word";Accessible.name:"Jarvis wake word";onActiveFocusChanged:if(activeFocus)settings.activationRequested()}
        }
        IslandTextField {id:voiceModel;objectName:"settingsJarvisVoiceModel";Layout.fillWidth:true;placeholderText:language.currentIndex===1?"Vosk model folder · blank uses bundled Russian model":"Vosk model folder · blank uses bundled English model";Accessible.name:"Jarvis speech recognition model";onActiveFocusChanged:if(activeFocus)settings.activationRequested()}
        QQC2.Label {
            objectName:"settingsJarvisVoiceModelHelp";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText
            text:recognitionEngine.currentIndex===1?"With Russian + English selected, a custom Vosk folder changes only wake-word detection. Leave it blank to use the bundled model for fast commands when speaking Russian. Whisper handles the rest, including mixed-language sentences.":"A custom Vosk folder selects your existing recognition model in Automatic or Existing Vosk mode. Leave it blank for bundled models. Speech models load when voice is used, and the microphone records only while listening."
        }
    }
}
