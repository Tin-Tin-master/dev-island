#include "SystemMonitor.h"
#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QStorageInfo>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace {
QString bytes(double n){const auto unit=n>=1073741824.?"GiB":n>=1048576.?"MiB":"KiB";const double divisor=n>=1073741824.?1073741824.:n>=1048576.?1048576.:1024.;return QString::number(std::max(0.,n)/divisor,'f',1)+' '+unit;}
}
// Load the driver's optional read-only NVML API only for a visible, awake NVIDIA card.
class NvidiaSensor {
public:
    NvidiaSensor() {
        library.setFileNameAndVersion("nvidia-ml", 1);
        if (!library.load()) {
            library.setFileName("/run/opengl-driver/lib/libnvidia-ml.so.1");
            if (!library.load()) return;
        }
        init = reinterpret_cast<int(*)()>(library.resolve("nvmlInit_v2"));
        shutdown = reinterpret_cast<int(*)()>(library.resolve("nvmlShutdown"));
        deviceForPci = reinterpret_cast<DeviceForPci>(library.resolve("nvmlDeviceGetHandleByPciBusId_v2"));
        utilization = reinterpret_cast<Utilization>(library.resolve("nvmlDeviceGetUtilizationRates"));
    }
    int load(const QByteArray &pci) const {
        void *device = nullptr;
        Rates rates{};
        if (!init || !shutdown || !deviceForPci || !utilization || init() != 0) return -1;
        const bool ok = deviceForPci(pci.constData(), &device) == 0 && utilization(device, &rates) == 0;
        // Release the device between snapshots so the driver can autosuspend.
        shutdown();
        return ok && rates.gpu <= 100 ? int(rates.gpu) : -1;
    }
private:
    struct Rates { unsigned int gpu, memory; };
    using DeviceForPci = int (*)(const char *, void **);
    using Utilization = int (*)(void *, Rates *);
    QLibrary library;
    int (*init)() = nullptr;
    int (*shutdown)() = nullptr;
    DeviceForPci deviceForPci = nullptr;
    Utilization utilization = nullptr;
};

SystemMonitor::~SystemMonitor() = default;
SystemMonitor::SystemMonitor(QObject *parent):QObject(parent){m_clock.start();m_timer.setInterval(1000);connect(&m_timer,&QTimer::timeout,this,&SystemMonitor::refresh);}
void SystemMonitor::setActive(bool value){if(value==active())return;if(value){m_lastMs=-1;refresh();m_timer.start();}else {m_timer.stop();m_nvidia.reset();}emit activeChanged();}
QByteArray SystemMonitor::read(const QString &path)const{QFile f(m_root+path);return f.open(QIODevice::ReadOnly)?f.read(131072):QByteArray();}
void SystemMonitor::metric(QString id,QString name,QString text,double value,bool available){
    if(!std::isfinite(value))value=0;auto &history=m_history[id];history.append(std::max(0.,value));while(history.size()>60)history.removeFirst();
    m_metrics.append(QVariantMap{{"id",id},{"name",name},{"text",available?text:QString("Unavailable")},{"value",value},{"available",available},{"history",history}});
}
void SystemMonitor::setEnabledMetrics(const QStringList &metrics)
{
    if (metrics == m_enabledMetrics) return;
    m_enabledMetrics = metrics;
    if (!metrics.contains("gpu")) m_nvidia.reset();
    m_lastMs = -1;
    if (active()) refresh();
    emit enabledMetricsChanged();
}

void SystemMonitor::sampleAt(qint64 ms){
    const double seconds = m_lastMs >= 0 && ms > m_lastMs ? (ms - m_lastMs) / 1000. : 0;
    m_metrics.clear();
    if (m_enabledMetrics.contains("memory")) sampleMemory();
    if (m_enabledMetrics.contains("storage")) sampleStorage(seconds);
    if (m_enabledMetrics.contains("network")) sampleNetwork(seconds);
    if (m_enabledMetrics.contains("battery")) sampleBattery();
    if (m_enabledMetrics.contains("cpu")) sampleCpu(seconds > 0);
    if (m_enabledMetrics.contains("temperature")) sampleTemperature();
    if (m_enabledMetrics.contains("gpu")) sampleGpu();
    m_lastMs = ms;
    emit changed();
}

void SystemMonitor::sampleMemory() {
    QHash<QByteArray,quint64> memory;
    for(const auto &line:read("/proc/meminfo").split('\n')){const auto p=line.simplified().split(' ');if(p.size()>1)memory[p[0]]=p[1].toULongLong()*1024;}
    const double total=memory.value("MemTotal:"),free=memory.value("MemAvailable:",memory.value("MemFree:"));
    metric("memory","Memory",bytes(std::max(0.,total-free))+" / "+bytes(total),total>0?std::clamp((total-free)/total,0.,1.):0,total>0);
}

void SystemMonitor::sampleStorage(double seconds) {
    quint64 disk=0;bool diskFound=false;
    static const QRegularExpression physical("^(nvme[0-9]+n[0-9]+|sd[a-z]+|vd[a-z]+|mmcblk[0-9]+)$");
    for(const auto &line:read("/proc/diskstats").split('\n')){const auto p=line.simplified().split(' ');if(p.size()>10 && physical.match(QString::fromLatin1(p[2])).hasMatch()){disk+=(p[5].toULongLong()+p[9].toULongLong())*512;diskFound=true;}}
    const double diskRate=seconds>0 && disk>=m_disk?(disk-m_disk)/seconds:0;
    const auto storage=QStorageInfo(m_root.isEmpty()?QDir::homePath():m_root);
    const auto space=storage.isValid() && storage.bytesTotal()>0?bytes(storage.bytesTotal()-storage.bytesAvailable())+" used · ":QString();
    metric("storage","Storage",space+bytes(diskRate)+"/s",diskRate,diskFound);
    m_disk = disk;
}

void SystemMonitor::sampleNetwork(double seconds) {
    quint64 rx=0,tx=0;bool network=false;
    for(const auto &line:read("/proc/net/dev").split('\n')){const auto colon=line.indexOf(':');if(colon<0 || line.left(colon).trimmed()=="lo")continue;const auto p=line.mid(colon+1).simplified().split(' ');if(p.size()>=9){rx+=p[0].toULongLong();tx+=p[8].toULongLong();network=true;}}
    if(!network)for(const auto &name:QDir(m_root+"/sys/class/net").entryList(QDir::Dirs|QDir::NoDotAndDotDot)){
        if(name=="lo")continue;const auto path="/sys/class/net/"+name+"/statistics/";bool okRx=false,okTx=false;
        const auto r=read(path+"rx_bytes").trimmed().toULongLong(&okRx),t=read(path+"tx_bytes").trimmed().toULongLong(&okTx);
        if(okRx && okTx){rx+=r;tx+=t;network=true;}
    }
    const double down=seconds>0 && rx>=m_rx?(rx-m_rx)/seconds:0,up=seconds>0 && tx>=m_tx?(tx-m_tx)/seconds:0;
    metric("network","Network","↓ "+bytes(down)+"/s  ↑ "+bytes(up)+"/s",down+up,network);
    m_rx = rx;
    m_tx = tx;
}

void SystemMonitor::sampleBattery() {
    double battery=0;int batteries=0;bool charging=false;
    for(const auto &name:QDir(m_root+"/sys/class/power_supply").entryList(QDir::Dirs|QDir::NoDotAndDotDot)){
        const auto path="/sys/class/power_supply/"+name+'/';if(read(path+"type").trimmed()!="Battery")continue;
        bool ok=false;const double value=read(path+"capacity").trimmed().toDouble(&ok);if(ok){battery+=std::clamp(value,0.,100.);++batteries;}
        charging=charging || read(path+"status").trimmed()=="Charging";
    }
    metric("battery","Battery",batteries?QString::number(qRound(battery/batteries))+"% · "+(charging?"Charging":"On battery"):QString("No battery"),batteries?battery/batteries/100.:0,true);
}

void SystemMonitor::sampleCpu(bool previous)
{
    // guest / guest_nice are already included in user / nice.
    const auto fields = read("/proc/stat").split('\n').value(0).simplified().split(' ');
    quint64 total = 0, idle = 0;
    bool valid = fields.size() > 4 && fields.first() == "cpu";
    for (int i = 1; valid && i < std::min<qsizetype>(fields.size(), 9); ++i) {
        const auto ticks = fields[i].toULongLong(&valid);
        total += ticks;
        if (i == 4 || i == 5) idle += ticks;
    }
    const bool delta = valid && previous && m_cpuTotal > 0 && total > m_cpuTotal && idle >= m_cpuIdle;
    const double usage = delta ? std::clamp(1.0 - double(idle - m_cpuIdle) / double(total - m_cpuTotal), 0.0, 1.0) : 0.0;
    metric("cpu", "CPU", delta ? QString::number(qRound(usage * 100)) + '%' : tr("Sampling…"), usage, valid);
    m_cpuTotal = valid ? total : 0;
    m_cpuIdle = idle;
}

void SystemMonitor::sampleTemperature()
{
    // Prefer CPU package/core sensors to unrelated ACPI and wireless sensors.
    const QString base = "/sys/class/thermal/";
    double temperature = -1;
    for (const auto &name : QDir(m_root + base).entryList({"thermal_zone*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto prefix = base + name + '/';
        const auto type = read(prefix + "type").trimmed().toLower();
        if (!(type.contains("pkg_temp") || type.contains("cpu") || type == "acpitz")) continue;
        bool ok = false;
        const auto value = read(prefix + "temp").trimmed().toDouble(&ok) / 1000.0;
        if (!ok || value <= 0 || value > 160) continue;
        temperature = value;
        if (type != "acpitz") break;
    }
    metric("temperature", tr("Temperature"), QString::number(qRound(temperature)) + " °C",
           qMax(0.0, temperature / 100.0), temperature >= 0);
}

void SystemMonitor::sampleGpu()
{
    const QString base = "/sys/class/drm/";
    int usage = -1;
    bool asleep = false;
    for (const auto &name : QDir(m_root + base).entryList({"card[0-9]*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (name.contains('-')) continue; // Connector objects also begin with cardN.
        const auto path = base + name + "/device/";
        const auto vendor = read(path + "vendor").trimmed();
        if (vendor != "0x10de" && !QFileInfo::exists(m_root + path + "gpu_busy_percent")) continue;
        if (read(path + "power/runtime_status").trimmed() == "suspended") { asleep = true; continue; }
        bool ok = false;
        const auto percent = read(path + "gpu_busy_percent").trimmed().toInt(&ok);
        if (ok && percent >= 0 && percent <= 100) { usage = percent; break; }
        if (vendor == "0x10de" && m_root.isEmpty()) {
            if (!m_nvidia) m_nvidia = std::make_unique<NvidiaSensor>();
            const auto pci = QFileInfo(m_root + path).canonicalFilePath().section('/', -1).toLatin1();
            usage = m_nvidia->load(pci);
            if (usage >= 0) break;
        }
    }
    if (usage < 0 && asleep) m_nvidia.reset();
    metric("gpu", "GPU", usage >= 0 ? QString::number(usage) + '%' : tr("Asleep"),
           qMax(0, usage) / 100.0, usage >= 0 || asleep);
}
