#pragma once
#include <QObject>
#include <QFileSystemWatcher>
#include <QVariantMap>

// Independent of shortcut data: old shortcut editors cannot erase preferences.
class Preferences final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap values READ values NOTIFY changed)
    Q_PROPERTY(QVariantMap defaults READ defaultValues CONSTANT)
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY stateChanged)
public:
    explicit Preferences(QString path, QObject *parent = nullptr);
    static QString pathFor(const QString &shortcutPath);
    static QVariantMap defaultValues();
    QVariantMap values() const { return m_values; }
    QString path() const { return m_path; }
    QString status() const { return m_status; }
    bool canEdit() const { return m_canEdit; }
    Q_INVOKABLE bool reload(bool clearStatus = true);
    Q_INVOKABLE bool save(const QVariantMap &draft, const QVariantMap &original);
signals:
    void changed();
    void stateChanged();
private:
    bool read(QVariantMap &values, QString &error) const;
    static bool validate(const QVariantMap &input, QVariantMap &values, QString &error);
    void watch();
    void setState(QString message, bool canEdit);
    QString m_path;
    QVariantMap m_values = defaultValues();
    QString m_status;
    bool m_canEdit = true;
    QFileSystemWatcher m_watcher;
};
