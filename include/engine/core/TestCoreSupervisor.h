#pragma once

#include <QLocalServer>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <condition_variable>
#include <memory>
#include <mutex>

#include "include/api/RPC.h"

namespace Engine {
    class TestCoreSupervisor : public QObject {
        Q_OBJECT
    public:
        struct EgressHint {
            QString physicalInterface;
            QStringList physicalResolvers;
            quint32 autoRedirectMark = 0;
        };

        class ScopedWorkerLease {
        public:
            ScopedWorkerLease(TestCoreSupervisor *sup = nullptr, std::shared_ptr<API::Client> client = nullptr);
            ~ScopedWorkerLease();
            ScopedWorkerLease(const ScopedWorkerLease &) = delete;
            ScopedWorkerLease &operator=(const ScopedWorkerLease &) = delete;
            ScopedWorkerLease(ScopedWorkerLease &&other) noexcept;
            ScopedWorkerLease &operator=(ScopedWorkerLease &&other) noexcept;
            [[nodiscard]] bool isValid() const { return m_sup != nullptr && m_client != nullptr && m_client->IsConnected(); }
            [[nodiscard]] API::Client *client() const { return m_client.get(); }

        private:
            TestCoreSupervisor *m_sup = nullptr;
            std::shared_ptr<API::Client> m_client;
        };

        explicit TestCoreSupervisor(QObject *parent = nullptr);
        ~TestCoreSupervisor() override;

        void setKillSwitchBlocked(bool blocked);
        [[nodiscard]] bool isKillSwitchBlocked() const;
        [[nodiscard]] bool isWorkerRunning() const;

        void updateEgressHint(const EgressHint &hint);
        [[nodiscard]] EgressHint egressHint() const;
        void refreshEgressFromRunner1Async(API::Client *runner1Client);

        // Acquires a lease on Runner #2, spawning `--test-worker` on demand if needed.
        // Returns an invalid lease if blocked by Kill Switch or spawn fails.
        ScopedWorkerLease acquireLease(const QString &coreExecutable);
        void killWorkerNow();

    private:
        void scheduleIdleKillLocked();

        mutable std::mutex m_lifecycleMu;
        std::condition_variable m_spawnCv;
        bool m_killSwitchBlocked = false;
        bool m_spawning = false;
        quint64 m_killGeneration = 0;
        int m_inFlight = 0;
        std::unique_ptr<QProcess> m_worker;
        std::shared_ptr<API::Client> m_client;
        QTimer m_idleTimer;
        EgressHint m_egressHint;
    };
}
