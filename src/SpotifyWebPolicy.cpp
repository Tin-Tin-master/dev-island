#include "SpotifyWebPolicy.h"
#include <QDir>
#include <QStandardPaths>
QString SpotifyWebPolicy::profileStoragePath()const {
    if(!persistentProfile())return {};
    // The embedded child receives an owned, locked XDG data root from Island.
    // This never points at the user's regular browser or desktop Spotify data.
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath("web-profiles/spotify-web");
}
bool SpotifyWebPolicy::allowedNavigation(const QUrl &url) const {
    if(url==QUrl("about:blank"))return true;
    const auto host=url.host().toLower();
    return url.isValid() && url.scheme()=="https" && url.userInfo().isEmpty() && (url.port()==-1 || url.port()==443)
        && (host=="spotify.com" || host.endsWith(".spotify.com"));
}
QString SpotifyWebPolicy::origin(const QUrl &url) const {
    if(!allowedNavigation(url) || url.scheme()!="https")return "Spotify Web";
    return "https://"+url.host();
}
