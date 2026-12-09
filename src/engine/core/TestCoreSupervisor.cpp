#include "include/engine/core/TestCoreSupervisor.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QEventLoop>
#include <QLocalSocket>
#include <QProcessEnvironment>

#include "include/global/Configs.hpp"
#include "include/global/Logger.hpp"
#include "include/global/Utils.hpp"
#include "include/sys/ServiceManager.hpp"

namespace Engine {
    TestCoreSupervisor::ScopedWorkerLease::ScopedWorkerLease(TestCoreSupervisor *sup, std::shared_ptr<API::Client> client)
        : m_sup(sup), m_client(std::move(client)) {}

    TestCoreSupervisor::ScopedWorkerLease::~ScopedWorkerLease() {
        if (!m_sup) return;
        std::lock_guard<std::mutex> lock(m_sup->m_lifecycleMu);
        if (m_sup->m_inFlight > 0) {
            --m_sup->m_inFlight;
        }
        if (m_sup->m_inFlight == 0) {
            m_sup->scheduleIdleKillLocked();
        }
    }

    TestCoreSupervisor::ScopedWorkerLease::ScopedWorkerLease(ScopedWorkerLease &&other) noexcept
        : m_sup(other.m_sup), m_client(std::move(other.m_client)) {
        other.m_sup = nullptr;
    }

    TestCoreSupervisor::ScopedWorkerLease &TestCoreSupervisor::ScopedWorkerLease::operator=(ScopedWorkerLease &&other) noexcept {
        if (this != &other) {
            if (m_sup) {
                std::lock_guard<std::mutex> lock(m_sup->m_lifecycleMu);
                if (m_sup->m_inFlight > 0) --m_sup->m_inFlight;
                if (m_sup->m_inFlight == 0) m_sup->scheduleIdleKillLocked();
            }
            m_sup = other.m_sup;
            m_client = std::move(other.m_client);
            other.m_sup = nullptr;
        }
        return *this;
    }

    TestCoreSupervisor::TestCoreSupervisor(QObject *parent) : QObject(parent) {
        m_idleTimer.setSingleShot(true);
        m_idleTimer.setInterval(60000);
        connect(&m_idleTimer, &QTimer::timeout, this, [this] {
            std::unique_ptr<QProcess> toKill;
            {
                std::lock_guard<std::mutex> lock(m_lifecycleMu);
                if (m_inFlight == 0 && !m_spawning && m_worker) {
                    toKill = std::move(m_worker);
                    m_client.reset();
                }
            }
            if (toKill) {
                toKill->kill();
                toKill->waitForFinished(1000);
            }
        });
    }

    TestCoreSupervisor::~TestCoreSupervisor() {
        killWorkerNow();
    }

    void TestCoreSupervisor::setKillSwitchBlocked(bool blocked) {
        std::unique_ptr<QProcess> toKill;
        {
            std::lock_guard<std::mutex> lock(m_lifecycleMu);
            m_killSwitchBlocked = blocked;
            if (blocked) {
                ++m_killGeneration;
                m_client.reset();
                toKill = std::move(m_worker);
            }
        }
        if (toKill) {
            toKill->kill();
            toKill->waitForFinished(1000);
        }
    }

    bool TestCoreSupervisor::isKillSwitchBlocked() const {
        std::lock_guard<std::mutex> lock(m_lifecycleMu);
        return m_killSwitchBlocked;
    }

    bool TestCoreSupervisor::isWorkerRunning() const {
        std::lock_guard<std::mutex> lock(m_lifecycleMu);
        return m_worker && m_worker->state() == QProcess::Running && m_client && m_client->IsConnected();
    }

    void TestCoreSupervisor::updateEgressHint(const EgressHint &hint) {
        std::lock_guard<std::mutex> lock(m_lifecycleMu);
        m_egressHint = hint;
    }

    TestCoreSupervisor::EgressHint TestCoreSupervisor::egressHint() const {
        std::lock_guard<std::mutex> lock(m_lifecycleMu);
        return m_egressHint;
    }

    void TestCoreSupervisor::refreshEgressFromRunner1Async(API::Client *runner1Client) {
        if (!runner1Client || !runner1Client->IsConnected()) return;
        runOnNewThread([this, runner1Client] {
            bool ok = false;
            const auto resp = runner1Client->GetPhysicalEgress(&ok, 2500);
            if (!ok) return;
            EgressHint hint;
            hint.physicalInterface = QString::fromStdString(resp.interface_name.value());
            hint.autoRedirectMark = resp.auto_redirect_output_mark.value();
            for (const auto &r : resp.resolvers) {
                hint.physicalResolvers << QString::fromStdString(r);
            }
            updateEgressHint(hint);
        });
    }

    void TestCoreSupervisor::scheduleIdleKillLocked() {
        QMetaObject::invokeMethod(&m_idleTimer, [this] { m_idleTimer.start(); }, Qt::QueuedConnection);
    }

    TestCoreSupervisor::ScopedWorkerLease TestCoreSupervisor::acquireLease(const QString &coreExecutable) {
        std::unique_lock<std::mutex> lock(m_lifecycleMu);
        while (m_spawning) {
            m_spawnCv.wait(lock);
        }
        if (m_killSwitchBlocked) {
            return ScopedWorkerLease{};
        }
        if (m_worker && m_worker->state() == QProcess::Running && m_client && m_client->IsConnected()) {
            ++m_inFlight;
            return ScopedWorkerLease(this, m_client);
        }

        m_spawning = true;
        const quint64 genAtStart = m_killGeneration;
        lock.unlock();

        const QString sockName = QString("throne-worker-%1-%2").arg(QCoreApplication::applicationPid()).arg(genAtStart);
        QLocalServer server;
        server.setSocketOptions(QLocalServer::UserAccessOption);
        QLocalServer::removeServer(sockName);
        const bool listening = server.listen(sockName);

        auto proc = std::make_unique<QProcess>();
        std::shared_ptr<API::Client> client;
        bool ipcReady = false;
        if (listening) {
            auto env = Sys::ServiceManager::ChildEnvironment();
            env.remove("THRONE_GUARD");
            env.insert("THRONE_CORE_SOCKET", sockName);
            env.insert("GOTRACEBACK", "crash");
            env.insert("XRAY_LOCATION_ASSET", Configs::GetBasePath());
            proc->setProcessEnvironment(env);
            proc->start(coreExecutable, {QStringLiteral("--test-worker")});
            if (proc->waitForStarted(3000)) {
                const QDeadlineTimer deadline(5000);
                while (!deadline.hasExpired()) {
                    if (server.waitForNewConnection(100)) {
                        if (QLocalSocket *sock = server.nextPendingConnection()) {
                            client = std::make_shared<API::Client>();
                            client->Reconnect(sock);
                            ipcReady = client->IsConnected();
                            break;
                        }
                    }
                    if (proc->state() != QProcess::Running) break;
                }
            }
        }
        server.close();

        lock.lock();
        m_spawning = false;
        if (!ipcReady || m_killSwitchBlocked || m_killGeneration != genAtStart) {
            if (proc->state() == QProcess::Running) {
                proc->kill();
                proc->waitForFinished(1000);
            }
            m_spawnCv.notify_all();
            return ScopedWorkerLease{};
        }

        m_worker = std::move(proc);
        m_client = std::move(client);
        ++m_inFlight;
        m_spawnCv.notify_all();
        return ScopedWorkerLease(this, m_client);
    }

    void TestCoreSupervisor::killWorkerNow() {
        std::unique_ptr<QProcess> toKill;
        {
            std::lock_guard<std::mutex> lock(m_lifecycleMu);
            ++m_killGeneration;
            m_client.reset();
            toKill = std::move(m_worker);
        }
        if (toKill) {
            toKill->kill();
            toKill->waitForFinished(1000);
        }
    }
}
