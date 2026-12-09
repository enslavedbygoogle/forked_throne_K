#include "include/engine/services/QuotaService.h"

#include <QDate>
#include <QTimeZone>
#include <algorithm>

#include "include/database/DatabaseManager.h"
#include "include/database/TrafficStatsRepo.h"
#include "include/global/Configs.hpp"
#include "include/stats/traffic/TrafficStatsManager.hpp"

namespace Engine::QuotaService {
    std::pair<long long, long long> ComputeCycleBoundsUtc(bool monthly, int billingResetDay, bool useLocalTimezone,
                                                          const QDateTime &nowUtc) {
        const QTimeZone tz = useLocalTimezone ? QTimeZone::systemTimeZone() : QTimeZone::utc();
        const QDateTime localNow = nowUtc.toTimeZone(tz);
        const QDate today = localNow.date();

        if (!monthly) {
            const QDateTime start(today, QTime(0, 0), tz);
            const QDateTime end(today.addDays(1), QTime(0, 0), tz);
            return {start.toSecsSinceEpoch(), end.toSecsSinceEpoch()};
        }

        const int clampedDay = std::clamp(billingResetDay, 1, 31);
        auto makeClampedDate = [clampedDay](int year, int month) -> QDate {
            const int daysInMonth = QDate(year, month, 1).daysInMonth();
            return QDate(year, month, std::min(clampedDay, daysInMonth));
        };

        QDate startDay = makeClampedDate(today.year(), today.month());
        if (today < startDay) {
            const QDate prevMonth = today.addMonths(-1);
            startDay = makeClampedDate(prevMonth.year(), prevMonth.month());
        }
        const QDate nextMonthBase = startDay.addMonths(1);
        const QDate endDay = makeClampedDate(nextMonthBase.year(), nextMonthBase.month());

        const QDateTime startDt(startDay, QTime(0, 0), tz);
        const QDateTime endDt(endDay, QTime(0, 0), tz);
        return {startDt.toSecsSinceEpoch(), endDt.toSecsSinceEpoch()};
    }

    QuotaEvaluation EvaluateProfile(int profileId, const QuotaPolicy &policy, const QDateTime &nowUtc) {
        QuotaEvaluation eval;
        eval.limitBytes = policy.limitBytes;
        const auto [startUtc, endUtc] = ComputeCycleBoundsUtc(policy.monthly, policy.billingResetDay, policy.useLocalTimezone, nowUtc);
        eval.cycleStartUtc = startUtc;
        eval.cycleEndUtc = endUtc;

        if (profileId < 0 || profileId == Stats::DIRECT_STAT_PROFILE_ID) {
            return eval;
        }

        qint64 dbTotal = 0;
        if (Configs::dataManager && Configs::dataManager->trafficStatsRepo) {
            const auto rows = Configs::dataManager->trafficStatsRepo->QueryConfigUsage(startUtc, endUtc);
            for (const auto &row : rows) {
                if (row.profile_id == Stats::DIRECT_STAT_PROFILE_ID && policy.excludeDirectTraffic) continue;
                if (row.profile_id == profileId) {
                    dbTotal += row.up + row.down;
                }
            }
        }
        const qint64 unflushed = Stats::trafficStatsManager ? Stats::trafficStatsManager->SnapshotConfigUnflushedBytes(profileId) : 0;
        eval.usedBytes = dbTotal + unflushed;
        if (eval.limitBytes > 0) {
            eval.percentUsed = (static_cast<double>(eval.usedBytes) / static_cast<double>(eval.limitBytes)) * 100.0;
            eval.exhausted = eval.usedBytes >= eval.limitBytes;
        }
        return eval;
    }
}
