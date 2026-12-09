#pragma once

#include <QDateTime>
#include <QSet>
#include <QString>

namespace Engine {
    // Priority: Manual/Scene > Quota Stop/Switch > Health Failover / AutoSelector
    enum class SwitchSource : int {
        AutoSelector = 0,
        HealthFailover = 1,
        QuotaPolicy = 2,
        ManualOrScene = 3,
    };

    enum class QuotaExceedAction : int {
        NotifyOnly = 0,
        SwitchNext = 1,
        Stop = 2,
    };

    struct QuotaPolicy {
        bool enabled = false;
        qint64 limitBytes = 0;
        bool monthly = true;
        int billingResetDay = 1; // 1..31
        bool useLocalTimezone = true;
        QuotaExceedAction exceedAction = QuotaExceedAction::NotifyOnly;
        bool excludeDirectTraffic = true;
    };

    struct HealthPolicy {
        bool enabled = false;
        bool deadFailoverOnly = true;
        int minImprovementMs = 0;
        int quarantineTtlSeconds = 120;
        int manualGraceSeconds = 300;
    };

    class ConnectionArbitrator {
    public:
        static constexpr int DIRECT_STAT_PROFILE_ID = -9999;

        void setQuotaOverrideForSession(bool allow);
        [[nodiscard]] bool quotaOverrideForSession() const { return m_quotaOverride; }
        void onStoppedOrProfileSwitched();

        void markManualSelection(const QDateTime &now = QDateTime::currentDateTimeUtc());
        [[nodiscard]] bool inManualGraceWindow(int graceSeconds, const QDateTime &now = QDateTime::currentDateTimeUtc()) const;

        void quarantineProfile(int profileId, int ttlSeconds, const QDateTime &now = QDateTime::currentDateTimeUtc());
        [[nodiscard]] bool isQuarantined(int profileId, const QDateTime &now = QDateTime::currentDateTimeUtc()) const;
        void clearQuarantines();

        [[nodiscard]] bool canSwitch(SwitchSource source, bool targetQuotaExhausted) const;

    private:
        bool m_quotaOverride = false;
        QDateTime m_lastManualSelectUtc;
        QMap<int, QDateTime> m_quarantineUntilUtc;
    };
}
