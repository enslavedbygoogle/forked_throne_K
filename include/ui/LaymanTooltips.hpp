#pragma once

#include <QAction>
#include <QCoreApplication>
#include <QWidget>

namespace Ui {
    struct LaymanTooltips {
        static inline constexpr const char *StartStop =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Connect or disconnect your VPN tunnel.");
        static inline constexpr const char *TunMode =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Route all apps on your device through the VPN, including apps that ignore proxy settings.");
        static inline constexpr const char *SystemProxy =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Set Windows/OS proxy settings so browsers and proxy-aware apps use the VPN.");
        static inline constexpr const char *KillSwitch =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Block all internet traffic if the VPN drops unexpectedly so your real IP is never exposed.");
        static inline constexpr const char *AddProfile =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Import or create a new VPN server profile or subscription.");
        static inline constexpr const char *TestLatency =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Measure how fast each server responds so you can pick the quickest one.");
        static inline constexpr const char *OutOfTunnelTest =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Test servers directly over your normal internet without disconnecting your active VPN.");
        static inline constexpr const char *SplitTunnel =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Choose which specific apps use the VPN and which ones bypass it.");
        static inline constexpr const char *RouteLookup =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Check whether a website or IP goes through the VPN, direct internet, or is blocked.");
        static inline constexpr const char *Snapshots =
            QT_TRANSLATE_NOOP("LaymanTooltips", "View and restore automatic backups of your settings and routes.");
        static inline constexpr const char *Scenes =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Switch between saved presets (server, route, and TUN/proxy mode) in one click.");
        static inline constexpr const char *Settings =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Open general, security, DNS, and startup settings.");
        static inline constexpr const char *Portal =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Open your VPN provider's account dashboard in your browser.");
        static inline constexpr const char *Support =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Open your VPN provider's help or support page.");
        static inline constexpr const char *UpdateSub =
            QT_TRANSLATE_NOOP("LaymanTooltips", "Refresh your subscription to fetch the latest servers and traffic quota.");

        static QString text(const char *key) {
            return QCoreApplication::translate("LaymanTooltips", key);
        }

        static void apply(QWidget *w, const char *key, const QString &shortAccessibleName = {}) {
            if (!w) return;
            const QString tip = text(key);
            w->setToolTip(tip);
            w->setAccessibleDescription(tip);
            if (!shortAccessibleName.isEmpty()) {
                w->setAccessibleName(shortAccessibleName);
            }
        }

        static void apply(QAction *a, const char *key) {
            if (!a) return;
            const QString tip = text(key);
            a->setToolTip(tip);
            a->setStatusTip(tip);
        }
    };
}
