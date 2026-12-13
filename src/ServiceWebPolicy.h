#pragma once
#include <QObject>
#include <QUrl>

class ServiceWebPolicy final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString service READ service CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QUrl home READ home CONSTANT)
    Q_PROPERTY(bool persistentProfile READ persistentProfile CONSTANT)
    Q_PROPERTY(QString profileStorageName READ profileStorageName CONSTANT)
    Q_PROPERTY(QString profileStoragePath READ profileStoragePath CONSTANT)
public:
    explicit ServiceWebPolicy(QString service,bool preview=false,QObject *parent=nullptr)
        :QObject(parent),m_service(std::move(service)),m_preview(preview){}
    QString service() const {return m_service;}
    QString title() const {return m_service=="youtube"?"YouTube":m_service=="youtube-music"?"YouTube Music":m_service=="soundcloud"?"SoundCloud":m_service=="bandcamp"?"Bandcamp":m_service=="telegram"?"Telegram":m_service=="notion"?"Notion":m_service=="chatgpt"?"ChatGPT":m_service=="openrouter"?"OpenRouter":m_service=="codex-web"?"Codex":m_service=="claude-code-web"?"Claude Code":"Service";}
    QUrl home() const;
    bool persistentProfile() const;
    QString profileStorageName() const {return persistentProfile()?"island-"+m_service:QString();}
    QString profileStoragePath() const;
    Q_INVOKABLE bool allowedNavigation(const QUrl &url) const;
    Q_INVOKABLE bool isAccountNavigation(const QUrl &url) const;
    Q_INVOKABLE QString origin(const QUrl &url) const;
    Q_INVOKABLE void openInBrowser(){if(!m_preview)emit externalLinkRequested(home());}
    Q_INVOKABLE void openExternal(const QUrl &url);
signals:
    void externalLinkRequested(QUrl url);
private:
    QString m_service;
    bool m_preview;
};
