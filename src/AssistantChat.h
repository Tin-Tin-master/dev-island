#pragma once
#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>

// Wire adapters own their processes. Nothing here edits CLI configuration or credentials.
class AssistantChat : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *messages READ messages CONSTANT)
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString diagnostics READ diagnostics NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(bool viewActive READ viewActive WRITE setViewActive NOTIFY changed)
    Q_PROPERTY(QVariantList requests READ requests NOTIFY requestsChanged)
    Q_PROPERTY(bool needsKey READ needsKey CONSTANT)
    Q_PROPERTY(bool hasKey READ hasKey NOTIFY changed)
public:
    explicit AssistantChat(QString provider, bool preview=false, QObject *parent=nullptr, QNetworkAccessManager *network=nullptr);
    ~AssistantChat() override;
    QAbstractItemModel *messages(){return this;}
    int rowCount(const QModelIndex &parent={}) const override{return parent.isValid()?0:int(m_messages.size());}
    QVariant data(const QModelIndex &,int) const override;
    QHash<int,QByteArray> roleNames()const override;
    QVariantList models()const{return m_models;}
    QString model()const{return m_model;}
    QString reasoningEffort()const;
    void setModel(QString);
    QString state()const{return m_state;}
    QString status()const{return m_status;}
    QString diagnostics()const{return m_diagnostics;}
    bool busy()const{return m_busy;}
    bool connected()const{return m_connected;}
    bool viewActive()const{return m_visible;}
    void setViewActive(bool);
    QVariantList requests()const;
    bool needsKey()const{return m_provider=="openrouter";}
    bool hasKey()const{return !m_key.isEmpty();}
    void configure(QString executable,QString directory);
    Q_INVOKABLE void connectService();
    Q_INVOKABLE bool send(QString text);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void newConversation();
    Q_INVOKABLE void setApiKey(QString key);
    Q_INVOKABLE void acknowledge(QString token);
    Q_INVOKABLE bool decide(QString token,bool approve);
    Q_INVOKABLE bool answer(QString token,QVariantMap answers);
    // Shared pure validation/parsing paths used by deterministic protocol tests.
    static QVariantList catalog(const QJsonArray &);
    static QStringList claudeArguments(const QString &session={});
signals:
    void changed();
    void requestsChanged();
private:
    struct Message {QString role,text,item;};
    struct Pending {QString token,method;QJsonValue id;QJsonObject params;bool shown=false;qint64 created=0;};
    void state(QString name,QString message,bool busy=false);
    void fail(QString message);
    void append(QString role,QString text,QString item={});
    void delta(QString text,QString item={});
    void scheduleTextChange(int row);
    void launch(bool catalogOnly=false);
    void consume(QByteArray);
    void dispatch(const QJsonObject &);
    void codex(const QJsonObject &);
    void claude(const QJsonObject &);
    int rpc(QString method,QJsonObject params);
    void write(QJsonObject);
    void beginCodexTurn();
    void response(Pending request,QJsonObject result);
    void cancelRequests();
    void interrupt();
    void dispose();
    void httpModels();
    void httpSend(QString);
    void consumeSse(QByteArray);
    void deadline();
    QString clean(QString)const;
    QString m_provider,m_program,m_directory,m_model,m_thread,m_turn,m_claudeSession,m_prompt,m_key;
    QString m_state="idle",m_status="Choose Chat, Terminal or Web for this section.",m_diagnostics;
    bool m_preview=false,m_busy=false,m_connected=false,m_visible=false,m_initialized=false,m_stopping=false,m_sseDone=false;
    QPointer<QProcess> m_process;
    QPointer<QNetworkReply> m_reply;
    QNetworkAccessManager m_network;
    QNetworkAccessManager *m_http=nullptr;
    int m_catalogPages=0;
    QTemporaryDir m_emptyDirectory;
    QByteArray m_buffer,m_httpBuffer;
    QList<Message> m_messages;
    QVariantList m_models;
    QList<Pending> m_pending;
    QHash<int,QString> m_calls;
    QHash<QString,QJsonObject> m_items;
    int m_nextId=0,m_dirtyFirst=-1;
    QTimer m_textTimer,m_deadline;
    QElapsedTimer m_clock;
    qint64 m_activity=0,m_retryAt=0;
};
