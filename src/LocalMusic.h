#pragma once
#include <QObject>
#include <QElapsedTimer>
#include <QVariantList>
#include <QUrl>
#include <memory>
class QMediaPlayer;
class QAudioOutput;
class QAudioBufferOutput;
class QTemporaryFile;

class LocalMusic final:public QObject {
    Q_OBJECT
public:
    explicit LocalMusic(bool preview=false,QObject *parent=nullptr);
    ~LocalMusic()override;
    static QString checkedPath(QString path);
    bool add(const QStringList &paths);
    bool play(int index);
    void command(const QString &action);
    void seek(double seconds);
    void setVolume(double value);
    void setPlaybackRate(double rate);
    void pause();
    void setMeterActive(bool active);
    double audioLevel() const { return m_level; }
    void remove(int index);
    void clear();
    QVariantList queue()const;
    QVariantMap track()const;
    double position()const;
    bool hasTrack()const{return m_index>=0 && m_index<m_files.size();}
    QString file()const{return hasTrack()?m_files[m_index]:QString();}
    QString status()const{return m_status;}
signals:
    void changed();
    void audioLevelChanged();
    void positionChanged();
private:
    void initialize();
    void updateCover();
    std::unique_ptr<QTemporaryFile> m_cover;
    qint64 m_coverKey = 0;
    QStringList m_files;
    int m_index=-1;
    bool m_preview=false;
    QString m_status="Choose audio files or drop them into Music.",m_lyrics;
    double m_level = 0;
    QElapsedTimer m_meterTimer;
    std::unique_ptr<QAudioBufferOutput> m_meter;
    std::unique_ptr<QMediaPlayer> m_player;
    std::unique_ptr<QAudioOutput> m_audio;
};
