#include "include/engine/app/InstanceServer.h"

#include <memory>

#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QLocalSocket>

#include "include/global/Logger.hpp"

#ifdef Q_OS_WIN
#include <windows.h>
#undef SetPort
#include <vector>
#endif

namespace Engine {
    InstanceServer::InstanceServer(const QString &name, QLocalServer::SocketOptions options)
        : m_name(name), m_server(QCoreApplication::instance()) {
        m_server.setSocketOptions(options);
    }

    bool InstanceServer::listen() {
        return m_server.listen(m_name);
    }

    void InstanceServer::close() {
        m_server.close();
    }

    QString InstanceServer::errorString() const {
        return m_server.errorString();
    }

    void InstanceServer::setHandlers(LineHandler onLine, ConnectHandler onConnected) {
        QObject::connect(&m_server, &QLocalServer::newConnection, QCoreApplication::instance(),
                         [this, onLine = std::move(onLine), onConnected = std::move(onConnected)] {
            auto s = m_server.nextPendingConnection();
#ifdef Q_OS_WIN
            // Defense-in-depth: verify the client process's TokenUser SID matches ours.
            auto verifySameUserSid = [](QLocalSocket *sock) -> bool {
                const HANDLE pipe = reinterpret_cast<HANDLE>(sock->socketDescriptor());
                ULONG clientPid = 0;
                if (!pipe || !GetNamedPipeClientProcessId(pipe, &clientPid) || clientPid == 0) {
                    return true; // if unavailable on descriptor type, Qt UserAccessOption DACL still holds
                }
                HANDLE cProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, clientPid);
                if (!cProc) return false;
                HANDLE cTok = nullptr, sTok = nullptr;
                bool ok = false;
                if (OpenProcessToken(cProc, TOKEN_QUERY, &cTok) && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &sTok)) {
                    DWORD cs = 0, ss = 0;
                    GetTokenInformation(cTok, TokenUser, nullptr, 0, &cs);
                    GetTokenInformation(sTok, TokenUser, nullptr, 0, &ss);
                    std::vector<BYTE> cb(cs), sb(ss);
                    if (cs > 0 && ss > 0 &&
                        GetTokenInformation(cTok, TokenUser, cb.data(), cs, &cs) &&
                        GetTokenInformation(sTok, TokenUser, sb.data(), ss, &ss)) {
                        ok = EqualSid(reinterpret_cast<TOKEN_USER *>(cb.data())->User.Sid,
                                      reinterpret_cast<TOKEN_USER *>(sb.data())->User.Sid) != FALSE;
                    }
                }
                if (cTok) CloseHandle(cTok);
                if (sTok) CloseHandle(sTok);
                CloseHandle(cProc);
                return ok;
            };
            if (!verifySameUserSid(s)) {
                LOG_WARN("InstanceServer: rejected IPC client from different user SID");
                s->abort();
                s->deleteLater();
                return;
            }
#endif
            qDebug() << "Another instance tried to wake us up on " << m_name << s;
            // One url per line; the tail carries no trailing newline, so it is only flushed on disconnect.
            auto pending = std::make_shared<QByteArray>();
            auto handleLine = [s, onLine](const QString &line) { onLine(s, line); };
            auto readPayload = [s, pending, handleLine](bool last) {
                pending->append(s->readAll());
                while (true) {
                    const auto at = pending->indexOf('\n');
                    if (at < 0) break;
                    handleLine(QString::fromUtf8(pending->first(at)).trimmed());
                    pending->remove(0, at + 1);
                }
                if (last) {
                    handleLine(QString::fromUtf8(*pending).trimmed());
                    pending->clear();
                }
            };
            QObject::connect(s, &QLocalSocket::readyRead, s, [readPayload] { readPayload(false); });
            QObject::connect(s, &QLocalSocket::disconnected, s, [readPayload] { readPayload(true); });
            QObject::connect(s, &QLocalSocket::disconnected, s, &QLocalSocket::deleteLater);
            readPayload(false); // in case the payload already arrived
            onConnected(s);
        });
    }

    void InstanceServer::installQuitCleanup() {
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, &m_server, [this]
        {
            m_server.close();
            QLocalServer::removeServer(m_name);
            // Every quit path lands here; missing it is reported as a crash next start.
            Logging::Shutdown();
        });
    }

    // Framing is one url per line, so paths go over as file:// urls: a newline in a name would break it.
    bool InstanceServer::HandOff(const QString &serverName, const QStringList &payload) {
        QLocalSocket socket;
        socket.connectToServer(serverName);
        if (!socket.waitForConnected(250)) return false;
        qDebug() << "Another instance answered on" << serverName;
        if (!payload.isEmpty()) {
            socket.write(payload.join('\n').toUtf8());
            socket.flush();
            socket.waitForBytesWritten(250);
        }
        socket.disconnectFromServer();
        return true;
    }
} // namespace Engine
