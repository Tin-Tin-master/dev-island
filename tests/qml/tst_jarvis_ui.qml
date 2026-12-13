import QtQuick
import QtTest
import "../../panel/full/package/contents/ui" as Island

TestCase {
    id: testCase
    name: "JarvisUi"
    width: 760; height: 680; visible: true
    when: windowShown
    QtObject {
        id: controller
        property bool enabled: true
        property bool running: false
        property bool ready: false
        property bool busy: false
        property bool listening: false
        property bool speaking: false
        property bool speechEnabled: true
        property bool speechActive: false
        property string speechStatus: ""
        readonly property bool hasAssistantReply: messages.some(message => message.role === "assistant" && !!message.text.trim())
        property int speechTests: 0
        property int speechReads: 0
        property int speechStops: 0
        property string status: "Ready for local setup"
        property bool statusError: false
        function busySeconds() {return busy ? 27 : 0;}
        property string transcript: ""
        property string telegramStatus: "Not configured"
        property string microphoneStatus: "Choose a speech model in Settings"
        property string microphonePhase: ""
        property real microphoneLevel: 0
        property real microphonePeak: 0
        property bool microphoneSpeech: false
        property string microphoneDevice: ""
        property bool microphoneTestActive: false
        property string microphoneTestStatus: ""
        property int microphoneTests: 0
        property int microphoneTestStops: 0
        property var microphoneDevices: []
        property string microphoneDevicesStatus: ""
        property string microphoneTarget: ""
        property int microphoneRefreshes: 0
        property bool desktopActionsAvailable: false
        property string desktopActionStatus: ""
        property string recognitionTrace: ""
        property string commandTrace: ""
        property string desktopActionPhase: ""
        property string accessMode: "danger-full-access"
        property string assistantEngine: "hermes"
        property string voiceProvider: "offline"
        property string voiceState: "stopped"
        property string voiceStatus: "Live voice is not connected."
        property int voiceLatencyMs: -1
        property bool conversationActive: false
        property bool fastConversation: false
        property int talkCalls: 0
        property int voiceStarts: 0
        property int voiceStops: 0
        property int listenCalls: 0
        property var messages: []
        property string sent: ""
        property int cancelled: 0
        signal wakeRequested()
        function start() {running = true;ready = true;}
        function stop() {running = false;ready = false;busy = false;listening = false;conversationActive = false;voiceState = "stopped";speechActive = false;speaking = false;speechStatus = "";}
        function testSpeech() {speechTests++;speechActive = true;speaking = true;speechStatus = "Reading local test";return true;}
        function speakLastReply() {speechReads++;speechActive = true;speaking = true;speechStatus = "Reading local reply";return true;}
        function stopSpeech() {speechStops++;speechActive = false;speaking = false;speechStatus = "Local reading stopped";return true;}
        function setListening(on) {listenCalls++;listening = on;return true;}
        function talk() {talkCalls++;speaking = false;speechActive = false;listening = true;return true;}
        function testMicrophone() {microphoneTests++;microphoneTestActive=true;microphonePhase="checking";listening=true;return true;}
        function stopMicrophoneTest() {microphoneTestStops++;microphoneTestActive=false;microphonePhase="off";listening=false;return true;}
        function refreshMicrophoneDevices() {microphoneRefreshes++;return true;}
        function startVoiceConversation() {voiceStarts++;conversationActive = true;voiceState = "listening";voiceStatus = "Gemini Live is listening";listening = true;return true;}
        function stopVoiceConversation() {voiceStops++;conversationActive = false;voiceState = "stopped";voiceStatus = "Live voice stopped";listening = false;return true;}
        function sendText(text) {sent = text;return true;}
        function cancel() {cancelled++;busy = false;speaking = false;speechActive = false;conversationActive = false;voiceState = "stopped";listening = false;}
    }
    Island.JarvisPane {
        id: pane
        anchors.fill: parent
        controller: controller
        resourceSettings: ({animationsEnabled: false})
    }
    Component {id: hudComponent;Island.JarvisSummonOverlay {}}
    Component {id: settingsComponent;Island.JarvisSettings {}}
    function init() {
        controller.assistantEngine = "hermes";
        controller.status = "Ready for local setup";controller.statusError = false;
        controller.enabled = true;controller.running = false;controller.ready = false;controller.busy = false;
        controller.listening = false;controller.speaking = false;controller.sent = "";controller.messages = [];controller.cancelled = 0;
        controller.speechEnabled = true;controller.speechActive = false;controller.speechStatus = "";controller.speechTests = 0;controller.speechReads = 0;controller.speechStops = 0;
        controller.microphoneStatus = "Choose a speech model in Settings";
        controller.microphonePhase="";controller.microphoneLevel=0;controller.microphonePeak=0;controller.microphoneSpeech=false;controller.microphoneDevice="";
        controller.microphoneTestActive=false;controller.microphoneTestStatus="";controller.microphoneTests=0;controller.microphoneTestStops=0;controller.microphoneDevices=[];controller.microphoneDevicesStatus="";controller.microphoneTarget="";controller.microphoneRefreshes=0;
        controller.desktopActionsAvailable=false;controller.desktopActionStatus="";controller.desktopActionPhase="";controller.transcript="";pane.compactView="auto";
        controller.recognitionTrace="";controller.commandTrace="";
        controller.voiceProvider = "offline";controller.voiceState = "stopped";controller.voiceStatus = "Live voice is not connected.";
        controller.voiceLatencyMs = -1;controller.conversationActive = false;controller.voiceStarts = 0;controller.voiceStops = 0;controller.listenCalls = 0;
        controller.fastConversation = false;controller.talkCalls = 0;
        findChild(pane,"jarvisComposer").text = "";
    }
    function test_providerWaitAndErrorStayVisibleInSmallPanel() {
        const oldWidth = testCase.width, oldHeight = testCase.height;
        const status = findChild(pane, "jarvisServiceStatus");
        try {
            testCase.width = 360;testCase.height = 200;
            controller.running = true;controller.ready = true;
            controller.status = "Waiting for Codex to reply.";controller.busy = true;
            tryCompare(status, "visible", true, 1000);
            verify(status.text.indexOf("27 s") >= 0 && status.text.indexOf(controller.status) >= 0);
            const cancel = findChild(pane, "jarvisCancelButton");
            waitForRendering(pane);
            verify(cancel.visible && cancel.mapToItem(pane, 0, cancel.height).y <= pane.height,
                   "Cancel ends at " + cancel.mapToItem(pane, 0, cancel.height).y + " of " + pane.height);
            controller.busy = false;controller.statusError = true;
            controller.status = "Codex could not connect.";
            waitForRendering(pane);verify(status.visible);compare(status.text,controller.status);
            controller.statusError = false;tryCompare(status,"visible",false);
        } finally {testCase.width = oldWidth;testCase.height = oldHeight;}
    }
    function test_historyTailAfterModelReplacement() {
        const oldWidth=testCase.width, oldHeight=testCase.height;
        try {
            testCase.width=651; testCase.height=340;
            controller.running=true; controller.ready=true;
            const list=findChild(pane,"jarvisMessageList");
            const viewport=findChild(pane,"jarvisHistoryViewport");
            const rows=Array.from({length:100}, (_,i)=>({role:"assistant",source:"text",text:"Test "+i}));
            controller.messages=rows;
            wait(160);
            controller.messages=rows.slice(1).concat([{role:"assistant",source:"text",text:"42"}]);
            wait(160);
            const last=list.itemAtIndex(99);
            verify(last!==null,"last row missing. height="+list.height+" position="+list.contentY+" contentHeight="+list.contentHeight);
            const body=findChild(last,"jarvisMessageText");
            verify(body.mapToItem(viewport,0,body.height).y<=viewport.height && body.mapToItem(viewport,0,0).y>=0);
        } finally {testCase.width=oldWidth;testCase.height=oldHeight;}
    }
    function test_compactReplyOpensHistoryAndHonorsVoiceDetailsChoice() {
        const oldWidth=testCase.width, oldHeight=testCase.height;
        try {
            testCase.width=360;testCase.height=200;
            controller.running=true;controller.ready=true;
            const view=findChild(pane,"jarvisHistoryViewport"), button=findChild(pane,"jarvisCompactHistoryButton");
            verify(!view.visible);compare(button.text,"History");
            controller.messages=[{role:"user",source:"text",text:"Привет"},{role:"assistant",source:"text",text:"Привет, Тигран!"}];
            tryCompare(view,"visible",true);compare(button.text,"Voice details");
            waitForRendering(pane);
            const list=findChild(pane,"jarvisMessageList");
            tryVerify(()=>!!list.itemAtIndex(1));
            const body=findChild(list.itemAtIndex(1),"jarvisMessageText");
            verify(body);compare(body.text,"Привет, Тигран!");
            tryVerify(()=>body.mapToItem(view,0,0).y>=0 && body.mapToItem(view,0,body.height).y<=view.height);
            mouseClick(button);verify(!view.visible);
            controller.messages=controller.messages.concat([{role:"assistant",source:"telegram",text:"Еще ответ"}]);
            waitForRendering(pane);verify(!view.visible);verify(findChild(pane,"jarvisDiagnosticDetails").visible);
            mouseClick(button);verify(view.visible);
        } finally {testCase.width=oldWidth;testCase.height=oldHeight;}
    }
    function test_hermesTextProgressWithLiveVoiceSelected() {
        controller.voiceProvider="gemini-live";controller.running=true;controller.ready=true;
        verify(findChild(pane,"jarvisActiveEngine").text.includes("HERMES AGENT"));
        verify(findChild(pane,"jarvisVoiceStartButton").visible);verify(!controller.conversationActive);
        controller.busy=true;controller.commandTrace="Typed command · routing to Hermes";
        controller.status="Hermes is waiting for ChatGPT…";
        const status=findChild(pane,"jarvisServiceStatus");
        verify(status.visible);verify(status.text.includes(controller.status));
        verify(findChild(pane,"jarvisLiveTextCommandTrace").visible);
        compare(controller.voiceStarts,0);
        controller.assistantEngine="codex";
        verify(!findChild(pane,"jarvisLiveTextCommandTrace").visible);
        verify(!findChild(pane,"jarvisActiveEngine").text.includes("HERMES"));
    }
    function test_microphonePhasesMeterAndPlainRecognizedTextStayDistinct() {
        controller.running=true;controller.ready=true;controller.listening=true;
        const phase=findChild(pane,"jarvisMicrophonePhase"), meter=findChild(pane,"jarvisMicrophoneLevel"), fill=findChild(pane,"jarvisMicrophoneLevelFill"), heard=findChild(pane,"jarvisRecognizedText");
        for(const state of [["waiting_wake","Waiting for"],["listening_command","Ready for command"],["hearing","Hearing speech"],["transcribing","Recognizing"],["checking","Checking microphone"],["no_audio","No audio"],["suppressed","paused while speaking"],["error","Microphone error"]]){
            controller.microphonePhase=state[0];verify(phase.text.indexOf(state[1])>=0,state[0]);compare(phase.textFormat,Text.PlainText);
        }
        controller.microphoneLevel=.5;controller.microphonePeak=.8;controller.microphoneSpeech=true;waitForRendering(pane);verify(Math.abs(fill.width-meter.width*.5)<1);
        controller.microphoneLevel=5;waitForRendering(pane);verify(fill.width<=meter.width);controller.microphoneLevel=-1;waitForRendering(pane);compare(fill.width,0);
        controller.transcript="<b>Джарвис, открой YouTube</b>";compare(heard.text,"Heard · "+controller.transcript);compare(heard.textFormat,TextEdit.PlainText);verify(heard.readOnly);verify(heard.selectByMouse);
    }
    function test_microphoneTestIsExplicitStopsAndDoesNotSendACommand() {
        controller.running=true;controller.ready=true;
        const button=findChild(pane,"jarvisTestMicrophoneButton");verify(button.visible);verify(button.enabled);compare(button.text,"Test microphone");
        mouseClick(button);compare(controller.microphoneTests,1);compare(controller.sent,"");compare(controller.listenCalls,0);verify(controller.microphoneTestActive);verify(pane.interacting);compare(button.text,"Stop mic test");
        controller.transcript="открой Firefox";compare(controller.sent,"");mouseClick(button);compare(controller.microphoneTestStops,1);verify(!controller.microphoneTestActive);compare(controller.sent,"");
        controller.busy=true;verify(!button.enabled);controller.busy=false;controller.ready=false;verify(!button.enabled);controller.ready=true;controller.voiceProvider="gemini-live";verify(!button.visible);
    }
    function test_microphoneTestResultPersistsAfterWakeListeningResumes() {
        controller.running=true;controller.ready=true;controller.microphoneTestActive=false;
        controller.microphoneTestStatus="No audio was received. Choose the connected input in Settings and test again.";
        controller.listening=true;controller.microphonePhase="waiting_wake";controller.microphoneStatus="Listening for Jarvis";
        const result=findChild(pane,"jarvisMicrophoneTestStatus");verify(result.visible);verify(result.text.indexOf("No audio was received")>=0);
        compare(result.textFormat,Text.PlainText);compare(result.wrapMode,Text.Wrap);compare(result.elide,Text.ElideNone);
        controller.microphoneStatus="Waiting for the next wake word";verify(result.text.indexOf("No audio was received")>=0);verify(!controller.microphoneTestActive);
        const oldWidth=testCase.width,oldHeight=testCase.height;
        try {
            testCase.width=360;testCase.height=200;waitForRendering(pane);
            const details=findChild(pane,"jarvisDiagnosticDetails");verify(details.visible);verify(result.mapToItem(details,0,0).y>=0);verify(details.mapToItem(pane,details.width,details.height).y<=pane.height);
        } finally {testCase.width=oldWidth;testCase.height=oldHeight;}
    }
    function test_realMicrophoneInputsKeepDraftThroughAsyncRefreshAndDisconnect() {
        controller.running=true;controller.ready=true;
        const settings=createTemporaryObject(settingsComponent,testCase,{controller:controller,width:700});verify(settings);
        settings.setDraft({jarvisEnabled:true,jarvisMicrophoneTarget:"saved.disconnected",jarvisLanguage:"ru"});
        const input=findChild(settings,"settingsJarvisMicrophoneInput"), refresh=findChild(settings,"settingsJarvisRefreshMicrophones");
        tryCompare(input,"currentValue","saved.disconnected");verify(input.currentText.indexOf("Saved input")>=0);
        controller.microphoneDevices=[{id:"alsa_input.usb-headset",name:"USB headset"}];tryCompare(input,"currentValue","saved.disconnected");
        const usb=settings.microphoneInputs.findIndex(item=>item.id==="alsa_input.usb-headset");verify(usb>0);input.currentIndex=usb;input.activated(usb);
        let draft={};settings.appendDraft(draft);compare(draft.jarvisMicrophoneTarget,"alsa_input.usb-headset");compare(draft.jarvisLanguage,"ru");
        mouseClick(refresh);compare(controller.microphoneRefreshes,1);controller.microphoneDevices=[];tryCompare(input,"currentValue","alsa_input.usb-headset");
        controller.microphoneDevicesStatus="<b>PipeWire input enumeration failed</b>";const enumeration=findChild(settings,"settingsJarvisMicrophoneInputsStatus");verify(enumeration.visible);compare(enumeration.text,controller.microphoneDevicesStatus);compare(enumeration.textFormat,Text.PlainText);compare(enumeration.wrapMode,Text.Wrap);
        draft={};settings.appendDraft(draft);compare(draft.jarvisMicrophoneTarget,"alsa_input.usb-headset");
        input.popup.open();tryCompare(settings,"popupOpen",true);input.popup.close();tryCompare(settings,"popupOpen",false);
        input.currentIndex=0;input.activated(0);draft={};settings.appendDraft(draft);compare(draft.jarvisMicrophoneTarget,"");
        controller.ready=false;verify(!refresh.enabled);
        const help=findChild(settings,"settingsJarvisMicrophoneHelp");verify(help.text.indexOf("Talk")>=0);verify(help.text.indexOf("never runs a command")>=0);
        const legacy=createTemporaryObject(settingsComponent,testCase,{width:700});verify(legacy);legacy.setDraft({jarvisEnabled:true,jarvisMicrophoneTarget:"kept.offline"});const saved={};legacy.appendDraft(saved);compare(saved.jarvisMicrophoneTarget,"kept.offline");verify(!findChild(legacy,"settingsJarvisMicrophoneInput").visible);
    }
    function test_compactDiagnosticsKeepTranscriptAndWrappedErrorsReachable() {
        controller.running=true;controller.ready=true;controller.listening=true;controller.microphonePhase="error";
        verify(!findChild(pane,"jarvisCommandTrace").visible);
        controller.recognitionTrace="Speech recognized · 330 ms to transcribe";
        controller.commandTrace="Voice command · desktop request acknowledged · 120 ms";
        controller.microphoneStatus="Input device is unavailable. Choose the connected microphone in Settings and Apply the change. ".repeat(5);
        controller.transcript="Джарвис, открой YouTube и Notion. ".repeat(12);controller.desktopActionPhase="timeout";controller.desktopActionStatus="The selected desktop action timed out; no new command was sent.";
        const oldWidth=testCase.width,oldHeight=testCase.height;
        try {
            for(const size of [[360,200],[360,320],[360,480],[760,680]]){
                testCase.width=size[0];testCase.height=size[1];waitForRendering(pane);
                for(const name of ["jarvisTranscriptViewport","jarvisDiagnosticDetails","jarvisTestMicrophoneButton","jarvisMicrophoneButton","jarvisSendButton"]){
                    const item=findChild(pane,name);verify(item.visible,name);const corner=item.mapToItem(pane,item.width,item.height);verify(corner.x<=pane.width && corner.y<=pane.height,name+" escapes "+size);
                }
                const status=findChild(pane,"jarvisMicrophoneStatus");compare(status.wrapMode,Text.Wrap);compare(status.elide,Text.ElideNone);verify(status.text.indexOf("Choose the connected microphone")>=0);
                const details=findChild(pane,"jarvisDiagnosticDetails");if(pane.shortLayout)verify(details.contentHeight>details.height,"Details must scroll for "+size+": "+details.contentHeight+" / "+details.height);verify(findChild(pane,"jarvisRecognizedText").text.indexOf("YouTube")>=0);
                const action=findChild(pane,"jarvisDesktopActionStatus");verify(action.text.indexOf("Action timed out")>=0);compare(action.textFormat,Text.PlainText);
                for(const name of ["jarvisRecognitionTrace","jarvisCommandTrace"]){
                    const label=findChild(pane,name);verify(label.visible);compare(label.wrapMode,Text.Wrap);compare(label.textFormat,Text.PlainText);
                }
            }
            testCase.width=360;testCase.height=200;waitForRendering(pane);mouseClick(findChild(pane,"jarvisCompactHistoryButton"));verify(findChild(pane,"jarvisHistoryViewport").visible);verify(findChild(pane,"jarvisTranscriptViewport").visible);
        } finally {testCase.width=oldWidth;testCase.height=oldHeight;}
    }
    function test_localActionsRemainAvailableDuringAnUnrelatedBusyTurn() {
        controller.running=true;controller.ready=true;controller.busy=true;
        const composer=findChild(pane,"jarvisComposer"),send=findChild(pane,"jarvisSendButton");composer.text="открой YouTube";verify(!send.enabled);
        controller.desktopActionsAvailable=true;verify(send.enabled);mouseClick(send);compare(controller.sent,"открой YouTube");verify(controller.busy);
        for(const stage of [["selected","Selected action"],["requested","Request sent"],["success","Completed"],["timeout","Action timed out"]]){
            controller.desktopActionPhase=stage[0];controller.desktopActionStatus="YouTube";verify(findChild(pane,"jarvisDesktopActionStatus").text.indexOf(stage[1])>=0);
        }
    }
    function test_recognitionSettingsPersistOfflineChoicesAndKeepPopupInteraction() {
        const settings = createTemporaryObject(settingsComponent,testCase,{width:700});verify(settings);
        settings.setDraft({jarvisEnabled:true,jarvisAssistantEngine:"codex",jarvisLanguage:"ru",jarvisSpeechEngine:"piper-denis",jarvisVoskModelPath:"/fixture/custom-vosk",jarvisFastConversation:true});
        const engine = findChild(settings,"settingsJarvisRecognitionEngine"), pause = findChild(settings,"settingsJarvisRecognitionPause");
        verify(engine);verify(pause);compare(engine.currentIndex,0);compare(pause.value,800);compare(pause.from,500);compare(pause.to,2000);
        compare(engine.model[0],"Automatic");compare(engine.model[1],"Russian + English · local");compare(engine.model[2],"Existing Vosk model");
        const help = findChild(settings,"settingsJarvisVoiceModelHelp"), pauseHelp = findChild(settings,"settingsJarvisRecognitionPauseHelp");
        verify(help.text.indexOf("Automatic")>=0);verify(pauseHelp.text.indexOf("not Codex response time")>=0);
        for(const choice of [[1,"whisper",500],[2,"vosk",2000],[0,"auto",800]]){
            engine.currentIndex=choice[0];pause.value=choice[2];
            const draft={};settings.appendDraft(draft);compare(draft.jarvisRecognitionEngine,choice[1]);compare(draft.jarvisRecognitionPauseMs,choice[2]);
            compare(draft.jarvisVoskModelPath,"/fixture/custom-vosk");compare(draft.jarvisSpeechEngine,"piper-denis");compare(draft.jarvisLanguage,"ru");compare(draft.jarvisFastConversation,true);
            settings.setDraft(draft);compare(engine.currentIndex,choice[0]);compare(pause.value,choice[2]);
            if(choice[0]===1)verify(help.text.indexOf("only wake-word detection")>=0);
        }
        engine.currentIndex=1;pause.value=1100;
        engine.popup.open();tryCompare(settings,"popupOpen",true);engine.popup.close();tryCompare(settings,"popupOpen",false);
        const provider=findChild(settings,"settingsJarvisVoiceProvider");provider.currentIndex=1;verify(!engine.visible);verify(!pause.visible);
        const retained={};settings.appendDraft(retained);compare(retained.jarvisRecognitionEngine,"whisper");compare(retained.jarvisRecognitionPauseMs,1100);
        provider.currentIndex=0;verify(engine.visible);verify(pause.visible);
    }
    function test_transcriptionStatusKeepsStopListeningAvailable() {
        controller.running=true;controller.ready=true;controller.listening=true;controller.microphoneStatus="Transcribing Russian + English locally…";
        const status=findChild(pane,"jarvisMicrophoneStatus"), listen=findChild(pane,"jarvisMicrophoneButton");
        verify(status.visible);verify(status.text.indexOf("Transcribing Russian + English")>=0);verify(listen);verify(listen.visible);verify(listen.enabled);
        compare(listen.text,"Mic on");verify(listen.checked);mouseClick(listen);compare(controller.listenCalls,1);verify(!controller.listening);
    }
    function test_hermesMigrationPreservesLegacyCommandAndPopupDraft() {
        const settings = createTemporaryObject(settingsComponent, testCase, {width:700});
        verify(settings);
        settings.setDraft({jarvisEnabled:true, jarvisCommand:"/old/codex", jarvisModel:"old-model", jarvisLanguage:"ru"});
        const engine = findChild(settings, "settingsJarvisAssistantEngine");
        const hermes = findChild(settings, "settingsJarvisHermesCommand");
        const codex = findChild(settings, "settingsJarvisCommand");
        compare(engine.currentText, "Hermes Agent");
        verify(hermes.visible);verify(!codex.visible);
        hermes.text = "/usr/bin/hermes";
        engine.popup.open();tryCompare(settings, "popupOpen", true);engine.popup.close();tryCompare(settings, "popupOpen", false);
        engine.currentIndex=1;
        verify(codex.visible);verify(!hermes.visible);compare(codex.text, "/old/codex");
        const draft = {};settings.appendDraft(draft);
        compare(draft.jarvisAssistantEngine, "codex");compare(draft.jarvisHermesCommand, "/usr/bin/hermes");
        compare(draft.jarvisCommand, "/old/codex");compare(draft.jarvisModel, "old-model");
        engine.currentIndex=0;settings.appendDraft(draft);settings.setDraft(draft);compare(draft.jarvisAssistantEngine,"hermes");
        compare(draft.jarvisLanguage,"ru");compare(hermes.text,"/usr/bin/hermes");
    }
    function test_hermesHoldsSecondChatUntilCurrentTurnCompletes() {
        controller.running=true;controller.ready=true;
        const talk = findChild(pane,"jarvisTalkButton");verify(talk.visible);verify(talk.enabled);
        controller.busy=true;controller.fastConversation=true;verify(!talk.enabled);
        const send = findChild(pane, "jarvisSendButton"), composer = findChild(pane, "jarvisComposer");
        verify(findChild(pane,"jarvisActiveEngine").text.indexOf("HERMES AGENT")>=0);
        composer.text="Next question";verify(!send.enabled);compare(composer.text,"Next question");
        controller.busy=false;verify(send.enabled);mouseClick(send);compare(controller.sent,"Next question");
    }
    function test_fastConversationSettingsAreOptInAndRetainOtherChoices() {
        const settings = createTemporaryObject(settingsComponent,testCase,{width:700});verify(settings);
        settings.setDraft({jarvisEnabled:true,jarvisSpeechEngine:"piper-gor",jarvisLanguage:"ru",jarvisVoskModelPath:"/fixture/custom-vosk"});
        const fast = findChild(settings,"settingsJarvisFastConversation");verify(fast);verify(!fast.checked);
        fast.checked = true;let draft = {};settings.appendDraft(draft);
        compare(draft.jarvisFastConversation,true);compare(draft.jarvisSpeechEngine,"piper-gor");compare(draft.jarvisLanguage,"ru");compare(draft.jarvisVoskModelPath,"/fixture/custom-vosk");
        settings.setDraft(draft);verify(fast.checked);
        const provider = findChild(settings,"settingsJarvisVoiceProvider");provider.currentIndex = 1;verify(!fast.visible);
        draft = {};settings.appendDraft(draft);compare(draft.jarvisFastConversation,true); // Switching provider does not erase the offline preference.
    }
    function test_fastConversationAcceptsFollowUpsAndTalkDuringSpeech() {
        controller.assistantEngine = "codex";
        controller.running = true;controller.ready = true;controller.busy = true;
        const composer = findChild(pane,"jarvisComposer"), send = findChild(pane,"jarvisSendButton"), talk = findChild(pane,"jarvisTalkButton");
        composer.text = "A follow-up";verify(!send.enabled);verify(!talk.visible);
        controller.fastConversation = true;waitForRendering(pane);verify(send.enabled);verify(talk.visible);verify(talk.enabled);
        mouseClick(send);compare(controller.sent,"A follow-up");compare(composer.text,"");verify(controller.busy);
        controller.speaking = true;controller.speechActive = true;waitForRendering(pane);
        compare(talk.text,"Interrupt / Talk");mouseClick(talk);compare(controller.talkCalls,1);verify(!controller.speaking);verify(controller.listening);verify(controller.busy);
        controller.voiceProvider = "gemini-live";composer.text = "Must remain guarded";waitForRendering(pane);verify(!talk.visible);verify(!send.enabled);
    }
    function test_fastConversationTalkFitsNarrowPages() {
        controller.assistantEngine = "codex";
        controller.running = true;controller.ready = true;controller.fastConversation = true;
        const oldWidth = testCase.width, oldHeight = testCase.height;
        try {
            for(const size of [[360,200],[360,480],[760,680]]){
                testCase.width = size[0];testCase.height = size[1];waitForRendering(pane);
                const talk = findChild(pane,"jarvisTalkButton"), testVoice = findChild(pane,"jarvisTestSpeechButton");
                verify(talk.visible);verify(testVoice.visible);
                for(const button of [talk,testVoice]){
                    verify(button.mapToItem(pane,0,0).x>=0);verify(button.mapToItem(pane,button.width,button.height).x<=pane.width);verify(button.mapToItem(pane,button.width,button.height).y<=pane.height);
                }
                controller.speaking = true;controller.busy = true;waitForRendering(pane);verify(talk.enabled);verify(talk.mapToItem(pane,talk.width,talk.height).x<=pane.width);
                controller.speaking = false;controller.busy = false;
            }
        } finally {testCase.width = oldWidth;testCase.height = oldHeight;}
    }
    function test_textUsesNativeFieldAndSends() {
        const start = findChild(pane,"jarvisStartButton");verify(start.visible);mouseClick(start);
        verify(controller.running);
        const composer = findChild(pane,"jarvisComposer");verify(composer.enabled);
        mouseClick(composer,30,20);keyClick(Qt.Key_H);keyClick(Qt.Key_I);
        compare(composer.text,"hi");verify(pane.focused);
        keyClick(Qt.Key_Return,Qt.ControlModifier);
        compare(controller.sent,"hi");compare(composer.text,"");
    }
    function test_localVoiceTestAndLastReplyReadWithoutOpeningTheMicrophone() {
        controller.running = true;controller.ready = true;
        const test = findChild(pane,"jarvisTestSpeechButton"), read = findChild(pane,"jarvisReadReplyButton"), stop = findChild(pane,"jarvisStopSpeechButton");
        verify(test.visible);verify(test.enabled);verify(read.visible);verify(!read.enabled);verify(!stop.visible);
        mouseClick(test);compare(controller.speechTests,1);compare(controller.listenCalls,0);verify(stop.visible);verify(!test.visible);verify(pane.interacting);
        controller.busy = true;mouseClick(stop);compare(controller.speechStops,1);verify(controller.busy);compare(controller.cancelled,0);verify(!controller.speaking);
        controller.busy = false;controller.messages = [{role:"assistant",source:"text",text:"Բարև, Ջարվիս"}];
        verify(read.enabled);mouseClick(read);compare(controller.speechReads,1);compare(controller.listenCalls,0);verify(stop.visible);mouseClick(stop);
        controller.speechStatus = "<b>Local voice error</b>";const status = findChild(pane,"jarvisLocalSpeechStatus");
        compare(status.text,"<b>Local voice error</b>");compare(status.textFormat,Text.PlainText);
        controller.speechEnabled = false;verify(!test.enabled);verify(!read.enabled);
        controller.speechEnabled = true;controller.ready = false;verify(!test.enabled);verify(!read.enabled);
        controller.voiceProvider = "gemini-live";verify(!test.visible);verify(!read.visible);verify(!stop.visible);
    }
    function test_russianLanguageAndVoiceKeepCustomRecognitionAndOtherSelections() {
        const settings = createTemporaryObject(settingsComponent,testCase,{width:720});verify(settings);
        settings.setDraft({jarvisEnabled:true,jarvisVoiceProvider:"offline",jarvisSpeechEnabled:true,jarvisSpeechEngine:"piper-gor",jarvisVoskModelPath:"/fixture/custom-vosk"});
        const language = findChild(settings,"settingsJarvisLanguage"), engine = findChild(settings,"settingsJarvisSpeechEngine"), voiceModel = findChild(settings,"settingsJarvisVoiceModel");
        compare(language.currentIndex,0);compare(engine.currentIndex,1);compare(voiceModel.text,"/fixture/custom-vosk");
        language.currentIndex = 1;engine.currentIndex = 2;
        const draft = {};settings.appendDraft(draft);compare(draft.jarvisLanguage,"ru");compare(draft.jarvisSpeechEngine,"piper-denis");compare(draft.jarvisVoskModelPath,"/fixture/custom-vosk");
        settings.setDraft(draft);compare(language.currentIndex,1);compare(engine.currentIndex,2);verify(voiceModel.placeholderText.indexOf("Russian")>=0);
        const provider = findChild(settings,"settingsJarvisVoiceProvider");provider.currentIndex = 1;verify(!language.visible);
        const retained = {};settings.appendDraft(retained);compare(retained.jarvisLanguage,"ru");compare(retained.jarvisSpeechEngine,"piper-denis");compare(retained.jarvisVoskModelPath,"/fixture/custom-vosk");
        provider.currentIndex = 0;language.currentIndex = 0;engine.currentIndex = 1;
        const restored = {};settings.appendDraft(restored);compare(restored.jarvisLanguage,"default");compare(restored.jarvisSpeechEngine,"piper-gor");
        language.popup.open();tryCompare(settings,"popupOpen",true);language.popup.close();tryCompare(settings,"popupOpen",false);
    }
    function test_localSpeechSettingsKeepLegacyDefaultsAndPersistGorSelection() {
        const settings = createTemporaryObject(settingsComponent,testCase,{width:720});verify(settings);
        settings.setDraft({jarvisEnabled:true,jarvisVoiceProvider:"offline",jarvisSpeechEnabled:true});
        const engine = findChild(settings,"settingsJarvisSpeechEngine"), read = findChild(settings,"settingsJarvisReadTextReplies");
        compare(engine.currentIndex,0);verify(!read.checked);verify(engine.visible);verify(engine.enabled);
        engine.currentIndex = 1;read.checked = true;
        const draft = {};settings.appendDraft(draft);compare(draft.jarvisSpeechEngine,"piper-gor");compare(draft.jarvisReadTextReplies,true);
        settings.setDraft(draft);compare(engine.currentIndex,1);verify(read.checked);
        findChild(settings,"settingsJarvisSpeech").checked = false;verify(!engine.enabled);verify(!read.enabled);
        findChild(settings,"settingsJarvisVoiceProvider").currentIndex = 1;verify(!engine.visible);
        const retained = {};settings.appendDraft(retained);compare(retained.jarvisSpeechEngine,"piper-gor");compare(retained.jarvisReadTextReplies,true);
    }
    function test_localSpeechStatusPreservesMicrophoneFailureFeedback() {
        controller.running = true;controller.ready = true;
        controller.speechStatus = "Local speech is idle.";controller.microphoneStatus = "Vosk model is missing";
        const voice = findChild(pane,"jarvisLocalSpeechStatus"), microphone = findChild(pane,"jarvisMicrophoneStatus");
        verify(voice.visible);compare(voice.text,"Local speech is idle.");verify(microphone.visible);verify(microphone.text.indexOf("Vosk model is missing")>=0);
        const oldWidth = testCase.width, oldHeight = testCase.height;
        try {
            testCase.width = 360;testCase.height = 200;waitForRendering(pane);
            for(const label of [voice,microphone]){
                verify(label.visible);verify(label.mapToItem(pane,0,label.height).y<=pane.height);
            }
            const send = findChild(pane,"jarvisSendButton");verify(send.mapToItem(pane,send.width,send.height).y<=pane.height);
        } finally {testCase.width = oldWidth;testCase.height = oldHeight;}
    }
    function test_localSpeechControlsRemainInsideCompactPages() {
        controller.running = true;controller.ready = true;controller.messages = [{role:"assistant",source:"text",text:"Բարև"}];
        const oldWidth = testCase.width, oldHeight = testCase.height;
        try {
            for(const height of [400,320,220,200]){
                testCase.width = 360;testCase.height = height;
                for(const reading of [false,true]){
                    controller.speechActive = reading;controller.speaking = reading;controller.speechStatus = reading ? "Reading local reply." : "Local speech is idle.";waitForRendering(pane);
                    const names = reading ? ["jarvisStopSpeechButton","jarvisMicrophoneButton","jarvisSendButton","jarvisCancelButton"] : ["jarvisTestSpeechButton","jarvisReadReplyButton","jarvisMicrophoneButton","jarvisSendButton"];
                    let previous = null;
                    for(const name of names){
                        const button = findChild(pane,name);verify(button.visible);const point = button.mapToItem(pane,0,0);
                        verify(point.x>=0 && point.y>=0,name+" starts outside "+height+"px page");
                        verify(point.x+button.width<=pane.width,name+" exceeds compact width");
                        verify(point.y+button.height<=pane.height,name+" exceeds "+height+"px page");
                        if(previous && point.y===previous.y)verify(point.x>=previous.x+previous.width,name+" overlaps prior control");
                        previous = {x:point.x,y:point.y,width:button.width};
                    }
                }
            }
        } finally {testCase.width = oldWidth;testCase.height = oldHeight;}
    }
    function test_liveConversationStartsWithoutWakeAndStopsExplicitly() {
        controller.voiceProvider = "gemini-live";controller.running = true;controller.ready = true;
        const start = findChild(pane,"jarvisVoiceStartButton");verify(start.visible);verify(start.enabled);verify(!controller.listening);
        mouseClick(start);compare(controller.voiceStarts,1);compare(controller.listenCalls,0);verify(controller.conversationActive);
        verify(pane.interacting);verify(!start.visible);verify(!findChild(pane,"jarvisMicrophoneButton").visible);
        const stop = findChild(pane,"jarvisVoiceStopButton");verify(stop.visible);mouseClick(stop);
        compare(controller.voiceStops,1);verify(!controller.conversationActive);verify(!controller.listening);
        verify(findChild(pane,"jarvisMicrophoneButton").visible);verify(!findChild(pane,"jarvisPageHud").animationRunning);
        controller.ready = false;verify(!start.enabled);
    }
    function test_liveStatusAndTimingDoNotImplyAnActiveMicrophone() {
        controller.voiceProvider = "gemini-live";controller.running = true;controller.ready = true;
        controller.voiceState = "playback";controller.voiceStatus = "Typed answer";controller.voiceLatencyMs = 88;
        verify(!controller.conversationActive);verify(findChild(pane,"jarvisVoiceStartButton").visible);
        const timing = findChild(pane,"jarvisVoiceLatency");verify(timing.visible);verify(timing.text.indexOf("88 ms")>=0);
        const status = findChild(pane,"jarvisVoiceStatus");
        for(const state of ["connecting","listening","processing","playback","missing-key","quota","stopped","error"]){
            controller.voiceState = state;controller.voiceStatus = "<b>"+state+"</b>";
            compare(status.text,"<b>"+state+"</b>");compare(status.textFormat,Text.PlainText);
        }
        controller.conversationActive = true;controller.voiceState = "error";
        const stop = findChild(pane,"jarvisVoiceStopButton");verify(stop.visible);verify(stop.enabled);mouseClick(stop);
        compare(controller.voiceStops,1);verify(!controller.conversationActive);
    }
    function test_providerSettingsRoundTripWithoutAKeyField() {
        const settings = createTemporaryObject(settingsComponent,testCase,{width:720});verify(settings);
        settings.setDraft({jarvisEnabled:true,jarvisVoiceProvider:"offline",jarvisGeminiIdleSeconds:25,jarvisAccessMode:"danger-full-access"});
        const provider = findChild(settings,"settingsJarvisVoiceProvider");compare(provider.currentIndex,0);
        provider.currentIndex = 1;verify(findChild(settings,"settingsJarvisGeminiFreeTier").visible);
        const idle = findChild(settings,"settingsJarvisGeminiIdle");compare(idle.from,10);compare(idle.to,120);idle.value = 40;
        const draft = {};settings.appendDraft(draft);
        compare(draft.jarvisVoiceProvider,"gemini-live");compare(draft.jarvisGeminiModel,"gemini-3.8-live");compare(draft.jarvisGeminiIdleSeconds,40);
        verify(!("apiKey" in draft));verify(!("GEMINI_API_KEY" in draft));verify(!("GOOGLE_API_KEY" in draft));
        verify(!findChild(settings,"settingsJarvisApiKey"));
    }
    function test_liveControlsRemainInsideCompactPages() {
        controller.voiceProvider = "gemini-live";controller.running = true;controller.ready = true;
        const oldWidth = testCase.width, oldHeight = testCase.height;
        try {
            for(const height of [400,320,220,200]){
                testCase.width = 360;testCase.height = height;
                for(const active of [false,true]){
                    controller.conversationActive = active;controller.listening = active;waitForRendering(pane);
                    const voice = findChild(pane,active?"jarvisVoiceStopButton":"jarvisVoiceStartButton");verify(voice.visible);
                    verify(voice.mapToItem(pane,voice.width,voice.height).x<=pane.width);
                    verify(voice.mapToItem(pane,voice.width,voice.height).y<=pane.height);
                    const send = findChild(pane,"jarvisSendButton");
                    verify(send.mapToItem(pane,send.width,send.height).x<=pane.width);
                    verify(send.mapToItem(pane,send.width,send.height).y<=pane.height,"Send escaped "+height+"px live page; active="+active+", bottom="+send.mapToItem(pane,send.width,send.height).y);
                }
            }
        } finally {testCase.width = oldWidth;testCase.height = oldHeight;}
    }
    function test_readOnlyTranscriptAndBusyControls() {
        controller.running = true;
        controller.messages = [{role:"assistant",text:"<b>Plain text</b>",source:"telegram"}];
        const history = findChild(pane,"jarvisMessageList");tryCompare(history,"count",1);
        const body = findChild(pane,"jarvisMessageText");verify(body);verify(body.readOnly);
        compare(body.text,"<b>Plain text</b>");compare(body.textFormat,TextEdit.PlainText);
        controller.busy = true;verify(!findChild(pane,"jarvisSendButton").enabled);
        waitForRendering(pane);mouseClick(findChild(pane,"jarvisCancelButton"));compare(controller.cancelled,1);verify(!controller.busy);
    }
    function test_microphoneControlIsExplicitAndMotionRespectsPreference() {
        controller.running = true;
        verify(!controller.listening);
        mouseClick(findChild(pane,"jarvisMicrophoneButton"));verify(controller.listening);
        const hud = findChild(pane,"jarvisPageHud");verify(!hud.animationRunning);
        controller.listening = false;controller.busy = true;verify(!hud.animationRunning);
        controller.busy = false;
    }
    function test_visualAndCompactLayout() {
        controller.running = true;
        controller.messages = [{role:"user",text:"Jarvis, show me what is running.",source:"text"},{role:"assistant",text:"All three channels share this conversation. Your microphone and Telegram bot are configured in Settings.",source:"text"}];
        waitForRendering(pane);
        const oldHeight = testCase.height, oldWidth = testCase.width;
        for (const size of [[760,400],[360,320],[360,220],[360,200]]) {
            testCase.width = size[0];testCase.height = size[1];waitForRendering(pane);
            const send = findChild(pane,"jarvisSendButton");
            verify(send.mapToItem(pane,0,send.height).y <= pane.height);
            verify(send.mapToItem(pane,send.width,0).x <= pane.width);
            const microphone = findChild(pane,"jarvisMicrophoneButton");
            verify(microphone.mapToItem(pane,0,microphone.height).y <= pane.height);
            controller.busy = true;waitForRendering(pane);
            const cancel = findChild(pane,"jarvisCancelButton");
            verify(cancel.mapToItem(pane,0,cancel.height).y <= pane.height);
            verify(cancel.mapToItem(pane,cancel.width,0).x <= pane.width);
            controller.busy = false;
        }
        testCase.height = oldHeight;testCase.width = oldWidth;
    }
    function test_visibleHudKeepsItsExitFade() {
        controller.running=true;
        const fresh=createTemporaryObject(hudComponent,testCase,{controller:controller,active:true,animationsEnabled:true,width:360,height:116});verify(fresh);
        // Visibility follows exact endpoints. QtTest's numeric comparison also
        // accepts the penultimate frame of an OutCubic animation.
        tryVerify(() => fresh.reveal === 1);fresh.active=false;verify(fresh.visible);compare(fresh.reveal,1);
        tryVerify(()=>fresh.reveal>0 && fresh.reveal<1);verify(fresh.visible);verify(fresh.animationRunning);
        tryVerify(() => fresh.reveal === 0);verify(!fresh.visible);verify(!fresh.animationRunning);
    }
    function test_hiddenHudClearsItsAnimationSynchronously() {
        const hud=findChild(pane,"jarvisPageHud");pane.resourceSettings=({animationsEnabled:true});controller.running=true;controller.busy=true;
        try {
            controller.wakeRequested();compare(hud.reveal,0);tryVerify(()=>hud.reveal>0 && hud.reveal<1);verify(hud.animationRunning);
            pane.visible=false;verify(!hud.visible);compare(hud.reveal,0);verify(!hud.animationRunning);
        } finally {controller.busy=false;pane.visible=true;pane.resourceSettings=({animationsEnabled:false});}
    }
    function test_hudShowsWorkAndSpeechBeforeTheContinuousMicrophone() {
        const hud=findChild(pane,"jarvisPageHud");controller.running=true;controller.listening=true;controller.microphonePhase="waiting_wake";
        verify(hud.phase.indexOf("Waiting for")>=0);controller.busy=true;compare(hud.phase,"Thinking");controller.speaking=true;compare(hud.phase,"Speaking");
        controller.desktopActionPhase="executing";compare(hud.phase,"Executing desktop action");controller.microphoneTestActive=true;compare(hud.phase,"Checking microphone");
        controller.microphoneTestActive=false;controller.desktopActionPhase="requested";controller.speaking=false;compare(hud.phase,"Thinking");
        controller.busy=false;verify(hud.phase.indexOf("Waiting for")>=0);controller.desktopActionPhase="";
        for(const phase of [["listening_command","Ready for command"],["hearing","Hearing speech"],["transcribing","Recognizing speech"],["no_audio","No audio detected"]]){controller.microphonePhase=phase[0];compare(hud.phase,phase[1]);}
        controller.microphonePhase="";compare(hud.phase,"Listening");
    }
    function test_hudStopsWhenHiddenOrDisabled() {
        const hud = findChild(pane,"jarvisPageHud");
        pane.resourceSettings = ({animationsEnabled:true});
        controller.running = true;controller.busy = true;
        tryCompare(hud,"animationRunning",true);
        controller.enabled = false;
        tryCompare(hud,"animationRunning",false);
        controller.enabled = true;
        tryCompare(hud,"animationRunning",true);
        pane.visible = false;wait(300);
        verify(!hud.animationRunning);
        controller.busy = false;pane.visible = true;wait(300);
        pane.resourceSettings = ({animationsEnabled:false});
    }
    function test_firstCreationAndRepeatedWakeAnimateOnlyTheNewHud() {
        const fresh = createTemporaryObject(hudComponent,testCase,{controller:controller,active:true,animationsEnabled:true,width:360,height:116});
        verify(fresh);tryVerify(() => fresh.animationRunning);verify(fresh.reveal < 1);
        tryCompare(fresh,"reveal",1);
        const hud = findChild(pane,"jarvisPageHud");
        pane.resourceSettings = ({animationsEnabled:true});
        controller.running = true;wait(300);
        controller.wakeRequested();compare(hud.reveal,0);tryVerify(() => hud.animationRunning);
        tryCompare(hud,"reveal",1);
        pane.resourceSettings = ({animationsEnabled:false});
        controller.wakeRequested();compare(hud.reveal,1);verify(!hud.animationRunning);
    }
    function test_speakingCanBeCancelledAfterTheAnswer() {
        controller.running = true;controller.busy = false;controller.speaking = true;
        const cancel = findChild(pane,"jarvisCancelButton");waitForRendering(pane);
        verify(cancel.visible);verify(pane.interacting);mouseClick(cancel);
        compare(controller.cancelled,1);verify(!controller.speaking);
    }
    function test_idleHudDoesNotAnimate() {
        const hud = findChild(pane,"jarvisPageHud");verify(!hud.animationRunning);
    }
}
