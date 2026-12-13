#pragma once
#include <QObject>
#include <QProcess>
#include <QVariantMap>

class AccountService : public QObject {
    Q_OBJECT
public:
    explicit AccountService(bool preview, QObject *parent) : QObject(parent), m_preview(preview) {}
    ~AccountService() override;
    Q_INVOKABLE bool startSetup(const QString &service);
    Q_INVOKABLE bool connected(const QString &service) const;
    Q_INVOKABLE bool request(const QString &service, const QVariantMap &parameters);
signals:
    void setupFinished(QString service, bool connected);
    void completed(QString service, QVariantMap result);
private:
    const bool m_preview;
    QHash<QString, QProcess *> m_pending;
};
