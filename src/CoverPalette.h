#pragma once
#include <QObject>
#include <QColor>
#include <QUrl>
#include <QCache>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QPointer>
class QNetworkReply;

// One bounded background sample per distinct cover; never runs per playback tick.
class CoverPalette final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY changed)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
public:
    explicit CoverPalette(QObject *parent=nullptr);
    ~CoverPalette() override;
    QUrl source() const { return m_source; }
    bool active() const { return m_active; }
    QColor accent() const { return m_accent; }
    bool ready() const { return m_ready; }
    bool busy() const { return m_busy; }
    void setSource(QUrl source);
    void setActive(bool active);
    static QColor sample(const QByteArray &bytes);
signals:
    void changed();
private:
    void start();
    void decode(QByteArray bytes, QString path={});
    void complete(QColor color);
    void cancel();
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
    QFutureWatcher<QColor> m_worker;
    QCache<QString,QColor> m_cache{32};
    QUrl m_source;
    QColor m_accent{"#356453"};
    bool m_active=false,m_ready=false,m_busy=false,m_pending=false,m_decoding=false;
    quint64 m_generation=0,m_workGeneration=0;
};
