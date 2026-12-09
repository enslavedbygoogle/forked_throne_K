#pragma once

#include <QString>

class QHBoxLayout;
class QToolButton;
class QWidget;
class MainWindow;

namespace Ui::FeaturesHub {
    void InstallFeaturesToolbarButton(::MainWindow *win, QWidget *toolbarHost, QHBoxLayout *topBarLayout,
                                      QWidget *btnProgram, QWidget *btnPrefs,
                                      QWidget *btnRouting, QWidget *btnTesting,
                                      QWidget *btnTools, QWidget *btnStartStop,
                                      QWidget *chkVpn, QWidget *chkSysProxy);

    void OpenAppSplitTunnelDialog(QWidget *parent, const QString &prefillProcess = {}, int forceMode = -1);
    void OpenOutOfTunnelTestDialog(QWidget *parent);
    void OpenRouteLookupDialog(QWidget *parent, const QString &initialHost = {},
                               const QString &initialIp = {}, const QString &initialProcess = {});
    void OpenGroupHealthDialog(QWidget *parent);
    void OpenTrafficQuotaDialog(QWidget *parent);
    void OpenSnapshotsDialog(QWidget *parent);
    void OpenScenesDialog(::MainWindow *win);
    void OpenPrivilegeModeDialog(QWidget *parent);
}
