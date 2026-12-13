#pragma once
#include <QObject>
#include <QProcess>
#include <QColor>
#include <QVector>
#include <vterm.h>

class TerminalSession final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool initialized READ initialized NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString directory READ directory NOTIFY changed)
    Q_PROPERTY(int historyLines READ historySize NOTIFY screenChanged)
    Q_PROPERTY(int screenRows READ rows NOTIFY screenChanged)
public:
    explicit TerminalSession(bool preview=false,QObject *parent=nullptr);
    ~TerminalSession() override;
    void setHelperExecutable(QString path) {m_helper=std::move(path);emit changed();}
    bool running() const {return m_process.state()!=QProcess::NotRunning;}
    bool initialized() const {return m_initialized;}
    bool available() const;
    QString status() const {return m_status;}
    QString directory() const {return m_directory;}
    Q_INVOKABLE bool start(QString directory={},QString shell={});
    bool startProgram(QString program,QStringList arguments,QString directory);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void paste(const QString &text);
    void resize(int rows,int columns);
    void key(int key,const QString &text,int modifiers);
    void feed(const QByteArray &bytes);
    QString plainText() const;
    int rows() const {return m_rows;}
    int columns() const {return m_columns;}
    int historySize() const {return int(m_history.size());}
    VTermScreenCell cell(int absoluteRow,int column) const;
    QColor color(VTermColor value) const;
    VTermPos cursor() const;
    bool cursorVisible() const {return m_cursorVisible;}
signals:
    void changed();
    void screenChanged();
private:
    bool launch(QString directory,QString executable,const QStringList &arguments,bool shell);
    void frame(unsigned char type,const QByteArray &data);
    static void output(const char *,size_t,void *);
    VTerm *m_term=nullptr;
    VTermScreen *m_screen=nullptr;
    QProcess m_process;
    QString m_helper,m_status,m_directory;
    QString m_title="Shell";
    bool m_preview=false,m_initialized=false,m_cursorVisible=true;
    int m_rows=24,m_columns=80;
    QVector<QVector<VTermScreenCell>> m_history;
    QByteArray m_generated;
    bool m_collecting=false;
    quint64 m_serial=0;
    QString m_errorOutput;
};
