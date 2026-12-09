#include "include/engine/services/SceneService.h"

#include <QJsonArray>
#include <QJsonDocument>

#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/global/Configs.hpp"

namespace Engine::SceneService {
    QList<Configs::QuickScene> LoadAll() {
        QList<Configs::QuickScene> out;
        if (!Configs::dataManager || !Configs::dataManager->settingsRepo) return out;
        const QString raw = Configs::dataManager->settingsRepo->scenes_json;
        const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
        if (!doc.isArray()) return out;
        for (const auto &v : doc.array()) {
            if (v.isObject()) out.append(Configs::QuickScene::fromJson(v.toObject()));
        }
        return out;
    }

    bool SaveAll(const QList<Configs::QuickScene> &scenes) {
        if (!Configs::dataManager || !Configs::dataManager->settingsRepo) return false;
        QJsonArray arr;
        for (const auto &s : scenes) arr.append(s.toJson());
        Configs::dataManager->settingsRepo->scenes_json = QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        Configs::dataManager->settingsRepo->Save();
        return true;
    }

    int NextId(const QList<Configs::QuickScene> &scenes) {
        int maxId = 0;
        for (const auto &s : scenes) {
            if (s.id > maxId) maxId = s.id;
        }
        return maxId + 1;
    }

    bool UpsertScene(Configs::QuickScene scene, QString *outError) {
        if (scene.name.trimmed().isEmpty()) {
            if (outError) *outError = QStringLiteral("Scene name cannot be empty.");
            return false;
        }
        const QString hkErr = ValidateHotkeyConflict(scene.hotkey, scene.id);
        if (!hkErr.isEmpty()) {
            if (outError) *outError = hkErr;
            return false;
        }
        auto all = LoadAll();
        if (scene.profileId >= 0) {
            if (const auto ent = Configs::dataManager->profilesRepo->GetProfile(scene.profileId)) {
                scene.fallbackProfileName = ent->name;
                if (const auto grp = Configs::dataManager->groupsRepo->GetGroup(ent->gid)) {
                    scene.fallbackGroupName = grp->name;
                }
            }
        }
        if (scene.id <= 0) {
            scene.id = NextId(all);
            all.append(scene);
        } else {
            bool replaced = false;
            for (auto &it : all) {
                if (it.id == scene.id) {
                    it = scene;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) all.append(scene);
        }
        return SaveAll(all);
    }

    bool DeleteScene(int sceneId) {
        auto all = LoadAll();
        const int before = all.size();
        all.erase(std::remove_if(all.begin(), all.end(), [sceneId](const auto &s) { return s.id == sceneId; }), all.end());
        if (all.size() == before) return false;
        return SaveAll(all);
    }

    std::optional<Configs::QuickScene> FindById(int sceneId) {
        for (const auto &s : LoadAll()) {
            if (s.id == sceneId) return s;
        }
        return std::nullopt;
    }

    int ResolveTargetProfile(Configs::QuickScene &scene, bool persistHealedId) {
        if (!Configs::dataManager || !Configs::dataManager->profilesRepo) return -1;
        if (scene.profileId >= 0 && Configs::dataManager->profilesRepo->GetProfile(scene.profileId) != nullptr) {
            return scene.profileId;
        }
        if (!scene.fallbackProfileName.isEmpty()) {
            for (const int gid : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
                const auto grp = Configs::dataManager->groupsRepo->GetGroup(gid);
                if (!grp) continue;
                if (!scene.fallbackGroupName.isEmpty() && grp->name != scene.fallbackGroupName) continue;
                for (const int pid : grp->Profiles()) {
                    const auto ent = Configs::dataManager->profilesRepo->GetProfile(pid);
                    if (ent && ent->name == scene.fallbackProfileName) {
                        scene.profileId = ent->id;
                        if (persistHealedId) UpsertScene(scene);
                        return ent->id;
                    }
                }
            }
        }
        return -1;
    }

    QString ValidateHotkeyConflict(const QString &hotkey, int ignoreSceneId) {
        const QString clean = hotkey.trimmed();
        if (clean.isEmpty()) return {};
        for (const auto &s : LoadAll()) {
            if (s.id != ignoreSceneId && !s.hotkey.isEmpty() && s.hotkey.compare(clean, Qt::CaseInsensitive) == 0) {
                return QString("Hotkey \"%1\" is already used by scene \"%2\".").arg(clean, s.name);
            }
        }
        return {};
    }

    QString ValidatePreFlight(Configs::QuickScene &scene, QString *outWarning) {
        if (scene.profileId >= 0 || !scene.fallbackProfileName.isEmpty()) {
            if (ResolveTargetProfile(scene, true) < 0) {
                return QString("Target profile for scene \"%1\" could not be resolved.").arg(scene.name);
            }
        }
        if (scene.routeId >= 0 && Configs::dataManager && Configs::dataManager->routesRepo) {
            const auto route = Configs::dataManager->routesRepo->GetRouteProfile(scene.routeId);
            if (!route) {
                return QString("Target route profile (id=%1) no longer exists.").arg(scene.routeId);
            }
            if (!scene.tunEnabled && route->appSplitMode != Configs::RouteProfile::AppSplitMode::Disabled && outWarning) {
                *outWarning = QStringLiteral("Per-App Split Tunneling requires Tun Mode; non-proxy-aware apps ignore System Proxy.");
            }
        }
        return {};
    }
}
