#include "MemoryReport.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <optional>
#include <unistd.h>

namespace {
QByteArray read(const QString &path,qint64 limit){
    QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};
    const auto bytes=file.read(limit+1);return bytes.size()<=limit?bytes:QByteArray();
}
QByteArray field(const QByteArray &bytes,const QByteArray &key){
    for(const auto &line:bytes.split('\n'))if(line.startsWith(key+':'))return line.mid(key.size()+1).trimmed();
    return {};
}
std::optional<qint64> number(QByteArray text){
    text=text.trimmed().split(' ').first();bool ok=false;const auto value=text.toLongLong(&ok);
    if(!ok||value<0)return {};
    return value;
}
QJsonValue jsonNumber(std::optional<qint64> value){return value?QJsonValue(*value):QJsonValue(QJsonValue::Null);}
bool privateDisplay(const QByteArray &environment){
    static const QRegularExpression owned(QStringLiteral("^(?:di-web-|di-tg-|wayland-di-nt-)[0-9a-f]{16}$"));
    for(const auto &entry:environment.split('\0'))if(entry.startsWith("WAYLAND_DISPLAY=")){
        const auto name=QFileInfo(QString::fromLocal8Bit(entry.mid(16))).fileName();return owned.match(name).hasMatch();
    }
    return false;
}
qint64 declaredOwner(const QByteArray &environment){
    QByteArray owner,service;
    for(const auto &entry:environment.split('\0')){
        if(entry.startsWith("DEV_ISLAND_OWNER_PID="))owner=entry.mid(21);
        else if(entry.startsWith("DEV_ISLAND_SERVICE="))service=entry.mid(19);
    }
    if(service.isEmpty()||service.size()>64)return 0;
    for(const auto c:service)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'))return 0;
    return number(owner).value_or(0);
}
bool diagnostic(const QList<QByteArray> &arguments){
    static const QList<QByteArray> flags={"--memory-report","--version","-v","--help","-h","--print-config","--inspect-panels","--stop-floating","--notion-link","--restore-notion-handler","--enable-panel-mode","--disable-panel-mode","--install-panel-widget","--remove-panel-widget","--ui-preset"};
    for(const auto &argument:arguments)for(const auto &flag:flags)if(argument==flag||argument.startsWith(flag+'='))return true;
    return false;
}
struct Process {
    qint64 pid=0,parent=0;
    QString directory,name;
    QByteArray status;
    QString kind;
    bool selected=false,plasma=false;
    qint64 owner=0;
};
QJsonObject sample(const Process &process){
    const auto rollup=read(process.directory+"/smaps_rollup",128*1024);
    const auto pss=number(field(rollup,"Pss"));
    auto rss=number(field(rollup,"Rss"));if(!rss)rss=number(field(process.status,"VmRSS"));
    return {{"pid",process.pid},{"parentPid",process.parent},{"name",process.name},
            {"kind",process.kind},{"rssKiB",jsonNumber(rss)},{"pssKiB",jsonNumber(pss)},
            {"measurement",pss?"pss-and-rss":rss?"rss-only":"unavailable"}};
}
}

QJsonObject memoryReport(MemoryReportOptions options){
    if(options.userId<0)options.userId=qint64(::geteuid());
    if(options.excludedPid==0)options.excludedPid=QCoreApplication::applicationPid();
    QMap<qint64,Process> processes;
    const QDir proc(options.procRoot);
    for(const auto &entry:proc.entryList(QDir::Dirs|QDir::NoDotAndDotDot)){
        bool ok=false;const auto pid=entry.toLongLong(&ok);if(!ok||pid<=0||pid==options.excludedPid)continue;
        const auto directory=proc.filePath(entry);const auto status=read(directory+"/status",64*1024);if(status.isEmpty())continue;
        const auto ids=field(status,"Uid").simplified().split(' ');if(ids.size()<2)continue;
        const auto uid=number(ids[1]);if(!uid||*uid!=options.userId)continue;
        const auto arguments=read(directory+"/cmdline",512*1024).split('\0');
        const auto target=QFileInfo(directory+"/exe").symLinkTarget();
        auto name=QFileInfo(target.isEmpty()?QString::fromLocal8Bit(arguments.value(0)):target).fileName();
        if(name.isEmpty())name=QString::fromLocal8Bit(field(status,"Name")).left(80);
        Process process{pid,number(field(status,"PPid")).value_or(0),directory,name,status,{},false,false};
        const bool island=name=="dev-island"||name==".dev-island-wrapped"||name=="dev-island-wrapped";
        if(island&&diagnostic(arguments))continue;
        const auto environment=read(directory+"/environ",512*1024);process.owner=declaredOwner(environment);
        if (process.owner && environment.split('\0').contains("DEV_ISLAND_SERVICE=jarvis")) process.kind = "jarvis-worker";
        if(island){process.selected=true;process.kind=arguments.contains("--embedded-web-client")?"web-renderer":arguments.contains("--app-window")?"web-window":"island";}
        else if(privateDisplay(environment)){process.selected=true;process.kind="owned-renderer";}
        if(name=="plasmashell" || name==".plasmashell-wrapped" || name=="plasmashell-wrapped" || field(status,"Name")=="plasmashell"){
            const auto maps=read(directory+"/maps",16*1024*1024);
            process.plasma=maps.contains("libdevislandfullpanel")||maps.contains("libdevislandpanelplugin");
            process.selected=false;process.kind="plasma-host";
        }
        processes.insert(pid,std::move(process));
    }
    for(auto it=processes.begin();it!=processes.end();++it){
        if(it->selected||it->plasma||it->owner<=0)continue;
        const auto owner=processes.constFind(it->owner);
        if(owner!=processes.cend()&&(owner->selected||owner->plasma)){it->selected=true;if(it->kind.isEmpty())it->kind="owned-browser";}
    }
    // Panel terminal helpers are launched by the shared Plasma process, not
    // by a standalone Island root. Do not include arbitrary Plasma children.
    for(auto it=processes.begin();it!=processes.end();++it){
        if(it->selected||it->name!="dev-island-pty")continue;
        const auto parent=processes.constFind(it->parent);
        if(parent!=processes.cend()&&parent->plasma){it->selected=true;it->kind="terminal-helper";}
    }
    bool changed=true;
    while(changed){
        changed=false;
        for(auto it=processes.begin();it!=processes.end();++it){
            if(it->selected||it->plasma||it->pid==options.excludedPid)continue;
            const auto parent=processes.constFind(it->parent);
            if(parent!=processes.cend()&&parent->selected){it->selected=true;it->kind="child";changed=true;}
        }
    }
    QJsonArray selected,hosts; qint64 knownRss=0,knownPss=0;int rssCount=0,pssCount=0;
    for(const auto &process:processes){
        if(!process.selected&&!process.plasma)continue;
        auto object=sample(process);
        if(process.plasma){object.insert("attribution","Whole Plasma process; cannot attribute this amount to Island.");hosts.append(object);continue;}
        if(object["rssKiB"].isDouble()){knownRss+=object["rssKiB"].toInteger();++rssCount;}
        if(object["pssKiB"].isDouble()){knownPss+=object["pssKiB"].toInteger();++pssCount;}
        selected.append(object);
    }
    const int count=selected.size();const bool rssComplete=rssCount==count,pssComplete=pssCount==count;
    return {{"schemaVersion",1},{"sampledAtUtc",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"procAvailable",proc.exists()&&QFileInfo(options.procRoot).isReadable()},
            {"units","KiB"},{"processes",selected},{"plasmaHosts",hosts},
            {"islandProcessTotals",QJsonObject{{"processCount",count},{"rssKiB",rssComplete?QJsonValue(knownRss):QJsonValue(QJsonValue::Null)},
                {"pssKiB",pssComplete?QJsonValue(knownPss):QJsonValue(QJsonValue::Null)},
                {"knownRssKiB",knownRss},{"knownPssKiB",knownPss},{"rssProcessCount",rssCount},{"pssProcessCount",pssCount},
                {"rssComplete",rssComplete},{"pssComplete",pssComplete},
                {"scope","Separate owned processes only; excludes the shared Plasma host."}}},
            {"panelIncrementalPssKiB",QJsonValue(QJsonValue::Null)},
            {"notes",QJsonArray{
                "Prefer PSS for approximate physical RAM: it apportions shared pages. Summed RSS can double-count shared pages.",
                "Totals include discovered Island processes and owned renderer descendants for this user; the reporting process is excluded.",
                "Plasma host totals are separate and include the whole desktop process and its other widgets. Island's panel-only overhead cannot be isolated here.",
                "A zero separate-process total does not mean the panel widget uses no RAM: its memory is shared with Plasma and cannot be separated here.",
                "Missing PSS is reported as null, never guessed. Process snapshots are not atomic; processes can start or exit while sampling.",
                "GPU/VRAM allocations are not included. Actual web pages and videos can use substantially more memory than an idle menu."}}};
}
