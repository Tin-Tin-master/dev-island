#pragma once
#include <QObject>
#include <QByteArray>
#include <QElapsedTimer>
#include <QUrl>

// Text clipboard and explicit browser actions over the owned renderer pipes.
// Clipboard contents are requested only by a user paste/copy action.
class WebClipboardChannel final:public QObject {
    Q_OBJECT
    Q_PROPERTY(bool audioMuted READ audioMuted NOTIFY audioMutedChanged)
public:
    explicit WebClipboardChannel(QObject *parent=nullptr);
    Q_INVOKABLE void requestPaste();
    Q_INVOKABLE void armCopy();
    void openExternal(const QUrl &url);
    bool audioMuted()const{return m_audioMuted;}
signals:
    void pasteReady();
    void audioMutedChanged();
    void quitRequested();
private:
    void receive();
    void send(const QByteArray &bytes);
    QByteArray m_input;
    QElapsedTimer m_copyIntent;
    bool m_settingClipboard=false;
    bool m_audioMuted=false;
};
