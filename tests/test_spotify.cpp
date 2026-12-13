#include "SpotifyClient.h"
#include "LyricsController.h"
#include "PointerPresence.h"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>
#include <memory>

namespace {
const QString trackId=QString(22,'t'),playlistId=QString(22,'p');
QByteArray json(QJsonObject object){return QJsonDocument(object).toJson(QJsonDocument::Compact);}
QJsonObject track(QString name="Fixture song"){return {{"type","track"},{"id",trackId},{"name",name},{"artists",QJsonArray{QJsonObject{{"name","Fixture artist"}}}},{"album",QJsonObject{{"name","Fixture album"}}},{"is_playable",true}};}
struct HttpRequest {QByteArray method,body,authorization;QUrl url;};
struct HttpResponse {int status=200;QByteArray body="{}",extra;int delay=0;};
class MemoryCredentials final : public SpotifyCredentialStore {
public:
    QMap<QString,QByteArray> values;
    QStringList reads,writes,removes;
    bool available=true;
    int readDelay=0;
    void read(QString key,Done done)override{
        reads.append(key);const auto value=values.value(key);const bool ok=available;
        QTimer::singleShot(readDelay,[done=std::move(done),value,ok]{done(ok,value,ok?QString():QString("Fixture wallet is locked."));});
    }
    void write(QString key,QByteArray value,Done done)override{
        writes.append(key);if(available)values.insert(key,std::move(value));const bool ok=available;
        QTimer::singleShot(0,[done=std::move(done),ok]{done(ok,{},ok?QString():QString("Fixture wallet is locked."));});
    }
    void remove(QString key,Done done)override{
        removes.append(key);if(available)values.remove(key);const bool ok=available;
        QTimer::singleShot(0,[done=std::move(done),ok]{done(ok,{},ok?QString():QString("Fixture wallet is locked."));});
    }
};
class SpotifyHttp final : public QObject {
public:
    QTcpServer server;
    QList<HttpRequest> requests;
    std::function<HttpResponse(const HttpRequest &)> handler;
    int tokenCount=0;
    SpotifyHttp(){
        connect(&server,&QTcpServer::newConnection,this,[this]{while(server.hasPendingConnections()){
            auto *socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QIODevice::readyRead,this,[this,socket]{
                auto bytes=socket->property("request").toByteArray()+socket->readAll();socket->setProperty("request",bytes);
                const auto end=bytes.indexOf("\r\n\r\n");if(end<0||socket->property("answered").toBool())return;
                int length=0;HttpRequest request;const auto first=bytes.split('\n').first().trimmed().split(' ');request.method=first.value(0);request.url=QUrl::fromEncoded(first.value(1));
                for(const auto &line:bytes.left(end).split('\n')){if(line.toLower().startsWith("content-length:"))length=line.mid(15).trimmed().toInt();if(line.toLower().startsWith("authorization:"))request.authorization=line.mid(14).trimmed();}
                if(bytes.size()<end+4+length)return;socket->setProperty("answered",true);request.body=bytes.mid(end+4,length);requests.append(request);
                const auto response=handler?handler(request):defaultResponse(request);
                QTimer::singleShot(response.delay,socket,[socket,response]{if(socket->state()!=QAbstractSocket::ConnectedState)return;socket->write("HTTP/1.1 "+QByteArray::number(response.status)+" Fixture\r\nContent-Type: application/json\r\nConnection: close\r\n"+response.extra+"Content-Length: "+QByteArray::number(response.body.size())+"\r\n\r\n"+response.body);socket->disconnectFromHost();});
            });
        }});
    }
    QUrl url(QString path)const{return QUrl("http://127.0.0.1:"+QString::number(server.serverPort())+path);}
    SpotifyOptions options(QString path)const{return {path,false,0,url("/authorize"),url("/token"),url("/v1/")};}
    HttpResponse defaultResponse(const HttpRequest &request){
        const auto path=request.url.path();
        if(path=="/token"){++tokenCount;return {200,json({{"access_token","fixture-access-"+QString::number(tokenCount)},{"refresh_token","fixture-refresh-"+QString::number(tokenCount)},
            {"token_type","Bearer"},{"expires_in",3600},{"scope","playlist-read-private playlist-read-collaborative user-read-private user-read-playback-state user-modify-playback-state"}})};}
        if(path=="/v1/me")return {200,json({{"display_name","Fixture account"}})};
        if(path=="/v1/me/playlists")return {200,json({{"items",QJsonArray{QJsonObject{{"type","playlist"},{"id",playlistId},{"name","Fixture playlist"},{"items",QJsonObject{{"total",3}}},{"owner",QJsonObject{{"display_name","Fixture owner"}}}}}},{"next",QJsonValue()}})};
        if(path=="/v1/me/player/devices")return {200,json({{"devices",QJsonArray{QJsonObject{{"id","device-one"},{"name","Fixture desktop"},{"type","Computer"},{"is_active",true}},QJsonObject{{"id","restricted"},{"is_restricted",true}}}}})};
        if(path=="/v1/search")return {200,json({{"tracks",QJsonObject{{"items",QJsonArray{track()}},{"next",QJsonValue()}}}})};
        if(path=="/v1/playlists/"+playlistId+"/items")return {200,json({{"items",QJsonArray{QJsonObject{{"item",track()}}}},{"next",QJsonValue()}})};
        if(path=="/v1/me/player/play")return {204,{}};
        return {404,"{}"};
    }
    int count(QString path)const{return int(std::count_if(requests.begin(),requests.end(),[path](const auto &request){return request.url.path()==path;}));}
};
}

class SpotifyTests final : public QObject {
    Q_OBJECT
    QTemporaryDir directory;
    QUrl begin(SpotifyClient &client){
        QSignalSpy authorization(&client,&SpotifyClient::authorizationRequested);
        if(!client.configureClient(QString(32,'a')))return {};
        client.connectAccount();if(authorization.size()!=1)return {};return authorization.first().first().toUrl();
    }
    QByteArray callback(const QUrl &authorization,QString state={},QString code="fixture-code+&") {
        const QUrlQuery query(authorization);QUrl url(query.queryItemValue("redirect_uri",QUrl::FullyDecoded));QUrlQuery target;
        target.addQueryItem("state",state.isNull()?query.queryItemValue("state"):state);target.addQueryItem("code",code);url.setQuery(target);
        QNetworkAccessManager network;auto *reply=network.get(QNetworkRequest(url));QSignalSpy finished(reply,&QNetworkReply::finished);if(finished.isEmpty())finished.wait(3000);return reply->readAll();
    }
    void login(SpotifyClient &client){const auto url=begin(client);QVERIFY(url.isValid());QVERIFY(callback(url).contains("authorization received"));QTRY_VERIFY(client.connected());QTRY_VERIFY(!client.busy());}
    QQuickItem *find(QQuickItem *parent,const QString &name){if(parent->objectName()==name)return parent;for(auto *child:parent->childItems())if(auto *result=find(child,name))return result;return nullptr;}
    void click(QQuickWindow *window,const QString &name){auto *item=find(window->contentItem(),name);QVERIFY2(item,qPrintable(name));QVERIFY(item->isVisible());QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,item->mapToScene(QPointF(item->width()/2,item->height()/2)).toPoint());QTest::qWait(30);}
private slots:
    void previewNeverReadsOrWritesTheCredentialStore(){
        auto wallet=std::make_shared<MemoryCredentials>();SpotifyOptions options;options.configPath=directory.filePath("preview-wallet.json");options.preview=true;options.credentialStore=wallet;
        SpotifyClient preview(options);preview.restoreAccount();preview.rememberAccount();preview.disconnectAccount();QTest::qWait(20);
        QVERIFY(wallet->reads.isEmpty());QVERIFY(wallet->writes.isEmpty());QVERIFY(wallet->removes.isEmpty());QVERIFY(!preview.connected());QVERIFY(!preview.remembered());
    }
    void rememberedAccountRestoresAndRotatesWithoutOpeningTheBrowser(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));
        auto wallet=std::make_shared<MemoryCredentials>();auto options=http.options(directory.filePath("remembered.json"));options.credentialStore=wallet;
        {
            SpotifyClient first(options);login(first);QTRY_VERIFY(first.remembered());QCOMPARE(wallet->values.size(),1);
            const auto saved=QJsonDocument::fromJson(wallet->values.first()).object();QCOMPARE(saved.value("refreshToken").toString(),QString("fixture-refresh-1"));
            QVERIFY(!wallet->values.first().contains("fixture-access"));QVERIFY(!wallet->values.first().contains("code_verifier"));
            QFile publicConfig(options.configPath);QVERIFY(publicConfig.open(QIODevice::ReadOnly));const auto bytes=publicConfig.readAll();QVERIFY(!bytes.contains("refresh"));QVERIFY(!bytes.contains("access"));
        }
        SpotifyClient restored(options);QSignalSpy browser(&restored,&SpotifyClient::authorizationRequested);
        QTRY_VERIFY(restored.connected());QTRY_VERIFY(!restored.busy());QTRY_VERIFY(restored.remembered());QCOMPARE(browser.size(),0);QCOMPARE(http.tokenCount,2);
        QVERIFY(restored.canPlay());QCOMPARE(restored.accountName(),QString("Fixture account"));QCOMPARE(restored.entries().size(),1);
        const auto request=*std::find_if(http.requests.rbegin(),http.requests.rend(),[](const auto &r){return r.url.path()=="/token";});const QUrlQuery refresh(QString::fromUtf8(request.body));
        QCOMPARE(refresh.queryItemValue("grant_type"),QString("refresh_token"));QCOMPARE(refresh.queryItemValue("refresh_token"),QString("fixture-refresh-1"));
        QCOMPARE(QJsonDocument::fromJson(wallet->values.first()).object().value("refreshToken").toString(),QString("fixture-refresh-2"));
        restored.disconnectAccount();QTRY_VERIFY(wallet->values.isEmpty());QTRY_VERIFY(!restored.remembered());QVERIFY(!restored.connected());
        SpotifyClient disconnected(options);QTRY_VERIFY(!disconnected.busy());QTest::qWait(20);QVERIFY(!disconnected.connected());QCOMPARE(http.tokenCount,2);
    }
    void savedGrantsAreIsolatedByConfigurationAndClientId(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();
        auto options=http.options(directory.filePath("isolated-a.json"));options.credentialStore=wallet;
        SpotifyClient first(options);login(first);QTRY_VERIFY(first.remembered());const auto firstKey=wallet->values.firstKey();
        auto other=options;other.configPath=directory.filePath("isolated-b.json");QVERIFY(QFile::copy(options.configPath,other.configPath));
        SpotifyClient second(other);QSignalSpy browser(&second,&SpotifyClient::authorizationRequested);QTest::qWait(25);QTRY_VERIFY(!second.busy());QVERIFY(!second.connected());QCOMPARE(browser.size(),0);QCOMPARE(http.tokenCount,1);
        QVERIFY(!wallet->reads.isEmpty());QVERIFY(wallet->reads.last()!=firstKey);
        QVERIFY(first.configureClient(QString(32,'b')));QTRY_VERIFY(wallet->values.isEmpty());QVERIFY(!first.connected());
    }
    void offlineRefreshKeepsTheGrantButRevocationRemovesIt(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();
        auto options=http.options(directory.filePath("offline-saved.json"));options.credentialStore=wallet;
        {SpotifyClient first(options);login(first);QTRY_VERIFY(first.remembered());}
        const auto saved=wallet->values;
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/token")return HttpResponse{503,"{}"};return http.defaultResponse(request);};
        SpotifyClient restored(options);QTRY_VERIFY(!restored.busy());QTRY_VERIFY(restored.status().contains("kept"));QVERIFY(!restored.connected());QVERIFY(restored.remembered());QCOMPARE(wallet->values,saved);
        http.handler={};restored.restoreAccount();QTRY_VERIFY(restored.connected());QTRY_VERIFY(!restored.busy());QTRY_VERIFY(restored.remembered());
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{401,"{}"};if(request.url.path()=="/token")return HttpResponse{400,"{\"error\":\"invalid_grant\"}"};return http.defaultResponse(request);};
        restored.search("Revoked grant");QTRY_VERIFY(!restored.connected());QTRY_VERIFY(!restored.busy());QTRY_VERIFY(wallet->values.isEmpty());QTRY_VERIFY(!restored.remembered());
    }
    void delayedWalletReadCannotRestoreAfterDisconnect(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();
        auto options=http.options(directory.filePath("delayed-wallet.json"));options.credentialStore=wallet;
        {SpotifyClient first(options);login(first);QTRY_VERIFY(first.remembered());}
        wallet->readDelay=100;SpotifyClient restored(options);QTRY_VERIFY(restored.busy());restored.disconnectAccount();QTest::qWait(150);
        QVERIFY(!restored.connected());QVERIFY(!restored.busy());QTRY_VERIFY(wallet->values.isEmpty());QCOMPARE(http.tokenCount,1);
    }
    void unavailableWalletKeepsSignInSessionOnlyAndCanRetrySaving(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();wallet->available=false;
        auto options=http.options(directory.filePath("locked-wallet.json"));options.credentialStore=wallet;
        SpotifyClient client(options);login(client);QTRY_VERIFY(!client.storageStatus().isEmpty());QVERIFY(client.connected());QVERIFY(!client.remembered());QVERIFY(wallet->values.isEmpty());
        wallet->available=true;client.rememberAccount();QTRY_VERIFY(client.remembered());QCOMPARE(wallet->values.size(),1);
    }
    void concurrentRestoresSerializeAndUseTheLatestRotatedGrant(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();
        auto options=http.options(directory.filePath("parallel-wallet.json"));options.credentialStore=wallet;
        {SpotifyClient first(options);login(first);QTRY_VERIFY(first.remembered());}
        SpotifyClient panel(options),floating(options);QSignalSpy panelBrowser(&panel,&SpotifyClient::authorizationRequested),floatingBrowser(&floating,&SpotifyClient::authorizationRequested);
        QTRY_VERIFY(panel.connected());QTRY_VERIFY(floating.connected());QTRY_VERIFY(!panel.busy()&&!floating.busy());QTRY_VERIFY(panel.remembered()&&floating.remembered());
        QCOMPARE(http.tokenCount,3);QCOMPARE(panelBrowser.size(),0);QCOMPARE(floatingBrowser.size(),0);
        QStringList grants;for(const auto &request:http.requests)if(request.url.path()=="/token"){const QUrlQuery body(QString::fromUtf8(request.body));if(body.queryItemValue("grant_type")=="refresh_token")grants.append(body.queryItemValue("refresh_token"));}
        QCOMPARE(grants,QStringList({"fixture-refresh-1","fixture-refresh-2"}));
        QCOMPARE(QJsonDocument::fromJson(wallet->values.first()).object().value("refreshToken").toString(),QString("fixture-refresh-3"));
    }
    void disconnectElsewhereCannotBeUndoneByABackgroundRefresh(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();
        auto options=http.options(directory.filePath("parallel-disconnect.json"));options.credentialStore=wallet;
        SpotifyClient panel(options);login(panel);QTRY_VERIFY(panel.remembered());SpotifyClient floating(options);QTRY_VERIFY(floating.connected());QTRY_VERIFY(!floating.busy());QTRY_VERIFY(floating.remembered());QCOMPARE(http.tokenCount,2);
        panel.disconnectAccount();QTRY_VERIFY(wallet->values.isEmpty());QTRY_VERIFY(!panel.remembered());
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{401,"{}"};return http.defaultResponse(request);};
        floating.search("Old access token");QTRY_VERIFY(!floating.connected());QTRY_VERIFY(!floating.busy());QVERIFY(wallet->values.isEmpty());QCOMPARE(http.tokenCount,2);QVERIFY(floating.status().contains("another Island instance"));
    }
    void aRejectedOlderGrantCannotDeleteANewerWalletGrant(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();
        auto options=http.options(directory.filePath("superseded-grant.json"));options.credentialStore=wallet;SpotifyClient client(options);login(client);QTRY_VERIFY(client.remembered());
        bool rejected=false;
        http.handler=[&](const HttpRequest &request){
            if(request.url.path()=="/v1/search")return HttpResponse{401,"{}"};
            if(request.url.path()=="/token"&&QUrlQuery(QString::fromUtf8(request.body)).queryItemValue("refresh_token")=="fixture-refresh-1"){
                auto newer=QJsonDocument::fromJson(wallet->values.first()).object();newer["refreshToken"]="newer-fixture-refresh";wallet->values[wallet->values.firstKey()]=json(newer);rejected=true;
                return HttpResponse{400,"{\"error\":\"invalid_grant\"}"};
            }
            return http.defaultResponse(request);
        };
        client.search("Superseded token");QTRY_VERIFY(rejected);
        QTRY_VERIFY(std::any_of(http.requests.begin(),http.requests.end(),[](const auto &request){return request.url.path()=="/token"&&QUrlQuery(QString::fromUtf8(request.body)).queryItemValue("refresh_token")=="newer-fixture-refresh";}));
        QTRY_VERIFY(client.connected());QTRY_VERIFY(!client.busy());QTRY_VERIFY(client.remembered());
        QVERIFY(wallet->removes.isEmpty());QVERIFY(!wallet->values.isEmpty());
        QVERIFY(std::any_of(http.requests.begin(),http.requests.end(),[](const auto &request){return request.url.path()=="/token"&&QUrlQuery(QString::fromUtf8(request.body)).queryItemValue("refresh_token")=="newer-fixture-refresh";}));
    }
    void refreshWithoutRotationKeepsTheStoredGrantAndPermissions(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));auto wallet=std::make_shared<MemoryCredentials>();
        auto options=http.options(directory.filePath("unchanged-grant.json"));options.credentialStore=wallet;
        {SpotifyClient first(options);login(first);QTRY_VERIFY(first.remembered());}
        http.handler=[&](const HttpRequest &request){auto response=http.defaultResponse(request);if(request.url.path()=="/token"){auto object=QJsonDocument::fromJson(response.body).object();object.remove("refresh_token");object.remove("scope");response.body=json(object);}return response;};
        SpotifyClient restored(options);QTRY_VERIFY(restored.connected());QTRY_VERIFY(!restored.busy());QTRY_VERIFY(restored.remembered());QVERIFY(restored.canPlay());
        QCOMPARE(QJsonDocument::fromJson(wallet->values.first()).object().value("refreshToken").toString(),QString("fixture-refresh-1"));
    }
    void configurationIsAtomicPublicOnlyAndPreviewCannotConnect(){
        QTemporaryDir dir;const auto path=dir.filePath("spotify.json");SpotifyOptions options;options.configPath=path;options.credentialStore=std::make_shared<MemoryCredentials>();SpotifyClient first(options),second(options);
        QVERIFY(!first.configureClient("not-a-client"));QVERIFY(first.configureClient(QString(32,'b')));
        QVERIFY(!second.configureClient(QString(32,'c')));QVERIFY(second.status().contains("changed elsewhere"));QVERIFY(second.reloadConfiguration());QVERIFY(second.configureClient(QString(32,'c')));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto before=file.readAll();file.close();QCOMPARE(QJsonDocument::fromJson(before).object().size(),2);
        SpotifyClient preview({dir.filePath("preview.json"),true});QSignalSpy auth(&preview,&SpotifyClient::authorizationRequested);QVERIFY(!preview.configureClient(QString(32,'a')));preview.connectAccount();QCOMPARE(auth.size(),0);QVERIFY(!QFile::exists(dir.filePath("preview.json")));
        QVERIFY(file.open(QIODevice::WriteOnly));file.write("{ broken file");file.close();QVERIFY(!second.reloadConfiguration());QVERIFY(!second.configureClient(QString(32,'d')));
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),QByteArray("{ broken file"));
        QTRY_VERIFY(!QFile::exists(path+".credentials.lock"));
    }
    void pkceValidatesStateAndOnlySavesClientId(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));const auto path=directory.filePath("oauth.json");SpotifyClient client(http.options(path));
        const auto url=begin(client);QVERIFY(client.authorizing());const QUrlQuery query(url);
        QCOMPARE(query.queryItemValue("code_challenge_method"),QString("S256"));QVERIFY(query.queryItemValue("state").size()>=40);
        QVERIFY(query.queryItemValue("redirect_uri",QUrl::FullyDecoded).startsWith("http://127.0.0.1:"));
        QVERIFY(callback(url,"wrong-state").contains("Invalid callback state"));QVERIFY(client.authorizing());QCOMPARE(http.tokenCount,0);
        QVERIFY(callback(url).contains("authorization received"));QTRY_VERIFY(client.connected());QTRY_VERIFY(!client.busy());QCOMPARE(client.accountName(),QString("Fixture account"));
        const auto token=*std::find_if(http.requests.begin(),http.requests.end(),[](const auto &request){return request.url.path()=="/token";});const QUrlQuery tokenForm(QString::fromUtf8(token.body));
        const auto verifier=tokenForm.queryItemValue("code_verifier");QCOMPARE(verifier.size(),64);QCOMPARE(tokenForm.queryItemValue("code",QUrl::FullyDecoded),QString("fixture-code+&"));
        QCOMPARE(query.queryItemValue("code_challenge"),QString::fromLatin1(QCryptographicHash::hash(verifier.toLatin1(),QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals)));
        QVERIFY(token.authorization.isEmpty());QVERIFY(!token.body.contains("client_secret"));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto saved=file.readAll();QVERIFY(!saved.contains("access"));QVERIFY(!saved.contains("refresh"));QVERIFY(!saved.contains(verifier.toUtf8()));
        client.disconnectAccount();QVERIFY(!client.connected());QVERIFY(client.entries().isEmpty());QVERIFY(!client.canPlay());
        const auto next=begin(client);QVERIFY(next!=url);client.cancelConnect();QVERIFY(!client.authorizing());QVERIFY(!client.busy());
    }
    void cataloguePaginationDevicesAndExplicitPlayback(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));SpotifyClient client(http.options(directory.filePath("catalog.json")));login(client);
        QCOMPARE(client.entries().size(),1);QVERIFY(client.entries().first().toMap().value("subtitle").toString().startsWith("3 tracks"));QCOMPARE(client.devices().size(),1);QCOMPARE(client.deviceId(),QString("device-one"));QVERIFY(client.canPlay());QCOMPARE(http.count("/v1/me/player/play"),0);
        client.openPlaylist(playlistId,"Fixture playlist");QTRY_VERIFY(!client.busy());QVERIFY(client.inPlaylist());QCOMPARE(client.entries().first().toMap().value("kind").toString(),QString("track"));QVERIFY(http.count("/v1/playlists/"+playlistId+"/items")==1);
        QSignalSpy played(&client,&SpotifyClient::playbackRequested);client.play("spotify:track:"+trackId);QTRY_COMPARE(played.size(),1);
        const auto request=http.requests.last();QCOMPARE(request.method,QByteArray("PUT"));QCOMPARE(QUrlQuery(request.url).queryItemValue("device_id"),QString("device-one"));QCOMPARE(QJsonDocument::fromJson(request.body).object().value("uris").toArray().first().toString(),"spotify:track:"+trackId);
        client.play("spotify:playlist:"+playlistId);QTRY_COMPARE(played.size(),2);QCOMPARE(QJsonDocument::fromJson(http.requests.last().body).object().value("context_uri").toString(),"spotify:playlist:"+playlistId);
        QSignalSpy external(&client,&SpotifyClient::externalLinkRequested);client.openInSpotify("spotify:track:"+trackId);QCOMPARE(external.size(),1);client.openInSpotify("https://malicious.invalid");QCOMPARE(external.size(),1);
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{200,json({{"tracks",QJsonObject{{"items",QJsonArray{track("Our <plain> title")}},{"next","https://hostile.invalid/steal"}}}})};return http.defaultResponse(request);};
        client.search("Armenian & Հայերեն / ?");QTRY_VERIFY(!client.busy());QVERIFY(client.canNext());QCOMPARE(client.entries().first().toMap().value("name").toString(),QString("Our <plain> title"));
        QUrlQuery search(http.requests.last().url);QCOMPARE(search.queryItemValue("q",QUrl::FullyDecoded),QString("Armenian & Հայերեն / ?"));QCOMPARE(search.queryItemValue("limit"),QString("10"));
        client.nextPage();QTRY_VERIFY(!client.busy());QCOMPARE(QUrlQuery(http.requests.last().url).queryItemValue("offset"),QString("10"));QVERIFY(client.canPrevious());QCOMPARE(http.requests.last().url.path(),QString("/v1/search"));client.previousPage();QTRY_VERIFY(!client.busy());QVERIFY(!client.canPrevious());
    }
    void refreshRetries401OnceAndRotatesRefreshTokens(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));SpotifyClient client(http.options(directory.filePath("refresh.json")));login(client);
        int searches=0;http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search"&&++searches==1)return HttpResponse{401,"{}"};return http.defaultResponse(request);};
        client.search("Refresh fixture");QTRY_VERIFY(!client.busy());QCOMPARE(http.tokenCount,2);QCOMPARE(searches,2);QCOMPARE(http.requests.last().authorization,QByteArray("Bearer fixture-access-2"));
        const auto refresh=*std::find_if(http.requests.rbegin(),http.requests.rend(),[](const auto &request){return request.url.path()=="/token";});QCOMPARE(QUrlQuery(QString::fromUtf8(refresh.body)).queryItemValue("refresh_token"),QString("fixture-refresh-1"));
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{401,"{}"};return http.defaultResponse(request);};
        client.search("Still unauthorized");QTRY_VERIFY(!client.busy());QCOMPARE(http.tokenCount,3);QVERIFY(client.status().contains("expired"));
        const auto rotated=*std::find_if(http.requests.rbegin(),http.requests.rend(),[](const auto &request){return request.url.path()=="/token";});QCOMPARE(QUrlQuery(QString::fromUtf8(rotated.body)).queryItemValue("refresh_token"),QString("fixture-refresh-2"));
    }
    void unavailableItemsPermissionsAndRateLimitsStayExplicit(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));SpotifyClient client(http.options(directory.filePath("limits.json")));login(client);
        http.handler=[&](const HttpRequest &request){if(request.url.path().endsWith("/items")){auto local=track();local["is_local"]=true;return HttpResponse{200,json({{"items",QJsonArray{QJsonObject{{"item",track()}},QJsonObject{{"track",local}},QJsonObject{{"item",QJsonValue()}}}}})};}
            if(request.url.path()=="/v1/me/player/devices")return HttpResponse{200,"{\"devices\":[]}"};return http.defaultResponse(request);};
        client.openPlaylist(playlistId,"Fixture playlist");QTRY_VERIFY(!client.busy());QCOMPARE(client.entries().size(),2);QVERIFY(client.entries().first().toMap().value("playable").toBool());QVERIFY(!client.entries().last().toMap().value("playable").toBool());
        client.refreshDevices();QTRY_VERIFY(!client.busy());QVERIFY(!client.canPlay());client.play("spotify:track:"+trackId);QCOMPARE(http.count("/v1/me/player/play"),0);
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{403,"{}"};return http.defaultResponse(request);};client.search("Permission fixture");QTRY_VERIFY(!client.busy());QVERIFY(client.status().contains("denied"));
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{429,"{\"error\":{\"reason\":\"QUOTA_EXCEEDED\"}}","Retry-After: 20\r\n"};return http.defaultResponse(request);};
        client.search("Quota fixture");QTRY_VERIFY(!client.busy());QVERIFY(client.status().contains("quota"));const int before=http.requests.size();client.search("Do not retry");QTest::qWait(80);QCOMPARE(http.requests.size(),before);QVERIFY(!client.busy());
    }
    void stalePagesAndDisconnectCannotRepopulateTheSession(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));SpotifyClient client(http.options(directory.filePath("stale.json")));login(client);
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search"){const bool old=QUrlQuery(request.url).queryItemValue("q")=="old";return HttpResponse{200,json({{"tracks",QJsonObject{{"items",QJsonArray{track(old?"Old":"New")}}}}}),{},old?150:0};}return http.defaultResponse(request);};
        client.search("old");QTRY_COMPARE(http.count("/v1/search"),1);client.search("new");QTRY_VERIFY(!client.busy());QCOMPARE(client.entries().first().toMap().value("name").toString(),QString("New"));QTest::qWait(200);QCOMPARE(client.entries().first().toMap().value("name").toString(),QString("New"));
        client.search("old");QTRY_COMPARE(http.count("/v1/search"),3);client.disconnectAccount();QTest::qWait(200);QVERIFY(client.entries().isEmpty());QVERIFY(!client.connected());QVERIFY(!client.busy());
    }
    void expiryAndBadResponsesRemainBounded(){
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));
        http.handler=[&](const HttpRequest &request){auto response=http.defaultResponse(request);if(request.url.path()=="/token"&&http.tokenCount==1){auto object=QJsonDocument::fromJson(response.body).object();object["expires_in"]=1;response.body=json(object);}return response;};
        SpotifyClient client(http.options(directory.filePath("expiry.json")));login(client);QTest::qWait(1000);client.search("Expired fixture");QTRY_VERIFY(!client.busy());QCOMPARE(http.tokenCount,2);
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{302,"{}","Location: "+http.url("/unexpected-redirect").toEncoded()+"\r\n"};return http.defaultResponse(request);};
        client.search("Redirect fixture");QTRY_VERIFY(!client.busy());QVERIFY(client.status().contains("redirected"));QCOMPARE(http.count("/unexpected-redirect"),0);
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/v1/search")return HttpResponse{200,QByteArray(2*1024*1024+50000,'x')};return http.defaultResponse(request);};
        client.search("Oversized fixture");QTRY_VERIFY(!client.busy());QVERIFY(client.status().contains("size limit"));QVERIFY(client.entries().isEmpty());
        http.handler=[&](const HttpRequest &request){if(request.url.path()=="/token")return HttpResponse{200,"{\"access_token\":\"bad\",\"token_type\":\"Bearer\",\"expires_in\":3600}"};return http.defaultResponse(request);};
        client.disconnectAccount();const auto authorization=begin(client);QVERIFY(callback(authorization).contains("received"));QTRY_VERIFY(!client.busy());QVERIFY(!client.connected());QVERIFY(client.status().contains("failed"));
        auto transient=std::make_unique<SpotifyClient>(http.options(directory.filePath("destroy.json")));const auto waiting=begin(*transient);QVERIFY(callback(waiting).contains("received"));transient.reset();QTest::qWait(30);
    }
    void sharedMusicUiConnectsSearchesAndKeepsThePlayer(){
        registerPointerTypes();
        QTest::failOnWarning(QRegularExpression(".*(Binding loop|ReferenceError|TypeError).*"));
        SpotifyHttp http;QVERIFY(http.server.listen(QHostAddress::LocalHost));SpotifyClient client(http.options(directory.filePath("ui.json")));LyricsController lyrics(true);
        QQmlEngine engine;QQmlComponent component(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_SPOTIFY_MUSIC_FIXTURE)));
        std::unique_ptr<QObject> root(component.createWithInitialProperties({{"lyricsController",QVariant::fromValue(&lyrics)},{"spotifyController",QVariant::fromValue(&client)}}));
        QVERIFY2(root,qPrintable(component.errorString()));auto *window=qobject_cast<QQuickWindow *>(root.get());QVERIFY(window);QVERIFY(QTest::qWaitForWindowExposed(window));
        click(window,"spotifyBrowseButton");auto *field=find(window->contentItem(),"spotifyClientIdField");QVERIFY(field);field->setProperty("text",QString(32,'a'));
        QSignalSpy authorization(&client,&SpotifyClient::authorizationRequested);click(window,"spotifyConnectButton");QCOMPARE(authorization.size(),1);QVERIFY(callback(authorization.first().first().toUrl()).contains("received"));QTRY_VERIFY(!client.busy());QVERIFY(client.connected());
        auto *search=find(window->contentItem(),"spotifySearchField");QVERIFY(search);click(window,"spotifySearchField");QTRY_VERIFY(search->hasActiveFocus());for(char key:QByteArray("Fixture"))QTest::keyClick(window,key);QCOMPARE(search->property("text").toString(),QString("Fixture"));click(window,"spotifySearchButton");QTRY_COMPARE(http.count("/v1/search"),1);QTRY_VERIFY(!client.busy());
        QTRY_VERIFY(find(window->contentItem(),"spotifyEntryPlay0"));click(window,"spotifyEntryPlay0");QTRY_COMPARE(http.count("/v1/me/player/play"),1);QVERIFY(find(window->contentItem(),"mediaPlayPauseButton")->isVisible());
        window->setWidth(540);QTest::qWait(50);QVERIFY(find(window->contentItem(),"spotifyResults")->width()>200);window->setWidth(1040);QTest::qWait(50);
        click(window,"spotifyBrowseButton");QVERIFY(find(window->contentItem(),"mediaLyricsPanel")->isVisible());
    }
};
QTEST_MAIN(SpotifyTests)
#include "test_spotify.moc"
