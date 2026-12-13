#pragma once
#include <QByteArray>
#include <QString>
#include <functional>
#include <memory>

// Only the refresh grant belongs here. Access tokens and PKCE material remain
// in memory; the ordinary settings file continues to contain a public ID only.
class SpotifyCredentialStore {
public:
    using Done=std::function<void(bool,QByteArray,QString)>;
    virtual ~SpotifyCredentialStore()=default;
    virtual void read(QString key,Done done)=0;
    virtual void write(QString key,QByteArray value,Done done)=0;
    virtual void remove(QString key,Done done)=0;
};

std::shared_ptr<SpotifyCredentialStore> makeSpotifyCredentialStore();
