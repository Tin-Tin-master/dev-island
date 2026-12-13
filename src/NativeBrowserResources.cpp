#include "NativeBrowserResources.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr auto preference="dom.ipc.processPrelaunch.enabled";
constexpr qint64 maximumPrefsBytes=1024*1024;
const auto privateFile=QFileDevice::ReadOwner|QFileDevice::WriteOwner;
struct Original {bool value=true;bool inferredDefault=true;};
QByteArray contents(Original original,bool lowMemory){
    return QByteArray("// Dev Island managed Firefox spare-process preference v1\n")
        +"// Original value: "+(original.value?"true":"false")+'\n'
        +"// Original source: "+(original.inferredDefault?"Firefox160-default":"prefs.js")+'\n'
        +"// Only spare processes are affected; site isolation and sandbox stay unchanged.\n"
        +"user_pref(\""+preference+"\", "+(lowMemory?"false":original.value?"true":"false")+");\n";
}
std::optional<Original> managedOriginal(const QByteArray &bytes){
    for(bool inferred:{false,true})for(bool value:{false,true}){
        if(inferred&&!value)continue; // Verified Firefox160 desktop default is true.
        const Original original{value,inferred};
        if(bytes==contents(original,true)||bytes==contents(original,false))return original;
    }
    return {};
}
bool regularOwnedFile(const QString &path){
    struct stat info{};const auto native=QFile::encodeName(path);
    return ::lstat(native.constData(),&info)==0 && S_ISREG(info.st_mode) && info.st_uid==::geteuid();
}
std::optional<QByteArray> read(const QString &path,qint64 maximum){
    if(!regularOwnedFile(path))return {};
    QFile file(path);if(!file.open(QIODevice::ReadOnly)||file.size()>maximum)return {};
    const auto bytes=file.read(maximum+1);if(bytes.size()>maximum||file.error()!=QFileDevice::NoError)return {};
    return bytes;
}
std::optional<Original> originalPreference(const QString &profile){
    const auto path=QDir(profile).filePath("prefs.js");const QFileInfo info(path);
    if(info.isSymLink())return {};
    if(!info.exists())return Original{};
    const auto bytes=read(path,maximumPrefsBytes);if(!bytes)return {};
    static const QRegularExpression entry(QStringLiteral(R"(^\s*user_pref\(\s*"dom\.ipc\.processPrelaunch\.enabled"\s*,\s*(true|false)\s*\)\s*;\s*$)"));
    std::optional<Original> found;
    for(const auto &line:bytes->split('\n')){
        const auto trimmed=line.trimmed();if(trimmed.startsWith("//"))continue;
        if(trimmed.contains("/*")||trimmed.contains("*/"))return {}; // Avoid interpreting preferences inside custom block comments.
        if(!trimmed.contains(preference))continue;
        const auto match=entry.match(QString::fromUtf8(line));
        if(!match.hasMatch()||found)return {}; // Ambiguous/custom syntax is preserved.
        found=Original{match.captured(1)=="true",false};
    }
    // Firefox160's official defaults/preferences/firefox.js enables prelaunch
    // outside fuzzing builds. Record that value instead of assuming that
    // deleting user.js would undo the persisted user preference later.
    return found.value_or(Original{});
}
}

NativeBrowserResourceResult configureOwnedFirefoxResources(const QString &profile,const QString &mode){
    if(mode!="balanced"&&mode!="low-memory")return {false,false,"Unknown Firefox memory mode; preferences were preserved."};
    const QFileInfo directory(profile);
    if(!directory.isAbsolute()||directory.isSymLink()||!directory.isDir())return {false,false,"Firefox profile is unavailable; preferences were preserved."};
    const auto path=QDir(profile).filePath("user.js");const QFileInfo info(path);
    if(info.isSymLink())return {false,false,"Custom Firefox user.js link was preserved."};
    std::optional<Original> original;
    std::optional<QByteArray> current;
    if(info.exists()){
        current=read(path,4096);
        if(!current)return {false,false,"Custom or unreadable Firefox user.js was preserved."};
        original=managedOriginal(*current);
        if(!original)return {false,false,"Custom Firefox user.js was preserved."};
    }else{
        if(mode=="balanced")return {};
        original=originalPreference(profile);
        if(!original)return {false,false,"Existing Firefox prelaunch preference could not be classified; preferences were preserved."};
    }
    const bool low=mode=="low-memory";const auto wanted=contents(*original,low);
    const auto publicOrExecute=QFileDevice::ExeOwner|QFileDevice::ReadGroup|QFileDevice::WriteGroup|QFileDevice::ExeGroup|QFileDevice::ReadOther|QFileDevice::WriteOther|QFileDevice::ExeOther;
    if(current&&*current==wanted&&(info.permissions()&privateFile)==privateFile&&!(info.permissions()&publicOrExecute))return {false,true,{}};
    // An atomic replacement never edits prefs.js or any other preference.
    // Do not enable QSaveFile's in-place fallback.
    QSaveFile file(path);file.setDirectWriteFallback(false);
    if(!file.open(QIODevice::WriteOnly)||!file.setPermissions(privateFile)||file.write(wanted)!=wanted.size())
        return {false,false,"Firefox resource preferences could not be saved; the previous file was preserved."};
    // Preserve an editor's intervening change instead of replacing a file
    // which stopped being the exact managed snapshot we read above.
    const QFileInfo latest(path);const auto latestBytes=latest.exists()?read(path,4096):std::optional<QByteArray>{};
    if(latest.isSymLink()||(current?(!latestBytes||*latestBytes!=*current):latest.exists()))
        return {false,false,"Firefox user.js changed while saving; it was preserved."};
    if(!file.commit())return {false,false,"Firefox resource preferences could not be saved; the previous file was preserved."};
    return {true,true,low?"Low memory: Firefox will not keep spare content processes.":"Balanced: Firefox's original spare-process preference was restored."};
}
