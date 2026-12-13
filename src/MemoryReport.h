#pragma once
#include <QJsonObject>
#include <QString>

struct MemoryReportOptions {
    QString procRoot=QStringLiteral("/proc");
    qint64 userId=-1;
    qint64 excludedPid=0;
};

// A bounded, read-only Linux snapshot. Raw command lines, environment values,
// profile paths and memory mappings are never included in the returned JSON.
QJsonObject memoryReport(MemoryReportOptions options={});
