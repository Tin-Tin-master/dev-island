#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTemporaryFile>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <memory>
#include <functional>
class QJsonObject;

struct JarvisOptions {
    QString pythonExecutable;
    QStringList pythonArguments{QStringLiteral("-u")};
    QString serviceScript;
    QString stateDirectory;
    QString voskModelPath;
    int startupTimeoutMs=15000;
    int shutdownTimeoutMs=5000;
    int ownerRetryMs=500;
    int maximumOwnerRetries=10;
    int desktopActionTimeoutMs=8000;
};

class JarvisController final:public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool listening READ listening NOTIFY changed)
    Q_PROPERTY(bool speaking READ speaking NOTIFY changed)
    Q_PROPERTY(bool speechEnabled READ speechEnabled NOTIFY changed)
    Q_PROPERTY(bool speechActive READ speechActive NOTIFY changed)
    Q_PROPERTY(bool hasAssistantReply READ hasAssistantReply NOTIFY changed)
    Q_PROPERTY(QString speechStatus READ speechStatus NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool statusError READ statusError NOTIFY changed)
    Q_PROPERTY(QString transcript READ transcript NOTIFY changed)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString telegramStatus READ telegramStatus NOTIFY changed)
    Q_PROPERTY(QString microphoneStatus READ microphoneStatus NOTIFY changed)
    Q_PROPERTY(QString accessMode READ accessMode NOTIFY changed)
    Q_PROPERTY(QString assistantEngine READ assistantEngine NOTIFY changed)
    Q_PROPERTY(QString voiceProvider READ voiceProvider NOTIFY changed)
    Q_PROPERTY(QString voiceState READ voiceState NOTIFY changed)
    Q_PROPERTY(QString voiceStatus READ voiceStatus NOTIFY changed)
    Q_PROPERTY(int voiceLatencyMs READ voiceLatencyMs NOTIFY changed)
    Q_PROPERTY(bool conversationActive READ conversationActive NOTIFY changed)
    Q_PROPERTY(bool fastConversation READ fastConversation NOTIFY changed)
    Q_PROPERTY(bool desktopActionsAvailable READ desktopActionsAvailable NOTIFY changed)
    Q_PROPERTY(QString desktopActionStatus READ desktopActionStatus NOTIFY changed)
    Q_PROPERTY(QString desktopActionPhase READ desktopActionPhase NOTIFY changed)
    Q_PROPERTY(QString microphonePhase READ microphonePhase NOTIFY changed)
    Q_PROPERTY(double microphoneLevel READ microphoneLevel NOTIFY changed)
    Q_PROPERTY(double microphonePeak READ microphonePeak NOTIFY changed)
    Q_PROPERTY(bool microphoneSpeech READ microphoneSpeech NOTIFY changed)
    Q_PROPERTY(QString microphoneDevice READ microphoneDevice NOTIFY changed)
    Q_PROPERTY(QString microphoneTarget READ microphoneTarget NOTIFY changed)
    Q_PROPERTY(QVariantList microphoneDevices READ microphoneDevices NOTIFY changed)
    Q_PROPERTY(QString microphoneDevicesStatus READ microphoneDevicesStatus NOTIFY changed)
    Q_PROPERTY(bool microphoneTestActive READ microphoneTestActive NOTIFY changed)
    Q_PROPERTY(QString microphoneTestStatus READ microphoneTestStatus NOTIFY changed)
    Q_PROPERTY(QString recognitionTrace READ recognitionTrace NOTIFY changed)
    Q_PROPERTY(QString commandTrace READ commandTrace NOTIFY changed)
public:
    using DesktopResult = std::function<void(bool,QString,QString)>;
    using DesktopHandler = std::function<void(QString,QString,QString,DesktopResult)>;
    explicit JarvisController(QString configPath,bool preview=false,QObject *parent=nullptr);
    JarvisController(QString configPath,JarvisOptions options,bool preview=false,QObject *parent=nullptr);
    ~JarvisController() override;
    static JarvisOptions defaultOptions();
    void configure(const QVariantMap &preferences,bool activeOwner);
    bool enabled()const{return m_enabled;}
    bool running()const{return m_process->state()!=QProcess::NotRunning;}
    bool ready()const{return m_ready;}
    bool busy()const{return m_busy;}
    bool listening()const{return m_listening;}
    bool speaking()const{return m_speaking;}
    bool speechEnabled()const{return m_configuration.value("speechEnabled",true).toBool();}
    bool speechActive()const{return m_speechActive;}
    bool hasAssistantReply()const;
    QString speechStatus()const{return m_speechStatus;}
    QString status()const{return m_status;}
    bool statusError()const{return m_serviceError || m_terminalError;}
    Q_INVOKABLE int busySeconds()const{return m_busy ? int(m_turnClock.elapsed()/1000) : 0;}
    QString transcript()const{return m_transcript;}
    QVariantList messages()const{return m_messages;}
    QString telegramStatus()const{return m_telegramStatus;}
    QString microphoneStatus()const{return m_microphoneStatus;}
    QString accessMode()const{return m_configuration.value("accessMode").toString();}
    QString assistantEngine()const{return m_configuration.value("assistantEngine","hermes").toString();}
    QString voiceProvider()const{return m_configuration.value("voiceProvider","offline").toString();}
    QString voiceState()const{return m_voiceState;}
    QString voiceStatus()const{return m_voiceStatus;}
    int voiceLatencyMs()const{return m_voiceLatencyMs;}
    bool conversationActive()const{return m_voiceConversationActive;}
    bool fastConversation()const{return voiceProvider()=="offline" && m_configuration.value("fastConversation",false).toBool();}
    bool desktopActionsAvailable()const{return bool(m_desktopHandler) && (voiceProvider()=="offline" || assistantEngine()=="hermes") && accessMode()=="danger-full-access" && !m_preview;}
    QString desktopActionStatus()const{return m_desktopStatus;}
    QString desktopActionPhase()const{return m_desktopPhase;}
    QString microphonePhase()const{return m_microphonePhase;}
    double microphoneLevel()const{return m_microphoneLevel;}
    double microphonePeak()const{return m_microphonePeak;}
    bool microphoneSpeech()const{return m_microphoneSpeech;}
    QString microphoneDevice()const{return m_microphoneDevice;}
    QString microphoneTarget()const{return m_configuration.value("microphoneTarget").toString();}
    QVariantList microphoneDevices()const{return m_microphoneDevices;}
    QString microphoneDevicesStatus()const{return m_microphoneDevicesStatus;}
    bool microphoneTestActive()const{return m_microphoneTestActive;}
    QString microphoneTestStatus()const{return m_microphoneTestStatus;}
    QString recognitionTrace()const{return m_recognitionTrace.label;}
    QString commandTrace()const{return m_commandTrace.label;}
    void setDesktopActionHandler(DesktopHandler handler);
    qint64 processId()const{return m_process->processId();}
    Q_INVOKABLE bool sendText(const QString &text);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE bool setListening(bool enabled);
    Q_INVOKABLE bool talk();
    Q_INVOKABLE bool startVoiceConversation();
    Q_INVOKABLE bool stopVoiceConversation();
    Q_INVOKABLE bool speakLastReply();
    Q_INVOKABLE bool testSpeech();
    Q_INVOKABLE bool stopSpeech();
    Q_INVOKABLE bool testMicrophone();
    Q_INVOKABLE bool stopMicrophoneTest();
    Q_INVOKABLE bool refreshMicrophoneDevices();
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void reset();
signals:
    void messagesChanged();
    void replyReceived();
    void changed();
    void wakeRequested();
    void desktopActionInvalidated();
private:
    void advertiseDesktopActions();
    void handleDesktopAction(const QJsonObject &event);
    void finishDesktopAction(QString id,quint64 generation,bool ok,QString state,QString message);
    void invalidateDesktopAction();
    bool shouldRun()const;
    void launch();
    void requestStop();
    bool send(QJsonObject command);
    void readOutput();
    void handleEvent(const QJsonObject &event);
    void appendMessage(const QString &role,const QString &source,const QString &text);
    void setBusy(bool busy);
    void updateRecognitionTrace(const QJsonObject &event);
    void updateCommandTrace(const QJsonObject &event);
    void clearTraceLabels();
    void fail(const QString &message);
    void clearRuntime();
    QProcess *m_process;
    JarvisOptions m_options;
    QTimer m_startup,m_shutdown,m_retry,m_desktopTimer;
    std::unique_ptr<QTemporaryFile> m_configFile;
    QVariantMap m_configuration;
    QByteArray m_output;
    QVariantList m_messages;
    QString m_status=QStringLiteral("Jarvis is off. Enable it in Settings.");
    QElapsedTimer m_turnClock;
    bool m_providerProgress=false;
    QString m_transcript,m_telegramStatus=QStringLiteral("Off"),m_microphoneStatus=QStringLiteral("Off"),m_pendingId;
    QString m_voiceState=QStringLiteral("stopped"),m_voiceStatus=QStringLiteral("Live voice is not connected.");
    QString m_speechStatus;
    bool m_speechActive=false,m_speechStopPending=false;
    int m_voiceLatencyMs=-1;
    bool m_voiceConversationActive=false,m_voiceStopPending=false;
    bool m_preview=false,m_enabled=false,m_activeOwner=false,m_ready=false,m_busy=false,m_listening=false,m_speaking=false;
    bool m_manualStop=false,m_stopping=false,m_restartPending=false,m_terminalError=false,m_serviceError=false;
    int m_badFrames=0,m_ownerRetries=0;
    quint64 m_requestSerial=0;
    DesktopHandler m_desktopHandler;
    QString m_desktopPendingId,m_desktopStatus,m_desktopPhase;
    quint64 m_desktopGeneration=0,m_desktopLastSequence=0;
    QString m_microphonePhase="off",m_microphoneDevice;
    double m_microphoneLevel=0,m_microphonePeak=0;
    bool m_microphoneSpeech=false,m_microphoneTestActive=false;
    QVariantList m_microphoneDevices;
    QString m_microphoneDevicesStatus;
    QString m_microphoneTestStatus;
    struct TraceStatus {
        qint64 sequence=0;
        bool finished=false;
        QString label;
    };
    TraceStatus m_recognitionTrace,m_commandTrace;
};
