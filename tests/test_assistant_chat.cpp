#include "AssistantChat.h"
#include "AssistantSections.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <cstring>
class MemoryReply:public QNetworkReply {
    QByteArray m_data;qsizetype m_offset=0;bool m_aborted=false;
public:
    MemoryReply(QNetworkRequest request,QByteArray body,int status,QObject *parent):QNetworkReply(parent),m_data(std::move(body)){
        setRequest(request);setUrl(request.url());setAttribute(QNetworkRequest::HttpStatusCodeAttribute,status);setRawHeader("Retry-After","1");open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        QTimer::singleShot(0,this,[this]{if(m_aborted)return;emit readyRead();if(!m_aborted){setFinished(true);emit finished();}});
    }
    void abort()override{if(m_aborted)return;m_aborted=true;setError(OperationCanceledError,"Cancelled");setFinished(true);emit finished();}
    qint64 bytesAvailable()const override{return m_data.size()-m_offset+QNetworkReply::bytesAvailable();}
protected:
    qint64 readData(char *out,qint64 max)override{auto n=std::min(qint64(m_data.size()-m_offset),max);if(n<=0)return -1;memcpy(out,m_data.constData()+m_offset,size_t(n));m_offset+=n;return n;}
};
class MemoryNetwork:public QNetworkAccessManager {
public:
    QList<QNetworkRequest> calls;QByteArray sent;int responseStatus=200;QByteArray stream;
protected:
    QNetworkReply *createRequest(Operation op,const QNetworkRequest &request,QIODevice *body)override{
        calls.append(request);if(body)sent=body->readAll();
        const auto bytes=op==GetOperation?QByteArray("{\"data\":[{\"id\":\"test/model\",\"name\":\"Fixture model\"}]}"):stream;
        return new MemoryReply(request,bytes,op==GetOperation?200:responseStatus,this);
    }
};

class ChatTests:public QObject {
    Q_OBJECT
    static QByteArray read(QString p){QFile f(p);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();}
    static QString fixture(){return QStringLiteral(ISLAND_CHAT_FIXTURE);}
private slots:
    void catalogExcludesHiddenAndInvalidIds(){auto rows=AssistantChat::catalog(QJsonArray{QJsonObject{{"id","valid"},{"name","A"}},QJsonObject{{"id","hidden"},{"hidden",true}},QJsonObject{{"id","valid"}},QJsonObject{{"id","bad\n--flag"}}});QCOMPARE(rows.size(),1);QCOMPARE(rows.first().toMap()["id"].toString(),QString("valid"));}
    void codexUsesItsCatalogAndStreamsWithoutDuplicates(){QTemporaryDir d;AssistantChat chat("codex");chat.configure(fixture(),d.path());chat.setViewActive(true);chat.connectService();QTRY_VERIFY(chat.connected());QCOMPARE(chat.model(),QString("codex-account-default"));chat.setModel("gpt-6.1-sol");QCOMPARE(chat.model(),QString("codex-account-default"));QVERIFY(chat.send("hello"));QTRY_COMPARE(chat.state(),QString("finished"));QCOMPARE(chat.rowCount(),2);QCOMPARE(chat.data(chat.index(1,0),Qt::UserRole+1).toString(),QString("Hello Island"));QVERIFY(!read(d.filePath("wire.jsonl")).contains("gpt-6.1-sol"));}
    void approvalIsOnlyOnceAfterVisibleAcknowledgement(){QTemporaryDir d;AssistantChat chat("codex");chat.configure(fixture(),d.path());chat.setViewActive(true);chat.connectService();QTRY_VERIFY(chat.connected());QVERIFY(chat.send("approval"));QTRY_COMPARE(chat.requests().size(),1);auto token=chat.requests().first().toMap()["token"].toString();QVERIFY(!chat.decide(token,true));QVERIFY(!read(d.filePath("wire.jsonl")).contains("\"accept\""));chat.acknowledge(token);QVERIFY(chat.decide(token,true));QVERIFY(!chat.decide(token,true));QTRY_COMPARE(chat.state(),QString("finished"));QVERIFY(read(d.filePath("wire.jsonl")).contains("\"decision\":\"accept\""));QVERIFY(!QFile::exists(d.filePath("needs-approval")));}
    void hiddenOrClosedCardNeverApproves(){QTemporaryDir d;AssistantChat chat("codex");chat.configure(fixture(),d.path());chat.setViewActive(true);chat.connectService();QTRY_VERIFY(chat.connected());QVERIFY(chat.send("approval"));QTRY_COMPARE(chat.requests().size(),1);chat.setViewActive(false);QTRY_VERIFY(read(d.filePath("wire.jsonl")).contains("\"decision\":\"cancel\""));QVERIFY(!read(d.filePath("wire.jsonl")).contains("\"accept\""));QVERIFY(chat.requests().isEmpty());}
    void stoppingOneOwnedCliDoesNotStopAnother(){
        QTemporaryDir firstDir,secondDir;AssistantChat first("codex"),second("codex");first.configure(fixture(),firstDir.path());second.configure(fixture(),secondDir.path());first.connectService();second.connectService();QTRY_VERIFY(first.connected()&&second.connected());first.stop();QVERIFY(!first.connected());QVERIFY(second.connected());QVERIFY(second.send("still here"));QTRY_COMPARE(second.state(),QString("finished"));
    }
    void aCardThatWasNeverPresentedExpiresWithoutApproval(){
        QTemporaryDir d;AssistantChat chat("codex");chat.configure(fixture(),d.path());chat.setViewActive(true);chat.connectService();QTRY_VERIFY(chat.connected());QVERIFY(chat.send("approval"));QTRY_COMPARE(chat.requests().size(),1);QTRY_COMPARE_WITH_TIMEOUT(chat.state(),QString("cancelled"),7000);QVERIFY(chat.requests().isEmpty());QVERIFY(!read(d.filePath("wire.jsonl")).contains("\"accept\""));
    }
    void questionsValidateEveryAnswerAndPreserveRequestId(){QTemporaryDir d;AssistantChat chat("codex");chat.configure(fixture(),d.path());chat.setViewActive(true);chat.connectService();QTRY_VERIFY(chat.connected());QVERIFY(chat.send("question"));QTRY_COMPARE(chat.requests().size(),1);auto row=chat.requests().first().toMap();auto token=row["token"].toString();chat.acknowledge(token);QVERIFY(!chat.answer(token,{{"color","blue"}}));QVERIFY(chat.answer(token,{{"color","blue"},{"token","fixture-secret"}}));QTRY_COMPARE(chat.state(),QString("finished"));QVERIFY(read(d.filePath("wire.jsonl")).contains("\"answers\":[\"blue\"]"));QVERIFY(!chat.status().contains("fixture-secret"));}
    void malformedAndUnknownRequestsFailWithoutHanging(){QTemporaryDir d;AssistantChat chat("codex");chat.configure(fixture(),d.path());chat.setViewActive(true);chat.connectService();QTRY_VERIFY(chat.connected());QVERIFY(chat.send("unknown"));QTRY_COMPARE(chat.state(),QString("finished"));QVERIFY(read(d.filePath("wire.jsonl")).contains("-32601"));QVERIFY(chat.send("malformed"));QTRY_COMPARE(chat.state(),QString("error"));QVERIFY(!chat.busy());}
    void claudeUsesOfficialSignInAndNoChatTools(){QTemporaryDir d;AssistantChat chat("claude-code");chat.configure(fixture(),d.path());QVERIFY(chat.send("hi"));QTRY_COMPARE(chat.state(),QString("finished"));QCOMPARE(chat.data(chat.index(1,0),Qt::UserRole+1).toString(),QString("Claude answer"));auto args=QJsonDocument::fromJson(read(d.filePath("claude-arguments.json"))).array().toVariantList();QVERIFY(args.contains("--tools"));QVERIFY(args.contains("mcp__*"));QVERIFY(!args.contains("--dangerously-skip-permissions"));QVERIFY(chat.send("again"));QTRY_COMPARE(chat.state(),QString("finished"));QVERIFY(read(d.filePath("claude-arguments.json")).contains("--resume"));}
    void terminalReceivesCatalogModelAsLiteralArgument(){QTemporaryDir d;const auto bin=d.filePath("bin");QDir().mkpath(bin);const auto exe=bin+"/codex";QVERIFY(QFile::copy(fixture(),exe));AssistantSections sections(d.filePath("items.json"),false);sections.setHelperExecutable(QStringLiteral(ISLAND_PTY_FIXTURE));sections.setExecutableSearchPaths({bin});QVERIFY(sections.add("codex"));QVERIFY(sections.setDirectory("assistant-codex",d.path()));QVERIFY(!sections.start("assistant-codex"));auto *chat=qobject_cast<AssistantChat *>(sections.chatFor("assistant-codex"));QTRY_VERIFY(chat->connected());QVERIFY(sections.start("assistant-codex"));auto *terminal=qobject_cast<TerminalSession *>(sections.terminalFor("assistant-codex"));QTRY_VERIFY(terminal->plainText().contains("ISLAND_SELECTED_MODEL codex-account-default"));QVERIFY(!sections.setDirectory("assistant-codex",bin));terminal->stop();}
    void nativeChatModeMigratesV2WithoutChangingOldSettings(){QTemporaryDir d;const auto file=d.filePath("sections.json");QFile f(file);QVERIFY(f.open(QIODevice::WriteOnly));auto original=QJsonDocument(QJsonObject{{"schemaVersion",2},{"sections",QJsonArray{QJsonObject{{"id","assistant-chatgpt"},{"provider","chatgpt"},{"title","My ChatGPT"},{"directory",""},{"mode","web"}}}}}).toJson();f.write(original);f.close();AssistantSections s(d.filePath("items.json"),true);QCOMPARE(read(file),original);QVERIFY(s.setMode("assistant-chatgpt","chat"));QCOMPARE(read(file+".before-v3.bak"),original);AssistantSections again(d.filePath("items.json"),true);QCOMPARE(again.resolvedMode("assistant-chatgpt"),QString("chat"));QVERIFY(s.chatFor("assistant-chatgpt"));QVERIFY(!s.setMode("assistant-chatgpt","terminal"));}
    void routerStreamsPlainTextAndDoesNotLeakItsKeyAcrossRedirects(){
        MemoryNetwork network;AssistantChat chat("openrouter",false,nullptr,&network);chat.setApiKey("fixture-key");chat.connectService();QTRY_COMPARE(chat.state(),QString("ready"));QCOMPARE(chat.models().size(),1);chat.setModel("test/model");
        network.stream=": keepalive\n\ndata: {\"choices\":[{\"delta\":{\"content\":\"<b>Hello</b>\"}}]}\n\ndata: [DONE]\n\n";
        QVERIFY(chat.send("hi"));QTRY_COMPARE(chat.state(),QString("finished"));QCOMPARE(chat.data(chat.index(1,0),Qt::UserRole+1).toString(),QString("<b>Hello</b>"));
        QCOMPARE(network.calls.last().url(),QUrl("https://openrouter.ai/api/v1/chat/completions"));QCOMPARE(network.calls.last().rawHeader("Authorization"),QByteArray("Bearer fixture-key"));QCOMPARE(network.calls.last().attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),int(QNetworkRequest::ManualRedirectPolicy));QVERIFY(!network.sent.contains("fixture-key"));
        network.responseStatus=401;QVERIFY(chat.send("again"));QTRY_COMPARE(chat.state(),QString("error"));QVERIFY(chat.status().contains("rejected"));QVERIFY(!chat.status().contains("fixture-key"));
    }
    void routerDetectsTruncatedStreamsAndRateLimits(){
        MemoryNetwork network;AssistantChat chat("openrouter",false,nullptr,&network);chat.setApiKey("fixture-key");chat.connectService();QTRY_COMPARE(chat.state(),QString("ready"));chat.setModel("test/model");network.stream="data: {\"choices\":[{\"delta\":{\"content\":\"partial\"}}]}\n\n";
        QVERIFY(chat.send("hello"));QTRY_COMPARE(chat.state(),QString("error"));QVERIFY(chat.status().contains("completion marker"));network.responseStatus=429;QVERIFY(chat.send("hello"));QTRY_COMPARE(chat.state(),QString("error"));QVERIFY(!chat.send("retry"));QVERIFY(chat.status().contains("wait"));
    }
    void previewNeverConnectsAndKeysNeverTouchDisk(){QTemporaryDir d;AssistantChat chat("openrouter",true);chat.configure({},d.path());chat.setApiKey("fixture-only-key");QVERIFY(chat.hasKey());chat.connectService();QVERIFY(!chat.send("hi"));QVERIFY(!chat.busy());QCOMPARE(QDir(d.path()).entryList(QDir::Files).size(),0);chat.setApiKey({});QVERIFY(!chat.hasKey());}
};
QTEST_GUILESS_MAIN(ChatTests)
#include "test_assistant_chat.moc"
