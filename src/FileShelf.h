#pragma once

#include <QObject>
#include <QUrl>
#include <QVariantList>

class FileShelf final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(bool converting READ converting NOTIFY conversionChanged)
    Q_PROPERTY(QString conversionNote READ conversionNote NOTIFY conversionChanged)
    Q_PROPERTY(bool canShare READ canShare CONSTANT)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
public:
    explicit FileShelf(QString settingsPath, QObject *parent = nullptr);
    QVariantList entries() const { return m_entries; }
    QString error() const { return m_error; }
    bool converting() const { return m_converting; }
    QString conversionNote() const { return m_conversionNote; }
    Q_INVOKABLE bool isConvertibleImage(const QUrl &url) const;
    Q_INVOKABLE bool convertImage(const QUrl &url, const QString &format);
    bool canShare() const { return !m_shareHelper.isEmpty(); }
    Q_INVOKABLE bool copyPaths(const QList<QUrl> &urls);
    Q_INVOKABLE bool reveal(const QList<QUrl> &urls);
    Q_INVOKABLE bool share(const QList<QUrl> &urls);
    Q_INVOKABLE void dragFiles(const QList<QUrl> &urls, QObject *source);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool add(const QList<QUrl> &urls);
    Q_INVOKABLE bool forget(const QUrl &url);
    Q_INVOKABLE void dragFile(const QUrl &url, QObject *source);
signals:
    void changed();
    void errorChanged();
    void conversionChanged();
private:
    void setError(const QString &message);
    QList<QUrl> currentFiles(const QList<QUrl> &urls);
    QString m_settingsPath, m_shareHelper;
    QVariantList m_entries;
    QString m_error, m_conversionNote;
    bool m_converting = false;
};
