#include "include/database/SnapshotManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include "3rdparty/SQLiteCpp/include/sqlite3.h"

#ifdef Q_OS_WIN
#include <windows.h>
#undef SetPort
#endif

namespace Database {
    SnapshotManager::SnapshotManager(QString snapshotsDir, int maxSlots)
        : m_dir(std::move(snapshotsDir)), m_maxSlots(maxSlots > 0 ? maxSlots : 15) {
        QDir().mkpath(m_dir);
    }

    bool SnapshotManager::createSnapshot(const QString &dbPath, const QString &reason, int schemaVersion, QString *outError) {
        QDir().mkpath(m_dir);
        const QString stamp = QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss_zzz");
        const QString safeReason = QString(reason).replace(QRegularExpression("[^a-zA-Z0-9_-]"), "_");
        const QString baseName = QString("snap_%1_v%2_%3.db").arg(stamp).arg(schemaVersion).arg(safeReason);
        const QString tmpPath = QDir(m_dir).filePath(baseName + ".tmp");
        const QString finalPath = QDir(m_dir).filePath(baseName);

        sqlite3 *srcDb = nullptr;
        sqlite3 *dstDb = nullptr;
        if (sqlite3_open_v2(dbPath.toUtf8().constData(), &srcDb, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
            if (outError) *outError = QString::fromUtf8(srcDb ? sqlite3_errmsg(srcDb) : "sqlite3_open_v2 src failed");
            if (srcDb) sqlite3_close(srcDb);
            return false;
        }
        if (sqlite3_open_v2(tmpPath.toUtf8().constData(), &dstDb, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
            if (outError) *outError = QString::fromUtf8(dstDb ? sqlite3_errmsg(dstDb) : "sqlite3_open_v2 dst failed");
            if (dstDb) sqlite3_close(dstDb);
            sqlite3_close(srcDb);
            QFile::remove(tmpPath);
            return false;
        }
        sqlite3_exec(dstDb, "PRAGMA journal_mode=DELETE;", nullptr, nullptr, nullptr);
        sqlite3_backup *backup = sqlite3_backup_init(dstDb, "main", srcDb, "main");
        if (!backup) {
            if (outError) *outError = QString::fromUtf8(sqlite3_errmsg(dstDb));
            sqlite3_close(dstDb);
            sqlite3_close(srcDb);
            QFile::remove(tmpPath);
            return false;
        }
        const int rc = sqlite3_backup_step(backup, -1);
        sqlite3_backup_finish(backup);
        sqlite3_close(dstDb);
        sqlite3_close(srcDb);
        if (rc != SQLITE_DONE) {
            if (outError) *outError = QStringLiteral("sqlite3_backup_step failed");
            QFile::remove(tmpPath);
            return false;
        }

#ifdef Q_OS_WIN
        const bool moved = MoveFileExW(
            reinterpret_cast<const wchar_t *>(tmpPath.utf16()),
            reinterpret_cast<const wchar_t *>(finalPath.utf16()),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        if (!moved) {
            QFile::remove(tmpPath);
            if (outError) *outError = QStringLiteral("MoveFileExW failed");
            return false;
        }
#else
        if (!QFile::rename(tmpPath, finalPath)) {
            QFile::remove(tmpPath);
            if (outError) *outError = QStringLiteral("QFile::rename failed");
            return false;
        }
#endif
        enforceFifoLimit();
        return true;
    }

    std::vector<SnapshotInfo> SnapshotManager::listSnapshots() const {
        std::vector<SnapshotInfo> out;
        QDir dir(m_dir);
        const auto entries = dir.entryInfoList({"snap_*.db"}, QDir::Files, QDir::Name | QDir::Reversed);
        for (const auto &fi : entries) {
            SnapshotInfo info;
            info.fileName = fi.fileName();
            info.fullPath = fi.absoluteFilePath();
            info.createdAt = fi.lastModified().toUTC();
            info.sizeBytes = fi.size();
            out.push_back(std::move(info));
        }
        return out;
    }

    bool SnapshotManager::restoreSnapshot(const QString &snapshotPath, const QString &targetDbPath, QString *outError) {
        if (!QFileInfo::exists(snapshotPath)) {
            if (outError) *outError = QStringLiteral("Snapshot file does not exist");
            return false;
        }
        sqlite3 *srcDb = nullptr;
        sqlite3 *dstDb = nullptr;
        if (sqlite3_open_v2(snapshotPath.toUtf8().constData(), &srcDb, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
            if (outError) *outError = QString::fromUtf8(srcDb ? sqlite3_errmsg(srcDb) : "sqlite3_open_v2 src failed");
            if (srcDb) sqlite3_close(srcDb);
            return false;
        }
        if (sqlite3_open_v2(targetDbPath.toUtf8().constData(), &dstDb, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
            if (outError) *outError = QString::fromUtf8(dstDb ? sqlite3_errmsg(dstDb) : "sqlite3_open_v2 dst failed");
            if (dstDb) sqlite3_close(dstDb);
            sqlite3_close(srcDb);
            return false;
        }
        sqlite3_backup *backup = sqlite3_backup_init(dstDb, "main", srcDb, "main");
        if (!backup) {
            if (outError) *outError = QString::fromUtf8(sqlite3_errmsg(dstDb));
            sqlite3_close(dstDb);
            sqlite3_close(srcDb);
            return false;
        }
        const int rc = sqlite3_backup_step(backup, -1);
        sqlite3_backup_finish(backup);
        sqlite3_close(dstDb);
        sqlite3_close(srcDb);
        return rc == SQLITE_DONE;
    }

    bool SnapshotManager::clearSnapshots() {
        QDir dir(m_dir);
        bool ok = true;
        for (const auto &fi : dir.entryInfoList({"snap_*.db", "*.tmp"}, QDir::Files)) {
            if (!QFile::remove(fi.absoluteFilePath())) ok = false;
        }
        return ok;
    }

    void SnapshotManager::pruneStaleTmpFiles() const {
        QDir dir(m_dir);
        for (const auto &fi : dir.entryInfoList({"*.tmp"}, QDir::Files)) {
            QFile::remove(fi.absoluteFilePath());
        }
    }

    void SnapshotManager::enforceFifoLimit() const {
        const auto list = listSnapshots();
        for (size_t i = static_cast<size_t>(m_maxSlots); i < list.size(); ++i) {
            QFile::remove(list[i].fullPath);
        }
    }
}
