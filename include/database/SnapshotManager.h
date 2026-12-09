#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <vector>

namespace Database {
    struct SnapshotInfo {
        QString fileName;
        QString fullPath;
        QString reason;
        QDateTime createdAt;
        int schemaVersion = 1;
        qint64 sizeBytes = 0;
    };

    class SnapshotManager {
    public:
        explicit SnapshotManager(QString snapshotsDir, int maxSlots = 15);

        // Creates an atomic crash-safe snapshot of dbPath via .tmp + MoveFileExW/rename.
        bool createSnapshot(const QString &dbPath, const QString &reason, int schemaVersion = 1, QString *outError = nullptr);

        [[nodiscard]] std::vector<SnapshotInfo> listSnapshots() const;
        bool restoreSnapshot(const QString &snapshotPath, const QString &targetDbPath, QString *outError = nullptr);
        bool clearSnapshots();
        void pruneStaleTmpFiles() const;

    private:
        void enforceFifoLimit() const;

        QString m_dir;
        int m_maxSlots;
    };
}
