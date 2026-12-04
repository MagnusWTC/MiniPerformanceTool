#pragma once

#include "MetricsProvider.h"

#include <QElapsedTimer>
#include <QHash>

class WindowsMetricsProvider final : public MetricsProvider
{
public:
    WindowsMetricsProvider();
    MetricsSnapshot sample() override;

private:
    struct NetworkCounters
    {
        quint64 inOctets = 0;
        quint64 outOctets = 0;
    };

    bool sampleNetwork(double &downloadMBps, double &uploadMBps);

    bool m_hasCpuBaseline = false;
    quint64 m_previousIdle = 0;
    quint64 m_previousKernel = 0;
    quint64 m_previousUser = 0;

    bool m_hasNetworkBaseline = false;
    QHash<quint64, NetworkCounters> m_previousNetworkCounters;
    QElapsedTimer m_networkTimer;
};
