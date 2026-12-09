#include "include/engine/services/ConnectionArbitrator.h"

namespace Engine {
    void ConnectionArbitrator::setQuotaOverrideForSession(bool allow) {
        m_quotaOverride = allow;
    }

    void ConnectionArbitrator::onStoppedOrProfileSwitched() {
        m_quotaOverride = false;
    }

    void ConnectionArbitrator::markManualSelection(const QDateTime &now) {
        m_lastManualSelectUtc = now;
    }

    bool ConnectionArbitrator::inManualGraceWindow(int graceSeconds, const QDateTime &now) const {
        if (!m_lastManualSelectUtc.isValid() || graceSeconds <= 0) {
            return false;
        }
        return m_lastManualSelectUtc.secsTo(now) < graceSeconds;
    }

    void ConnectionArbitrator::quarantineProfile(int profileId, int ttlSeconds, const QDateTime &now) {
        if (ttlSeconds <= 0) return;
        m_quarantineUntilUtc[profileId] = now.addSecs(ttlSeconds);
    }

    bool ConnectionArbitrator::isQuarantined(int profileId, const QDateTime &now) const {
        const auto it = m_quarantineUntilUtc.constFind(profileId);
        if (it == m_quarantineUntilUtc.constEnd()) return false;
        return now < it.value();
    }

    void ConnectionArbitrator::clearQuarantines() {
        m_quarantineUntilUtc.clear();
    }

    bool ConnectionArbitrator::canSwitch(SwitchSource source, bool targetQuotaExhausted) const {
        if (source == SwitchSource::ManualOrScene) {
            return !targetQuotaExhausted || m_quotaOverride;
        }
        return !targetQuotaExhausted;
    }
}
