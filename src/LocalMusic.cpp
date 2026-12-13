#include "LocalMusic.h"
#include <QAudioOutput>
#include <QAudioBufferOutput>
#include <QAudioBuffer>
#include <QCoreApplication>
#include <QMediaPlayer>
#include <QMediaMetaData>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QImage>
#include <QTemporaryFile>
#include <algorithm>
#include <cmath>

LocalMusic::LocalMusic(bool preview,QObject *parent):QObject(parent),m_preview(preview){}
LocalMusic::~LocalMusic(){if(m_player){m_player->disconnect(this);m_player->stop();m_player.reset();}m_audio.reset();}
QString LocalMusic::checkedPath(QString path){
    if(path.size()>4096)return {};const QUrl url(path);if(url.isLocalFile() && url.host().isEmpty())path=url.toLocalFile();
    if(path.startsWith("~/"))path=QDir::homePath()+path.mid(1);
    const QFileInfo info(path);
    if(!QDir::isAbsolutePath(path) || !info.isFile() || !info.isReadable() || !QStringList{"mp3","flac","wav","ogg","opus","m4a","aac","aiff","aif","wma"}.contains(info.suffix().toLower()))return {};
    return info.canonicalFilePath();
}
void LocalMusic::initialize(){
    if(m_player || m_preview)return;
#ifdef ISLAND_MULTIMEDIA_PLUGIN_PATH
    // Plasma is not started through our wrapper. Add only this module's plugin
    // directory, never the WebEngine plugin tree, before initializing audio.
    QCoreApplication::addLibraryPath(QString::fromUtf8(ISLAND_MULTIMEDIA_PLUGIN_PATH));
#endif
    m_audio=std::make_unique<QAudioOutput>();m_audio->setVolume(.7);
    m_player=std::make_unique<QMediaPlayer>();m_player->setAudioOutput(m_audio.get());
    connect(m_player.get(),&QMediaPlayer::positionChanged,this,&LocalMusic::positionChanged);
    connect(m_player.get(),&QMediaPlayer::durationChanged,this,&LocalMusic::changed);
    connect(m_player.get(), &QMediaPlayer::metaDataChanged, this, [this] {
        updateCover();
        emit changed();
    });
    connect(m_player.get(), &QMediaPlayer::playbackRateChanged, this, &LocalMusic::changed);
    connect(m_player.get(),&QMediaPlayer::seekableChanged,this,&LocalMusic::changed);
    connect(m_player.get(),&QMediaPlayer::playbackStateChanged,this,&LocalMusic::changed);
    connect(m_player.get(),&QMediaPlayer::errorOccurred,this,[this]{m_status=m_player->errorString();emit changed();});
    connect(m_player.get(),&QMediaPlayer::mediaStatusChanged,this,[this](QMediaPlayer::MediaStatus state){if(state==QMediaPlayer::EndOfMedia && m_index+1<m_files.size())play(m_index+1);});
}
void LocalMusic::setMeterActive(bool active) {
    if (active == bool(m_meter) || !m_player || m_preview) return;
    if (!active) {
        m_player->setAudioBufferOutput(nullptr);
        m_meter.reset();
        m_meterTimer.invalidate();
        if (m_level != 0) { m_level = 0; emit audioLevelChanged(); }
        return;
    }
    m_meter = std::make_unique<QAudioBufferOutput>();
    // A decoder thread can deliver buffers after the page closed. Queued
    // callbacks belong to the short-lived meter and disappear with it.
    connect(m_meter.get(), &QAudioBufferOutput::audioBufferReceived, m_meter.get(), [this](const QAudioBuffer &buffer) {
        if (!buffer.isValid() || (m_meterTimer.isValid() && m_meterTimer.elapsed() < 75)) return;
        m_meterTimer.start();
        const auto format = buffer.format();
        const auto bytes = buffer.constData<char>();
        const auto stride = std::max<qsizetype>(1, buffer.sampleCount() / 256);
        double peak = 0;
        for (qsizetype i = 0; i < buffer.sampleCount(); i += stride)
            peak = std::max(peak, std::abs(double(format.normalizedSampleValue(bytes + i * format.bytesPerSample()))));
        peak = std::clamp(peak, 0., 1.);
        if (!qFuzzyCompare(peak, m_level)) { m_level = peak; emit audioLevelChanged(); }
    });
    m_player->setAudioBufferOutput(m_meter.get());
}
void LocalMusic::updateCover() {
    const auto metadata = m_player->metaData();
    auto image = metadata.value(QMediaMetaData::CoverArtImage).value<QImage>();
    if (image.isNull()) image = metadata.value(QMediaMetaData::ThumbnailImage).value<QImage>();
    if (image.cacheKey() == m_coverKey) return;
    m_cover.reset();
    m_coverKey = image.cacheKey();
    if (image.isNull()) return;
    if (image.width() > 320 || image.height() > 320)
        image = image.scaled(320, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    auto cover = std::make_unique<QTemporaryFile>(QDir::temp().filePath("dev-island-art-XXXXXX.png"));
    if (cover->open() && image.save(cover.get(), "PNG") && cover->flush()) {
        cover->close();
        m_cover = std::move(cover);
    }
}
bool LocalMusic::add(const QStringList &paths){
    if(paths.isEmpty() || paths.size()>500){m_status="Choose between 1 and 500 audio files.";emit changed();return false;}
    QStringList checked;
    for(const auto &path:paths){const auto p=checkedPath(path);if(p.isEmpty()){m_status="Choose readable local audio files (MP3, FLAC, WAV, Ogg, Opus or M4A).";emit changed();return false;}if(!m_files.contains(p) && !checked.contains(p))checked.append(p);}
    if(m_files.size()+checked.size()>500){m_status="The queue is limited to 500 files.";emit changed();return false;}
    m_files.append(checked);m_status="Added "+QString::number(checked.size())+" audio files";emit changed();return true;
}
bool LocalMusic::play(int index){
    if(index<0 || index>=m_files.size())return false;
    const auto path=checkedPath(m_files[index]);if(path.isEmpty()){m_status="That audio file is no longer available.";emit changed();return false;}
    const bool different=index!=m_index;m_index=index;initialize();m_lyrics.clear();
    const QFileInfo info(path);QFile lyrics(info.dir().filePath(info.completeBaseName()+".lrc"));if(lyrics.open(QIODevice::ReadOnly) && lyrics.size()<=262144)m_lyrics=QString::fromUtf8(lyrics.readAll());
    if(m_player){if(different || m_player->source()!=QUrl::fromLocalFile(path)){m_cover.reset();m_coverKey=0;m_player->setSource(QUrl::fromLocalFile(path));}m_player->play();}
    m_status=m_preview?"Preview · audio playback is disabled":"Local audio";emit changed();emit positionChanged();return true;
}
QVariantList LocalMusic::queue()const{QVariantList result;for(int i=0;i<m_files.size();++i)result.append(QVariantMap{{"index",i},{"title",QFileInfo(m_files[i]).completeBaseName()},{"file",m_files[i]},{"current",i==m_index}});return result;}
QVariantMap LocalMusic::track()const{
    if(!hasTrack())return {};
    const auto meta=m_player?m_player->metaData():QMediaMetaData();auto title=meta.stringValue(QMediaMetaData::Title),artist=meta.stringValue(QMediaMetaData::ContributingArtist);
    if(title.isEmpty())title=QFileInfo(file()).completeBaseName();
    return {{"title",title},{"artist",artist.isEmpty()?QString("Local file"):artist},{"primaryArtist",artist},{"album",meta.stringValue(QMediaMetaData::AlbumTitle)},
        {"trackId",QUrl::fromLocalFile(file()).toString()},{"artUrl",m_cover ? QUrl::fromLocalFile(m_cover->fileName()).toString() : QString()},{"lyrics",m_lyrics},{"playing",m_player && m_player->playbackState()==QMediaPlayer::PlayingState},
        {"duration",m_player?m_player->duration()/1000.:0.},{"position",position()},{"rate",m_player ? m_player->playbackRate() : 1.},{"canSetRate",bool(m_player)},{"minimumRate",0.5},{"maximumRate",2.0},{"canToggle",!m_preview},
        {"canNext",m_index+1<m_files.size()},{"canPrevious",m_index>0},{"canSeek",m_player && m_player->isSeekable()},{"hasVolume",!m_preview},{"volume",m_audio?m_audio->volume():.7}};
}
double LocalMusic::position()const{return m_player?m_player->position()/1000.:0.;}
void LocalMusic::command(const QString &action){if(!hasTrack())return;if(action=="Next")play(m_index+1);else if(action=="Previous")play(m_index-1);else if(action=="PlayPause"){if(m_player && m_player->playbackState()==QMediaPlayer::PlayingState)pause();else play(m_index);}}
void LocalMusic::pause(){if(m_player)m_player->pause();}
void LocalMusic::seek(double seconds){if(m_player && std::isfinite(seconds))m_player->setPosition(qRound64(std::clamp(seconds,0.,m_player->duration()/1000.)*1000));}
void LocalMusic::setVolume(double value){if(m_audio && std::isfinite(value)){m_audio->setVolume(std::clamp(value,0.,1.));emit changed();}}
void LocalMusic::remove(int index){if(index<0 || index>=m_files.size())return;if(index==m_index){pause();if(m_player)m_player->setSource({});m_cover.reset();m_coverKey=0;m_index=-1;}else if(index<m_index)--m_index;m_files.removeAt(index);emit changed();}
void LocalMusic::clear(){pause();if(m_player)m_player->setSource({});m_cover.reset();m_coverKey=0;m_files.clear();m_index=-1;m_lyrics.clear();emit changed();}


void LocalMusic::setPlaybackRate(double rate) {
    if (m_player && hasTrack() && std::isfinite(rate) && rate >= 0.5 && rate <= 2.0)
        m_player->setPlaybackRate(rate);
}
