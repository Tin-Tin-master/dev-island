#include "WebClipboardChannel.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSocketNotifier>
#include <unistd.h>
#include <cerrno>

WebClipboardChannel::WebClipboardChannel(QObject *parent):QObject(parent) {
    auto *input=new QSocketNotifier(STDIN_FILENO,QSocketNotifier::Read,this);
    connect(input,&QSocketNotifier::activated,this,[this,input]{
        receive();
        if(m_input=="EOF")input->setEnabled(false);
    });
    connect(QGuiApplication::clipboard(),&QClipboard::dataChanged,this,[this]{
        if(m_settingClipboard || !m_copyIntent.isValid() || m_copyIntent.elapsed()>2000)return;
        m_copyIntent.invalidate();
        const auto text=QGuiApplication::clipboard()->text();
        if(text.toUtf8().size()<=1024*1024)
            send("DI_WEB "+QJsonDocument(QJsonObject{{"action","copy"},{"text",text}}).toJson(QJsonDocument::Compact)+'\n');
    });
}
void WebClipboardChannel::send(const QByteArray &bytes) {
    qsizetype sent=0;
    while(sent<bytes.size()) {
        const auto n=::write(STDOUT_FILENO,bytes.constData()+sent,size_t(bytes.size()-sent));
        if(n<0 && errno==EINTR)continue;
        if(n<=0)break;
        sent+=n;
    }
}
void WebClipboardChannel::requestPaste(){send("DI_WEB {\"action\":\"paste-request\"}\n");}
void WebClipboardChannel::armCopy(){m_copyIntent.start();}
void WebClipboardChannel::openExternal(const QUrl &url) {
    if(!url.isValid() || url.scheme()!="https" || url.host().isEmpty() || !url.userInfo().isEmpty() || url.toString().size()>8192)return;
    send("DI_WEB "+QJsonDocument(QJsonObject{{"action","open-external"},{"url",url.toString(QUrl::FullyEncoded)}}).toJson(QJsonDocument::Compact)+'\n');
}
void WebClipboardChannel::receive() {
    char buffer[32768];
    const auto n=::read(STDIN_FILENO,buffer,sizeof(buffer));
    if(n==0){m_input="EOF";return;}
    if(n<0)return;
    m_input.append(buffer,int(n));
    if(m_input.size()>8*1024*1024){m_input.clear();return;}
    for(;;) {
        const auto end=m_input.indexOf('\n');
        if(end<0)break;
        const auto line=m_input.left(end);
        m_input.remove(0,end+1);
        if(!line.startsWith("DI_WEB "))continue;
        const auto data=QJsonDocument::fromJson(line.mid(7)).object();
        // Only the owning Island process writes this private stdin pipe.
        // Returning through QApplication lets persistent web profiles flush.
        if(data["action"]=="close"){emit quitRequested();continue;}
        if(data["action"]=="audio-mute" && data["muted"].isBool()){
            const bool muted=data["muted"].toBool();if(m_audioMuted!=muted){m_audioMuted=muted;emit audioMutedChanged();}continue;
        }
        if(data["action"]!="paste" || !data["text"].isString())continue;
        const auto text=data["text"].toString();
        if(text.toUtf8().size()>1024*1024)continue;
        m_settingClipboard=true;
        QGuiApplication::clipboard()->setText(text);
        m_settingClipboard=false;
        emit pasteReady();
    }
}
