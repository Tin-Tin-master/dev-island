#pragma once
#include <QObject>
#include <QUrl>

class SpotifyWebPolicy final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString service READ service CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QUrl home READ home CONSTANT)
    Q_PROPERTY(bool persistentProfile READ persistentProfile CONSTANT)
    Q_PROPERTY(QString profileStorageName READ profileStorageName CONSTANT)
    Q_PROPERTY(QString profileStoragePath READ profileStoragePath CONSTANT)
public:
    explicit SpotifyWebPolicy(bool preview=false,QObject *parent=nullptr):QObject(parent),m_preview(preview){}
    QString service()const{return "spotify-web";}
    QString title()const{return "Spotify";}
    QUrl home()const{return QUrl("https://open.spotify.com/");}
    bool persistentProfile()const{return !m_preview;}
    QString profileStorageName()const{return persistentProfile()?QStringLiteral("island-spotify-web"):QString();}
    QString profileStoragePath()const;
    Q_INVOKABLE bool allowedNavigation(const QUrl &url) const;
    Q_INVOKABLE QString origin(const QUrl &url) const;
    Q_INVOKABLE void openInBrowser(){if(!m_preview)emit externalLinkRequested(QUrl("https://open.spotify.com/"));}
signals:
    void externalLinkRequested(QUrl url);
private:
    bool m_preview;
};
