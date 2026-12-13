#include "ServiceWebPolicy.h"
#include <QDir>
#include <QStandardPaths>
#include <QStringList>
namespace {
bool secure(const QUrl &url) {
    return url.isValid() && url.scheme()=="https" && !url.host().isEmpty()
        && url.userInfo().isEmpty() && (url.port()==-1 || url.port()==443);
}
bool domain(const QString &host,const QString &name){return host==name || host.endsWith('.'+name);}
bool googleAccount(const QUrl &url) {
    if(!secure(url))return false;
    const auto host=url.host().toLower();
    // YouTube's account picker and consent flow cross these exact origins.
    // Do not permit arbitrary Google services or lookalike subdomains.
    return host=="accounts.google.com" || host=="consent.google.com"
        || (host=="www.google.com" && url.path().startsWith("/accounts/"));
}
}
bool ServiceWebPolicy::persistentProfile() const {
    // Keep account state in the service's owned profile. Preview and unknown
    // service names must never allocate persistent storage or become paths.
    return !m_preview && QStringList{"youtube","youtube-music","soundcloud","bandcamp",
        "telegram","notion","chatgpt","openrouter","codex-web","claude-code-web"}.contains(m_service);
}
QString ServiceWebPolicy::profileStoragePath() const {
    if(!persistentProfile())return {};
    // Embedded renderers already have an owned per-config/service/role
    // XDG_DATA_HOME. Standalone views use this application's own data tree.
    // No browser profile, cookie database or credential is imported.
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath("web-profiles/"+m_service);
}
bool ServiceWebPolicy::isAccountNavigation(const QUrl &url) const {
    return (m_service=="youtube" || m_service=="youtube-music") && googleAccount(url);
}
QUrl ServiceWebPolicy::home() const {
    if(m_service=="youtube")return QUrl("https://www.youtube.com/");
    if(m_service=="youtube-music")return QUrl("https://music.youtube.com/");
    if(m_service=="soundcloud")return QUrl("https://soundcloud.com/");
    if(m_service=="bandcamp")return QUrl("https://bandcamp.com/");
    if(m_service=="telegram")return QUrl("https://web.telegram.org/a/");
    if(m_service=="notion")return QUrl("https://www.notion.so/login");
    if(m_service=="codex-web")return QUrl("https://chatgpt.com/codex");
    if(m_service=="claude-code-web")return QUrl("https://claude.ai/code");
    if(m_service=="chatgpt")return QUrl("https://chatgpt.com/");
    if(m_service=="openrouter")return QUrl("https://openrouter.ai/chat");
    return {};
}
bool ServiceWebPolicy::allowedNavigation(const QUrl &url) const {
    if(url==QUrl("about:blank"))return true;
    if(!secure(url))return false;
    const auto host=url.host().toLower();
    if(m_service=="youtube" || m_service=="youtube-music")return domain(host,"youtube.com") || host=="youtu.be" || googleAccount(url);
    if(m_service=="soundcloud")return domain(host,"soundcloud.com");
    if(m_service=="bandcamp")return domain(host,"bandcamp.com");
    if(m_service=="telegram")return domain(host,"telegram.org");
    if(m_service=="notion")return domain(host,"notion.so") || domain(host,"notion.com") || domain(host,"notion.site");
    if(m_service=="claude-code-web")return domain(host,"claude.ai") || domain(host,"claude.com") || domain(host,"anthropic.com");
    if(m_service=="chatgpt" || m_service=="codex-web")return domain(host,"chatgpt.com") || domain(host,"openai.com");
    if(m_service=="openrouter")return domain(host,"openrouter.ai");
    return false;
}
QString ServiceWebPolicy::origin(const QUrl &url) const {return secure(url)?"https://"+url.host():title();}
void ServiceWebPolicy::openExternal(const QUrl &url) {
    if(!m_preview && secure(url))emit externalLinkRequested(url);
}
