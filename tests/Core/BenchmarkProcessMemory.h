#pragma once

#include <QByteArray>
#include <QFile>
#include <QList>
#include <QSet>
#include <QString>

namespace qmltui::bench {

// Linux /proc/self memory and mapped shared-library snapshot for startup probes.
struct ProcessMemory {
    qint64 vmRssKiB = -1;
    qint64 vmHwmKiB = -1;
    int sharedLibCount = -1;
};

inline ProcessMemory sampleProcessMemory() {
    ProcessMemory mem;
    QFile status(QStringLiteral("/proc/self/status"));
    if (status.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> lines = status.readAll().split('\n');
        for (const QByteArray& line : lines) {
            if (line.startsWith("VmRSS:")) {
                const QList<QByteArray> parts = line.simplified().split(' ');
                if (parts.size() >= 2) mem.vmRssKiB = parts[1].toLongLong();
            } else if (line.startsWith("VmHWM:")) {
                const QList<QByteArray> parts = line.simplified().split(' ');
                if (parts.size() >= 2) mem.vmHwmKiB = parts[1].toLongLong();
            }
        }
    }
    QFile maps(QStringLiteral("/proc/self/maps"));
    if (maps.open(QIODevice::ReadOnly)) {
        QSet<QByteArray> libs;
        const QList<QByteArray> lines = maps.readAll().split('\n');
        for (const QByteArray& line : lines) {
            const qsizetype slash = line.indexOf('/');
            if (slash < 0) continue;
            const QByteArray path = line.mid(slash).trimmed();
            if (path.contains(".so")) libs.insert(path);
        }
        mem.sharedLibCount = int(libs.size());
    }
    return mem;
}

} // namespace qmltui::bench
