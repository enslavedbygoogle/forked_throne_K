#pragma once

#include <QString>

bool AutoRun_SetEnabled(bool enable, QString *error = nullptr);

bool AutoRun_IsEnabled();

void AutoRun_FixTaskIfNeeded();

void AutoRun_MigrateIfNeeded();

#ifdef Q_OS_WIN
// The elevated grant helper, which has no settings: this user's existing autorun task for exePath starts it unelevated.
void AutoRun_SetLeastPrivilege(const QString &exePath);
// Applies --fix-autorun=admin|user|remove using AutoRun's exact Task Scheduler XML & hash-based task name.
bool AutoRun_ApplyPrivilegeMode(const QString &mode, const QString &exePath, QString *error = nullptr);
#endif
