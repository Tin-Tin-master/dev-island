#pragma once
#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QMap>

class LyricsController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString plainText READ plainText NOTIFY changed)
    Q_PROPERTY(QVariantList lines READ lines NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString source READ source NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool onlineEnabled READ onlineEnabled WRITE setOnlineEnabled NOTIFY changed)
    Q_PROPERTY(int currentLine READ currentLine NOTIFY currentLineChanged)
public:
    enum class Provider { LrcLib, Plain };
    explicit LyricsController(bool preview=false,QObject *parent=nullptr,QUrl endpoint=QUrl("https://lrclib.net/api/get"),Provider provider=Provider::LrcLib,QUrl fallback=QUrl("https://api.lyrics.ovh/v1"));
    QString plainText() const {return m_text;}
    QVariantList lines() const {return m_lines;}
    QString status() const {return m_status;}
    QString source() const {return m_source;}
    bool busy() const {return m_busy;}
    bool onlineEnabled() const {return m_online;}
    int currentLine() const;
    void setTrack(const QVariantMap &track);
    Q_INVOKABLE void setPosition(double seconds);
    void setOnlineEnabled(bool value);
    static QVariantList parseLrc(const QString &text);
    Q_INVOKABLE void setActive(bool value);
    Q_INVOKABLE void requestLyrics();
    Q_INVOKABLE void enableAutomaticLookup();
    Q_INVOKABLE bool importFile(const QUrl &file);
signals:
    void changed();
    void currentLineChanged();
private:
    struct Entry {QString text,status,source;QVariantList lines;};
    void cancel();
    void schedule();
    void fetch();
    void apply(const Entry &entry);
    void remember();
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
    QTimer m_debounce;
    QUrl m_endpoint;
    QUrl m_fallback;
    Provider m_provider;
    QMap<QString,Entry> m_cache;
    QVariantMap m_track;
    QVariantList m_lines;
    QString m_key,m_text,m_status="Lyrics supplied by the player appear here. Load online or import a lyrics file.",m_source;
    bool m_preview=false,m_active=false,m_online=false,m_busy=false;
    bool m_choiceMade=false,m_pendingFallback=false;
    double m_position=0;
    quint64 m_generation=0;
    qint64 m_lastRequest=0,m_retryAt=0;
};
