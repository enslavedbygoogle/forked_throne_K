#pragma once

#include <QList>
#include <QString>
#include <optional>

#include "include/database/entities/Scene.h"

namespace Engine::SceneService {
    QList<Configs::QuickScene> LoadAll();
    bool SaveAll(const QList<Configs::QuickScene> &scenes);
    int NextId(const QList<Configs::QuickScene> &scenes);
    bool UpsertScene(Configs::QuickScene scene, QString *outError = nullptr);
    bool DeleteScene(int sceneId);
    std::optional<Configs::QuickScene> FindById(int sceneId);

    // Resolves scene.profileId; if stale after subscription refresh, matches (fallbackGroupName, fallbackProfileName).
    int ResolveTargetProfile(Configs::QuickScene &scene, bool persistHealedId = true);

    // Validates hotkey doesn't conflict with existing scenes. Returns empty string if valid.
    QString ValidateHotkeyConflict(const QString &hotkey, int ignoreSceneId);

    // Validates scene before execution; populates non-fatal warnings in outWarning.
    QString ValidatePreFlight(Configs::QuickScene &scene, QString *outWarning = nullptr);
}
