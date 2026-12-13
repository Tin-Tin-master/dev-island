#include "SpotifyClient.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTcpSocket>
#include <QUrlQuery>
#include <algorithm>
#include <memory>

namespace {
const QString scopes="playlist-read-private playlist-read-collaborative user-read-private user-read-playback-state user-modify-playback-state";
bool validId(const QString &id) { static const QRegularExpression re("^[A-Za-z0-9]{22}$"); return re.match(id).hasMatch(); }
bool validClient(const QString &id) { static const QRegularExpression re("^[a-fA-F0-9]{32}$"); return re.match(id).hasMatch(); }
bool validToken(const QString &value) {
    return !value.isEmpty() && value.size()<=4096 && std::all_of(value.begin(),value.end(),[](QChar c){return c.unicode()>=33 && c.unicode()<=126;});
}
QString randomValue(int bytes) {
    QByteArray result; result.reserve(bytes);
    for(int i=0;i<bytes;++i) result.append(char(QRandomGenerator::system()->generate()&255));
    return QString::fromLatin1(result.toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals));
}
bool sameState(const QString &a,const QString &b) {
    if(a.size()!=b.size() || a.isEmpty()) return false;
    ushort difference=0;for(qsizetype i=0;i<a.size();++i)difference|=a[i].unicode()^b[i].unicode();return difference==0;
}
bool endpoint(const QUrl &url) {
    return url.isValid() && !url.hasFragment() && url.userInfo().isEmpty() && !url.hasQuery()
        && ((url.scheme()=="https" && (url.host()=="accounts.spotify.com" || url.host()=="api.spotify.com"))
            || (url.scheme()=="http" && url.host()=="127.0.0.1" && url.port()>0));
}
QByteArray form(const QList<QPair<QString,QString>> &items) {QByteArray result;for(const auto &item:items){if(!result.isEmpty())result+='&';result+=QUrl::toPercentEncoding(item.first)+'='+QUrl::toPercentEncoding(item.second);}return result;}
QString plain(const QJsonValue &value,int limit=256) {QString text=value.toString().left(limit);text.replace(QChar(0),QChar::ReplacementCharacter);return text;}
QString artwork(const QJsonArray &images) {
    for(const auto &image:images){const QUrl url(image.toObject().value("url").toString());if(url.scheme()=="https" && !url.host().isEmpty() && url.userInfo().isEmpty())return url.toString();}return {};
}
}

SpotifyClient::SpotifyClient(SpotifyOptions options,QObject *parent)
    :QObject(parent),m_options(std::move(options)),m_credentials(m_options.credentialStore?m_options.credentialStore:(m_options.tokenUrl==QUrl("https://accounts.spotify.com/api/token")?makeSpotifyCredentialStore():nullptr)),m_network(this),m_listener(this),m_authTimeout(this)
{
    m_endpointsValid=endpoint(m_options.authorizeUrl)&&endpoint(m_options.tokenUrl)&&endpoint(m_options.apiBase)&&m_options.apiBase.path().endsWith('/');
    m_authTimeout.setSingleShot(true);m_authTimeout.setInterval(5*60*1000);
    connect(&m_authTimeout,&QTimer::timeout,this,[this]{clearSession("Spotify sign-in expired. Connect again.");});
    connect(&m_listener,&QTcpServer::newConnection,this,&SpotifyClient::acceptCallbacks);
    reloadConfiguration();
    if(m_options.preview)m_status="Preview: Spotify account connections are disabled.";
    else if(!m_clientId.isEmpty())QTimer::singleShot(0,this,&SpotifyClient::restoreAccount);
}
SpotifyClient::~SpotifyClient() {
    for(const auto &reply:m_replies)if(reply){disconnect(reply,nullptr,this,nullptr);reply->abort();}
}
QString SpotifyClient::redirectUri() const {
    return QString("http://127.0.0.1:%1/callback").arg(m_listener.isListening()?m_listener.serverPort():m_options.callbackPort);
}
QString SpotifyClient::viewTitle() const {return m_view=="search"?"Search results":m_view=="tracks"?m_playlistName:"My playlists";}
void SpotifyClient::setStatus(QString status) {m_status=std::move(status);emit changed();}
bool SpotifyClient::readConfiguration(QByteArray &bytes,QString &id,QString &error) const {
    const QFileInfo info(m_options.configPath);
    if(info.isSymLink()){error="Spotify settings are a symbolic link; the file was preserved.";return false;}
    if(!info.exists())return true;
    QFile file(m_options.configPath);
    if(!file.open(QIODevice::ReadOnly)||file.size()>4096){error="Cannot read Spotify settings. The file was preserved.";return false;}
    bytes=file.read(4097);QJsonParseError parse;const auto doc=QJsonDocument::fromJson(bytes,&parse);
    if(bytes.size()>4096||parse.error!=QJsonParseError::NoError||!doc.isObject()||doc.object().value("schemaVersion")!=QJsonValue(1)
        ||!validClient(doc.object().value("clientId").toString())){error="Invalid Spotify settings. Repair the file and reload.";return false;}
    id=doc.object().value("clientId").toString();return true;
}
bool SpotifyClient::reloadConfiguration() {
    QByteArray bytes;QString id,error;if(!readConfiguration(bytes,id,error)){setStatus(error);return false;}
    if(id!=m_clientId && !m_clientId.isEmpty()){
        const auto oldKey=credentialKey();clearSession("Spotify Client ID changed. Connect again.");forgetCredential(oldKey);
    }
    m_configBytes=bytes;m_clientId=id;emit changed();return true;
}
bool SpotifyClient::configureClient(QString id) {
    id=id.trimmed();if(!available()){setStatus("Spotify settings cannot be changed in preview.");return false;}
    if(!validClient(id)){setStatus("Paste the 32-character Client ID from Spotify Dashboard.");return false;}
    if(!QDir().mkpath(QFileInfo(m_options.configPath).absolutePath())){setStatus("Cannot create the Spotify settings directory.");return false;}
    QLockFile lock(m_options.configPath+".lock");if(!lock.tryLock(0)){setStatus("Spotify settings are being edited. Retry.");return false;}
    QByteArray current;QString currentId,error;if(!readConfiguration(current,currentId,error)){setStatus(error);return false;}
    if(current!=m_configBytes){setStatus("Spotify settings changed elsewhere. Reload before saving.");return false;}
    const auto bytes=QJsonDocument(QJsonObject{{"schemaVersion",1},{"clientId",id}}).toJson();
    QSaveFile file(m_options.configPath);if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit()){setStatus("Could not save the Spotify Client ID.");return false;}
    if(id!=m_clientId){const auto oldKey=m_clientId.isEmpty()?QString():credentialKey();clearSession("Client ID saved. Connect your Spotify account.");if(!oldKey.isEmpty())forgetCredential(oldKey);}
    m_clientId=id;m_configBytes=bytes;emit changed();return true;
}
void SpotifyClient::clearSession(QString message) {
    ++m_authGeneration;++m_catalogGeneration;++m_deviceGeneration;m_listener.close();m_authTimeout.stop();
    const auto replies=m_replies;m_replies.clear();for(const auto &reply:replies)if(reply)reply->abort();
    m_access.clear();m_refresh.clear();m_state.clear();m_verifier.clear();m_callback.clear();m_scopes.clear();m_expiry=QDeadlineTimer(0);
    m_connected=m_authorizing=m_tokenBusy=m_profileBusy=m_catalogBusy=m_devicesBusy=m_playBusy=false;
    m_restoreBusy=m_restoring=m_remembered=false;m_storageStatus.clear();m_credentialLease.reset();
    m_entries.clear();m_devices.clear();m_deviceId.clear();m_accountName.clear();m_hasNext=false;m_offset=0;m_retryAt=0;
    auto waiters=std::move(m_waiters);m_waiters.clear();m_status=std::move(message);
    for(const auto &waiter:waiters)waiter(false);emit changed();
}
QString SpotifyClient::credentialKey() const {
    const auto identity=QDir::cleanPath(QFileInfo(m_options.configPath).absoluteFilePath()).toUtf8()+'\0'+m_clientId.toUtf8()+'\0'+m_options.tokenUrl.toEncoded();
    return "refresh-v1-"+QString::fromLatin1(QCryptographicHash::hash(identity,QCryptographicHash::Sha256).toHex());
}
void SpotifyClient::acquireCredentialLease(std::function<void(CredentialLease)> done){
    if(!QDir().mkpath(QFileInfo(m_options.configPath).absolutePath())){done({});return;}
    auto lease=std::make_shared<QLockFile>(m_options.configPath+".credentials.lock");lease->setStaleLockTime(0);
    const auto generation=m_authGeneration;QPointer<SpotifyClient> self(this);const QDeadlineTimer deadline(45000);
    auto attempt=std::make_shared<std::function<void()>>();const std::weak_ptr<std::function<void()>> retry=attempt;
    *attempt=[self,generation,lease,deadline,done=std::move(done),retry]{
        if(!self||generation!=self->m_authGeneration)return;
        if(lease->tryLock(0)){done(lease);return;}
        if(lease->error()!=QLockFile::LockFailedError||deadline.hasExpired()){done({});return;}
        if(auto again=retry.lock())QTimer::singleShot(80,self,[again]{(*again)();});
    };
    (*attempt)();
}
void SpotifyClient::forgetCredential(QString key,bool report,CredentialLease lease,QString rejectedRefresh){
    if(!m_credentials||m_options.preview||key.isEmpty())return;
    const auto generation=m_authGeneration;QPointer<SpotifyClient> self(this);
    auto remove=[self,generation,report,key=std::move(key),rejectedRefresh=std::move(rejectedRefresh)](CredentialLease locked){
        if(!self||generation!=self->m_authGeneration)return;
        auto finished=[self,generation,report,locked](bool ok,QByteArray,QString){
            if(!self||generation!=self->m_authGeneration)return;
            self->m_remembered=!ok;
            if(report)self->m_status=ok?"Disconnected. The saved Spotify sign-in was removed from KWallet.":"Disconnected in Island. Unlock KWallet and select Disconnect again to remove the saved sign-in.";
            if(!ok)self->m_storageStatus="KWallet could not remove the saved sign-in.";
            emit self->changed();
        };
        if(!locked){finished(false,{},{});return;}
        if(rejectedRefresh.isEmpty()){self->m_credentials->remove(key,std::move(finished));return;}
        self->m_credentials->read(key,[self,generation,key,rejectedRefresh,finished=std::move(finished),locked](bool ok,QByteArray bytes,QString error)mutable{
            if(!self||generation!=self->m_authGeneration)return;
            if(!ok){finished(false,{},std::move(error));return;}
            const auto current=QJsonDocument::fromJson(bytes).object().value("refreshToken").toString();
            if(validToken(current)&&current!=rejectedRefresh){
                self->m_remembered=true;self->setStatus("Spotify was updated by another Island instance. Restoring the newer sign-in…");
                QTimer::singleShot(0,self,&SpotifyClient::restoreAccount);return;
            }
            self->m_credentials->remove(key,std::move(finished));
        });
    };
    if(lease)remove(std::move(lease));else acquireCredentialLease(std::move(remove));
}
void SpotifyClient::disconnectAccount(){const auto key=validClient(m_clientId)?credentialKey():QString();clearSession("Disconnected. Removing the saved sign-in…");if(key.isEmpty()||!m_credentials)setStatus("Disconnected. Session tokens were removed from memory.");else forgetCredential(key,true);}
void SpotifyClient::cancelConnect(){if(m_restoreBusy||m_authorizing||m_tokenBusy)clearSession("Spotify sign-in cancelled.");}
void SpotifyClient::rememberAccount(){
    if(!available()||!m_credentials||!m_connected||!validToken(m_refresh))return;
    const auto bytes=QJsonDocument(QJsonObject{{"schemaVersion",1},{"clientId",m_clientId},{"refreshToken",m_refresh},{"scopes",QJsonArray::fromStringList(m_scopes)}}).toJson(QJsonDocument::Compact);
    const auto generation=m_authGeneration;const auto storedGeneration=++m_credentialGeneration;m_remembered=false;m_storageStatus="Saving the sign-in securely in KWallet…";QPointer<SpotifyClient> self(this);const auto key=credentialKey();
    auto save=[self,generation,storedGeneration,bytes,key](CredentialLease lease){
        if(!self||generation!=self->m_authGeneration||storedGeneration!=self->m_credentialGeneration)return;
        if(!lease){self->m_storageStatus="Another Island instance is updating Spotify. Retry saving the sign-in.";emit self->changed();return;}
        self->m_credentials->write(key,bytes,[self,generation,storedGeneration,lease](bool ok,QByteArray,QString error){
            if(!self||generation!=self->m_authGeneration||storedGeneration!=self->m_credentialGeneration)return;
            self->m_remembered=ok;self->m_storageStatus=ok?"Sign-in is saved securely in KWallet and reconnects automatically.":std::move(error);emit self->changed();
        });
    };
    auto lease=std::move(m_credentialLease);if(lease)save(std::move(lease));else acquireCredentialLease(std::move(save));
}
void SpotifyClient::restoreAccount(){
    if(!available()||!m_credentials||!validClient(m_clientId)||m_connected||m_authorizing||m_tokenBusy||m_restoreBusy)return;
    m_restoreBusy=true;setStatus("Restoring the saved Spotify account…");refreshSavedSession();
}
void SpotifyClient::refreshSavedSession(){
    const bool restoring=!m_connected;const auto generation=m_authGeneration;QPointer<SpotifyClient> self(this);m_tokenBusy=true;
    acquireCredentialLease([self,generation,restoring](CredentialLease lease){
        if(!self||generation!=self->m_authGeneration)return;
        auto failed=[self,generation](QString message){
            if(!self||generation!=self->m_authGeneration)return;
            self->m_restoreBusy=self->m_tokenBusy=self->m_restoring=false;self->m_credentialLease.reset();
            auto waiters=std::move(self->m_waiters);self->m_waiters.clear();for(const auto &waiter:waiters)waiter(false);self->setStatus(std::move(message));
        };
        if(!lease){failed("Another Island instance is updating Spotify. Wait and retry.");return;}
        self->m_credentialLease=lease;
        self->m_credentials->read(self->credentialKey(),[self,generation,restoring,lease,failed](bool ok,QByteArray bytes,QString error){
            if(!self||generation!=self->m_authGeneration)return;self->m_restoreBusy=false;
            if(!ok){
                self->m_storageStatus=std::move(error);
                if(restoring||self->m_remembered){failed("Unlock KWallet to restore Spotify, or connect your account.");return;}
            }else if(bytes.isEmpty()){
                if(restoring){failed("Connect your Spotify account to search and browse playlists.");return;}
                if(self->m_remembered){self->clearSession("Spotify was disconnected in another Island instance. Connect again when ready.");return;}
            }else{
                if(bytes.size()>16384){const auto key=self->credentialKey();self->clearSession("The saved Spotify sign-in is invalid. Connect again.");self->forgetCredential(key,false,lease);return;}
                QJsonParseError parse;const auto doc=QJsonDocument::fromJson(bytes,&parse);const auto object=doc.object();
                const auto token=object.value("refreshToken").toString();const auto scopes=object.value("scopes").toArray();
                bool valid=parse.error==QJsonParseError::NoError&&doc.isObject()&&object.value("schemaVersion")==QJsonValue(1)&&object.value("clientId").toString()==self->m_clientId&&validToken(token)&&object.value("scopes").isArray()&&scopes.size()<=32;
                QStringList permissions;for(const auto &value:scopes){const auto scope=value.toString();if(scope.isEmpty()||scope.size()>128||scope.contains(' ')){valid=false;break;}permissions.append(scope);}
                if(!valid){const auto key=self->credentialKey();self->clearSession("The saved Spotify sign-in is invalid. Connect again.");self->forgetCredential(key,false,lease);return;}
                self->m_refresh=token;self->m_scopes=permissions;self->m_remembered=true;
            }
            if(!validToken(self->m_refresh)){failed("Spotify session expired. Connect again.");return;}
            self->m_restoring=restoring;self->tokenRequest(form({{"grant_type","refresh_token"},{"refresh_token",self->m_refresh},{"client_id",self->m_clientId}}),true);
        });
    });
}
void SpotifyClient::connectAccount() {
    if(!available()){setStatus("Spotify account connections are disabled in preview.");return;}
    if(m_authorizing||m_tokenBusy)return;
    if(!reloadConfiguration()||!validClient(m_clientId)){setStatus("Save a valid Spotify Client ID first.");return;}
    clearSession("Opening Spotify sign-in in your browser…");
    if(!m_listener.listen(QHostAddress::LocalHost,m_options.callbackPort)){setStatus("Cannot listen on 127.0.0.1:43821. Close the other Spotify connection attempt and retry.");return;}
    m_state=randomValue(32);m_verifier=randomValue(48);m_callback=redirectUri();m_authorizing=true;m_authTimeout.start();
    QUrl url=m_options.authorizeUrl;QUrlQuery query;
    query.addQueryItem("client_id",m_clientId);query.addQueryItem("response_type","code");query.addQueryItem("redirect_uri",m_callback);
    query.addQueryItem("scope",scopes);query.addQueryItem("state",m_state);query.addQueryItem("code_challenge_method","S256");
    query.addQueryItem("code_challenge",QString::fromLatin1(QCryptographicHash::hash(m_verifier.toLatin1(),QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals)));
    url.setQuery(query);emit changed();emit authorizationRequested(url);
}
void SpotifyClient::acceptCallbacks() {
    while(m_listener.hasPendingConnections()) {
        auto *socket=m_listener.nextPendingConnection();auto data=std::make_shared<QByteArray>();const auto generation=m_authGeneration;
        connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
        QTimer::singleShot(5000,socket,[socket]{socket->disconnectFromHost();});
        connect(socket,&QIODevice::readyRead,this,[this,socket,data,generation]{
            data->append(socket->readAll());
            auto respond=[socket](bool ok,const QByteArray &body){socket->write(QByteArray(ok?"HTTP/1.1 200 OK\r\n":"HTTP/1.1 400 Bad Request\r\n")+"Content-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);socket->disconnectFromHost();};
            if(data->size()>8192){respond(false,"Request too large.");return;}
            if(!data->contains("\r\n\r\n"))return;
            const auto lines=data->split('\n');const auto first=lines.value(0).trimmed().split(' ');int hosts=0;QByteArray host;
            for(const auto &line:lines)if(line.toLower().startsWith("host:")){++hosts;host=line.mid(5).trimmed();}
            if(generation!=m_authGeneration||!m_authorizing||m_tokenBusy||first.size()!=3||first[0]!="GET"||!first[2].startsWith("HTTP/1.")
                ||hosts!=1||host!=QByteArray("127.0.0.1:")+QByteArray::number(m_listener.serverPort())){respond(false,"Invalid callback request.");return;}
            const QUrl url=QUrl::fromEncoded(first[1],QUrl::StrictMode);const QUrlQuery query(url);
            int states=0,codes=0,errors=0;for(const auto &pair:query.queryItems()){states+=pair.first=="state";codes+=pair.first=="code";errors+=pair.first=="error";}
            if(!url.isValid()||!url.isRelative()||!url.authority().isEmpty()||url.hasFragment()||url.path()!="/callback"||states!=1||codes>1||errors>1||codes+errors!=1||!sameState(query.queryItemValue("state",QUrl::FullyDecoded),m_state)){
                respond(false,"Invalid callback state. Return to Island and retry sign-in.");return;
            }
            const auto code=query.queryItemValue("code",QUrl::FullyDecoded);
            if(errors){respond(true,"Spotify connection was declined. You may close this page.");clearSession("Spotify access was declined. Connect again when ready.");return;}
            if(!validToken(code)){respond(false,"Invalid authorization code.");return;}
            respond(true,"Spotify authorization received. Return to Dev Island. You may close this page.");
            m_listener.close();m_authTimeout.stop();m_state.clear();
            tokenRequest(form({{"grant_type","authorization_code"},{"client_id",m_clientId},{"code",code},{"redirect_uri",m_callback},{"code_verifier",m_verifier}}),false);
        });
    }
}
void SpotifyClient::request(QByteArray method,QUrl url,QByteArray body,QByteArray contentType,QString bearer,qsizetype limit,Done done) {
    if(m_replies.size()>=8){done({0,{},"Too many Spotify requests are pending. Wait and retry.",{}});return;}
    QNetworkRequest req(url);req.setTransferTimeout(12000);req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setRawHeader("User-Agent","DevIsland/0.35.0");req.setRawHeader("Accept","application/json");
    if(!contentType.isEmpty())req.setHeader(QNetworkRequest::ContentTypeHeader,contentType);
    if(!bearer.isEmpty())req.setRawHeader("Authorization","Bearer "+bearer.toLatin1());
    auto *reply=m_network.sendCustomRequest(req,method,body);reply->setReadBufferSize(limit+1);m_replies.append(reply);
    auto bytes=std::make_shared<QByteArray>();auto oversized=std::make_shared<bool>(false);
    connect(reply,&QIODevice::readyRead,this,[reply,bytes,oversized,limit]{bytes->append(reply->readAll());if(bytes->size()>limit){*oversized=true;reply->abort();}});
    connect(reply,&QNetworkReply::finished,this,[this,reply,bytes,oversized,limit,done=std::move(done)]{
        m_replies.removeAll(reply);if(reply->isOpen())bytes->append(reply->readAll());
        Response response;response.status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();response.retryAfter=reply->rawHeader("Retry-After").left(128);
        if(*oversized||bytes->size()>limit)response.error="Spotify response exceeded the size limit.";
        else if(response.status>=300&&response.status<400)response.error="Spotify redirected an API request. Please reconnect.";
        else if(response.status==0)response.error="Cannot reach Spotify. Check the connection and retry.";
        else if(response.status>=200&&response.status<300&&reply->error()!=QNetworkReply::NoError)response.error="Spotify's response was interrupted. Retry the request.";
        else if(!bytes->isEmpty()){QJsonParseError parse;response.json=QJsonDocument::fromJson(*bytes,&parse);if(parse.error!=QJsonParseError::NoError)response.error="Spotify returned an invalid response.";}
        reply->deleteLater();done(std::move(response));
    });
}
void SpotifyClient::tokenRequest(QByteArray body,bool refresh) {
    const auto generation=m_authGeneration;const bool restoring=m_restoring;const auto lease=m_credentialLease;const auto usedRefresh=m_refresh;m_tokenBusy=true;emit changed();
    request("POST",m_options.tokenUrl,body,"application/x-www-form-urlencoded",{},65536,[this,generation,refresh,restoring,lease,usedRefresh](Response response){
        if(generation!=m_authGeneration)return;
        const auto object=response.json.object();const auto access=object.value("access_token").toString();const auto nextRefresh=object.value("refresh_token").toString();
        const auto seconds=object.value("expires_in").toDouble();
        if(response.status!=200||!response.error.isEmpty()||!validToken(access)||object.value("token_type").toString().compare("Bearer",Qt::CaseInsensitive)!=0
            ||seconds<1||seconds>86400||(!nextRefresh.isEmpty()&&!validToken(nextRefresh))||(!refresh&&!validToken(nextRefresh))) {
            if(refresh&&(response.status==0||response.status==429||response.status>=500)){
                m_tokenBusy=m_authorizing=m_restoring=false;m_credentialLease.reset();setBackoff(response);
                auto waiters=std::move(m_waiters);m_waiters.clear();for(const auto &waiter:waiters)waiter(false);
                setStatus("Spotify is temporarily unavailable. Your sign-in was kept; retry when the connection is available.");return;
            }
            const bool revoked=refresh&&object.value("error").toString()=="invalid_grant";const auto key=revoked?credentialKey():QString();
            clearSession(response.status==429?"Spotify sign-in is rate limited. Wait and connect again.":"Spotify sign-in failed or expired. Check the Client ID, Redirect URI and allowed user, then reconnect.");
            if(revoked)forgetCredential(key,false,lease,usedRefresh);return;
        }
        m_access=access;if(!nextRefresh.isEmpty())m_refresh=nextRefresh;
        m_expiry=QDeadlineTimer(qint64(seconds*1000)-std::min(qint64(30000),qint64(seconds*100)));
        if(object.value("scope").isString())m_scopes=object.value("scope").toString().split(' ',Qt::SkipEmptyParts);
        else if(!refresh)m_scopes=scopes.split(' ');
        m_tokenBusy=false;m_authorizing=false;m_restoring=false;m_connected=true;m_verifier.clear();m_callback.clear();
        rememberAccount();
        auto waiters=std::move(m_waiters);m_waiters.clear();for(const auto &waiter:waiters)waiter(true);
        if(!refresh||restoring){m_status=restoring?"Spotify account restored.":"Connected to Spotify.";loadProfile();showPlaylists();refreshDevices();}emit changed();
    });
}
void SpotifyClient::withToken(std::function<void(bool)> done) {
    if(!m_connected){done(false);return;}
    if(!m_expiry.hasExpired()&&!m_access.isEmpty()){done(true);return;}
    m_waiters.append(std::move(done));if(m_tokenBusy)return;
    if(m_refresh.isEmpty()){clearSession("Spotify session expired. Connect again.");return;}
    if(m_credentials)refreshSavedSession();else tokenRequest(form({{"grant_type","refresh_token"},{"refresh_token",m_refresh},{"client_id",m_clientId}}),true);
}
void SpotifyClient::setBackoff(const Response &response) {
    if(response.status!=429)return;bool ok=false;qint64 seconds=response.retryAfter.toLongLong(&ok);
    if(!ok){const auto date=QDateTime::fromString(QString::fromLatin1(response.retryAfter),Qt::RFC2822Date);seconds=date.isValid()?QDateTime::currentDateTimeUtc().secsTo(date):60;}
    m_retryAt=QDateTime::currentMSecsSinceEpoch()+std::clamp(seconds,qint64(1),qint64(86400))*1000;
}
QString SpotifyClient::apiError(const Response &response) const {
    if(response.status==429){if(response.json.object().value("error").toObject().value("reason").toString()=="QUOTA_EXCEEDED")return "Spotify development quota is exhausted. Try again after the quota resets.";
        return "Spotify is busy. Retry after "+QString::number(std::max(qint64(1),(m_retryAt-QDateTime::currentMSecsSinceEpoch()+999)/1000))+" seconds.";}
    if(!response.error.isEmpty())return response.error;
    if(response.status==401)return "Spotify session expired. Disconnect and connect again.";
    if(response.status==403)return "Spotify denied access. Check Dashboard allowed users, Premium and this playlist's permissions.";
    if(response.status==404)return "Spotify content or playback device is unavailable. Open Spotify and refresh devices.";
    return "Spotify could not complete the request (HTTP "+QString::number(response.status)+").";
}
void SpotifyClient::api(QByteArray method,QString path,QByteArray body,Done done,Guard guard,bool retried) {
    const auto generation=m_authGeneration;
    if(QDateTime::currentMSecsSinceEpoch()<m_retryAt){done({429,{}, {},{}});return;}
    withToken([this,generation,method,path,body,done,guard,retried](bool ok){
        if(generation!=m_authGeneration||(guard&&!guard()))return;
        if(!ok){done({401,{}, {},{}});return;}
        const auto url=m_options.apiBase.resolved(QUrl(path));
        request(method,url,body,body.isEmpty()?QByteArray():QByteArray("application/json"),m_access,2*1024*1024,
            [this,generation,method,path,body,done,guard,retried](Response response){
                if(generation!=m_authGeneration||(guard&&!guard()))return;
                setBackoff(response);
                if(response.status==401&&!retried){m_expiry=QDeadlineTimer(0);api(method,path,body,done,guard,true);return;}
                done(std::move(response));
            });
    });
}
void SpotifyClient::loadProfile() {
    m_profileBusy=true;api("GET","me",{},[this](Response response){m_profileBusy=false;if(response.status==200&&response.error.isEmpty())m_accountName=plain(response.json.object().value("display_name"),120);emit changed();});
}
QVariantMap SpotifyClient::trackEntry(const QJsonObject &object) {
    const auto id=object.value("id").toString();QStringList artists;for(const auto &artist:object.value("artists").toArray())artists.append(plain(artist.toObject().value("name"),120));
    const bool available=object.value("type").toString()=="track"&&validId(id)&&!object.value("is_local").toBool()&&object.value("is_playable")!=QJsonValue(false)&&object.value("restrictions").toObject().isEmpty();
    const auto album=object.value("album").toObject();return {{"kind","track"},{"id",validId(id)?id:QString()},{"uri",validId(id)?"spotify:track:"+id:QString()},
        {"name",plain(object.value("name"))},{"subtitle",artists.join(", ").left(512)},{"artUrl",artwork(album.value("images").toArray())},{"playable",available}};
}
QVariantMap SpotifyClient::playlistEntry(const QJsonObject &object) {
    const auto id=object.value("id").toString();const auto total=object.value("items").isObject()?object.value("items").toObject().value("total"):object.value("tracks").toObject().value("total");
    return {{"kind","playlist"},{"id",validId(id)?id:QString()},{"uri",validId(id)?"spotify:playlist:"+id:QString()},
        {"name",plain(object.value("name"))},{"subtitle",QString::number(std::max(0,total.toInt()))+" tracks · "+plain(object.value("owner").toObject().value("display_name"),120)},
        {"artUrl",artwork(object.value("images").toArray())},{"playable",validId(id)}};
}
void SpotifyClient::loadCurrentPage() {
    if(!m_connected){setStatus("Connect Spotify to browse your music.");return;}
    const auto generation=++m_catalogGeneration;m_catalogBusy=true;m_entries.clear();m_hasNext=false;
    QString path;const int limit=m_view=="search"?10:25;
    if(m_view=="search"){QUrl url("search");QUrlQuery query;query.addQueryItem("q",m_query);query.addQueryItem("type","track");query.addQueryItem("limit",QString::number(limit));query.addQueryItem("offset",QString::number(m_offset));url.setQuery(query);path=url.toString(QUrl::FullyEncoded);}
    else path=(m_view=="tracks"?"playlists/"+m_playlistId+"/items":"me/playlists")+"?limit="+QString::number(limit)+"&offset="+QString::number(m_offset);
    setStatus("Loading Spotify…");
    api("GET",path,{},[this,generation](Response response){
        if(generation!=m_catalogGeneration)return;m_catalogBusy=false;
        if(response.status!=200||!response.error.isEmpty()||!response.json.isObject()){setStatus(apiError(response));return;}
        const auto root=response.json.object();const auto page=m_view=="search"?root.value("tracks").toObject():root;
        if(!page.value("items").isArray()){setStatus("Spotify returned an invalid catalogue page.");return;}
        const auto items=page.value("items").toArray();
        for(const auto &value:items){if(m_entries.size()>=(m_view=="search"?10:25))break;auto object=value.toObject();
            if(m_view=="tracks"){object=object.contains("item")?object.value("item").toObject():object.value("track").toObject();}
            if(object.isEmpty())continue;m_entries.append(m_view=="playlists"?playlistEntry(object):trackEntry(object));}
        // Never follow a provider-supplied next URL with the bearer token.
        m_hasNext=page.value("next").isString()&&!page.value("next").toString().isEmpty()&&(m_view!="search"||m_offset+10<=1000)&&m_offset<100000;
        setStatus(m_entries.isEmpty()?"No results on this page.":"Connected. Select a device to play.");
    },[this,generation]{return generation==m_catalogGeneration;});
}
void SpotifyClient::search(QString query) {query=query.trimmed();if(query.isEmpty()||query.size()>200){setStatus("Enter a search between 1 and 200 characters.");return;}m_view="search";m_query=query;m_offset=0;loadCurrentPage();}
void SpotifyClient::showPlaylists() {m_view="playlists";m_offset=0;loadCurrentPage();}
void SpotifyClient::openPlaylist(QString id,QString name) {if(!validId(id))return;m_parentOffset=m_view=="playlists"?m_offset:0;m_view="tracks";m_playlistId=id;m_playlistName=name.left(256);m_offset=0;loadCurrentPage();}
void SpotifyClient::backToPlaylists() {m_view="playlists";m_offset=m_parentOffset;loadCurrentPage();}
void SpotifyClient::nextPage() {if(!canNext())return;m_offset+=m_view=="search"?10:25;loadCurrentPage();}
void SpotifyClient::previousPage() {if(!canPrevious())return;m_offset=std::max(0,m_offset-(m_view=="search"?10:25));loadCurrentPage();}
void SpotifyClient::refreshDevices() {
    if(!m_connected||m_devicesBusy)return;const auto generation=++m_deviceGeneration;m_devicesBusy=true;emit changed();
    api("GET","me/player/devices",{},[this,generation](Response response){
        if(generation!=m_deviceGeneration)return;m_devicesBusy=false;
        if(response.status!=200||!response.error.isEmpty()||!response.json.object().value("devices").isArray()){setStatus(apiError(response));return;}
        m_devices.clear();QString active;
        for(const auto &value:response.json.object().value("devices").toArray()) {const auto object=value.toObject();const auto id=object.value("id").toString();
            if(id.isEmpty()||id.size()>256||object.value("is_restricted").toBool()||m_devices.size()>=50)continue;
            m_devices.append(QVariantMap{{"id",id},{"name",plain(object.value("name"),120)+" · "+plain(object.value("type"),40)}});if(object.value("is_active").toBool())active=id;}
        if(std::none_of(m_devices.begin(),m_devices.end(),[this](const QVariant &v){return v.toMap().value("id").toString()==m_deviceId;}))m_deviceId=active.isEmpty()?(m_devices.isEmpty()?QString():m_devices.first().toMap().value("id").toString()):active;
        if(m_devices.isEmpty())setStatus("Open Spotify, start a track, then refresh devices.");else emit changed();
    },[this,generation]{return generation==m_deviceGeneration;});
}
void SpotifyClient::selectDevice(QString id) {for(const auto &entry:m_devices)if(entry.toMap().value("id")==id){m_deviceId=id;emit changed();return;}}
void SpotifyClient::play(QString uri) {
    static const QRegularExpression valid("^spotify:(track|playlist):([A-Za-z0-9]{22})$");const auto match=valid.match(uri);
    if(!match.hasMatch())return;if(!canPlay()){setStatus("Select an available Spotify device before playing.");return;}
    QUrl url("me/player/play");QUrlQuery query;query.addQueryItem("device_id",m_deviceId);url.setQuery(query);
    const QJsonObject payload=match.captured(1)=="track"?QJsonObject{{"uris",QJsonArray{uri}}}:QJsonObject{{"context_uri",uri}};
    m_playBusy=true;emit changed();api("PUT",url.toString(QUrl::FullyEncoded),QJsonDocument(payload).toJson(QJsonDocument::Compact),[this](Response response){m_playBusy=false;
        if(response.status==204&&response.error.isEmpty()){setStatus("Playback requested on the selected device.");emit playbackRequested();}else setStatus(apiError(response));});
}
void SpotifyClient::openInSpotify(QString uri) {
    if(m_options.preview)return;static const QRegularExpression re("^spotify:(track|playlist):([A-Za-z0-9]{22})$");const auto match=re.match(uri);
    if(match.hasMatch())emit externalLinkRequested(QUrl("https://open.spotify.com/"+match.captured(1)+"/"+match.captured(2)));
}
