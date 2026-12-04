#include "WindowsMetricsProvider.h"

#include <QDateTime>

#ifdef Q_OS_WIN
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#  include <iphlpapi.h>
#  include <netioapi.h>
#endif

namespace
{
#ifdef Q_OS_WIN
quint64 fileTimeToUInt64(const FILETIME &fileTime)
{
    ULARGE_INTEGER value;
    value.LowPart = fileTime.dwLowDateTime;
    value.HighPart = fileTime.dwHighDateTime;
    return value.QuadPart;
}
#endif
}

WindowsMetricsProvider::WindowsMetricsProvider() = default;

bool WindowsMetricsProvider::sampleNetwork(double &downloadMBps, double &uploadMBps)
{
    downloadMBps = 0.0;
    uploadMBps = 0.0;

#ifdef Q_OS_WIN
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table)
        return false;

    QHash<quint64, NetworkCounters> hardwareCounters;
    QHash<quint64, NetworkCounters> fallbackCounters;

    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2 &row = table->Table[i];
        if (row.OperStatus != IfOperStatusUp)
            continue;
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.Type == IF_TYPE_TUNNEL)
            continue;
        if (row.InterfaceAndOperStatusFlags.FilterInterface != 0)
            continue;

        const quint64 luid = static_cast<quint64>(row.InterfaceLuid.Value);
        const NetworkCounters counters{
            static_cast<quint64>(row.InOctets),
            static_cast<quint64>(row.OutOctets)
        };
        if (row.InterfaceAndOperStatusFlags.HardwareInterface != 0)
            hardwareCounters.insert(luid, counters);
        else
            fallbackCounters.insert(luid, counters);
    }

    FreeMibTable(table);

    const QHash<quint64, NetworkCounters> &currentCounters =
        !hardwareCounters.isEmpty() ? hardwareCounters : fallbackCounters;

    if (!m_hasNetworkBaseline) {
        m_previousNetworkCounters = currentCounters;
        m_networkTimer.start();
        m_hasNetworkBaseline = true;
        return false;
    }

    const qint64 elapsedMs = m_networkTimer.restart();
    if (elapsedMs <= 0) {
        m_previousNetworkCounters = currentCounters;
        return false;
    }

    quint64 inDelta = 0;
    quint64 outDelta = 0;
    for (auto it = currentCounters.cbegin(); it != currentCounters.cend(); ++it) {
        const auto prevIt = m_previousNetworkCounters.constFind(it.key());
        if (prevIt == m_previousNetworkCounters.cend())
            continue;
        if (it.value().inOctets >= prevIt.value().inOctets)
            inDelta += (it.value().inOctets - prevIt.value().inOctets);
        if (it.value().outOctets >= prevIt.value().outOctets)
            outDelta += (it.value().outOctets - prevIt.value().outOctets);
    }

    m_previousNetworkCounters = currentCounters;

    constexpr double bytesPerMegabyte = 1024.0 * 1024.0;
    const double elapsedSeconds = static_cast<double>(elapsedMs) / 1000.0;
    downloadMBps = (static_cast<double>(inDelta) / elapsedSeconds) / bytesPerMegabyte;
    uploadMBps = (static_cast<double>(outDelta) / elapsedSeconds) / bytesPerMegabyte;
    return true;
#else
    return false;
#endif
}

MetricsSnapshot WindowsMetricsProvider::sample()
{
    MetricsSnapshot snapshot;
    snapshot.timestampMs = QDateTime::currentMSecsSinceEpoch();

#ifdef Q_OS_WIN
    FILETIME idleTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    MEMORYSTATUSEX memoryStatus{};
    memoryStatus.dwLength = sizeof(memoryStatus);

    const bool cpuRead = GetSystemTimes(&idleTime, &kernelTime, &userTime) != 0;
    const bool memoryRead = GlobalMemoryStatusEx(&memoryStatus) != 0;

    bool cpuIntervalRead = false;
    if (cpuRead) {
        const quint64 idle = fileTimeToUInt64(idleTime);
        const quint64 kernel = fileTimeToUInt64(kernelTime);
        const quint64 user = fileTimeToUInt64(userTime);

        if (m_hasCpuBaseline) {
            const quint64 idleDelta = idle - m_previousIdle;
            const quint64 totalDelta = (kernel - m_previousKernel) + (user - m_previousUser);
            if (totalDelta > 0) {
                const double busy = 1.0 - (static_cast<double>(idleDelta) /
                                           static_cast<double>(totalDelta));
                snapshot.cpuUsagePercent = qBound(0.0, busy * 100.0, 100.0);
                cpuIntervalRead = true;
            }
        }

        m_previousIdle = idle;
        m_previousKernel = kernel;
        m_previousUser = user;
        m_hasCpuBaseline = true;
    }

    if (memoryRead && memoryStatus.ullTotalPhys > 0) {
        const auto available = static_cast<double>(memoryStatus.ullAvailPhys);
        const auto total = static_cast<double>(memoryStatus.ullTotalPhys);
        snapshot.memoryUsagePercent = qBound(0.0, (1.0 - available / total) * 100.0, 100.0);
    }

    snapshot.valid = cpuIntervalRead && memoryRead;
    snapshot.networkValid = sampleNetwork(snapshot.downloadSpeedMBps, snapshot.uploadSpeedMBps);
#else
    // The provider remains buildable on non-Windows platforms. A platform-specific
    // implementation can be added later without changing the controller API.
    snapshot.valid = false;
    snapshot.networkValid = false;
#endif

    return snapshot;
}


