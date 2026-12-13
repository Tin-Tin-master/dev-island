#include "CoverPalette.h"
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <array>
#include <algorithm>
#include <cmath>
#include <memory>

namespace { constexpr qsizetype maxBytes=4*1024*1024; const QColor fallback("#356453"); }
CoverPalette::CoverPalette(QObject *parent):QObject(parent),m_network(this) {
    connect(&m_worker,&QFutureWatcher<QColor>::finished,this,[this] {
        m_decoding=false;
        if(m_workGeneration==m_generation && m_active)complete(m_worker.result());
        if(m_pending){m_pending=false;start();}
    });
}
void CoverPalette::cancel() {
    ++m_generation;m_pending=false;
    if(m_reply){auto *reply=m_reply.data();m_reply=nullptr;reply->disconnect(this);reply->abort();reply->deleteLater();}
    m_busy=false;
}
CoverPalette::~CoverPalette(){cancel();m_worker.disconnect(this);}
void CoverPalette::setSource(QUrl source) {
    source.setFragment({});
    if(source==m_source)return;
    cancel();m_source=source;m_ready=false;
    if(source.isEmpty())m_accent=fallback;
    emit changed();start();
}
void CoverPalette::setActive(bool active) {
    if(m_active==active)return;
    cancel();m_active=active;emit changed();if(active)start();
}
void CoverPalette::start() {
    if(!m_active || m_source.isEmpty())return;
    const auto scheme=m_source.scheme();
    if(!m_source.userInfo().isEmpty() || !(scheme=="http" || scheme=="https" || (m_source.isLocalFile() && m_source.host().isEmpty()))) {complete({});return;}
    if(auto *cached=m_cache.object(m_source.toString())){complete(*cached);return;}
    if(m_decoding){m_pending=true;return;}
    m_busy=true;emit changed();
    if(m_source.isLocalFile()){decode({},m_source.toLocalFile());return;}
    QNetworkRequest request(m_source);request.setTransferTimeout(6000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(4);
    request.setRawHeader("User-Agent","DevIsland/0.35.0 cover-palette");
    auto *reply=m_network.get(request);m_reply=reply;
    auto data=std::make_shared<QByteArray>();const auto generation=m_generation;
    QTimer::singleShot(8000,reply,[reply]{reply->abort();});
    connect(reply,&QNetworkReply::metaDataChanged,this,[reply]{if(reply->header(QNetworkRequest::ContentLengthHeader).toLongLong()>maxBytes)reply->abort();});
    connect(reply,&QNetworkReply::readyRead,this,[reply,data]{data->append(reply->readAll());if(data->size()>maxBytes)reply->abort();});
    connect(reply,&QNetworkReply::finished,this,[this,reply,data,generation] {
        if(reply->isOpen())data->append(reply->readAll());reply->deleteLater();if(m_reply==reply)m_reply=nullptr;
        if(generation!=m_generation || !m_active)return;
        const bool success=reply->error()==QNetworkReply::NoError && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200
            && (reply->url().scheme()=="https" || reply->url().scheme()=="http") && data->size()<=maxBytes;
        if(success)decode(std::move(*data));else complete({});
    });
}
void CoverPalette::decode(QByteArray bytes,QString path) {
    m_workGeneration=m_generation;
    m_decoding=true;
    m_worker.setFuture(QtConcurrent::run([bytes=std::move(bytes),path=std::move(path)]() mutable {
        if(!path.isEmpty()){
            QFileInfo info(path);if(!info.isFile() || info.size()>maxBytes)return QColor{};
            QFile file(path);if(!file.open(QIODevice::ReadOnly))return QColor{};
            bytes=file.read(maxBytes+1);
        }
        return CoverPalette::sample(bytes);
    }));
}
void CoverPalette::complete(QColor color) {
    m_busy=false;m_ready=color.isValid();
    if(m_ready){m_accent=color;m_cache.insert(m_source.toString(),new QColor(color));}else m_accent=fallback;
    emit changed();
}
QColor CoverPalette::sample(const QByteArray &bytes) {
    if(bytes.isEmpty() || bytes.size()>maxBytes)return {};
    QBuffer buffer;buffer.setData(bytes);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer);
    const auto size=reader.size();
    if(!size.isValid() || size.width()>8192 || size.height()>8192 || qint64(size.width())*size.height()>16000000)return {};
    reader.setAutoTransform(true);reader.setScaledSize(size.scaled(48,48,Qt::KeepAspectRatio));
    auto image=reader.read();if(image.isNull())return {};
    image=image.scaled(48,48,Qt::KeepAspectRatio,Qt::FastTransformation).convertToFormat(QImage::Format_ARGB32);
    if(image.isNull())return {};
    struct Bin {double weight=0,r=0,g=0,b=0;};std::array<Bin,32> bins{};
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
        const QColor pixel=image.pixelColor(x,y);const auto saturation=pixel.hsvSaturationF(),value=pixel.valueF();
        if(pixel.alpha()<160 || saturation<0.12 || value<0.12 || value>0.97 && saturation<0.3)continue;
        const int index=std::clamp(int(pixel.hsvHueF()*32),0,31);const double weight=0.3+saturation;
        auto &bin=bins[index];bin.weight+=weight;bin.r+=pixel.redF()*weight;bin.g+=pixel.greenF()*weight;bin.b+=pixel.blueF()*weight;
    }
    const auto best=std::max_element(bins.begin(),bins.end(),[](const auto &a,const auto &b){return a.weight<b.weight;});
    if(best->weight==0)return QColor("#747e86");
    const auto color=QColor::fromRgbF(best->r/best->weight,best->g/best->weight,best->b/best->weight);
    return QColor::fromHsvF(std::max(0.0f,color.hsvHueF()),std::clamp(color.hsvSaturationF(),0.25f,0.78f),std::clamp(color.valueF(),0.45f,0.8f));
}
