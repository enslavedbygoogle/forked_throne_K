#pragma once

#include <QJsonObject>
#include <QString>

namespace Configs {
    struct QuickScene {
        int id = -1;
        QString name;
        int profileId = -1;
        QString fallbackGroupName;
        QString fallbackProfileName;
        int routeId = -1;
        bool tunEnabled = false;
        bool systemProxyEnabled = false;
        QString hotkey;

        [[nodiscard]] QJsonObject toJson() const {
            return QJsonObject{
                {"id", id},
                {"name", name},
                {"profileId", profileId},
                {"fallbackGroupName", fallbackGroupName},
                {"fallbackProfileName", fallbackProfileName},
                {"routeId", routeId},
                {"tunEnabled", tunEnabled},
                {"systemProxyEnabled", systemProxyEnabled},
                {"hotkey", hotkey},
            };
        }

        static QuickScene fromJson(const QJsonObject &o) {
            QuickScene s;
            s.id = o.value("id").toInt(-1);
            s.name = o.value("name").toString();
            s.profileId = o.value("profileId").toInt(-1);
            s.fallbackGroupName = o.value("fallbackGroupName").toString();
            s.fallbackProfileName = o.value("fallbackProfileName").toString();
            s.routeId = o.value("routeId").toInt(-1);
            s.tunEnabled = o.value("tunEnabled").toBool(false);
            s.systemProxyEnabled = o.value("systemProxyEnabled").toBool(false);
            s.hotkey = o.value("hotkey").toString();
            return s;
        }
    };
}
