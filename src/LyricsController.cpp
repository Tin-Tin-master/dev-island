#include "LyricsController.h"
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrlQuery>
#include <limits>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStringDecoder>
#include <algorithm>
#include <cmath>
#include <memory>

namespace {constexpr qsizetype limit=262144;}
LyricsController::LyricsController(bool preview,QObject *parent,QUrl endpoint,Provider provider,QUrl fallback)
    :QObject(parent),m_endpoint(std::move(endpoint)),m_fallback(std::move(fallback)),m_provider(provider),m_preview(preview){
    m_debounce.setSingleShot(true);connect(&m_debounce,&QTimer::timeout,this,&LyricsController::fetch);
}
QVariantList LyricsController::parseLrc(const QString &text){
    QVariantList result;const QRegularExpression stamp(R"(\[(\d{1,3}):([0-5]\d)(?:[.:](\d{1,3}))?\])");
    const QRegularExpression offsetTag(R"(\[offset:([+-]?\d+)\])",QRegularExpression::CaseInsensitiveOption);
    const auto offsetMatch=offsetTag.match(text);const double offset=offsetMatch.hasMatch()?offsetMatch.captured(1).toDouble()/1000.0:0;
    for(const auto &line:text.left(limit).split('\n')){
        auto matches=stamp.globalMatch(line);QList<double> times;qsizetype end=0;
        while(matches.hasNext()){const auto match=matches.next();const auto fraction=match.captured(3);times.append(match.captured(1).toInt()*60.0+match.captured(2).toInt()+(fraction.isEmpty()?0:fraction.toDouble()/std::pow(10.0,fraction.size()))+offset);end=match.capturedEnd();}
        const auto value=line.mid(end).trimmed().left(2048);
        for(double time:times){if(result.size()>=4000)break;result.append(QVariantMap{{"time",std::max(0.0,time)},{"text",value}});}
        if(result.size()>=4000)break;
    }
    std::stable_sort(result.begin(),result.end(),[](const auto &a,const auto &b){return a.toMap()["time"].toDouble()<b.toMap()["time"].toDouble();});return result;
}
int LyricsController::currentLine() const{
    int index=-1;
    for(int i=0;i<m_lines.size();++i){if(m_lines[i].toMap()["time"].toDouble()>m_position)break;index=i;}return index;
}
void LyricsController::setPosition(double seconds){
    if(!std::isfinite(seconds))return;const int before=currentLine();m_position=std::max(0.0,seconds);if(before!=currentLine())emit currentLineChanged();
}
void LyricsController::apply(const Entry &entry){m_text=entry.text;m_lines=entry.lines;m_status=entry.status;m_source=entry.source;emit changed();emit currentLineChanged();}
void LyricsController::remember(){if(m_key.isEmpty())return;if(m_cache.size()>=16 && !m_cache.contains(m_key))m_cache.erase(m_cache.begin());m_cache[m_key]={m_text,m_status,m_source,m_lines};}
void LyricsController::cancel(){m_debounce.stop();m_pendingFallback=false;++m_generation;auto reply=m_reply;m_reply.clear();m_busy=false;if(reply){reply->abort();reply->deleteLater();}}
void LyricsController::setTrack(const QVariantMap &track){
    const auto key=track.value("title").toString().isEmpty()?QString():QString::fromUtf8(QJsonDocument(QJsonObject{{"title",track.value("title").toString()},{"artist",track.value("artist").toString()},{"album",track.value("album").toString()},{"duration",track.value("duration").toDouble()},{"id",track.value("trackId").toString()}}).toJson(QJsonDocument::Compact));
    const auto playerText=track.value("lyrics").toString().left(limit);const bool newPlayerText=playerText!=m_track.value("lyrics").toString();m_track=track;setPosition(track.value("position").toDouble());
    if(key==m_key && !newPlayerText)return;
    cancel();m_key=key;m_text.clear();m_lines.clear();m_source.clear();
    if(!playerText.trimmed().isEmpty()){const auto parsed=parseLrc(playerText);apply({playerText,parsed.isEmpty()?"Timing unavailable · Player":"Synced · Player","Player",parsed});remember();}
    else if(m_cache.contains(key))apply(m_cache.value(key));
    else {m_status=key.isEmpty()?"Start a song to see its lyrics.":"Synced lyrics will load while Music is open.";emit changed();emit currentLineChanged();schedule();}
}
void LyricsController::setActive(bool value){if(m_active==value)return;m_active=value;if(!value){cancel();emit changed();}else schedule();}
void LyricsController::setOnlineEnabled(bool value){m_choiceMade=true;if(m_online==value)return;m_online=value;if(!value)cancel();else schedule();emit changed();}
void LyricsController::enableAutomaticLookup(){if(!m_choiceMade)setOnlineEnabled(true);}
void LyricsController::requestLyrics(){m_choiceMade=true;m_online=true;if(!m_busy && !m_key.isEmpty() && m_source!="Player" && m_source!="Local file"){m_cache.remove(m_key);schedule();}emit changed();}
void LyricsController::schedule(){
    if(!m_active || !m_online || m_busy || m_preview || m_key.isEmpty() || m_cache.contains(m_key))return;
    const auto now=QDateTime::currentMSecsSinceEpoch();
    if(now<m_retryAt){m_status="Lyrics service is busy. Retry after "+QString::number((m_retryAt-now+999)/1000)+" seconds.";emit changed();return;}
    m_pendingFallback=false;m_debounce.start(int(std::max(qint64(400),600-(now-m_lastRequest))));
}
void LyricsController::fetch(){
    if(!m_active || !m_online || m_preview || m_key.isEmpty())return;
    const auto artist=m_track.value("primaryArtist",m_track.value("artist")).toString().trimmed(),title=m_track.value("title").toString().trimmed();
    if(artist.isEmpty() || title.isEmpty()){m_status="The player did not provide an artist and title.";emit changed();return;}
    const bool fallback=m_pendingFallback;m_pendingFallback=false;const bool synced=m_provider==Provider::LrcLib && !fallback;
    const auto providerName=synced?QStringLiteral("LRCLIB"):QStringLiteral("lyrics.ovh");QUrl url=fallback?m_fallback:m_endpoint;
    if(synced){
        QUrlQuery query;query.addQueryItem("track_name",title);query.addQueryItem("artist_name",artist);
        const auto album=m_track.value("album").toString();if(!album.isEmpty())query.addQueryItem("album_name",album);
        const double duration=m_track.value("duration").toDouble();if(duration>=1 && duration<=3600)query.addQueryItem("duration",QString::number(duration,'f',3));url.setQuery(query);
    }else url=QUrl::fromEncoded(url.toEncoded()+"/"+QUrl::toPercentEncoding(artist)+"/"+QUrl::toPercentEncoding(title));
    QNetworkRequest request(url);request.setRawHeader("User-Agent","DevIsland/0.35.0");request.setRawHeader("Accept","application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::SameOriginRedirectPolicy);request.setTransferTimeout(12000);
    m_lastRequest=QDateTime::currentMSecsSinceEpoch();const auto generation=++m_generation;m_busy=true;m_status="Finding lyrics · "+providerName;emit changed();
    auto *reply=m_network.get(request);m_reply=reply;reply->setReadBufferSize(limit+1);auto body=std::make_shared<QByteArray>();auto oversized=std::make_shared<bool>(false);
    connect(reply,&QIODevice::readyRead,this,[reply,body,oversized]{body->append(reply->readAll());if(body->size()>limit){*oversized=true;reply->abort();}});
    connect(reply,&QNetworkReply::finished,this,[this,reply,body,oversized,generation,synced,providerName]{
        reply->deleteLater();if(generation!=m_generation)return;m_reply.clear();m_busy=false;
        if(reply->isOpen())body->append(reply->readAll());const int status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto plainFallback=[this,synced]{
            if(!synced || m_fallback.isEmpty())return false;
            m_pendingFallback=true;m_status="No timed result · trying plain lyrics";m_debounce.start(int(std::max(qint64(400),600-(QDateTime::currentMSecsSinceEpoch()-m_lastRequest))));return true;
        };
        if(status==429 || status==503){
            const auto header=reply->rawHeader("Retry-After");bool ok=false;qint64 seconds=header.toLongLong(&ok);
            if(!ok){const auto date=QDateTime::fromString(QString::fromLatin1(header),Qt::RFC2822Date);seconds=date.isValid()?std::max(qint64(1),QDateTime::currentDateTimeUtc().secsTo(date)):60;}
            seconds=std::max(qint64(1),seconds);const auto now=QDateTime::currentMSecsSinceEpoch();const qint64 jitter=QRandomGenerator::global()->bounded(300);
            m_retryAt=seconds>(std::numeric_limits<qint64>::max()-now-jitter)/1000?std::numeric_limits<qint64>::max():now+seconds*1000+jitter;
            m_status=providerName+" is busy. Retry after "+QString::number(seconds)+" seconds.";
        }else if(*oversized || body->size()>limit)m_status="Lyrics response exceeded the size limit.";
        else if(status==404){if(!plainFallback()){m_status="No lyrics found for this track. You can import a local file.";remember();}}
        else if(reply->error()!=QNetworkReply::NoError || status!=200)m_status="Lyrics could not be loaded. Check the connection and retry.";
        else{
            QJsonParseError error;const auto doc=QJsonDocument::fromJson(*body,&error);const auto object=doc.object();
            const auto plain=object.value(synced?"plainLyrics":"lyrics"),timed=object.value("syncedLyrics");
            const bool validPlain=plain.isString() || plain.isNull() || plain.isUndefined();const bool validTimed=timed.isString() || timed.isNull() || timed.isUndefined();
            if(error.error!=QJsonParseError::NoError || !doc.isObject() || !validPlain || (synced && (!validTimed || (!object.contains("plainLyrics") && !object.contains("syncedLyrics") && !object.contains("instrumental")))) || (!synced && !plain.isString()))m_status="The lyrics service returned an invalid response.";
            else if(synced && m_track.value("duration").toDouble()>0 && object.value("duration").toDouble()>0 && std::abs(m_track.value("duration").toDouble()-object.value("duration").toDouble())>2.0){if(!plainFallback())m_status="Lyrics timing did not match this track version.";}
            else if(synced && object.value("instrumental").toBool()){m_source=providerName;m_status="Instrumental · no sung lyrics";remember();}
            else{
                const auto timedText=synced?timed.toString():plain.toString();const auto parsed=parseLrc(timedText);
                m_text=plain.toString().isEmpty()?timedText:plain.toString();m_lines=parsed;
                if(m_text.trimmed().isEmpty()){if(!plainFallback()){m_status="No lyrics found for this track.";remember();}}
                else {m_source=providerName;m_status=(m_lines.isEmpty()?"Timing unavailable · ":"Synced · ")+providerName;remember();}
            }
        }emit changed();emit currentLineChanged();
    });
}
bool LyricsController::importFile(const QUrl &url){
    if(!url.isLocalFile() || m_key.isEmpty()){m_status="Start a song and choose a local .lrc or .txt file.";emit changed();return false;}
    QFile file(url.toLocalFile());if(!file.open(QIODevice::ReadOnly) || file.size()>limit){m_status="Cannot read this lyrics file (maximum 256 KiB).";emit changed();return false;}
    const auto bytes=file.read(limit+1);if(bytes.size()>limit){m_status="Lyrics file exceeded the size limit.";emit changed();return false;}
    QStringDecoder decoder(QStringDecoder::Utf8);const QString text=decoder.decode(bytes);
    if(decoder.hasError() || text.trimmed().isEmpty()){m_status="Choose a nonempty UTF-8 lyrics file.";emit changed();return false;}
    cancel();m_text=text;m_lines=parseLrc(text);m_source="Local file";m_status=m_lines.isEmpty()?"Local lyrics · timing unavailable":"Synced · Local file";remember();emit changed();emit currentLineChanged();return true;
}
