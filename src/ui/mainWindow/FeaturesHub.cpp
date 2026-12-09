#include "include/ui/mainWindow/FeaturesHub.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "3rdparty/WinCommander.hpp"
#include "include/api/RPC.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/SnapshotManager.h"
#include "include/database/entities/RouteProfile.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/core/TestCoreSupervisor.h"
#include "include/engine/services/ConnectionArbitrator.h"
#include "include/engine/services/QuotaService.h"
#include "include/engine/services/RouteService.h"
#include "include/engine/services/SceneService.h"
#include "include/engine/services/SettingsService.h"
#include "include/global/Configs.hpp"
#include "include/global/Validation.hpp"
#include "include/sys/AutoRun.hpp"
#include "include/sys/windows/guihelper.h"
#include "include/ui/LaymanTooltips.hpp"
#include "include/ui/utils/ThemedIcon.hpp"
#include "include/ui/mainwindow.h"

namespace Ui::FeaturesHub {
    namespace {
        QString normalizeProcessRegexForPath(const QString &exePath) {
            const QString norm = QDir::fromNativeSeparators(exePath);
            // Versioned WindowsApps / MSIX / Snap / macOS .app folders use basename or folder wildcard.
            if (norm.contains("WindowsApps/", Qt::CaseInsensitive) || norm.contains("/App/", Qt::CaseInsensitive)) {
                return QString();
            }
            const int slash = norm.lastIndexOf('/');
            if (slash > 0) {
                QString dir = norm.left(slash + 1);
                return QRegularExpression::escape(dir) + QStringLiteral(".*");
            }
            return QString();
        }
    } // namespace

    void OpenAppSplitTunnelDialog(QWidget *parent, const QString &prefillProcess, int forceMode) {
        const int routeId = Configs::dataManager->settingsRepo->current_route_id;
        auto stored = Configs::dataManager->routesRepo->GetRouteProfile(routeId);
        if (!stored) {
            QMessageBox::warning(parent, QObject::tr("Per-App Split Tunneling"),
                                 QObject::tr("No active routing profile found."));
            return;
        }
        auto route = std::make_shared<Configs::RouteProfile>(*stored);
        if (forceMode >= 0 && forceMode <= 2) {
            route->appSplitMode = static_cast<Configs::RouteProfile::AppSplitMode>(forceMode);
        }
        if (!prefillProcess.trimmed().isEmpty() && !route->appProcessNames.contains(prefillProcess.trimmed(), Qt::CaseInsensitive)) {
            route->appProcessNames.append(prefillProcess.trimmed());
        }

        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Per-App Split Tunneling — %1").arg(route->name));
        dlg.resize(540, 560);
        auto *lay = new QVBoxLayout(&dlg);

        if (!Configs::dataManager->settingsRepo->spmode_vpn) {
            auto *warnBanner = new QLabel(
                QObject::tr("Tun Mode is OFF. System Proxy only routes proxy-aware apps; non-proxy-aware apps ignore System Proxy completely."),
                &dlg);
            warnBanner->setWordWrap(true);
            warnBanner->setStyleSheet(QStringLiteral("color: #d97706; font-weight: bold;"));
            lay->addWidget(warnBanner);
        }

        auto *modeCombo = new QComboBox(&dlg);
        modeCombo->addItem(QObject::tr("Disabled (All Apps Use Normal Rules)"));
        modeCombo->addItem(QObject::tr("Whitelist Only (Tunnel Only Selected Apps)"));
        modeCombo->addItem(QObject::tr("Blacklist / Except (Bypass Selected Apps)"));
        modeCombo->setCurrentIndex(static_cast<int>(route->appSplitMode));
        lay->addWidget(new QLabel(QObject::tr("Split Tunnel Mode:"), &dlg));
        lay->addWidget(modeCombo);

        auto *dnsCombo = new QComboBox(&dlg);
        dnsCombo->addItem(QObject::tr("Strict No-Leak (FakeIP + Direct Resolver)"));
        dnsCombo->addItem(QObject::tr("Compatibility (Real-IP DNS — leaks whitelisted DNS to ISP)"));
        dnsCombo->setCurrentIndex(static_cast<int>(route->whitelistDnsPolicy));
        auto *dnsHint = new QLabel(&dlg);
        dnsHint->setWordWrap(true);
        auto updateDnsHint = [dnsCombo, dnsHint] {
            if (dnsCombo->currentIndex() == 0) {
                dnsHint->setText(QObject::tr("Strict FakeIP prevents Windows dnscache DNS leaks for whitelisted apps. Note: non-VPN apps using LAN discovery, VoIP/STUN, ping, or IP-pinned games may prefer Compatibility mode."));
            } else {
                dnsHint->setText(QObject::tr("Compatibility mode uses physical network DNS directly. Non-VPN apps work cleanly, but OS DNS lookups from whitelisted apps leak to local/ISP DNS unless using in-app DoH."));
            }
        };
        updateDnsHint();
        QObject::connect(dnsCombo, &QComboBox::currentIndexChanged, &dlg, updateDnsHint);
        lay->addWidget(new QLabel(QObject::tr("Whitelist DNS Policy:"), &dlg));
        lay->addWidget(dnsCombo);
        lay->addWidget(dnsHint);

        auto *lanCheck = new QCheckBox(QObject::tr("Bypass LAN & Private IPs (excludes FakeIP 198.18.0.0/15, uses fd00::/8)"), &dlg);
        lanCheck->setChecked(route->appIncludeLanBypass);
        lay->addWidget(lanCheck);

        lay->addWidget(new QLabel(QObject::tr("Process Names (e.g. firefox.exe, curl.exe):"), &dlg));
        auto *procEdit = new QPlainTextEdit(route->appProcessNames.join('\n'), &dlg);
        procEdit->setPlaceholderText(QStringLiteral("firefox.exe\nchrome.exe"));
        lay->addWidget(procEdit);

        auto *pickRow = new QHBoxLayout();
        auto *btnPickRunning = new QPushButton(QObject::tr("+ Pick Running App"), &dlg);
        auto *btnBrowseExe = new QPushButton(QObject::tr("+ Browse Executable"), &dlg);
        pickRow->addWidget(btnPickRunning);
        pickRow->addWidget(btnBrowseExe);
        pickRow->addStretch();
        lay->addLayout(pickRow);

        lay->addWidget(new QLabel(QObject::tr("Folder Path Regexes (optional, one per line):"), &dlg));
        auto *regexEdit = new QPlainTextEdit(route->appFolderRegexes.join('\n'), &dlg);
        lay->addWidget(regexEdit);

        QObject::connect(btnPickRunning, &QPushButton::clicked, &dlg, [&] {
            bool ok = false;
            if (!API::defaultClient || !API::defaultClient->IsConnected()) {
                QMessageBox::warning(&dlg, QObject::tr("Pick Running App"), QObject::tr("Core is not connected."));
                return;
            }
            const auto resp = API::defaultClient->ListProcesses(&ok);
            if (!ok || resp.processes.empty()) {
                QMessageBox::warning(&dlg, QObject::tr("Pick Running App"), QObject::tr("Could not list running processes."));
                return;
            }
            QStringList items;
            QSet<QString> seen;
            for (const auto &p : resp.processes) {
                const QString nm = QString::fromStdString(p.name.value()).trimmed();
                if (!nm.isEmpty() && !seen.contains(nm.toLower())) {
                    seen.insert(nm.toLower());
                    items << nm;
                }
            }
            items.sort(Qt::CaseInsensitive);
            bool chosenOk = false;
            const QString chosen = QInputDialog::getItem(&dlg, QObject::tr("Pick Running App"), QObject::tr("Process:"), items, 0, false, &chosenOk);
            if (chosenOk && !chosen.isEmpty()) {
                auto list = procEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
                if (!list.contains(chosen, Qt::CaseInsensitive)) list << chosen;
                procEdit->setPlainText(list.join('\n'));
            }
        });

        QObject::connect(btnBrowseExe, &QPushButton::clicked, &dlg, [&] {
            const QString path = QFileDialog::getOpenFileName(&dlg, QObject::tr("Select Application Executable"), {}, QObject::tr("Executables (*.exe);;All Files (*)"));
            if (path.isEmpty()) return;
            const QFileInfo fi(path);
            const QString pattern = normalizeProcessRegexForPath(path);
            if (pattern.isEmpty()) {
                auto list = procEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
                if (!list.contains(fi.fileName(), Qt::CaseInsensitive)) list << fi.fileName();
                procEdit->setPlainText(list.join('\n'));
            } else {
                auto rList = regexEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
                if (!rList.contains(pattern)) rList << pattern;
                regexEdit->setPlainText(rList.join('\n'));
                auto pList = procEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
                if (!pList.contains(fi.fileName(), Qt::CaseInsensitive)) pList << fi.fileName();
                procEdit->setPlainText(pList.join('\n'));
            }
        });

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
            route->appSplitMode = static_cast<Configs::RouteProfile::AppSplitMode>(modeCombo->currentIndex());
            route->whitelistDnsPolicy = static_cast<Configs::RouteProfile::WhitelistDnsPolicy>(dnsCombo->currentIndex());
            route->appIncludeLanBypass = lanCheck->isChecked();
            route->appProcessNames = procEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
            route->appFolderRegexes = regexEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
            if (const auto err = Engine::RouteService::Save(route)) {
                QMessageBox::warning(&dlg, QObject::tr("Save Failed"), err->message);
                return;
            }
            dlg.accept();
        });
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        lay->addWidget(buttons);
        dlg.exec();
    }

    void OpenOutOfTunnelTestDialog(QWidget *parent) {
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Out-of-Tunnel Testing (Runner #2)"));
        dlg.resize(500, 360);
        auto *lay = new QVBoxLayout(&dlg);

        auto *sup = Engine::host() ? Engine::host()->testWorker() : nullptr;
        const auto hint = sup ? sup->egressHint() : Engine::TestCoreSupervisor::EgressHint{};
        const QString statusStr = !sup ? QObject::tr("Unavailable")
            : sup->isKillSwitchBlocked() ? QObject::tr("Blocked by Kill Switch")
            : sup->isWorkerRunning() ? QObject::tr("Active (Runner #2 --test-worker running)")
            : QObject::tr("Idle (spawns on demand, 0 MiB idle RAM, auto-exits after 60s)");

        auto *lblStatus = new QLabel(QObject::tr("Worker Status: %1").arg(statusStr), &dlg);
        lblStatus->setWordWrap(true);
        lay->addWidget(lblStatus);

        auto *lblEgress = new QLabel(
            QObject::tr("Cached Physical Egress: %1\nPhysical DNS: %2")
                .arg(hint.physicalInterface.isEmpty() ? QObject::tr("(auto-detect non-TUN)") : hint.physicalInterface,
                     hint.physicalResolvers.isEmpty() ? QObject::tr("(IPv4/IPv6 literal fallback)") : hint.physicalResolvers.join(", ")),
            &dlg);
        lblEgress->setWordWrap(true);
        lay->addWidget(lblEgress);

        auto *ksCheck = new QCheckBox(QObject::tr("Allow out-of-tunnel Runner #2 tests even while Kill Switch is ON"), &dlg);
        ksCheck->setChecked(Configs::dataManager->settingsRepo->allow_out_of_tunnel_test_with_kill_switch);
        lay->addWidget(ksCheck);

        lay->addWidget(new QLabel(QObject::tr("Fallback Out-of-Tunnel Direct DNS (IP-literal required):"), &dlg));
        auto *dnsEdit = new QLineEdit(Configs::dataManager->settingsRepo->test_direct_dns, &dlg);
        lay->addWidget(dnsEdit);

        auto *btnRow = new QHBoxLayout();
        auto *btnRunTest = new QPushButton(QObject::tr("Test Current Group Outside Tunnel"), &dlg);
        auto *btnKillWorker = new QPushButton(QObject::tr("Stop Runner #2 Now"), &dlg);
        btnRow->addWidget(btnRunTest);
        btnRow->addWidget(btnKillWorker);
        lay->addLayout(btnRow);

        QObject::connect(btnKillWorker, &QPushButton::clicked, &dlg, [sup, lblStatus] {
            if (sup) sup->killWorkerNow();
            lblStatus->setText(QObject::tr("Worker Status: Idle (stopped cleanly)"));
        });

        QObject::connect(btnRunTest, &QPushButton::clicked, &dlg, [&] {
            if (!Engine::host()) return;
            const auto grp = Configs::dataManager->groupsRepo->CurrentGroup();
            if (!grp || grp->Profiles().isEmpty()) {
                QMessageBox::information(&dlg, QObject::tr("Out-of-Tunnel Test"), QObject::tr("Current group has no profiles."));
                return;
            }
            Engine::host()->runTests(Engine::TestKind::Latency, grp->Profiles(), {});
            dlg.accept();
        });

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
            const Configs::SettingsValues snapshot = *Configs::dataManager->settingsRepo;
            Configs::SettingsValues proposed = snapshot;
            proposed.allow_out_of_tunnel_test_with_kill_switch = ksCheck->isChecked();
            proposed.test_direct_dns = dnsEdit->text().trimmed();
            if (const auto err = Engine::SettingsService::ApplyEdit(snapshot, proposed, {.interactive = true})) {
                QMessageBox::warning(&dlg, QObject::tr("Settings Error"), QObject::tr("Failed to save settings."));
                return;
            }
            dlg.accept();
        });
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        lay->addWidget(buttons);
        dlg.exec();
    }

    void OpenRouteLookupDialog(QWidget *parent, const QString &initialHost, const QString &initialIp, const QString &initialProcess) {
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Route Lookup & 1-Click Override"));
        dlg.resize(520, 400);
        auto *lay = new QVBoxLayout(&dlg);

        auto *form = new QFormLayout();
        auto *hostEdit = new QLineEdit(initialHost, &dlg);
        hostEdit->setPlaceholderText(QStringLiteral("example.com"));
        auto *ipEdit = new QLineEdit(initialIp, &dlg);
        ipEdit->setPlaceholderText(QStringLiteral("1.1.1.1"));
        auto *procEdit = new QLineEdit(initialProcess, &dlg);
        procEdit->setPlaceholderText(QStringLiteral("firefox.exe"));
        auto *scopeCombo = new QComboBox(&dlg);
        scopeCombo->addItem(QObject::tr("Domain Suffix (domain:)"));
        scopeCombo->addItem(QObject::tr("Exact Domain (full:)"));
        scopeCombo->addItem(QObject::tr("IP / CIDR (ip:)"));
        scopeCombo->addItem(QObject::tr("Process Name (processName:)"));
        form->addRow(QObject::tr("Domain / Host:"), hostEdit);
        form->addRow(QObject::tr("Destination IP:"), ipEdit);
        form->addRow(QObject::tr("Process Name:"), procEdit);
        form->addRow(QObject::tr("1-Click Override Scope:"), scopeCombo);
        lay->addLayout(form);

        auto *btnLookup = new QPushButton(QObject::tr("Explain Routing"), &dlg);
        auto *resultLabel = new QLabel(QObject::tr("Enter a domain, IP, or process and click Explain Routing or an override button."), &dlg);
        resultLabel->setWordWrap(true);
        lay->addWidget(btnLookup);
        lay->addWidget(resultLabel);

        auto *closeConnCheck = new QCheckBox(QObject::tr("Close matching connections after reconnect"), &dlg);
        closeConnCheck->setChecked(true);
        lay->addWidget(closeConnCheck);

        auto *overrideRow = new QHBoxLayout();
        auto *btnProxy = new QPushButton(QObject::tr("1-Click: Proxy"), &dlg);
        auto *btnDirect = new QPushButton(QObject::tr("1-Click: Direct / Bypass"), &dlg);
        auto *btnBlock = new QPushButton(QObject::tr("1-Click: Block"), &dlg);
        auto *btnReconnect = new QPushButton(QObject::tr("Reconnect Now"), &dlg);
        overrideRow->addWidget(btnProxy);
        overrideRow->addWidget(btnDirect);
        overrideRow->addWidget(btnBlock);
        overrideRow->addWidget(btnReconnect);
        lay->addLayout(overrideRow);

        auto formatRuleValue = [&]() -> QString {
            const int scope = scopeCombo->currentIndex();
            if (scope == 0) {
                const QString d = hostEdit->text().trimmed();
                return d.isEmpty() ? QString() : QStringLiteral("domain:") + d;
            }
            if (scope == 1) {
                const QString d = hostEdit->text().trimmed();
                return d.isEmpty() ? QString() : QStringLiteral("full:") + d;
            }
            if (scope == 2) {
                const QString ip = ipEdit->text().trimmed();
                return ip.isEmpty() ? QString() : QStringLiteral("ip:") + ip;
            }
            const QString p = procEdit->text().trimmed();
            return p.isEmpty() ? QString() : QStringLiteral("processName:") + p;
        };

        auto runLookup = [&] {
            if (!API::defaultClient || !API::defaultClient->IsConnected()) {
                resultLabel->setText(QObject::tr("Core is disconnected; cannot query live route matcher."));
                return;
            }
            libcore::TestRouteRequest req;
            req.domain = hostEdit->text().trimmed().toStdString();
            req.ip = ipEdit->text().trimmed().toStdString();
            req.process = procEdit->text().trimmed().toStdString();
            bool ok = false;
            QString coreErr;
            const auto resp = API::defaultClient->TestRoute(&ok, req, &coreErr);
            if (!ok || !resp.error.value().empty()) {
                resultLabel->setText(QObject::tr("Route lookup error: %1").arg(coreErr.isEmpty() ? QString::fromStdString(resp.error.value()) : coreErr));
                return;
            }
            QString matchedStep = QObject::tr("(final default)");
            if (!resp.steps.empty()) {
                const auto &lastStep = resp.steps.back();
                matchedStep = QString::fromStdString(lastStep.rule.value());
                if (matchedStep.isEmpty()) matchedStep = QString::fromStdString(lastStep.action_detail.value());
            }
            resultLabel->setText(QObject::tr("Matched Outbound: %1 (%2)\nRule: %3")
                .arg(QString::fromStdString(resp.outbound.value()),
                     QString::fromStdString(resp.action.value()),
                     matchedStep));
        };
        QObject::connect(btnLookup, &QPushButton::clicked, &dlg, runLookup);

        auto applyOverride = [&](Configs::simpleAction act, const QString &label) {
            const QString rule = formatRuleValue();
            if (rule.isEmpty()) {
                QMessageBox::warning(&dlg, QObject::tr("1-Click Override"), QObject::tr("Fill the matching Domain, IP, or Process field for the chosen scope."));
                return;
            }
            Engine::RouteService::QuickRuleMutation mut;
            mut.routeId = Configs::dataManager->settingsRepo->current_route_id;
            mut.action = Engine::RouteService::QuickRuleAction::Set;
            mut.target = Configs::SimpleTarget{act};
            mut.rawRule = rule;
            Engine::RouteService::QuickRuleResult res;
            if (const auto err = Engine::RouteService::ApplyQuickRuleMutation(mut, &res)) {
                QMessageBox::warning(&dlg, QObject::tr("Override Failed"), err->message);
                return;
            }
            const bool running = Engine::host() && Engine::host()->connectionState() == Engine::ConnectionState::Running;
            resultLabel->setText(running
                ? QObject::tr("Saved \"%1 -> %2\" (%3).\nPreview: offline simulation pending — click Reconnect Now to apply live.")
                      .arg(rule, label, res.routeName)
                : QObject::tr("Saved \"%1 -> %2\" in %3.").arg(rule, label, res.routeName));
        };
        QObject::connect(btnProxy, &QPushButton::clicked, &dlg, [&] { applyOverride(Configs::proxy, QObject::tr("Proxy")); });
        QObject::connect(btnDirect, &QPushButton::clicked, &dlg, [&] { applyOverride(Configs::bypass, QObject::tr("Direct")); });
        QObject::connect(btnBlock, &QPushButton::clicked, &dlg, [&] { applyOverride(Configs::block, QObject::tr("Block")); });

        QObject::connect(btnReconnect, &QPushButton::clicked, &dlg, [&, parent] {
            if (!Engine::host()) return;
            const auto running = Engine::host()->runningSnapshot();
            if (!running) {
                QMessageBox::information(&dlg, QObject::tr("Reconnect"), QObject::tr("No profile is currently running."));
                return;
            }
            const int pid = running->id;
            const bool shouldClose = closeConnCheck->isChecked();
            const QString hostFilter = hostEdit->text().trimmed();
            Engine::host()->stop({false, false, false, true});
            QTimer::singleShot(350, parent, [pid, shouldClose, hostFilter, parent] {
                if (!Engine::host()) return;
                Engine::host()->start({pid, true, Engine::host()->nextStartSerial()});
                if (shouldClose && !hostFilter.isEmpty() && API::defaultClient) {
                    QTimer::singleShot(1200, parent, [hostFilter] {
                        if (!API::defaultClient || !API::defaultClient->IsConnected()) return;
                        const auto conns = API::defaultClient->QueryConnections(0);
                        QStringList ids;
                        for (const auto &c : conns.active) {
                            const QString d = QString::fromStdString(c.domain.value());
                            const QString dst = QString::fromStdString(c.dest.value());
                            if (d.contains(hostFilter, Qt::CaseInsensitive) || dst.contains(hostFilter, Qt::CaseInsensitive)) {
                                ids << QString::fromStdString(c.id.value());
                            }
                        }
                        if (!ids.isEmpty()) {
                            bool ok = false;
                            API::defaultClient->CloseConnections(&ok, ids);
                        }
                    });
                }
            });
            dlg.accept();
        });
        dlg.exec();
    }

    void OpenGroupHealthDialog(QWidget *parent) {
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Auto-Failover & Group Health Policies"));
        dlg.resize(460, 320);
        auto *lay = new QVBoxLayout(&dlg);
        const auto &s = *Configs::dataManager->settingsRepo;

        auto *chkEnable = new QCheckBox(QObject::tr("Enable Automatic Dead-Server Failover"), &dlg);
        chkEnable->setChecked(s.health_enabled);
        lay->addWidget(chkEnable);

        auto *form = new QFormLayout();
        auto *spinFail = new QSpinBox(&dlg);
        spinFail->setRange(1, 20);
        spinFail->setValue(s.health_fail_threshold);
        auto *spinImprove = new QSpinBox(&dlg);
        spinImprove->setRange(0, 5000);
        spinImprove->setValue(s.health_min_improvement_ms);
        spinImprove->setSuffix(QStringLiteral(" ms"));
        auto *spinQuar = new QSpinBox(&dlg);
        spinQuar->setRange(10, 3600);
        spinQuar->setValue(s.health_quarantine_ttl_s);
        spinQuar->setSuffix(QStringLiteral(" s"));
        auto *spinGrace = new QSpinBox(&dlg);
        spinGrace->setRange(0, 3600);
        spinGrace->setValue(s.health_manual_grace_s);
        spinGrace->setSuffix(QStringLiteral(" s"));
        form->addRow(QObject::tr("Failure Threshold:"), spinFail);
        form->addRow(QObject::tr("Latency Switch Min Improvement (0=Dead Only):"), spinImprove);
        form->addRow(QObject::tr("Failed Node Quarantine TTL:"), spinQuar);
        form->addRow(QObject::tr("Manual Selection Grace Window:"), spinGrace);
        lay->addLayout(form);

        auto *warn = new QLabel(QObject::tr("Note: Setting Latency Min Improvement > 0 switches active servers mid-stream and can drop active calls/games; 0 keeps dead-failover only."), &dlg);
        warn->setWordWrap(true);
        lay->addWidget(warn);

        auto *btnClearQ = new QPushButton(QObject::tr("Clear All Quarantined Profiles"), &dlg);
        QObject::connect(btnClearQ, &QPushButton::clicked, &dlg, [&] {
            if (Engine::host() && Engine::host()->arbitrator()) Engine::host()->arbitrator()->clearQuarantines();
            QMessageBox::information(&dlg, QObject::tr("Quarantine Cleared"), QObject::tr("All temporary failover quarantines were cleared."));
        });
        lay->addWidget(btnClearQ);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
            const Configs::SettingsValues snap = *Configs::dataManager->settingsRepo;
            Configs::SettingsValues prop = snap;
            prop.health_enabled = chkEnable->isChecked();
            prop.health_fail_threshold = spinFail->value();
            prop.health_min_improvement_ms = spinImprove->value();
            prop.health_quarantine_ttl_s = spinQuar->value();
            prop.health_manual_grace_s = spinGrace->value();
            Engine::SettingsService::ApplyEdit(snap, prop, {.interactive = true});
            dlg.accept();
        });
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        lay->addWidget(buttons);
        dlg.exec();
    }

    void OpenTrafficQuotaDialog(QWidget *parent) {
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Traffic Quotas & Billing Alerts"));
        dlg.resize(480, 360);
        auto *lay = new QVBoxLayout(&dlg);
        const auto &s = *Configs::dataManager->settingsRepo;

        const int runningId = Engine::host() && Engine::host()->runningSnapshot() ? Engine::host()->runningSnapshot()->id : Configs::dataManager->settingsRepo->remember_id;
        Engine::QuotaPolicy pol;
        pol.enabled = s.quota_enabled;
        pol.limitBytes = static_cast<qint64>(s.quota_limit_mb) * 1024LL * 1024LL;
        pol.monthly = s.quota_monthly;
        pol.billingResetDay = s.quota_reset_day;
        pol.useLocalTimezone = s.quota_use_local_tz;
        pol.excludeDirectTraffic = s.quota_exclude_direct;
        const auto eval = Engine::QuotaService::EvaluateProfile(runningId, pol);

        auto *usageBar = new QProgressBar(&dlg);
        usageBar->setRange(0, 100);
        usageBar->setValue(qBound(0, static_cast<int>(eval.percentUsed), 100));
        lay->addWidget(new QLabel(QObject::tr("Current Cycle Usage: %1 MiB / %2 MiB (%3%)")
            .arg(eval.usedBytes / (1024.0 * 1024.0), 0, 'f', 1)
            .arg(s.quota_limit_mb)
            .arg(eval.percentUsed, 0, 'f', 1), &dlg));
        lay->addWidget(usageBar);

        auto *chkEnable = new QCheckBox(QObject::tr("Enable Traffic Quota Enforcement"), &dlg);
        chkEnable->setChecked(s.quota_enabled);
        lay->addWidget(chkEnable);

        auto *form = new QFormLayout();
        auto *spinLimit = new QSpinBox(&dlg);
        spinLimit->setRange(0, 10000000);
        spinLimit->setValue(s.quota_limit_mb);
        spinLimit->setSuffix(QStringLiteral(" MiB"));
        auto *periodCombo = new QComboBox(&dlg);
        periodCombo->addItem(QObject::tr("Monthly"));
        periodCombo->addItem(QObject::tr("Daily"));
        periodCombo->setCurrentIndex(s.quota_monthly ? 0 : 1);
        auto *spinDay = new QSpinBox(&dlg);
        spinDay->setRange(1, 31);
        spinDay->setValue(s.quota_reset_day);
        auto *actionCombo = new QComboBox(&dlg);
        actionCombo->addItem(QObject::tr("Notify Only"));
        actionCombo->addItem(QObject::tr("Switch to Next Available Profile"));
        actionCombo->addItem(QObject::tr("Stop VPN Connection"));
        actionCombo->setCurrentIndex(qBound(0, s.quota_exceed_action, 2));
        form->addRow(QObject::tr("Quota Limit (MiB):"), spinLimit);
        form->addRow(QObject::tr("Billing Period:"), periodCombo);
        form->addRow(QObject::tr("Monthly Reset Day (1-31):"), spinDay);
        form->addRow(QObject::tr("On Exceed:"), actionCombo);
        lay->addLayout(form);

        auto *chkLocalTz = new QCheckBox(QObject::tr("Use Local Timezone Midnight for Cycle Reset"), &dlg);
        chkLocalTz->setChecked(s.quota_use_local_tz);
        auto *chkExclDirect = new QCheckBox(QObject::tr("Exclude Direct / Bypassed Split-Tunnel Traffic"), &dlg);
        chkExclDirect->setChecked(s.quota_exclude_direct);
        lay->addWidget(chkLocalTz);
        lay->addWidget(chkExclDirect);

        auto *btnResetOvr = new QPushButton(QObject::tr("Clear Session Quota Override Flag"), &dlg);
        QObject::connect(btnResetOvr, &QPushButton::clicked, &dlg, [&] {
            if (Engine::host() && Engine::host()->arbitrator()) Engine::host()->arbitrator()->onStoppedOrProfileSwitched();
            QMessageBox::information(&dlg, QObject::tr("Quota Override"), QObject::tr("Session quota override reset."));
        });
        lay->addWidget(btnResetOvr);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
            const Configs::SettingsValues snap = *Configs::dataManager->settingsRepo;
            Configs::SettingsValues prop = snap;
            prop.quota_enabled = chkEnable->isChecked();
            prop.quota_limit_mb = spinLimit->value();
            prop.quota_monthly = (periodCombo->currentIndex() == 0);
            prop.quota_reset_day = spinDay->value();
            prop.quota_use_local_tz = chkLocalTz->isChecked();
            prop.quota_exceed_action = actionCombo->currentIndex();
            prop.quota_exclude_direct = chkExclDirect->isChecked();
            Engine::SettingsService::ApplyEdit(snap, prop, {.interactive = true});
            dlg.accept();
        });
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        lay->addWidget(buttons);
        dlg.exec();
    }

    void OpenSnapshotsDialog(QWidget *parent) {
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Pre-Edit Snapshots & Rollback"));
        dlg.resize(620, 400);
        auto *lay = new QVBoxLayout(&dlg);

        const QString snapDir = Configs::GetBasePath() + QStringLiteral("/snapshots");
        const QString dbPath = Configs::GetBasePath() + QStringLiteral("/throne.db");
        Database::SnapshotManager mgr(snapDir);
        mgr.pruneStaleTmpFiles();

        auto *table = new QTableWidget(0, 3, &dlg);
        table->setHorizontalHeaderLabels({QObject::tr("Snapshot File"), QObject::tr("Created (UTC)"), QObject::tr("Size (KB)")});
        table->horizontalHeader()->setStretchLastSection(true);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        lay->addWidget(table);

        std::vector<Database::SnapshotInfo> items;
        auto reloadTable = [&] {
            items = mgr.listSnapshots();
            table->setRowCount(static_cast<int>(items.size()));
            for (int r = 0; r < static_cast<int>(items.size()); ++r) {
                table->setItem(r, 0, new QTableWidgetItem(items[r].fileName));
                table->setItem(r, 1, new QTableWidgetItem(items[r].createdAt.toString(Qt::ISODate)));
                table->setItem(r, 2, new QTableWidgetItem(QString::number(items[r].sizeBytes / 1024)));
            }
            table->resizeColumnsToContents();
        };
        reloadTable();

        auto *row = new QHBoxLayout();
        auto *btnCreate = new QPushButton(QObject::tr("Create Snapshot Now"), &dlg);
        auto *btnRestore = new QPushButton(QObject::tr("Restore Selected Snapshot"), &dlg);
        auto *btnClear = new QPushButton(QObject::tr("Clear All Snapshots"), &dlg);
        row->addWidget(btnCreate);
        row->addWidget(btnRestore);
        row->addWidget(btnClear);
        lay->addLayout(row);

        QObject::connect(btnCreate, &QPushButton::clicked, &dlg, [&] {
            QString err;
            if (!mgr.createSnapshot(dbPath, QStringLiteral("manual"), 1, &err)) {
                QMessageBox::warning(&dlg, QObject::tr("Snapshot Failed"), err);
                return;
            }
            reloadTable();
        });
        QObject::connect(btnRestore, &QPushButton::clicked, &dlg, [&] {
            const int r = table->currentRow();
            if (r < 0 || r >= static_cast<int>(items.size())) return;
            if (QMessageBox::question(&dlg, QObject::tr("Restore Snapshot"),
                    QObject::tr("Restore database from \"%1\" and reload profiles/routes?").arg(items[r].fileName)) != QMessageBox::Yes) {
                return;
            }
            QString err;
            if (!mgr.restoreSnapshot(items[r].fullPath, dbPath, &err)) {
                QMessageBox::warning(&dlg, QObject::tr("Restore Failed"), err);
                return;
            }
            Engine::EngineEvents::RoutesChanged();
            QMessageBox::information(&dlg, QObject::tr("Snapshot Restored"),
                QObject::tr("Snapshot restored. Please restart Throne if active UI caches need a full reload."));
        });
        QObject::connect(btnClear, &QPushButton::clicked, &dlg, [&] {
            if (QMessageBox::question(&dlg, QObject::tr("Clear All Snapshots"),
                    QObject::tr("Delete all saved automatic and manual snapshots?")) == QMessageBox::Yes) {
                mgr.clearSnapshots();
                reloadTable();
            }
        });
        dlg.exec();
    }

    void OpenScenesDialog(::MainWindow *win) {
        QDialog dlg(static_cast<QWidget *>(win));
        dlg.setWindowTitle(QObject::tr("Quick-Switch Scenes"));
        dlg.resize(540, 380);
        auto *lay = new QVBoxLayout(&dlg);

        auto *list = new QListWidget(&dlg);
        lay->addWidget(list);

        QList<Configs::QuickScene> scenes;
        auto reload = [&] {
            scenes = Engine::SceneService::LoadAll();
            list->clear();
            for (const auto &s : scenes) {
                list->addItem(QObject::tr("%1  [Profile #%2 | Route #%3 | TUN: %4 | SysProxy: %5 | Hotkey: %6]")
                    .arg(s.name).arg(s.profileId).arg(s.routeId)
                    .arg(s.tunEnabled ? QObject::tr("ON") : QObject::tr("OFF"))
                    .arg(s.systemProxyEnabled ? QObject::tr("ON") : QObject::tr("OFF"))
                    .arg(s.hotkey.isEmpty() ? QObject::tr("none") : s.hotkey));
            }
        };
        reload();

        auto *row = new QHBoxLayout();
        auto *btnSaveCurrent = new QPushButton(QObject::tr("+ Save Current State as Scene"), &dlg);
        auto *btnActivate = new QPushButton(QObject::tr("Activate Scene"), &dlg);
        auto *btnDelete = new QPushButton(QObject::tr("Delete"), &dlg);
        row->addWidget(btnSaveCurrent);
        row->addWidget(btnActivate);
        row->addWidget(btnDelete);
        lay->addLayout(row);

        QObject::connect(btnSaveCurrent, &QPushButton::clicked, &dlg, [&] {
            bool ok = false;
            const QString name = QInputDialog::getText(&dlg, QObject::tr("New Scene"), QObject::tr("Scene Name:"), QLineEdit::Normal, {}, &ok).trimmed();
            if (!ok || name.isEmpty()) return;
            Configs::QuickScene s;
            s.name = name;
            const auto running = Engine::host() ? Engine::host()->runningSnapshot() : nullptr;
            s.profileId = running ? running->id : Configs::dataManager->settingsRepo->remember_id;
            s.routeId = Configs::dataManager->settingsRepo->current_route_id;
            s.tunEnabled = Configs::dataManager->settingsRepo->spmode_vpn;
            s.systemProxyEnabled = Configs::dataManager->settingsRepo->spmode_system_proxy;
            QString err;
            if (!Engine::SceneService::UpsertScene(s, &err)) {
                QMessageBox::warning(&dlg, QObject::tr("Scene Error"), err);
                return;
            }
            reload();
        });

        QObject::connect(btnActivate, &QPushButton::clicked, &dlg, [&] {
            const int r = list->currentRow();
            if (r < 0 || r >= scenes.size()) return;
            auto sc = scenes[r];
            QString warn;
            const QString err = Engine::SceneService::ValidatePreFlight(sc, &warn);
            if (!err.isEmpty()) {
                QMessageBox::warning(&dlg, QObject::tr("Scene Pre-Flight Failed"), err);
                return;
            }
            if (!warn.isEmpty()) {
                QMessageBox::information(&dlg, QObject::tr("Scene Notice"), warn);
            }
            if (!Engine::host()) return;
            const bool prevTun = Configs::dataManager->settingsRepo->spmode_vpn;
            const bool prevSys = Configs::dataManager->settingsRepo->spmode_system_proxy;
            const int prevRoute = Configs::dataManager->settingsRepo->current_route_id;
            if (sc.routeId >= 0) Engine::host()->chooseRoute(sc.routeId, true, Engine::host()->nextStartSerial());
            if (!Engine::host()->setTun(sc.tunEnabled, {.interactive = true})) {
                Engine::host()->chooseRoute(prevRoute, false, 0);
                Engine::host()->setTun(prevTun, {.interactive = false});
                QMessageBox::warning(&dlg, QObject::tr("Scene Rollback"), QObject::tr("TUN mode activation failed or elevation was cancelled; previous state preserved."));
                return;
            }
            Engine::host()->setSystemProxy(sc.systemProxyEnabled, {.interactive = true});
            if (Engine::host()->arbitrator()) {
                Engine::host()->arbitrator()->markManualSelection();
                Engine::host()->arbitrator()->onStoppedOrProfileSwitched();
            }
            if (sc.profileId >= 0) {
                Engine::host()->start({sc.profileId, true, Engine::host()->nextStartSerial()});
            }
            dlg.accept();
        });

        QObject::connect(btnDelete, &QPushButton::clicked, &dlg, [&] {
            const int r = list->currentRow();
            if (r < 0 || r >= scenes.size()) return;
            Engine::SceneService::DeleteScene(scenes[r].id);
            reload();
        });
        dlg.exec();
    }

    void OpenPrivilegeModeDialog(QWidget *parent) {
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Startup Privilege Mode (Always Run as Admin)"));
        dlg.resize(520, 300);
        auto *lay = new QVBoxLayout(&dlg);

#ifdef Q_OS_WIN
        const bool isAdmin = Windows_IsInAdmin();
        auto *statusLbl = new QLabel(
            QObject::tr("Current Process Privilege: %1").arg(isAdmin ? QObject::tr("Administrator (Elevated)") : QObject::tr("Standard User")),
            &dlg);
        lay->addWidget(statusLbl);

        auto *combo = new QComboBox(&dlg);
        combo->addItem(QObject::tr("Auto (Elevate Core Only When Needed)"));
        combo->addItem(QObject::tr("Always Run GUI as Administrator"));
        combo->addItem(QObject::tr("Never Auto-Elevate (Standard User)"));
        int mode = Configs::dataManager->settingsRepo->startup_privilege_mode;
        if (mode == 0 && Configs::dataManager->settingsRepo->disable_run_admin) mode = 2;
        combo->setCurrentIndex(qBound(0, mode, 2));
        lay->addWidget(combo);

        auto *note = new QLabel(
            QObject::tr("Note: Running the GUI as Administrator disables drag-and-drop from Windows Explorer/browsers (Windows UIPI). Standard Windows accounts will still receive a UAC prompt at logon."),
            &dlg);
        note->setWordWrap(true);
        lay->addWidget(note);

        auto *row = new QHBoxLayout();
        auto *btnRelaunchAdmin = new QPushButton(QObject::tr("Restart as Administrator Now"), &dlg);
        btnRelaunchAdmin->setEnabled(!isAdmin);
        QObject::connect(btnRelaunchAdmin, &QPushButton::clicked, &dlg, [&] {
            if (WinCommander::runProcessElevated(QApplication::applicationFilePath(), {"-no-elevate-retry"}, "", 1, false) == 0) {
                QApplication::quit();
            }
        });
        row->addWidget(btnRelaunchAdmin);
        lay->addLayout(row);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
            const Configs::SettingsValues snap = *Configs::dataManager->settingsRepo;
            Configs::SettingsValues prop = snap;
            prop.startup_privilege_mode = combo->currentIndex();
            prop.disable_run_admin = (prop.startup_privilege_mode == 2);
            Engine::SettingsService::ApplyEdit(snap, prop, {.interactive = true});
            AutoRun_FixTaskIfNeeded();
            dlg.accept();
        });
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        lay->addWidget(buttons);
#else
        lay->addWidget(new QLabel(QObject::tr("Windows Always-Admin privilege mode is only applicable on Windows."), &dlg));
#endif
        dlg.exec();
    }

    void InstallFeaturesToolbarButton(::MainWindow *win, QWidget *toolbarHost, QHBoxLayout *topBarLayout,
                                      QWidget *btnProgram, QWidget *btnPrefs,
                                      QWidget *btnRouting, QWidget *btnTesting,
                                      QWidget *btnTools, QWidget *btnStartStop,
                                      QWidget *chkVpn, QWidget *chkSysProxy) {
        if (!win || !toolbarHost) return;

        auto *btnFeatures = new QToolButton(toolbarHost);
        btnFeatures->setObjectName(QStringLiteral("toolButton_features"));
        btnFeatures->setText(QObject::tr("Features"));
        btnFeatures->setIcon(ThemedIcon(QStringLiteral("settings"), 185));
        btnFeatures->setIconSize(QSize(24, 24));
        btnFeatures->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        btnFeatures->setPopupMode(QToolButton::InstantPopup);
        if (btnTools) {
            btnFeatures->setStyleSheet(btnTools->styleSheet());
        }
        Ui::LaymanTooltips::apply(btnFeatures, Ui::LaymanTooltips::Scenes, QObject::tr("Features"));

        auto *menu = new QMenu(btnFeatures);
        menu->setToolTipsVisible(true);

        auto *actSplit = menu->addAction(QObject::tr("Per-App Split Tunneling..."));
        Ui::LaymanTooltips::apply(actSplit, Ui::LaymanTooltips::SplitTunnel);
        QObject::connect(actSplit, &QAction::triggered, win, [win] { OpenAppSplitTunnelDialog(win); });

        auto *actOutOfTunnel = menu->addAction(QObject::tr("Out-of-Tunnel Testing (Runner #2)..."));
        Ui::LaymanTooltips::apply(actOutOfTunnel, Ui::LaymanTooltips::OutOfTunnelTest);
        QObject::connect(actOutOfTunnel, &QAction::triggered, win, [win] { OpenOutOfTunnelTestDialog(win); });

        auto *actLookup = menu->addAction(QObject::tr("Route Lookup && 1-Click Override..."));
        Ui::LaymanTooltips::apply(actLookup, Ui::LaymanTooltips::RouteLookup);
        QObject::connect(actLookup, &QAction::triggered, win, [win] { OpenRouteLookupDialog(win); });

        auto *actFailover = menu->addAction(QObject::tr("Auto-Failover && Group Health..."));
        Ui::LaymanTooltips::apply(actFailover, Ui::LaymanTooltips::TestLatency);
        QObject::connect(actFailover, &QAction::triggered, win, [win] { OpenGroupHealthDialog(win); });

        auto *actQuota = menu->addAction(QObject::tr("Traffic Quotas && Alerts..."));
        Ui::LaymanTooltips::apply(actQuota, Ui::LaymanTooltips::UpdateSub);
        QObject::connect(actQuota, &QAction::triggered, win, [win] { OpenTrafficQuotaDialog(win); });

        auto *actSnapshots = menu->addAction(QObject::tr("Pre-Edit Snapshots && Rollback..."));
        Ui::LaymanTooltips::apply(actSnapshots, Ui::LaymanTooltips::Snapshots);
        QObject::connect(actSnapshots, &QAction::triggered, win, [win] { OpenSnapshotsDialog(win); });

        auto *actScenes = menu->addAction(QObject::tr("Quick-Switch Scenes..."));
        Ui::LaymanTooltips::apply(actScenes, Ui::LaymanTooltips::Scenes);
        QObject::connect(actScenes, &QAction::triggered, win, [win] { OpenScenesDialog(win); });

        auto *actPriv = menu->addAction(QObject::tr("Startup Privilege Mode (Always Admin)..."));
        Ui::LaymanTooltips::apply(actPriv, Ui::LaymanTooltips::Settings);
        QObject::connect(actPriv, &QAction::triggered, win, [win] { OpenPrivilegeModeDialog(win); });

        btnFeatures->setMenu(menu);
        if (topBarLayout) {
            const int toolsIdx = btnTools ? topBarLayout->indexOf(btnTools) : -1;
            if (toolsIdx >= 0) {
                topBarLayout->insertWidget(toolsIdx + 1, btnFeatures);
            } else {
                topBarLayout->addWidget(btnFeatures);
            }
        } else if (auto *lay = toolbarHost->layout()) {
            lay->addWidget(btnFeatures);
        }

        // Apply Layman Tooltips across all main window toolbar buttons & toggles (Feature 3)
        Ui::LaymanTooltips::apply(btnProgram, Ui::LaymanTooltips::AddProfile, QObject::tr("Program"));
        Ui::LaymanTooltips::apply(btnPrefs, Ui::LaymanTooltips::Settings, QObject::tr("Preferences"));
        Ui::LaymanTooltips::apply(btnRouting, Ui::LaymanTooltips::SplitTunnel, QObject::tr("Routing"));
        Ui::LaymanTooltips::apply(btnTesting, Ui::LaymanTooltips::TestLatency, QObject::tr("Testing"));
        Ui::LaymanTooltips::apply(btnTools, Ui::LaymanTooltips::Snapshots, QObject::tr("Tools"));
        Ui::LaymanTooltips::apply(btnStartStop, Ui::LaymanTooltips::StartStop, QObject::tr("Start or Stop"));
        Ui::LaymanTooltips::apply(chkVpn, Ui::LaymanTooltips::TunMode, QObject::tr("Tun Mode"));
        Ui::LaymanTooltips::apply(chkSysProxy, Ui::LaymanTooltips::SystemProxy, QObject::tr("System Proxy"));
    }
}
