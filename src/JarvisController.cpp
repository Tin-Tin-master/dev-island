#include "JarvisController.h"
#include <QPointer>
#include <QRegularExpression>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace {
constexpr qsizetype maximumFrame=64*1024;
constexpr qsizetype maximumInput=32*1024;
constexpr qsizetype maximumHistory=512*1024;
QString expanded(QString path){if(path=="~")return QDir::homePath();if(path.startsWith("~/"))return QDir::homePath()+path.mid(1);return path;}
QString bounded(const QJsonValue &value,qsizetype maximum=4096){return value.isString()?value.toString().left(maximum):QString();}
bool microphonePhaseKnown(const QString &phase){return QStringList{"waiting_wake","listening_command","hearing","transcribing","checking","no_speech","no_audio","suppressed","error","off","starting","idle"}.contains(phase);}
}

JarvisOptions JarvisController::defaultOptions(){
    JarvisOptions result;
#ifdef ISLAND_JARVIS_PYTHON
    result.pythonExecutable=QStringLiteral(ISLAND_JARVIS_PYTHON);
#else
    result.pythonExecutable=QStringLiteral("python3");
#endif
#ifdef ISLAND_JARVIS_SERVICE_SCRIPT
    result.serviceScript=QStringLiteral(ISLAND_JARVIS_SERVICE_SCRIPT);
#else
    result.serviceScript=QCoreApplication::applicationDirPath()+"/../share/dev-island/jarvis/island_service.py";
#endif
#ifdef ISLAND_JARVIS_VOSK_MODEL
    result.voskModelPath=QStringLiteral(ISLAND_JARVIS_VOSK_MODEL);
#endif
    result.stateDirectory=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/dev-island/jarvis";
    return result;
}
JarvisController::JarvisController(QString configPath,bool preview,QObject *parent)
    :JarvisController(std::move(configPath),defaultOptions(),preview,parent){}
JarvisController::JarvisController(QString configPath,JarvisOptions options,bool preview,QObject *parent)
    :QObject(parent),m_process(new QProcess(this)),m_options(std::move(options)),m_preview(preview){
    Q_UNUSED(configPath);
    m_startup.setSingleShot(true);m_shutdown.setSingleShot(true);m_retry.setSingleShot(true);
    m_startup.setInterval(std::max(1,m_options.startupTimeoutMs));
    m_shutdown.setInterval(std::max(1,m_options.shutdownTimeoutMs));
    m_retry.setInterval(std::max(1,m_options.ownerRetryMs));
    m_desktopTimer.setSingleShot(true);m_desktopTimer.setInterval(std::max(1,m_options.desktopActionTimeoutMs));
    connect(&m_desktopTimer,&QTimer::timeout,this,[this]{
        const auto id=m_desktopPendingId;const auto generation=m_desktopGeneration;
        finishDesktopAction(id,generation,false,"requested","Island did not confirm the action before its deadline.");
        emit desktopActionInvalidated();
    });
    connect(&m_startup,&QTimer::timeout,this,[this]{fail("Jarvis did not become ready. Check its Python runtime and service path.");});
    connect(&m_shutdown,&QTimer::timeout,this,[this]{if(running())m_process->kill();});
    connect(&m_retry,&QTimer::timeout,this,[this]{if(shouldRun())launch();});
    connect(m_process,&QProcess::stateChanged,this,[this]{emit changed();});
    connect(m_process,&QProcess::readyReadStandardOutput,this,&JarvisController::readOutput);
    // Do not expose stderr: imported providers may include credentials in errors.
    connect(m_process,&QProcess::readyReadStandardError,this,[this]{m_process->readAllStandardError();});
    connect(m_process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart){m_startup.stop();m_configFile.reset();clearRuntime();m_terminalError=true;m_status="Cannot start Jarvis. Check its Python runtime and service path.";emit changed();}
    });
    connect(m_process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus exitStatus){
        m_startup.stop();m_shutdown.stop();m_configFile.reset();
        const bool restart=m_restartPending;m_restartPending=false;
        const bool stopped=m_stopping;m_stopping=false;clearRuntime();
        if(restart && shouldRun()){QTimer::singleShot(0,this,[this]{if(shouldRun())launch();});emit changed();return;}
        if(!stopped && !m_terminalError && code==75 && exitStatus==QProcess::NormalExit && shouldRun()){
            if(m_ownerRetries++<std::max(0,m_options.maximumOwnerRetries)){m_status="Waiting for Jarvis in the other presentation…";m_retry.start();}
            else m_status="Jarvis is already running elsewhere. Stop that instance or use Start to retry.";
        }else if(!m_terminalError && !m_serviceError){
            if(!m_enabled)m_status="Jarvis is off. Enable it in Settings.";
            else if(!m_activeOwner)m_status="Jarvis follows the active Panel or Floating presentation.";
            else m_status=stopped?"Jarvis stopped. Use Start to resume.":"Jarvis exited. Use Start to retry.";
        }
        emit changed();
    });
#ifdef Q_OS_LINUX
    const auto parentPid=::getpid();
    m_process->setChildProcessModifier([parentPid]{::prctl(PR_SET_PDEATHSIG,SIGTERM);if(::getppid()!=parentPid)::_exit(127);});
#endif
}
JarvisController::~JarvisController(){
    m_retry.stop();m_startup.stop();m_shutdown.stop();
    auto *process=m_process;disconnect(process,nullptr,this,nullptr);process->setParent(nullptr);
    if(process->state()==QProcess::NotRunning){delete process;return;}
    // The owned child is reaped asynchronously; no waitForFinished on the GUI.
    process->write("{\"action\":\"shutdown\"}\n");process->closeWriteChannel();
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),process,&QObject::deleteLater);
    QTimer::singleShot(std::max(1,m_options.shutdownTimeoutMs),process,[process]{if(process->state()!=QProcess::NotRunning)process->kill();});
}
bool JarvisController::shouldRun()const{return m_enabled && m_activeOwner && !m_preview && !m_manualStop;}
void JarvisController::configure(const QVariantMap &preferences,bool activeOwner){
    QVariantMap next{{"assistantEngine",preferences.value("jarvisAssistantEngine","hermes")},{"hermesCommand",preferences.value("jarvisHermesCommand","")},
        {"command",preferences.value("jarvisCommand","")},{"project",expanded(preferences.value("jarvisProjectDirectory","").toString())},
        {"model",preferences.value("jarvisModel","")},{"accessMode",preferences.value("jarvisAccessMode","danger-full-access")},
        {"envFile",expanded(preferences.value("jarvisEnvFile",QDir::homePath()+"/JarvisYnger/.env").toString())},
        {"telegramEnabled",preferences.value("jarvisTelegramEnabled",true)},{"microphoneEnabled",preferences.value("jarvisMicrophoneEnabled",false)},
        {"speechEnabled",preferences.value("jarvisSpeechEnabled",true)},{"wakeWord",preferences.value("jarvisWakeWord","Jarvis")},
        {"speechEngine",preferences.value("jarvisSpeechEngine","system")},{"readTextReplies",preferences.value("jarvisReadTextReplies",false)},
        {"language",preferences.value("jarvisLanguage","default")},
        {"fastConversation",preferences.value("jarvisFastConversation",false)},
        {"recognitionEngine",preferences.value("jarvisRecognitionEngine","auto")},
        {"recognitionPauseMs",preferences.value("jarvisRecognitionPauseMs",800)},
        {"microphoneTarget",preferences.value("jarvisMicrophoneTarget","")},
        {"voiceProvider",preferences.value("jarvisVoiceProvider","offline")},{"geminiModel",preferences.value("jarvisGeminiModel","gemini-3.8-live")},
        {"geminiIdleSeconds",preferences.value("jarvisGeminiIdleSeconds",25)},
        {"voskModelPath",expanded(preferences.value("jarvisVoskModelPath","").toString())},{"stateDirectory",m_options.stateDirectory}};
    // Russian resolves its bundled model in the worker's packaged runtime.
    // Keep an explicit user model and the legacy default-language model intact.
    if(next["voskModelPath"].toString().isEmpty() && next["language"].toString()=="default")next["voskModelPath"]=m_options.voskModelPath;
    const bool enabled=preferences.value("jarvisEnabled",false).toBool();
    const bool settingsChanged=next!=m_configuration || enabled!=m_enabled;
    const bool ownerChanged=activeOwner!=m_activeOwner;
    m_configuration=std::move(next);m_enabled=enabled;m_activeOwner=activeOwner;
    if(settingsChanged || ownerChanged){m_manualStop=false;m_ownerRetries=0;m_retry.stop();}
    if(!shouldRun()){
        m_restartPending=false;requestStop();
        m_status=m_preview?"Jarvis does not run in preview mode.":!m_enabled?"Jarvis is off. Enable it in Settings.":m_manualStop?"Jarvis stopped. Use Start to resume.":"Jarvis follows the active Panel or Floating presentation.";
    }else if(running() && (settingsChanged || m_stopping)){m_restartPending=true;requestStop();}
    else if(!running() && (settingsChanged || ownerChanged))launch();
    emit changed();
}
void JarvisController::launch(){
    if(running() || !shouldRun())return;
    m_terminalError=false;m_serviceError=false;m_stopping=false;m_badFrames=0;m_output.clear();clearRuntime();
    const auto directory=expanded(m_options.stateDirectory);
    if(!QDir::isAbsolutePath(directory) || QFileInfo(directory).isSymLink() || !QDir().mkpath(directory)
        || !QFile::setPermissions(directory,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner)){
        m_terminalError=true;m_status="Cannot create Jarvis's private state directory.";emit changed();return;
    }
    if(!QFileInfo(m_options.serviceScript).isFile() || m_options.pythonExecutable.isEmpty()){
        m_terminalError=true;m_status="Jarvis service is unavailable. Install the complete package.";emit changed();return;
    }
    if(!QStringList{"read-only","workspace-write","danger-full-access"}.contains(accessMode())){
        m_terminalError=true;m_status="Choose a supported Jarvis computer access mode.";emit changed();return;
    }
    const auto hermesCommand=m_configuration.value("hermesCommand");
    if(!QStringList{"hermes","codex"}.contains(assistantEngine()) || hermesCommand.metaType().id()!=QMetaType::QString
        || hermesCommand.toString().size()>1024 || hermesCommand.toString().contains(QChar::Null)){
        m_terminalError=true;m_status="Choose a supported Jarvis assistant and launcher.";emit changed();return;
    }
    const auto idleValue=m_configuration.value("geminiIdleSeconds");const double idle=idleValue.toDouble();
    const bool idleValid=idleValue.metaType().id()==QMetaType::Int || idleValue.metaType().id()==QMetaType::LongLong
        || idleValue.metaType().id()==QMetaType::UInt || idleValue.metaType().id()==QMetaType::ULongLong || idleValue.metaType().id()==QMetaType::Double;
    if(!QStringList{"offline","gemini-live"}.contains(voiceProvider()) || m_configuration.value("geminiModel").toString()!="gemini-3.8-live"
        || !idleValid || !std::isfinite(idle) || idle!=std::floor(idle) || idle<10 || idle>120){
        m_terminalError=true;m_status="Choose a supported Jarvis conversation provider and live idle limit.";emit changed();return;
    }
    if(m_configuration.value("speechEngine").metaType().id()!=QMetaType::QString
        || !QStringList{"system","piper-gor","piper-denis"}.contains(m_configuration.value("speechEngine").toString())
        || m_configuration.value("readTextReplies").metaType().id()!=QMetaType::Bool){
        m_terminalError=true;m_status="Choose a supported local reply voice and reading option.";emit changed();return;
    }
    if(m_configuration.value("language").metaType().id()!=QMetaType::QString
        || !QStringList{"default","ru"}.contains(m_configuration.value("language").toString())){
        m_terminalError=true;m_status="Choose a supported local conversation language.";emit changed();return;
    }
    if(m_configuration.value("fastConversation").metaType().id()!=QMetaType::Bool){
        m_terminalError=true;m_status="Conversational mode must be enabled or disabled.";emit changed();return;
    }
    const auto pauseValue=m_configuration.value("recognitionPauseMs");const double pause=pauseValue.toDouble();
    const bool pauseNumber=pauseValue.metaType().id()==QMetaType::Int || pauseValue.metaType().id()==QMetaType::LongLong
        || pauseValue.metaType().id()==QMetaType::UInt || pauseValue.metaType().id()==QMetaType::ULongLong || pauseValue.metaType().id()==QMetaType::Double;
    if(m_configuration.value("recognitionEngine").metaType().id()!=QMetaType::QString
        || !QStringList{"auto","whisper","vosk"}.contains(m_configuration.value("recognitionEngine").toString())
        || !pauseNumber || !std::isfinite(pause) || pause!=std::floor(pause) || pause<500 || pause>2000){
        m_terminalError=true;m_status="Choose a supported local recognition engine and speech pause (500–2000 ms).";emit changed();return;
    }
    m_configFile=std::make_unique<QTemporaryFile>(directory+"/controller-XXXXXX.json");
    if(!m_configFile->open() || !m_configFile->setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)){
        m_configFile.reset();m_terminalError=true;m_status="Cannot save Jarvis's private configuration.";emit changed();return;
    }
    const auto bytes=QJsonDocument(QJsonObject::fromVariantMap(m_configuration)).toJson(QJsonDocument::Compact);
    if(m_configFile->write(bytes)!=bytes.size() || !m_configFile->flush()){
        m_configFile.reset();m_terminalError=true;m_status="Cannot save Jarvis's private configuration.";emit changed();return;
    }
    m_configFile->close();
    auto env=QProcessEnvironment::systemEnvironment();env.insert("PYTHONUNBUFFERED","1");
    env.insert("DEV_ISLAND_OWNER_PID",QString::number(QCoreApplication::applicationPid()));env.insert("DEV_ISLAND_SERVICE","jarvis");
    for(const auto *key:{"QT_PLUGIN_PATH","QML_IMPORT_PATH","QML2_IMPORT_PATH"})env.remove(key);
    m_process->setProcessEnvironment(env);m_process->setWorkingDirectory(directory);
    auto args=m_options.pythonArguments;args<<m_options.serviceScript<<"--config"<<m_configFile->fileName();
    m_process->setProgram(m_options.pythonExecutable);m_process->setArguments(args);
    m_status="Starting Jarvis…";m_telegramStatus="Starting";m_microphoneStatus="Starting";
    m_process->start();m_startup.start();emit changed();
}
void JarvisController::clearRuntime(){m_recognitionTrace={};m_commandTrace={};invalidateDesktopAction();m_desktopLastSequence=0;m_desktopStatus.clear();m_desktopPhase.clear();m_microphonePhase="off";m_microphoneLevel=m_microphonePeak=0;m_microphoneSpeech=m_microphoneTestActive=false;m_microphoneDevice.clear();m_microphoneDevices.clear();m_microphoneDevicesStatus.clear();m_microphoneTestStatus.clear();m_ready=false;m_busy=false;m_listening=false;m_speaking=false;m_pendingId.clear();m_telegramStatus="Off";m_microphoneStatus="Off";m_voiceState="stopped";m_voiceStatus="Live voice is not connected.";m_voiceLatencyMs=-1;m_voiceConversationActive=false;m_voiceStopPending=false;m_speechStatus.clear();m_speechActive=false;m_speechStopPending=false;}
void JarvisController::requestStop(){
    invalidateDesktopAction();
    m_retry.stop();m_startup.stop();
    if(running()){
        if(!m_stopping){m_stopping=true;send({{"action","shutdown"}});m_process->closeWriteChannel();m_shutdown.start();}
    }else{clearRuntime();m_configFile.reset();}
}
void JarvisController::start(){
    if(!m_enabled || !m_activeOwner || m_preview){emit changed();return;}
    m_manualStop=false;m_ownerRetries=0;m_retry.stop();
    if(m_stopping){m_restartPending=true;return;}
    launch();
}
void JarvisController::stop(){m_manualStop=true;m_terminalError=false;m_serviceError=false;m_restartPending=false;requestStop();m_status="Stopping Jarvis…";if(!running())m_status="Jarvis stopped. Use Start to resume.";emit changed();}
bool JarvisController::send(QJsonObject command){
    if(!running() || m_process->bytesToWrite()>maximumFrame*2)return false;
    const auto bytes=QJsonDocument(command).toJson(QJsonDocument::Compact)+'\n';
    return bytes.size()<=maximumFrame && m_process->write(bytes)==bytes.size();
}
bool JarvisController::sendText(const QString &text){
    if(!m_ready || m_stopping || !shouldRun() || (m_busy && !(fastConversation() && assistantEngine()=="codex") && !desktopActionsAvailable()) || text.trimmed().isEmpty())return false;
    if(text.toUtf8().size()>maximumInput){m_status="Message is too long. Use at most 32 KiB.";emit changed();return false;}
    const auto id=QString::number(++m_requestSerial);
    if(!send({{"id",id},{"action","text"},{"text",text}})){m_status="Jarvis could not accept this message.";emit changed();return false;}
    if(!m_busy || !desktopActionsAvailable())m_pendingId=id;
    setBusy(true);emit changed();return true;
}
void JarvisController::setBusy(bool busy){
    if(busy && !m_busy){
        m_turnClock.start();
        m_serviceError=false;
        m_providerProgress=false;
        m_status="Thinking…";
    }else if(!busy){
        m_pendingId.clear();
        if(!statusError() && (m_providerProgress || m_status=="Thinking…" || m_status=="Cancellation requested…"))
            m_status="Jarvis is ready.";
        m_providerProgress=false;
    }
    m_busy=busy;
}
void JarvisController::cancel(){invalidateDesktopAction();if(m_ready && send({{"action","cancel"}})){m_status="Cancellation requested…";emit changed();}}
bool JarvisController::setListening(bool enabled){if(!enabled)invalidateDesktopAction();return m_ready && !m_stopping && shouldRun() && send({{"action","listen"},{"enabled",enabled}});}
bool JarvisController::talk(){
    const bool talkAllowed=assistantEngine()=="hermes" ? voiceProvider()=="offline" && !m_busy : fastConversation();
    if(!m_ready || m_stopping || !shouldRun() || !talkAllowed)return false;
    invalidateDesktopAction();
    if(!send({{"id",QString::number(++m_requestSerial)},{"action","talk"}}))return false;
    clearTraceLabels();
    m_speechStopPending=m_speechActive || m_speaking;m_microphoneStatus="Preparing to listen…";emit changed();return true;
}
bool JarvisController::startVoiceConversation(){
    if(!m_ready || m_stopping || !shouldRun() || m_busy || m_voiceConversationActive || m_voiceStopPending || voiceProvider()!="gemini-live")return false;
    if(!send({{"action","voice_start"}}))return false;
    m_voiceState="connecting";m_voiceStatus="Connecting to Gemini Live…";m_voiceLatencyMs=-1;m_voiceConversationActive=true;
    emit changed();return true;
}
bool JarvisController::stopVoiceConversation(){
    if(!m_ready || m_stopping || !shouldRun() || m_voiceStopPending || voiceProvider()!="gemini-live")return false;
    if(!send({{"action","voice_stop"}}))return false;
    m_voiceStopPending=true;m_voiceStatus="Stopping live voice…";emit changed();return true;
}
bool JarvisController::hasAssistantReply()const{
    for(auto it=m_messages.crbegin();it!=m_messages.crend();++it){
        const auto message=it->toMap();
        if(message.value("role").toString()=="assistant" && !message.value("text").toString().trimmed().isEmpty())return true;
    }
    return false;
}
bool JarvisController::speakLastReply(){
    if(!m_ready || m_stopping || !shouldRun() || m_busy || m_speechActive || m_speechStopPending
        || !speechEnabled() || !hasAssistantReply() || voiceProvider()!="offline")return false;
    if(!send({{"id",QString::number(++m_requestSerial)},{"action","speak"}}))return false;
    m_speechActive=true;m_speechStatus="Starting local reading…";emit changed();return true;
}
bool JarvisController::testSpeech(){
    if(!m_ready || m_stopping || !shouldRun() || m_busy || m_speechActive || m_speechStopPending
        || !speechEnabled() || voiceProvider()!="offline")return false;
    if(!send({{"id",QString::number(++m_requestSerial)},{"action","speech_test"}}))return false;
    m_speechActive=true;m_speechStatus="Starting local voice test…";emit changed();return true;
}
bool JarvisController::stopSpeech(){
    if(!m_ready || m_stopping || !shouldRun() || m_speechStopPending || voiceProvider()!="offline"
        || (!m_speechActive && !m_speaking))return false;
    if(!send({{"id",QString::number(++m_requestSerial)},{"action","speech_stop"}}))return false;
    m_speechStopPending=true;m_speechStatus="Stopping local reading…";emit changed();return true;
}
void JarvisController::reset(){if(m_ready && !m_busy && !m_stopping){invalidateDesktopAction();send({{"action","reset"}});}}
bool JarvisController::testMicrophone(){
    if(!m_ready || m_stopping || !shouldRun() || voiceProvider()!="offline" || m_microphoneTestActive)return false;
    invalidateDesktopAction();
    if(!send({{"action","microphone_check"}}))return false;
    m_microphoneTestActive=true;m_microphoneTestStatus="Preparing microphone check…";m_microphonePhase="checking";m_microphoneStatus=m_microphoneTestStatus;emit changed();return true;
}
bool JarvisController::stopMicrophoneTest(){
    if(!m_ready || m_stopping || !m_microphoneTestActive || !send({{"action","microphone_check_cancel"}}))return false;
    m_microphoneTestActive=false;emit changed();return true;
}
bool JarvisController::refreshMicrophoneDevices(){
    if(!m_ready || m_stopping || !shouldRun() || voiceProvider()!="offline" || !send({{"action","microphone_devices"}}))return false;
    m_microphoneDevicesStatus="Reading microphone inputs…";emit changed();return true;
}
void JarvisController::setDesktopActionHandler(DesktopHandler handler){invalidateDesktopAction();m_desktopHandler=std::move(handler);if(m_ready)advertiseDesktopActions();emit changed();}
void JarvisController::advertiseDesktopActions(){
    QJsonArray actions;if(desktopActionsAvailable())actions={"open_section","media_control"};
    send({{"action","desktop_capabilities"},{"actions",actions}});
}
void JarvisController::invalidateDesktopAction(){
    ++m_desktopGeneration;m_desktopTimer.stop();
    if(!m_desktopPendingId.isEmpty()){m_desktopPendingId.clear();m_desktopPhase="cancelled";m_desktopStatus="Local action cancelled; already performed changes may remain.";emit desktopActionInvalidated();}
}
void JarvisController::finishDesktopAction(QString id,quint64 generation,bool ok,QString state,QString message){
    if(id.isEmpty() || generation!=m_desktopGeneration || id!=m_desktopPendingId)return;
    m_desktopPendingId.clear();m_desktopTimer.stop();
    if(!m_ready || m_stopping || !shouldRun())return;
    if(state!="requested" && state!="completed"){ok=false;state="requested";message="Island returned an invalid action receipt.";}
    m_desktopPhase=ok?state:"error";m_desktopStatus=message.left(512);
    send({{"action","desktop_result"},{"requestId",id},{"ok",ok},{"state",state},{"message",m_desktopStatus}});emit changed();
}
void JarvisController::handleDesktopAction(const QJsonObject &event){
    const auto id=event.value("requestId").toString();
    const auto action=event.value("action").toString(),target=event.value("target").toString();
    const auto seqValue=event.value("sequence");const double sequence=seqValue.toDouble();
    const bool validId=event.value("requestId").isString() && QRegularExpression("^[A-Za-z0-9_-]{1,128}$").match(id).hasMatch();
    const bool validSequence=seqValue.isDouble() && std::isfinite(sequence) && sequence>=1 && sequence<=9007199254740991. && sequence==std::floor(sequence);
    const bool validAction=event.value("action").isString() && event.value("target").isString() &&
        ((action=="open_section" && QStringList{"telegram","youtube","notion","music","terminal","home","shortcuts"}.contains(target)) ||
         (action=="media_control" && QStringList{"play","pause","next","previous"}.contains(target)));
    if(!validId || !validSequence)return;
    auto reject=[&](QString message){if(m_ready && !m_stopping)send({{"action","desktop_result"},{"requestId",id},{"ok",false},{"state","requested"},{"message",message}});};
    if(quint64(sequence)<=m_desktopLastSequence){if(id!=m_desktopPendingId)reject("Duplicate or stale local action was ignored.");return;}
    m_desktopLastSequence=quint64(sequence);
    if(!m_ready || m_stopping || !shouldRun() || !desktopActionsAvailable()){reject("Local actions are unavailable in this presentation.");return;}
    if(!validAction){reject("Unsupported local action or target.");return;}
    if(!m_desktopPendingId.isEmpty()){reject("Another local action is still pending.");return;}
    m_desktopPendingId=id;m_desktopPhase="executing";m_desktopStatus="Performing local action…";m_desktopTimer.start();
    const auto generation=++m_desktopGeneration;QPointer<JarvisController> guard(this);
    m_desktopHandler(id,action,target,[guard,id,generation](bool ok,QString state,QString message){if(guard)guard->finishDesktopAction(id,generation,ok,std::move(state),std::move(message));});
}
void JarvisController::fail(const QString &message){m_terminalError=true;m_restartPending=false;m_status=message;requestStop();emit changed();}
void JarvisController::readOutput(){
    qsizetype consumed=0;
    while(m_process->bytesAvailable()>0 && consumed<256*1024){
        const auto chunk=m_process->read(16*1024);consumed+=chunk.size();
        if(m_terminalError)continue;
        m_output+=chunk;
        for(;;){
            const auto end=m_output.indexOf('\n');if(end<0)break;
            if(end>maximumFrame){fail("Jarvis sent an oversized protocol message.");m_output.clear();return;}
            auto line=m_output.left(end);m_output.remove(0,end+1);if(line.trimmed().isEmpty())continue;
            QJsonParseError error;const auto document=QJsonDocument::fromJson(line,&error);
            if(error.error!=QJsonParseError::NoError || !document.isObject()){
                if(++m_badFrames>=4){fail("Jarvis returned invalid protocol data.");m_output.clear();return;}
                continue;
            }
            handleEvent(document.object());if(m_terminalError)return;
        }
        if(m_output.size()>maximumFrame){fail("Jarvis sent an oversized protocol message.");m_output.clear();return;}
    }
    if(m_process->bytesAvailable()>0)QTimer::singleShot(0,this,&JarvisController::readOutput);
}
void JarvisController::appendMessage(const QString &role,const QString &source,const QString &text){
    m_messages.append(QVariantMap{{"role",role},{"source",source},{"text",text}});
    qsizetype size=0;for(const auto &entry:m_messages)size+=entry.toMap().value("text").toString().toUtf8().size();
    while(m_messages.size()>100 || size>maximumHistory){size-=m_messages.front().toMap().value("text").toString().toUtf8().size();m_messages.removeFirst();}
    emit messagesChanged();
}
void JarvisController::clearTraceLabels(){
    // Keep the sequence watermarks until the worker process changes.
    m_recognitionTrace.label.clear();
    m_recognitionTrace.finished=true;
    m_commandTrace.label.clear();
    m_commandTrace.finished=true;
}

void JarvisController::updateRecognitionTrace(const QJsonObject &event){
    if(!m_ready || m_stopping || m_microphoneTestActive || event["checking"].toBool() || voiceProvider()!="offline"
            || event["source"].toString()!="microphone")return;
    auto &trace=m_recognitionTrace;
    const qint64 sequence=event["segmentId"].toInteger(-1);
    const auto stage=event["stage"].toString();
    if(sequence<=0)return;
    if(stage=="end_detected"){
        if(sequence>trace.sequence)trace={sequence,false,QStringLiteral("Speech ended · waiting for recognition")};
        return;
    }
    if(sequence!=trace.sequence || trace.finished)return;
    if(stage=="transcription_started"){
        trace.label="Speech ended · recognizing";
        return;
    }
    if(stage=="transcription_completed"){
        const auto elapsed=event["elapsedMs"].toInteger(-1);
        if(!event["recognized"].isBool() || elapsed<0 || elapsed>3600000)return;
        trace.label=(event["recognized"].toBool()?QStringLiteral("Speech recognized"):QStringLiteral("No words recognized"))
                +QStringLiteral(" · %1 ms to transcribe").arg(elapsed);
    }else if(stage=="transcription_failed")trace.label="Speech ended · recognition failed";
    else if(stage=="transcription_cancelled")trace.label="Speech ended · recognition cancelled";
    else if(stage=="recognition_busy")trace.label="Speech ended · recognizer was busy";
    else return;
    trace.finished=true;
}

void JarvisController::updateCommandTrace(const QJsonObject &event){
    if(!m_ready || m_stopping)return;
    auto &trace=m_commandTrace;
    const auto sequence=event["sequence"].toInteger(-1),elapsed=event["elapsedMs"].toInteger(-1);
    const auto source=event["source"].toString(),route=event["route"].toString(),state=event["state"].toString();
    if(sequence<=0 || elapsed<0 || elapsed>3600000 || (source!="text" && source!="microphone"))return;
    if(voiceProvider()!="offline" && (assistantEngine()!="hermes" || source!="text"))return;
    const auto prefix=source=="text"?QStringLiteral("Typed command · "):QStringLiteral("Voice command · ");
    if(state=="accepted" && route=="pending"){
        if(sequence>trace.sequence)trace={sequence,false,prefix+QStringLiteral("received")};
        return;
    }
    if(sequence!=trace.sequence || trace.finished)return;
    static const QHash<QString,QString> labels{
        {"local/answered","answered locally"}, {"desktop/executing","waiting for the desktop"},
        {"desktop/requested","desktop request acknowledged"}, {"desktop/completed","desktop action confirmed"},
        {"desktop/cancelled","desktop request cancelled"}, {"desktop/error","desktop action unconfirmed"},
        {"hermes/executing","routing to Hermes"}, {"hermes/answered","Hermes replied"},
        {"hermes/finished","Hermes turn finished"}, {"hermes/error","Hermes request failed"},
        {"hermes/cancelled","Hermes request cancelled"},
        {"codex/executing","routing to Codex"}, {"codex/answered","Codex replied"},
        {"codex/finished","Codex turn finished"}, {"codex/steered","added to the current Codex task"},
        {"codex/error","Codex request failed"}, {"codex/cancelled","Codex request cancelled"},
        {"pending/error","request failed"}, {"pending/cancelled","request cancelled"}
    };
    const auto entry=labels.constFind(route+"/"+state);
    if(entry==labels.constEnd())return;
    trace.finished=state!="executing";
    trace.label=prefix+entry.value()+(trace.finished?QStringLiteral(" · %1 ms").arg(elapsed):QString());
}

void JarvisController::handleEvent(const QJsonObject &event){
    const auto kind=bounded(event["event"],32);
    if(kind=="ready"){
        if(m_stopping || !shouldRun())return;
        if(event["protocol"].toInt()!=1){fail("Unsupported Jarvis service protocol.");return;}
        const bool firstReady=!m_ready;m_startup.stop();m_ready=true;m_messages.clear();emit messagesChanged();m_ownerRetries=0;m_status="Jarvis is ready.";
        if(firstReady && desktopActionsAvailable())advertiseDesktopActions();
    }else if(kind=="command_trace"){
        updateCommandTrace(event);
    }else if(kind=="timing"){
        updateRecognitionTrace(event);
    }else if(kind=="desktop_action"){
        handleDesktopAction(event);
    }else if(kind=="microphone_level"){
        const auto level=event.value("level"),peak=event.value("peak");
        if(level.isDouble() && std::isfinite(level.toDouble()) && level.toDouble()>=0 && level.toDouble()<=1)m_microphoneLevel=level.toDouble();
        if(peak.isDouble() && std::isfinite(peak.toDouble()) && peak.toDouble()>=0 && peak.toDouble()<=1)m_microphonePeak=peak.toDouble();
        if(event.value("speech").isBool())m_microphoneSpeech=event.value("speech").toBool();
        if(event.value("device").isString())m_microphoneDevice=bounded(event.value("device"),256);
        const auto phase=event.value("phase").toString();if(microphonePhaseKnown(phase))m_microphonePhase=phase;
    }else if(kind=="microphone_check"){
        const auto state=event.value("state").toString();
        if(QStringList{"starting","listening","recognized","finished","error","cancelled"}.contains(state)){
            m_microphoneTestActive=event.value("active").isBool()?event.value("active").toBool():state=="starting" || state=="listening" || state=="recognized";
            m_microphonePhase=m_microphoneTestActive?"checking":state=="error"?"error":state=="recognized"?"transcribing":m_listening?"waiting_wake":"off";
            const auto reason=event.value("reason").toString();
            if(!m_microphoneTestActive && QStringList{"no_audio","no_sound","too_quiet"}.contains(reason))m_microphonePhase="no_audio";
            else if(!m_microphoneTestActive && reason=="no_speech")m_microphonePhase="no_speech";
            if(event.value("message").isString())m_microphoneStatus=bounded(event.value("message"),512);
            else if(!reason.isEmpty())m_microphoneStatus=reason.left(512);
            if(state=="starting")m_microphoneTestStatus="Preparing microphone check…";
            else if(event.value("message").isString() && !event.value("message").toString().isEmpty())m_microphoneTestStatus=bounded(event.value("message"),512);
            else if(state=="recognized")m_microphoneTestStatus="Speech recognized. Finishing the microphone check…";
            else if(state=="cancelled")m_microphoneTestStatus="Microphone check cancelled.";
            else if(!reason.isEmpty())m_microphoneTestStatus=reason.left(512);
            if(event.value("device").isString())m_microphoneDevice=bounded(event.value("device"),256);
            if(event.value("text").isString() && !event.value("text").toString().isEmpty())m_transcript=bounded(event.value("text"),8192);
        }
    }else if(kind=="microphone_devices"){
        const auto devices=event.value("devices");
        if(devices.isArray() && devices.toArray().size()<=64){
            QVariantList checked;bool valid=true;
            for(const auto &entry:devices.toArray()){
                const auto object=entry.toObject();const auto id=object.value("id"),name=object.value("name");
                if(!entry.isObject() || !id.isString() || !name.isString() || id.toString().isEmpty() || id.toString().toUcs4().size()>256 || name.toString().toUcs4().size()>256){valid=false;break;}
                bool control=false;for(const auto ch:id.toString())if(ch.isNull() || ch.category()==QChar::Other_Control)control=true;
                if(control){valid=false;break;}checked.append(QVariantMap{{"id",id.toString()},{"name",name.toString()}});
            }
            if(valid)m_microphoneDevices=checked;
        }
        m_microphoneDevicesStatus=event.value("error").isString()?bounded(event.value("error"),512):QString();
        if(!m_microphoneDevicesStatus.isEmpty())m_microphoneStatus=m_microphoneDevicesStatus;
    }else if(kind=="status"){
        const auto channel=bounded(event["channel"],32),state=bounded(event["state"],64),message=bounded(event["message"]);
        if(channel=="engine"){
            if(state=="progress" && (!m_ready || !m_busy || m_stopping || m_status=="Cancellation requested…"))return;
            m_providerProgress=state=="progress" || state=="working";
            m_serviceError=state=="error" || state=="unavailable";
            m_status=message.isEmpty()?state:message;
        }
        else if(channel=="telegram")m_telegramStatus=message.isEmpty()?state:message;
        else if(channel=="microphone"){
            m_microphoneStatus=message.isEmpty()?state:message;
            // A local decoder may be transcribing while capture still runs.
            // Preserve Stop listening for that case; older workers omit active.
            m_listening=event["active"].isBool()?event["active"].toBool():state=="listening" || state=="recording" || state=="live";
            const auto phase=event.value("phase").toString();
            if(microphonePhaseKnown(phase))m_microphonePhase=phase;
            else m_microphonePhase=state=="transcribing"?"transcribing":m_listening?"waiting_wake":state=="error"?"error":"off";
        }else if(channel=="desktop"){
            if(QStringList{"executing","requested","completed","error","cancelled"}.contains(state)){m_desktopPhase=state;m_desktopStatus=message.isEmpty()?state:message;}
        }else if(channel=="voice"){
            if(!QStringList{"connecting","listening","processing","playback","missing-key","quota","stopped","error"}.contains(state))return;
            m_voiceState=state;m_voiceStatus=message.isEmpty()?state:message;
            const bool activeState=state=="connecting" || state=="listening" || state=="processing" || state=="playback";
            // Playback can degrade while the microphone still captures. The
            // service's explicit activity flag keeps Stop voice available.
            m_voiceConversationActive=event["active"].isBool()?event["active"].toBool():activeState;
            if(!m_voiceConversationActive)m_voiceStopPending=false;
            if(state=="connecting" || state=="processing")m_voiceLatencyMs=-1;
            if(event["latencyMs"].isDouble()){
                const double latency=event["latencyMs"].toDouble();
                if(latency>=0 && latency<=600000 && latency==std::floor(latency))m_voiceLatencyMs=int(latency);
            }
        }else if(channel=="speech"){
            if(!QStringList{"ready","starting","playing","stopped","error","unavailable"}.contains(state))return;
            m_speechStatus=(message.isEmpty()?state:message).left(2048);
            m_speechActive=state=="starting" || state=="playing";
            if(!m_speechActive)m_speechStopPending=false;
        }
    }else if(kind=="message"){
        const auto role=bounded(event["role"],32),source=bounded(event["source"],32),text=bounded(event["text"],16000);
        if(!QStringList{"user","assistant","system"}.contains(role) || !QStringList{"text","telegram","microphone","system"}.contains(source) || text.isEmpty())return;
        appendMessage(role,source,text);
        if (role == "assistant" && source != "system" && !event["history"].toBool()) emit replyReceived();
        if(m_busy && role=="assistant" && source!="system" && !event["history"].toBool() && m_serviceError){
            // A rejected follow-up can coexist with a successful original turn.
            m_serviceError=false;
            m_providerProgress=true;
            m_status="Jarvis received a reply.";
        }
    }
    else if(kind=="busy" && event["value"].isBool())setBusy(event["value"].toBool());
    else if(kind=="speaking" && event["value"].isBool()){
        m_speaking=event["value"].toBool();
        if(voiceProvider()=="offline"){
            m_speechActive=m_speaking;
            if(!m_speaking)m_speechStopPending=false;
        }
    }
    else if(kind=="transcript")m_transcript=bounded(event["text"],16000);
    else if(kind=="wake"){if(m_ready && shouldRun() && !m_stopping)emit wakeRequested();}
    else if(kind=="cleared"){m_messages.clear();emit messagesChanged();m_transcript.clear();clearTraceLabels();}
    else if(kind=="error"){
        m_serviceError=true;m_providerProgress=false;m_status=bounded(event["message"]);
        if(m_status.isEmpty())m_status="Jarvis could not complete the request.";
        if(m_ready && !m_stopping)appendMessage("error","system",m_status);
        // A rejected follow-up does not finish the original streaming turn.
        // In conversational mode the worker's busy events remain authoritative.
        if(!m_pendingId.isEmpty() && bounded(event["id"],128)==m_pendingId && !fastConversation())setBusy(false);
    }
    emit changed();
}
