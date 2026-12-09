#pragma once

#include <QDateTime>
#include <utility>

#include "include/engine/services/ConnectionArbitrator.h"

namespace Engine::QuotaService {
    struct QuotaEvaluation {
        qint64 usedBytes = 0;
        qint64 limitBytes = 0;
        double percentUsed = 0.0;
        bool exhausted = false;
        long long cycleStartUtc = 0;
        long long cycleEndUtc = 0;
    };

    // Computes [cycleStartUtc, cycleEndUtc) with month-end clamping (e.g. day 31 -> Feb 28/29).
    std::pair<long long, long long> ComputeCycleBoundsUtc(bool monthly, int billingResetDay, bool useLocalTimezone,
                                                          const QDateTime &nowUtc = QDateTime::currentDateTimeUtc());

    // Sums TrafficStatsRepo buckets + unflushed delta (strictly excluding DIRECT_STAT_PROFILE_ID = -101).
    QuotaEvaluation EvaluateProfile(int profileId, const QuotaPolicy &policy,
                                    const QDateTime &nowUtc = QDateTime::currentDateTimeUtc());
}
