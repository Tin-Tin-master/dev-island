#pragma once
#include <QObject>
#include <QTimer>
#include <QUrl>

struct NotionBridgePaths {
    QString root,applications,mimeApps;
    static NotionBridgePaths defaults();
};

// A reversible, user-local scheme handler while an Island Notion is running.
// The callback belongs to the last explicitly activated native Notion profile.
class NotionLinkBridge final:public QObject {
    Q_OBJECT
public:
    explicit NotionLinkBridge(NotionBridgePaths paths=NotionBridgePaths::defaults(),QObject *parent=nullptr);
    ~NotionLinkBridge() override;
    bool activate(const QString &executable,QString &error);
    void release();
    bool active() const;
    static bool validLink(const QUrl &url);
    static bool deliver(const QUrl &url,QString &error,const NotionBridgePaths &paths=NotionBridgePaths::defaults());
    static bool restore(QString &error,const NotionBridgePaths &paths=NotionBridgePaths::defaults());
    void poll();
signals:
    void received(QUrl url);
private:
    NotionBridgePaths m_paths;
    QString m_token;
    QTimer m_poll;
};
