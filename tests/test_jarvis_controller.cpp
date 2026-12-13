#include "JarvisController.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#include <chrono>
#include <iostream>
#include <thread>
#include <signal.h>
#include <unistd.h>

namespace {
void output(const QJsonObject &event){std::cout<<QJsonDocument(event).toJson(QJsonDocument::Compact).constData()<<'\n'<<std::flush;}
int fixture(const QStringList &arguments){
    const auto index=arguments.indexOf("--config");if(index<0)return 2;
    QFile file(arguments.value(index+1));if(!file.open(QIODevice::ReadOnly))return 3;
    const auto config=QJsonDocument::fromJson(file.readAll()).object();file.close();
    const auto scenario=config["command"].toString();
    QFile count(config["stateDirectory"].toString()+"/launches");
    if(count.open(QIODevice::WriteOnly|QIODevice::Append)){count.write("launch\n");count.close();}
    if(scenario=="owner-busy")return 75;
    if(scenario=="oversized"){std::cout<<std::string(70000,'x')<<'\n'<<std::flush;}
    else if(scenario=="partial-ready"){
        std::cout<<"{\"event\":\"rea"<<std::flush;std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::cout<<"dy\",\"protocol\":1}\n"<<std::flush;
    }else if(scenario!="silent")output({{"event","ready"},{"protocol",scenario=="wrong-protocol"?2:1}});
    std::cerr<<"FIXTURE_PRIVATE_STDERR_SHOULD_NOT_REACH_UI\n"<<std::flush;
    std::string line;
    while(std::getline(std::cin,line)){
        const auto request=QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();const auto action=request["action"].toString();
        QFile commands(config["stateDirectory"].toString()+"/commands");
        if(commands.open(QIODevice::WriteOnly|QIODevice::Append))commands.write(QJsonDocument(request).toJson(QJsonDocument::Compact)+'\n');
        if(action=="shutdown"){
            if(scenario=="ignore-shutdown")std::this_thread::sleep_for(std::chrono::seconds(30));
            return 0;
        }
        if(action=="text"){
            const auto text=request["text"].toString();
            output({{"event","busy"},{"value",true}});
            output({{"event","message"},{"role","user"},{"source","text"},{"text",text},{"id",request["id"]}});
            if(text=="hold-provider"){
                output({{"event","status"},{"channel","engine"},{"state","progress"},{"message","Waiting for the provider."}});
                continue;
            }
            if(text=="hold")continue;
            if(text=="steer-failure"){
                output({{"event","error"},{"message","Follow-up rejected; original task is still active"},{"id",request["id"]}});continue;
            }
            if(text=="failure")output({{"event","error"},{"message","Fixture request failed"},{"id",request["id"]}});
            else if(text=="live text"){
                output({{"event","status"},{"channel","voice"},{"state","processing"},{"active",false},{"message","Gemini text fixture"}});
                output({{"event","status"},{"channel","voice"},{"state","playback"},{"active",false},{"latencyMs",85},{"message","Gemini text answer"}});
                output({{"event","message"},{"role","assistant"},{"source","text"},{"text","Gemini text answer"}});
            }
            else if(text.startsWith("trace-fixture ")){
                const auto events=QJsonDocument::fromJson(text.sliced(14).toUtf8()).array();
                for(const auto &event:events)output(event.toObject());
            }
            else if(text.startsWith("desktop-")){
                const auto id=text=="desktop-next"?"00000000-0000-0000-0000-000000000002":"00000000-0000-0000-0000-000000000001";
                QJsonObject event{{"event","desktop_action"},{"requestId",id},{"sequence",text=="desktop-next"?2:1},{"action","open_section"},{"target",text=="desktop-next"?"youtube":"telegram"}};
                if(text=="desktop-invalid-target")event["target"]="telegram; arbitrary-shell";
                if(text=="desktop-invalid-sequence")event["sequence"]=true;
                output(event);if(text=="desktop-duplicate")output(event);
            }
            else if(text=="check-finished"){
                output({{"event","microphone_check"},{"state","finished"},{"active",false},{"reason","no_audio"},{"message","No audio reached the selected microphone."}});
                output({{"event","status"},{"channel","microphone"},{"state","listening"},{"phase","waiting_wake"},{"active",true},{"message","Waiting for Jarvis"}});
            }
            else if(text=="input-meter"){
                output({{"event","microphone_level"},{"level",.25},{"peak",.5},{"speech",true},{"phase","hearing"},{"device","alsa_input.test"}});
                output({{"event","microphone_level"},{"level",-1},{"peak",true},{"speech","false"},{"phase","invalid"}});
            }
            else if(text.startsWith("capture-")){
                QJsonObject event{{"event","status"},{"channel","microphone"},{"state","transcribing"},{"message",text}};
                if(text=="capture-active")event["active"]=true;
                else if(text=="capture-stopped")event["active"]=false;
                else if(text=="capture-explicit-stop"){event["state"]="listening";event["active"]=false;}
                else if(text=="capture-invalid-active")event["active"]="true";
                else if(text=="capture-legacy-listening")event["state"]="listening";
                else if(text=="capture-legacy-invalid-active"){event["state"]="recording";event["active"]="false";}
                output(event);
            }
            else if(text=="history"){
                for(int i=0;i<120;++i)output({{"event","message"},{"role","assistant"},{"source","telegram"},{"text",QString(8000,'a')}});
            }else output({{"event","message"},{"role","assistant"},{"source","text"},{"text","Answer: "+text}});
            if(text=="wake"){
                output({{"event","transcript"},{"text","Jarvis, hello"}});
                output({{"event","wake"},{"source","microphone"},{"word","Jarvis"}});
            }
            output({{"event","busy"},{"value",false}});
        }else if(action=="microphone_check"){
            output({{"event","microphone_check"},{"state","starting"},{"active",true}});
            output({{"event","microphone_check"},{"state","recognized"},{"active",true},{"text","Открывай Telegram"},{"device","alsa_input.test"}});
        }else if(action=="microphone_check_cancel"){
            output({{"event","microphone_check"},{"state","cancelled"},{"active",false}});
        }else if(action=="microphone_devices"){
            output({{"event","microphone_devices"},{"devices",QJsonArray{QJsonObject{{"id","alsa_input.test"},{"name","Built-in microphone"}}}},{"error",""}});
        }else if(action=="talk"){
            output({{"event","speaking"},{"value",false}});
            output({{"event","status"},{"channel","speech"},{"state","stopped"},{"message","Reading interrupted for speech input"}});
            output({{"event","status"},{"channel","microphone"},{"state","recording"},{"message","Listening for the next sentence"}});
        }else if(action=="listen"){
            output({{"event","status"},{"channel","microphone"},{"state",request["enabled"].toBool()?"listening":"idle"},{"message","Fixture microphone"}});
        }else if(action=="speak" || action=="speech_test"){
            if(scenario=="speech-unavailable"){
                output({{"event","status"},{"channel","speech"},{"state","unavailable"},{"message","Local voice is unavailable"}});
            }else{
                output({{"event","status"},{"channel","speech"},{"state","starting"},{"message","Starting local voice fixture"}});
                output({{"event","speaking"},{"value",true}});
                output({{"event","status"},{"channel","speech"},{"state","playing"},{"message","Local voice fixture"}});
                output({{"event","status"},{"channel","speech"},{"state","unrecognized-local-phase"},{"message","Must not replace valid speech state"}});
            }
        }else if(action=="speech_stop"){
            output({{"event","speaking"},{"value",false}});
            output({{"event","status"},{"channel","speech"},{"state","stopped"},{"message","Local reading stopped"}});
        }else if(action=="voice_start"){
            if(scenario=="voice-missing-key" || scenario=="voice-quota"){
                output({{"event","status"},{"channel","voice"},{"state",scenario=="voice-quota"?"quota":"missing-key"},{"active",false},{"message",scenario=="voice-quota"?"Free-tier quota reached; no fallback.":"Add GEMINI_API_KEY to the selected local file."}});
            }else{
                for(const auto &state:{QString("connecting"),QString("listening"),QString("processing"),QString("playback")})
                    output({{"event","status"},{"channel","voice"},{"state",state},{"active",true},{"message","Fixture "+state},{"latencyMs",state=="playback"?QJsonValue(123):QJsonValue()}});
                output({{"event","status"},{"channel","microphone"},{"state","live"},{"message","Live microphone fixture"}});
                // Invalid timing/state payloads cannot replace the last valid value.
                output({{"event","status"},{"channel","voice"},{"state","playback"},{"active",true},{"latencyMs",600001}});
                output({{"event","status"},{"channel","voice"},{"state","playback"},{"active",true},{"latencyMs",1.5}});
                output({{"event","status"},{"channel","voice"},{"state","unrecognized-phase"},{"active",true},{"latencyMs",999}});
                if(scenario=="voice-playback-error")output({{"event","status"},{"channel","voice"},{"state","error"},{"active",true},{"message","Speaker unavailable; microphone is still active."}});
            }
        }else if(action=="voice_stop"){
            output({{"event","status"},{"channel","voice"},{"state","stopped"},{"active",false},{"message","Live voice stopped"}});
            output({{"event","status"},{"channel","microphone"},{"state","idle"}});
        }else if(action=="cancel"){
            output({{"event","busy"},{"value",false}});
            if(scenario=="provider-progress")output({{"event","status"},{"channel","engine"},{"state","progress"},{"message","Late progress"}});
            output({{"event","status"},{"channel","voice"},{"state","stopped"},{"active",false},{"message","Live voice cancelled"}});
            output({{"event","speaking"},{"value",false}});
        }
        else if(action=="reset")output({{"event","cleared"}});
    }
    return 0;
}
}

class JarvisControllerTests:public QObject {
    Q_OBJECT
    QTemporaryDir temp;
    JarvisOptions options(const QString &name){
        JarvisOptions result;result.pythonExecutable=QCoreApplication::applicationFilePath();result.pythonArguments={"--jarvis-fixture"};
        result.stateDirectory=temp.filePath(name);result.serviceScript=temp.filePath("service.py");
        QFile script(result.serviceScript);if(script.open(QIODevice::WriteOnly))script.write("# fixture\n");
        result.startupTimeoutMs=500;result.shutdownTimeoutMs=100;result.ownerRetryMs=20;result.maximumOwnerRetries=2;
        return result;
    }
    QVariantMap preferences(QString command={}){return {{"jarvisEnabled",true},{"jarvisCommand",command},{"jarvisAccessMode","danger-full-access"},{"jarvisTelegramEnabled",false},{"jarvisMicrophoneEnabled",false}};}
    int launches(const JarvisOptions &o){QFile count(o.stateDirectory+"/launches");return count.open(QIODevice::ReadOnly)?count.readAll().count('\n'):0;}
    QList<QJsonObject> commands(const JarvisOptions &o,const QString &action){
        QList<QJsonObject> result;QFile file(o.stateDirectory+"/commands");if(!file.open(QIODevice::ReadOnly))return result;
        for(const auto &line:file.readAll().split('\n')){const auto item=QJsonDocument::fromJson(line).object();if(item["action"]==action)result.append(item);}return result;
    }
private slots:
    void manualTalkWithHermesDoesNotRequireStreamingOrEnableSteering() {
        const auto o=options("hermes-talk");JarvisController c("items.json",o);
        c.configure(preferences(),true);QTRY_VERIFY(c.ready());QVERIFY(!c.fastConversation());
        QVERIFY(c.talk());QTRY_VERIFY(c.listening());
        QVERIFY(c.sendText("hold"));QTRY_VERIFY(c.busy());
        QVERIFY(!c.sendText("next"));QVERIFY(!c.talk());
        c.cancel();QTRY_VERIFY(!c.busy());QVERIFY(c.talk());
    }
    void hermesDefaultAndLegacySelectionReachTheWorker() {
        const auto o=options("backend-choice");JarvisController c("items.json",o);auto p=preferences("/old/codex");
        p["jarvisHermesCommand"]="/custom/hermes";
        p["jarvisFastConversation"]=true;
        for (const auto &engine : {QString("hermes"), QString("codex")}) {
            if (engine=="codex")p["jarvisAssistantEngine"]=engine;
            c.configure(p,true);QTRY_VERIFY(c.ready());QCOMPARE(c.assistantEngine(),engine);
            const auto files=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(files.size(),1);
            QFile config(QDir(o.stateDirectory).filePath(files.first()));QVERIFY(config.open(QIODevice::ReadOnly));
            const auto data=QJsonDocument::fromJson(config.readAll()).object();
            QCOMPARE(data["assistantEngine"].toString(),engine);
            QCOMPARE(data["hermesCommand"].toString(),QString("/custom/hermes"));
            QCOMPARE(data["command"].toString(),QString("/old/codex"));
            c.stop();QTRY_VERIFY(!c.running());
        }
        p["jarvisAssistantEngine"]="unknown";c.configure(p,true);
        QVERIFY(!c.running());QCOMPARE(launches(o),2);
    }
    void providerProgressAndSessionNoticesFollowTheActiveRequest(){
        JarvisController c("items.json",options("progress"));
        c.configure(preferences("provider-progress"),true);QTRY_VERIFY(c.ready());
        QVERIFY(c.sendText("hold-provider"));QTRY_COMPARE(c.status(),QString("Waiting for the provider."));
        QTRY_VERIFY(c.busySeconds()>=1);QVERIFY(!c.statusError());
        c.cancel();QTRY_VERIFY(!c.busy());QCOMPARE(c.busySeconds(),0);QCOMPARE(c.status(),QString("Jarvis is ready."));
        QVERIFY(c.sendText("failure"));QTRY_VERIFY(c.statusError());QVERIFY(!c.busy());
        const auto notice=c.messages().last().toMap();
        QCOMPARE(notice["role"].toString(),QString("error"));QCOMPARE(notice["source"].toString(),QString("system"));
        QCOMPARE(notice["text"].toString(),QString("Fixture request failed"));QVERIFY(!c.hasAssistantReply());
        QVERIFY(c.sendText("hello"));QTRY_VERIFY(!c.busy());QVERIFY(!c.statusError());QVERIFY(c.hasAssistantReply());
        c.stop();QTRY_VERIFY(!c.running());c.start();QTRY_VERIFY(c.ready());QVERIFY(c.messages().isEmpty());
        c.stop();QTRY_VERIFY(!c.running());
    }
    void lastSpeechAndCommandKeepTheirOwnOrderingAndReceipt(){
        JarvisController c("items.json",options("trace"));
        c.configure(preferences(),true);QTRY_VERIFY(c.ready());
        auto sendEvents=[&](QJsonArray frames){
            return c.sendText("trace-fixture "+QString::fromUtf8(QJsonDocument(frames).toJson(QJsonDocument::Compact)));
        };
        auto timing=[](int segment,QString stage,bool recognized=true){
            return QJsonObject{{"event","timing"},{"segmentId",segment},{"source","microphone"},{"stage",stage},{"recognized",recognized},{"elapsedMs",325}};
        };
        auto command=[](int sequence,QString state,QString route){
            return QJsonObject{{"event","command_trace"},{"sequence",sequence},{"source","microphone"},{"state",state},{"route",route},{"elapsedMs",84}};
        };
        QVERIFY(sendEvents({timing(1,"end_detected"),timing(1,"transcription_started"),command(6,"accepted","pending"),command(6,"executing","desktop")}));
        QTRY_COMPARE(c.recognitionTrace(),QString("Speech ended · recognizing"));
        QTRY_COMPARE(c.commandTrace(),QString("Voice command · waiting for the desktop"));
        QVERIFY(sendEvents({timing(2,"end_detected"),timing(1,"transcription_completed"),timing(2,"transcription_completed",false),
                            command(6,"requested","desktop"),command(6,"completed","desktop"),command(5,"accepted","pending")}));
        QTRY_COMPARE(c.recognitionTrace(),QString("No words recognized · 325 ms to transcribe"));
        QTRY_COMPARE(c.commandTrace(),QString("Voice command · desktop request acknowledged · 84 ms"));
        QTRY_VERIFY(!c.busy());c.reset();QTRY_VERIFY(c.commandTrace().isEmpty() && c.recognitionTrace().isEmpty());
        auto isolatedCheck=timing(3,"end_detected");isolatedCheck["checking"]=true;
        QVERIFY(sendEvents({isolatedCheck,timing(2,"transcription_started"),command(6,"accepted","pending"),command(7,"accepted","pending"),command(7,"error","codex")}));
        QTRY_COMPARE(c.commandTrace(),QString("Voice command · Codex request failed · 84 ms"));
        QVERIFY(sendEvents({command(8,"accepted","pending"),command(8,"executing","hermes"),command(8,"answered","hermes")}));
        QTRY_COMPARE(c.commandTrace(),QString("Voice command · Hermes replied · 84 ms"));
        QVERIFY(c.recognitionTrace().isEmpty());
    }
    void hermesTypedTraceAndDesktopReceiptWorkWithGeminiVoiceSelected(){
        const auto o=options("hermes-live-text");JarvisController c("items.json",o);
        int calls=0;
        c.setDesktopActionHandler([&](QString,QString,QString,JarvisController::DesktopResult reply){
            ++calls;reply(true,"completed","Telegram opened");
        });
        auto p=preferences();p["jarvisAssistantEngine"]="hermes";p["jarvisVoiceProvider"]="gemini-live";
        c.configure(p,true);QTRY_VERIFY(c.ready());QVERIFY(c.desktopActionsAvailable());
        const auto frame=[](int n,QString source,QString state,QString route){
            return QJsonObject{{"event","command_trace"},{"sequence",n},{"source",source},{"state",state},{"route",route},{"elapsedMs",23}};
        };
        const QJsonArray frames{frame(1,"text","accepted","pending"),frame(1,"text","answered","hermes"),frame(2,"microphone","accepted","pending")};
        QVERIFY(c.sendText("trace-fixture "+QString::fromUtf8(QJsonDocument(frames).toJson(QJsonDocument::Compact))));
        QTRY_COMPARE(c.commandTrace(),QString("Typed command · Hermes replied · 23 ms"));
        QTRY_VERIFY(!c.busy());QVERIFY(c.sendText("desktop-request"));
        QTRY_COMPARE(calls,1);QTRY_COMPARE(commands(o,"desktop_result").size(),1);
        QVERIFY(commands(o,"desktop_result").first()["ok"].toBool());QVERIFY(!c.conversationActive());
        p["jarvisAccessMode"]="read-only";c.configure(p,true);QVERIFY(!c.desktopActionsAvailable());
        p["jarvisAssistantEngine"]="codex";p["jarvisAccessMode"]="danger-full-access";c.configure(p,true);QVERIFY(!c.desktopActionsAvailable());
        c.stop();QTRY_VERIFY(!c.running());
    }
    void localActionsRequireABoundHandlerAndReturnATypedReceipt(){
        auto o=options("desktop-bound");JarvisController c("items.json",o);int calls=0;
        QVERIFY(!c.desktopActionsAvailable());
        c.setDesktopActionHandler([&](QString id,QString action,QString target,JarvisController::DesktopResult reply){
            ++calls;QCOMPARE(id,QString("00000000-0000-0000-0000-000000000001"));QCOMPARE(action,QString("open_section"));QCOMPARE(target,QString("telegram"));reply(true,"completed","Telegram ready fixture");
        });
        c.configure(preferences(),true);QTRY_VERIFY(c.ready());QTRY_COMPARE(commands(o,"desktop_capabilities").size(),1);
        QVERIFY(c.desktopActionsAvailable());QVERIFY(c.sendText("desktop-request"));QTRY_COMPARE(calls,1);QTRY_COMPARE(commands(o,"desktop_result").size(),1);
        const auto receipt=commands(o,"desktop_result").first();QCOMPARE(receipt["ok"].toBool(),true);QCOMPARE(receipt["state"].toString(),QString("completed"));
        QCOMPARE(c.desktopActionStatus(),QString("Telegram ready fixture"));
        QVERIFY(c.sendText("desktop-request"));QTRY_COMPARE(commands(o,"desktop_result").size(),2);QCOMPARE(calls,1);QVERIFY(!commands(o,"desktop_result").last()["ok"].toBool());
    }
    void localActionsAreNotAdvertisedByStandaloneOrPreviewControllers(){
        auto o=options("desktop-unbound");JarvisController c("items.json",o);c.configure(preferences(),true);QTRY_VERIFY(c.ready());
        QVERIFY(commands(o,"desktop_capabilities").isEmpty());QVERIFY(c.sendText("desktop-request"));QTRY_COMPARE(commands(o,"desktop_result").size(),1);QVERIFY(!commands(o,"desktop_result").first()["ok"].toBool());
        auto previewOptions=options("desktop-preview");JarvisController preview("items.json",previewOptions,true);preview.setDesktopActionHandler([](QString,QString,QString,JarvisController::DesktopResult){});preview.configure(preferences(),true);
        QVERIFY(!preview.desktopActionsAvailable());QVERIFY(!preview.running());
    }
    void duplicateRequestsAndLateCancelledReceiptsCannotPerformAgain(){
        auto o=options("desktop-cancel");JarvisController c("items.json",o);QList<JarvisController::DesktopResult> replies;
        c.setDesktopActionHandler([&](QString,QString,QString,JarvisController::DesktopResult reply){replies.append(std::move(reply));});
        c.configure(preferences(),true);QTRY_VERIFY(c.ready());QVERIFY(c.sendText("desktop-duplicate"));QTRY_COMPARE(replies.size(),1);QVERIFY(commands(o,"desktop_result").isEmpty());
        c.cancel();replies.first()(true,"completed","Late old result");QTest::qWait(20);QVERIFY(commands(o,"desktop_result").isEmpty());
        QVERIFY(c.sendText("desktop-next"));QTRY_COMPARE(replies.size(),2);replies.last()(true,"requested","YouTube page selected");QTRY_COMPARE(commands(o,"desktop_result").size(),1);
        QCOMPARE(commands(o,"desktop_result").first()["requestId"].toString(),QString("00000000-0000-0000-0000-000000000002"));
    }
    void localActionsAreRevokedWhenComputerAccessBecomesRestricted(){
        auto o=options("desktop-restricted");JarvisController c("items.json",o);int calls=0;JarvisController::DesktopResult oldReply;
        c.setDesktopActionHandler([&](QString,QString,QString,JarvisController::DesktopResult reply){++calls;oldReply=std::move(reply);});
        auto p=preferences();c.configure(p,true);QTRY_VERIFY(c.ready());QVERIFY(c.desktopActionsAvailable());QVERIFY(c.sendText("desktop-request"));QTRY_COMPARE(calls,1);
        const auto before=launches(o);p["jarvisAccessMode"]="workspace-write";c.configure(p,true);QVERIFY(!c.desktopActionsAvailable());oldReply(true,"completed","Old permission result");
        QTRY_VERIFY(launches(o)>before && c.ready());QVERIFY(commands(o,"desktop_result").isEmpty());QVERIFY(c.sendText("desktop-next"));QTRY_COMPARE(commands(o,"desktop_result").size(),1);QCOMPARE(calls,1);QVERIFY(!commands(o,"desktop_result").last()["ok"].toBool());
        p["jarvisAccessMode"]="read-only";const auto second=launches(o);c.configure(p,true);QTRY_VERIFY(launches(o)>second && c.ready());QVERIFY(!c.desktopActionsAvailable());
    }
    void unsupportedDesktopPayloadCannotReachTheHandlerAndTimeoutIsBounded(){
        auto o=options("desktop-invalid");o.desktopActionTimeoutMs=35;JarvisController c("items.json",o);int calls=0;JarvisController::DesktopResult reply;
        c.setDesktopActionHandler([&](QString,QString,QString,JarvisController::DesktopResult result){++calls;reply=std::move(result);});
        c.configure(preferences(),true);QTRY_VERIFY(c.ready());QVERIFY(c.sendText("desktop-invalid-sequence"));QTRY_VERIFY(!c.busy());QCOMPARE(calls,0);
        QVERIFY(c.sendText("desktop-invalid-target"));QTRY_COMPARE(commands(o,"desktop_result").size(),1);QCOMPARE(calls,0);
        QVERIFY(c.sendText("desktop-next"));QTRY_COMPARE(calls,1);QTRY_COMPARE(commands(o,"desktop_result").size(),2);QCOMPARE(c.desktopActionPhase(),QString("error"));
        QVERIFY(!commands(o,"desktop_result").last()["ok"].toBool());reply(true,"completed","Too late");QTest::qWait(20);QCOMPARE(commands(o,"desktop_result").size(),2);
    }
    void microphoneDiagnosticsAreBoundedAndCheckDoesNotSendText(){
        auto o=options("diagnostics");JarvisController c("items.json",o);auto p=preferences();p["jarvisMicrophoneTarget"]="alsa_input.test";c.configure(p,true);QTRY_VERIFY(c.ready());
        QCOMPARE(c.microphoneTarget(),QString("alsa_input.test"));QVERIFY(c.refreshMicrophoneDevices());QTRY_COMPARE(c.microphoneDevices().size(),1);QCOMPARE(c.microphoneDevices().first().toMap()["id"].toString(),QString("alsa_input.test"));
        QVERIFY(c.sendText("input-meter"));QTRY_COMPARE(c.microphoneLevel(),.25);QCOMPARE(c.microphonePeak(),.5);QVERIFY(c.microphoneSpeech());QCOMPARE(c.microphonePhase(),QString("hearing"));
        const auto before=commands(o,"text").size();QVERIFY(c.testMicrophone());QTRY_COMPARE(c.transcript(),QString("Открывай Telegram"));QVERIFY(c.microphoneTestActive());
        QVERIFY(c.stopMicrophoneTest());QTRY_VERIFY(!c.microphoneTestActive());QCOMPARE(commands(o,"text").size(),before);
        QVERIFY(c.sendText("check-finished"));QTRY_COMPARE(c.microphonePhase(),QString("waiting_wake"));QCOMPARE(c.microphoneTestStatus(),QString("No audio reached the selected microphone."));
    }
    void recognitionConfigurationKeepsExplicitEnginePauseAndCustomModel(){
        int index=0;
        for(const auto &engine:{QString("auto"),QString("whisper"),QString("vosk")}){
            for(const int pause:{500,800,2000}){
                auto o=options("recognition-"+QString::number(index++));JarvisController c("items.json",o);auto p=preferences();
                p["jarvisLanguage"]="ru";p["jarvisRecognitionEngine"]=engine;p["jarvisRecognitionPauseMs"]=pause;p["jarvisVoskModelPath"]="/fixture/custom-vosk";
                c.configure(p,true);QTRY_VERIFY(c.ready());
                const auto names=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(names.size(),1);
                QFile config(QDir(o.stateDirectory).filePath(names.first()));QVERIFY(config.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(config.readAll()).object();
                QCOMPARE(data["recognitionEngine"].toString(),engine);QVERIFY(data["recognitionPauseMs"].isDouble());QCOMPARE(data["recognitionPauseMs"].toInt(),pause);
                QCOMPARE(data["language"].toString(),QString("ru"));QCOMPARE(data["voskModelPath"].toString(),QString("/fixture/custom-vosk"));
                c.stop();QTRY_VERIFY(!c.running());
            }
        }
        const auto o=options("recognition-default");JarvisController c("items.json",o);c.configure(preferences(),true);QTRY_VERIFY(c.ready());
        const auto names=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(names.size(),1);
        QFile config(QDir(o.stateDirectory).filePath(names.first()));QVERIFY(config.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(config.readAll()).object();
        QCOMPARE(data["recognitionEngine"].toString(),QString("auto"));QCOMPARE(data["recognitionPauseMs"].toInt(),800);c.stop();QTRY_VERIFY(!c.running());
    }
    void malformedRecognitionSettingsNeverLaunchAWorker(){
        int index=0;
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"jarvisRecognitionEngine","cloud"},{"jarvisRecognitionEngine",true},{"jarvisRecognitionEngine",QVariant()},{"jarvisRecognitionPauseMs",499},{"jarvisRecognitionPauseMs",2001},{"jarvisRecognitionPauseMs",800.5},{"jarvisRecognitionPauseMs","800"},{"jarvisRecognitionPauseMs",true},{"jarvisRecognitionPauseMs",QVariant()}}){
            const auto o=options("invalid-recognition-"+QString::number(index++));JarvisController c("items.json",o);auto p=preferences();p[entry.first]=entry.second;
            c.configure(p,true);QVERIFY(!c.running());QVERIFY(!c.ready());QCOMPARE(launches(o),0);QVERIFY(c.status().contains("recognition engine"));
        }
    }
    void transcriptionStatusUsesOnlyBooleanCaptureActivityAndKeepsLegacyFallback(){
        const auto o=options("capture-state");JarvisController c("items.json",o);c.configure(preferences(),true);QTRY_VERIFY(c.ready());
        for(const auto &entry:QList<QPair<QString,bool>>{{"capture-active",true},{"capture-stopped",false},{"capture-legacy-listening",true},{"capture-explicit-stop",false},{"capture-invalid-active",false},{"capture-legacy-invalid-active",true},{"capture-no-active",false}}){
            QVERIFY(c.sendText(entry.first));QTRY_COMPARE(c.microphoneStatus(),entry.first);QCOMPARE(c.listening(),entry.second);QTRY_VERIFY(!c.busy());
        }
        c.stop();QTRY_VERIFY(!c.running());
    }
    void fastConversationAllowsFollowUpsAndTalkWithoutEndingTheActiveTask(){
        const auto o=options("fast-actions");JarvisController c("items.json",o);auto p=preferences();p["jarvisAssistantEngine"]="codex";p["jarvisFastConversation"]=true;
        QVERIFY(!c.talk());c.configure(p,true);QTRY_VERIFY(c.ready());QVERIFY(c.fastConversation());
        const auto names=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(names.size(),1);
        QFile config(QDir(o.stateDirectory).filePath(names.first()));QVERIFY(config.open(QIODevice::ReadOnly));
        const auto data=QJsonDocument::fromJson(config.readAll()).object();QVERIFY(data["fastConversation"].isBool());QVERIFY(data["fastConversation"].toBool());config.close();
        QVERIFY(c.testSpeech());QTRY_VERIFY(c.speaking());QVERIFY(c.sendText("hold"));QTRY_VERIFY(c.busy());
        QVERIFY(c.talk());QTRY_VERIFY(c.listening());QTRY_VERIFY(!c.speaking());QVERIFY(c.busy());
        QVERIFY(c.sendText("steer-failure"));QTRY_COMPARE(c.status(),QString("Follow-up rejected; original task is still active"));QVERIFY(c.busy());
        QVERIFY(c.sendText("follow-up"));QTRY_VERIFY(!c.busy());QTRY_COMPARE(c.messages().last().toMap()["text"].toString(),QString("Answer: follow-up"));
        QFile commands(o.stateDirectory+"/commands");QVERIFY(commands.open(QIODevice::ReadOnly));const auto bytes=commands.readAll();
        QVERIFY(bytes.contains("\"action\":\"talk\""));QVERIFY(bytes.contains("follow-up"));
        c.stop();QTRY_VERIFY(!c.running());QVERIFY(!c.talk());
    }
    void legacyAndGeminiBusyTurnsKeepTheirOriginalInputGuards(){
        int index=0;
        for(const auto &provider:{QString("offline"),QString("gemini-live")}){
            const auto o=options("guarded-busy-"+QString::number(index++));JarvisController c("items.json",o);auto p=preferences();
            p["jarvisAssistantEngine"]="codex";p["jarvisVoiceProvider"]=provider;p["jarvisFastConversation"]=provider=="gemini-live";
            c.configure(p,true);QTRY_VERIFY(c.ready());QVERIFY(!c.fastConversation());QVERIFY(!c.talk());
            QVERIFY(c.sendText("hold"));QTRY_VERIFY(c.busy());QVERIFY(!c.sendText("follow-up"));QVERIFY(!c.talk());
            c.cancel();QTRY_VERIFY(!c.busy());c.stop();QTRY_VERIFY(!c.running());
        }
    }
    void malformedFastConversationNeverStartsAWorker(){
        int index=0;
        for(const auto &value:QVariantList{QVariant("true"),QVariant(1),QVariant()}){
            const auto o=options("invalid-fast-"+QString::number(index++));JarvisController c("items.json",o);auto p=preferences();p["jarvisFastConversation"]=value;
            c.configure(p,true);QVERIFY(!c.running());QCOMPARE(launches(o),0);QVERIFY(c.status().contains("Conversational mode"));
        }
    }
    void russianLanguageSelectsBundledRecognitionWithoutReplacingCustomModel(){
        int index=0;
        for(const auto &language:{QString("default"),QString("ru")}){
            for(const auto &model:{QString(),QString("/fixture/custom-vosk")}){
                auto o=options("russian-config-"+QString::number(index++));o.voskModelPath="/fixture/packaged-english";
                JarvisController c("items.json",o);auto p=preferences();p["jarvisLanguage"]=language;
                p["jarvisVoskModelPath"]=model;p["jarvisSpeechEngine"]="piper-denis";
                c.configure(p,true);QTRY_VERIFY(c.ready());
                const auto names=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(names.size(),1);
                QFile config(QDir(o.stateDirectory).filePath(names.first()));QVERIFY(config.open(QIODevice::ReadOnly));
                const auto data=QJsonDocument::fromJson(config.readAll()).object();
                QCOMPARE(data["language"].toString(),language);QCOMPARE(data["speechEngine"].toString(),QString("piper-denis"));
                QCOMPARE(data["voskModelPath"].toString(),model.isEmpty() && language=="default"?o.voskModelPath:model);
                QVERIFY(c.sendText(QString::fromUtf8("Привет, Джарвис")));QTRY_VERIFY(!c.busy());
                QCOMPARE(c.messages().first().toMap()["text"].toString(),QString::fromUtf8("Привет, Джарвис"));
                c.stop();QTRY_VERIFY(!c.running());
            }
        }
    }
    void unsupportedConversationLanguagesNeverLaunchAWorker(){
        int index=0;
        for(const auto &value:QVariantList{QVariant("de"),QVariant(true),QVariant(1),QVariant()}){
            const auto o=options("invalid-language-"+QString::number(index++));JarvisController c("items.json",o);auto p=preferences();p["jarvisLanguage"]=value;
            c.configure(p,true);QVERIFY(!c.running());QVERIFY(!c.ready());QCOMPARE(launches(o),0);
            QVERIFY(c.status().contains("conversation language"));
        }
    }
    void localReadingAndStandaloneVoiceTestUseExplicitCommandsWithoutMicrophone(){
        const auto o=options("local-reading");JarvisController c("items.json",o);auto p=preferences();
        p["jarvisSpeechEngine"]="piper-gor";p["jarvisReadTextReplies"]=true;p["jarvisSpeechEnabled"]=true;
        QVERIFY(!c.testSpeech());QVERIFY(!c.speakLastReply());QVERIFY(!c.stopSpeech());
        c.configure(p,true);QTRY_VERIFY(c.ready());QVERIFY(c.speechEnabled());QVERIFY(!c.hasAssistantReply());
        const auto configs=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(configs.size(),1);
        QFile config(QDir(o.stateDirectory).filePath(configs.first()));QVERIFY(config.open(QIODevice::ReadOnly));
        const auto data=QJsonDocument::fromJson(config.readAll()).object();QCOMPARE(data["speechEngine"].toString(),QString("piper-gor"));QCOMPARE(data["readTextReplies"].toBool(),true);config.close();
        QVERIFY(!c.speakLastReply());QVERIFY(c.testSpeech());QVERIFY(!c.testSpeech());QVERIFY(!c.speakLastReply());
        QTRY_VERIFY(c.speaking());QTRY_COMPARE(c.speechStatus(),QString("Local voice fixture"));QVERIFY(!c.busy());QVERIFY(!c.listening());QVERIFY(c.messages().isEmpty());
        QVERIFY(c.stopSpeech());QVERIFY(!c.stopSpeech());QTRY_VERIFY(!c.speechActive());QVERIFY(!c.speaking());
        QVERIFY(c.sendText(QString::fromUtf8("Բարև, Ջարվիս")));QTRY_VERIFY(!c.busy());QTRY_VERIFY(c.hasAssistantReply());
        QVERIFY(c.speakLastReply());QTRY_VERIFY(c.speaking());QTRY_COMPARE(c.speechStatus(),QString("Local voice fixture"));
        QVERIFY(c.sendText("hold"));QVERIFY(c.busy());QVERIFY(c.stopSpeech());QTRY_VERIFY(!c.speechActive());QVERIFY(c.busy());
        c.cancel();QTRY_VERIFY(!c.busy());c.reset();QTRY_VERIFY(!c.hasAssistantReply());QVERIFY(!c.speakLastReply());
        QFile commands(o.stateDirectory+"/commands");QVERIFY(commands.open(QIODevice::ReadOnly));const auto records=commands.readAll().split('\n');
        int tests=0,reads=0,stops=0;
        for(const auto &line:records){if(line.isEmpty())continue;const auto action=QJsonDocument::fromJson(line).object();
            QVERIFY(action["action"].toString()!="listen");
            if(action["action"]=="speech_test"){++tests;QVERIFY(!action.contains("text"));}
            if(action["action"]=="speak"){++reads;QVERIFY(!action.contains("text"));}
            if(action["action"]=="speech_stop")++stops;
        }
        QCOMPARE(tests,1);QCOMPARE(reads,1);QCOMPARE(stops,2);
        c.stop();QTRY_VERIFY(!c.running());QVERIFY(c.speechStatus().isEmpty());QVERIFY(!c.speechActive());
    }
    void localReadingRespectsMuteProviderAndMissingRuntime(){
        for(const auto &provider:{QString("offline"),QString("gemini-live")}){
            const auto o=options("muted-"+provider);JarvisController c("items.json",o);auto p=preferences();
            p["jarvisVoiceProvider"]=provider;p["jarvisSpeechEnabled"]=false;c.configure(p,true);QTRY_VERIFY(c.ready());
            QVERIFY(c.sendText("hello"));QTRY_VERIFY(!c.busy());QTRY_VERIFY(c.hasAssistantReply());
            QVERIFY(!c.testSpeech());QVERIFY(!c.speakLastReply());
            const auto previous=c.processId();p["jarvisSpeechEnabled"]=true;c.configure(p,true);QTRY_VERIFY(c.ready() && c.processId()!=previous);
            if(provider=="gemini-live"){QVERIFY(!c.testSpeech());QVERIFY(!c.speakLastReply());}
            c.stop();QTRY_VERIFY(!c.running());
        }
        const auto o=options("unavailable");JarvisController c("items.json",o);c.configure(preferences("speech-unavailable"),true);QTRY_VERIFY(c.ready());
        QVERIFY(c.testSpeech());QTRY_COMPARE(c.speechStatus(),QString("Local voice is unavailable"));QVERIFY(!c.speechActive());QVERIFY(!c.speaking());QVERIFY(c.ready());
        QVERIFY(c.sendText("still available"));QTRY_VERIFY(!c.busy());c.stop();QTRY_VERIFY(!c.running());
    }
    void malformedLocalReadingOptionsCannotLaunchAWorker(){
        int index=0;
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"jarvisSpeechEngine","cloud-voice"},{"jarvisSpeechEngine",true},{"jarvisReadTextReplies","true"},{"jarvisReadTextReplies",1}}){
            const auto o=options("invalid-speech-"+QString::number(index++));JarvisController c("items.json",o);auto p=preferences();p[entry.first]=entry.second;
            c.configure(p,true);QVERIFY(!c.running());QVERIFY(!c.ready());QCOMPARE(launches(o),0);QVERIFY(c.status().contains("local reply voice"));
        }
    }
    void liveConversationUsesExplicitActionsPrivateConfigAndBoundedStates(){
        const auto o=options("live-actions");JarvisController c("items.json",o);auto p=preferences();
        p["jarvisVoiceProvider"]="gemini-live";p["jarvisGeminiModel"]="gemini-3.8-live";p["jarvisGeminiIdleSeconds"]=25;
        p["jarvisEnvFile"]=temp.filePath("existing-private.env");QFile secret(p["jarvisEnvFile"].toString());QVERIFY(secret.open(QIODevice::WriteOnly));
        secret.write("GEMINI_API_KEY=fixture-secret-not-for-controller-json\n");secret.close();
        QVERIFY(!c.startVoiceConversation());c.configure(p,true);QTRY_VERIFY(c.ready());
        const auto names=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(names.size(),1);
        QFile config(QDir(o.stateDirectory).filePath(names.first()));QVERIFY(config.open(QIODevice::ReadOnly));const auto bytes=config.readAll();
        const auto data=QJsonDocument::fromJson(bytes).object();QCOMPARE(data["voiceProvider"].toString(),QString("gemini-live"));
        QCOMPARE(data["geminiModel"].toString(),QString("gemini-3.8-live"));QCOMPARE(data["geminiIdleSeconds"].toInt(),25);
        QVERIFY(!bytes.contains("fixture-secret"));QVERIFY(!bytes.contains("GEMINI_API_KEY"));QVERIFY(!data.contains("apiKey"));config.close();
        QVERIFY(c.sendText("live text"));QTRY_VERIFY(!c.busy());QTRY_COMPARE(c.voiceState(),QString("playback"));
        QVERIFY(!c.conversationActive());QCOMPARE(c.voiceLatencyMs(),85);QCOMPARE(c.messages().last().toMap()["text"].toString(),QString("Gemini text answer")); // A typed turn does not turn on the microphone.
        QStringList phases;connect(&c,&JarvisController::changed,&c,[&]{phases.append(c.voiceState());});
        QVERIFY(c.startVoiceConversation());QCOMPARE(c.voiceState(),QString("connecting"));QVERIFY(c.conversationActive());QVERIFY(!c.startVoiceConversation());
        QTRY_COMPARE(c.voiceState(),QString("playback"));QTRY_VERIFY(c.listening());QCOMPARE(c.voiceLatencyMs(),123);
        for(const auto &phase:{"connecting","listening","processing","playback"})QVERIFY(phases.contains(phase));
        QVERIFY(c.stopVoiceConversation());QVERIFY(!c.stopVoiceConversation());QTRY_COMPARE(c.voiceState(),QString("stopped"));QVERIFY(!c.conversationActive());QTRY_VERIFY(!c.listening());
        QVERIFY(c.startVoiceConversation());QTRY_COMPARE(c.voiceState(),QString("playback"));c.cancel();QTRY_COMPARE(c.voiceState(),QString("stopped"));QVERIFY(!c.conversationActive());
        c.stop();QTRY_VERIFY(!c.running());QCOMPARE(c.voiceLatencyMs(),-1);QCOMPARE(c.voiceState(),QString("stopped"));
    }
    void missingKeyAndQuotaKeepGeminiSelectedWithoutFallback(){
        for(const auto &scenario:{QString("voice-missing-key"),QString("voice-quota")}){
            const auto o=options(scenario);JarvisController c("items.json",o);auto p=preferences(scenario);p["jarvisVoiceProvider"]="gemini-live";
            c.configure(p,true);QTRY_VERIFY(c.ready());QVERIFY(c.startVoiceConversation());
            QTRY_COMPARE(c.voiceState(),scenario=="voice-quota"?QString("quota"):QString("missing-key"));
            QVERIFY(!c.conversationActive());QCOMPARE(c.voiceProvider(),QString("gemini-live"));QCOMPARE(launches(o),1);QVERIFY(!c.voiceStatus().isEmpty());
            QVERIFY(c.sendText("still connected"));QTRY_VERIFY(!c.busy()); // The controller is not killed by a voice setup error.
            c.stop();QTRY_VERIFY(!c.running());
        }
        const auto o=options("offline-voice");JarvisController offline("items.json",o);offline.configure(preferences(),true);QTRY_VERIFY(offline.ready());
        QCOMPARE(offline.voiceProvider(),QString("offline"));QVERIFY(!offline.startVoiceConversation());QVERIFY(!offline.stopVoiceConversation());offline.stop();QTRY_VERIFY(!offline.running());
    }
    void playbackErrorKeepsTheActualMicrophoneConversationStoppable(){
        const auto o=options("playback-error");JarvisController c("items.json",o);auto p=preferences("voice-playback-error");p["jarvisVoiceProvider"]="gemini-live";
        c.configure(p,true);QTRY_VERIFY(c.ready());QVERIFY(c.startVoiceConversation());QTRY_COMPARE(c.voiceState(),QString("error"));
        QVERIFY(c.conversationActive());QVERIFY(c.listening());QVERIFY(!c.startVoiceConversation());
        QVERIFY(c.stopVoiceConversation());QTRY_COMPARE(c.voiceState(),QString("stopped"));QVERIFY(!c.conversationActive());QTRY_VERIFY(!c.listening());
        c.stop();QTRY_VERIFY(!c.running());
    }
    void disabledPreviewAndInactiveOwnerNeverLaunchOrCreateState(){
        const auto o=options("off");JarvisController c("items.json",o);c.configure({},true);c.start();
        QVERIFY(!c.running());QVERIFY(!QFileInfo::exists(o.stateDirectory));
        c.configure(preferences(),false);c.start();QVERIFY(!c.running());QVERIFY(!QFileInfo::exists(o.stateDirectory));
        JarvisController preview("preview.json",o,true);preview.configure(preferences(),true);preview.start();QVERIFY(!preview.running());QVERIFY(!QFileInfo::exists(o.stateDirectory));
    }
    void textMicrophoneWakeAndPrivateConfigurationUseRealPipes(){
        const auto o=options("real-pipes");JarvisController c("items.json",o);QSignalSpy wake(&c,&JarvisController::wakeRequested);
        c.configure(preferences("partial-ready"),true);QTRY_VERIFY(c.ready());QVERIFY(c.running());
        const auto configs=QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files);QCOMPARE(configs.size(),1);
        QFile config(QDir(o.stateDirectory).filePath(configs.first()));QVERIFY(config.open(QIODevice::ReadOnly));
        const auto obj=QJsonDocument::fromJson(config.readAll()).object();QCOMPARE(obj["accessMode"].toString(),QString("danger-full-access"));
        QCOMPARE(obj["project"].toString(),QString());QCOMPARE(obj["command"].toString(),QString("partial-ready"));
        QVERIFY(!(QFileInfo(config).permissions()&(QFileDevice::ReadGroup|QFileDevice::WriteGroup|QFileDevice::ReadOther|QFileDevice::WriteOther)));
        config.close();QVERIFY(c.sendText("wake"));QVERIFY(!c.sendText("must wait"));QTRY_VERIFY(!c.busy());QTRY_COMPARE(c.messages().size(),2);
        QCOMPARE(c.messages().last().toMap()["text"].toString(),QString("Answer: wake"));QCOMPARE(wake.size(),1);QCOMPARE(c.transcript(),QString("Jarvis, hello"));
        QVERIFY(c.setListening(true));QTRY_VERIFY(c.listening());QVERIFY(c.setListening(false));QTRY_VERIFY(!c.listening());
        QVERIFY(!c.status().contains("PRIVATE_STDERR"));QVERIFY(!c.telegramStatus().contains("PRIVATE_STDERR"));
        QVERIFY(c.sendText("failure"));QTRY_VERIFY(!c.busy());QCOMPARE(c.status(),QString("Fixture request failed"));
        c.stop();QTRY_VERIFY(!c.running());QVERIFY(QDir(o.stateDirectory).entryList({"controller-*.json"},QDir::Files).isEmpty());
        QCOMPARE(c.status(),QString("Jarvis stopped. Use Start to resume."));
    }
    void stopDoesNotRestartFromAnUnrelatedPreferenceNotification(){
        const auto o=options("manual-stop");JarvisController c("items.json",o);auto p=preferences();c.configure(p,true);QTRY_VERIFY(c.ready());
        c.stop();QTRY_VERIFY(!c.running());p["theme"]="light";c.configure(p,true);QTest::qWait(60);QVERIFY(!c.running());QCOMPARE(launches(o),1);
        c.start();QTRY_VERIFY(c.ready());QCOMPARE(launches(o),2);c.stop();QTRY_VERIFY(!c.running());
    }
    void settingsAndModeChangesRetireThenRestartOnlyTheOwnedChild(){
        const auto o=options("owner-swap");JarvisController c("items.json",o);auto p=preferences();c.configure(p,true);QTRY_VERIFY(c.ready());const auto original=c.processId();
        p["jarvisModel"]="different-model";c.configure(p,true);QTRY_VERIFY(c.ready() && c.processId()!=original);QCOMPARE(launches(o),2);
        c.configure(p,false);QTRY_VERIFY(!c.running());QTest::qWait(60);QCOMPARE(launches(o),2);
        c.configure(p,true);QTRY_VERIFY(c.ready());QCOMPARE(launches(o),3);c.stop();QTRY_VERIFY(!c.running());
    }
    void returningToTheOwnerDuringShutdownRestartsAfterRetirement(){
        const auto o=options("quick-owner-return");JarvisController c("items.json",o);const auto p=preferences("ignore-shutdown");
        c.configure(p,true);QTRY_VERIFY(c.ready());const auto previous=c.processId();
        c.configure(p,false);c.configure(p,true);
        QTRY_VERIFY(c.ready() && c.processId()!=previous);QCOMPARE(launches(o),2);
        c.stop();QTRY_VERIFY(!c.running());
    }
    void malformedOrSilentServicesAndShutdownAreBounded(){
        for(const auto &scenario:{QString("wrong-protocol"),QString("oversized"),QString("silent")}){
            const auto o=options(scenario);JarvisController c("items.json",o);c.configure(preferences(scenario),true);
            QTRY_VERIFY(!c.running());QVERIFY(!c.ready());QCOMPARE(launches(o),1);QTest::qWait(50);QCOMPARE(launches(o),1);
            QVERIFY(!c.status().contains("PRIVATE_STDERR"));
        }
        const auto o=options("forced-stop");JarvisController c("items.json",o);c.configure(preferences("ignore-shutdown"),true);QTRY_VERIFY(c.ready());
        c.stop();QTRY_VERIFY(!c.running());
    }
    void busyOwnerRetriesAreFiniteAndCanBeCancelled(){
        const auto o=options("lock-busy");JarvisController c("items.json",o);c.configure(preferences("owner-busy"),true);
        QTRY_COMPARE(launches(o),3);QTRY_VERIFY(!c.running());QTest::qWait(100);QCOMPARE(launches(o),3);
        c.stop();QTest::qWait(60);QCOMPARE(launches(o),3);
    }
    void historyAndInputStayBounded(){
        const auto o=options("history");JarvisController c("items.json",o);c.configure(preferences(),true);QTRY_VERIFY(c.ready());
        QVERIFY(!c.sendText(QString(32769,'a')));QVERIFY(c.sendText("history"));QTRY_VERIFY(!c.busy());
        QVERIFY(c.messages().size()<=100);QVERIFY(!c.messages().isEmpty());qsizetype bytes=0;
        for(const auto &message:c.messages())bytes+=message.toMap()["text"].toString().toUtf8().size();QVERIFY(bytes<=512*1024);
        c.reset();QTRY_VERIFY(c.messages().isEmpty());
        c.stop();QTRY_VERIFY(!c.running());
    }
};
int main(int argc,char **argv){QCoreApplication app(argc,argv);if(app.arguments().contains("--jarvis-fixture"))return fixture(app.arguments());JarvisControllerTests tests;return QTest::qExec(&tests,argc,argv);}
#include "test_jarvis_controller.moc"
