#include "SessionDaemon.h"
#include "ChildSession.h"
#include "CliUtils.h"
#include "Formatters.h"
#include "LiveConsole.h"
#include "TerminalSize.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QMetaObject>
#include <QPointer>
#include <QRegularExpression>
#include <QTextStream>
#include <QThread>
#include <QTimer>

#if QMLTUI_RUNNER_HAS_SESSION_DAEMON
#include <QLocalServer>
#include <QLocalSocket>
#endif

#include <algorithm>
#include <memory>

namespace qmltui::runner_cli {

namespace {

QString sanitizeForFilename(const QString& raw) {
    QString out = raw;
    static const QRegularExpression bad(QStringLiteral("[^A-Za-z0-9_-]+"));
    out.replace(bad, QStringLiteral("_"));
    if (out.isEmpty()) out = QStringLiteral("user");
    return out.left(24);
}

QString readTextTrimmed(const QString& path) {
    return readTextFile(path).trimmed();
}

} // namespace

QString sessionRegistryDir() {
    const QString overrideDir = qEnvironmentVariable("QMLTUI_RUNNER_SESSION_DIR").trimmed();
    if (!overrideDir.isEmpty()) return QFileInfo(overrideDir).absoluteFilePath();
    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR").trimmed();
    if (!runtimeDir.isEmpty() && QFileInfo(runtimeDir).isDir()) {
        return QDir(runtimeDir).filePath(QStringLiteral("qmltui-runner-sessions"));
    }
    const QString user = sanitizeForFilename(
        qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME", QStringLiteral("default"))));
    return QDir(QDir::tempPath()).filePath(QStringLiteral("qmltui-runner-sessions-%1").arg(user));
}

bool ensureSessionRegistryDir(const QString& path) {
    if (!QDir().mkpath(path)) return false;
    (void)QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                          QFileDevice::ExeOwner);
    return true;
}

QString sessionSocketName(const QString& registryDir, const QString& sessionId) {
    const QByteArray hash =
        QCryptographicHash::hash(registryDir.toUtf8(), QCryptographicHash::Sha256).toHex().left(10);
    return QStringLiteral("qmltui-rs-%1-%2").arg(QString::fromLatin1(hash), sessionId);
}

bool isValidSessionName(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_-]{0,31}$"));
    return pattern.match(name).hasMatch();
}

#if QMLTUI_RUNNER_HAS_SESSION_DAEMON

namespace {

bool connectLocalSocket(std::unique_ptr<QLocalSocket>* outSocket, const QString& socketName,
                        int timeoutMs, QString* error) {
    // On Windows, QLocalServer uses Named Pipes and rapid back-to-back clients
    // (such as `session batch`) can briefly hit ERROR_PIPE_BUSY before the
    // daemon creates the next listening pipe instance. Use a fresh QLocalSocket
    // per retry so we never call abort() before the first connect attempt, and
    // fail fast when no server exists.
    const int budgetMs = (std::max)(100, (std::min)(timeoutMs, 2000));
    QDeadlineTimer deadline(budgetMs);
    constexpr int kMaxAttempts = 6;
    QString lastError;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        auto candidate = std::make_unique<QLocalSocket>();
        candidate->connectToServer(socketName, QIODevice::ReadWrite);
        const int remaining = static_cast<int>((std::max<qint64>)(1, deadline.remainingTime()));
        if (candidate->state() == QLocalSocket::ConnectedState ||
            candidate->waitForConnected((std::min)(remaining, 500))) {
            *outSocket = std::move(candidate);
            return true;
        }
        lastError = candidate->errorString();
        const QLocalSocket::LocalSocketError errCode = candidate->error();
        if (errCode == QLocalSocket::ServerNotFoundError || deadline.hasExpired() ||
            attempt + 1 >= kMaxAttempts) {
            if (error) *error = lastError;
            return false;
        }
        QThread::msleep(15);
    }
    if (error) *error = lastError;
    return false;
}

bool writeAllToLocalSocket(QLocalSocket& socket, const QByteArray& payload, int timeoutMs,
                           QString* error) {
    if (socket.write(payload) != payload.size()) {
        if (error) *error = socket.errorString();
        return false;
    }
    socket.flush();
    // On Windows, QLocalSocket::waitForBytesWritten() returns false when
    // QWindowsPipeWriter has already drained the buffer before waiting, so
    // only wait while bytesToWrite() remains non-zero.
    QDeadlineTimer deadline((std::max)(100, timeoutMs));
    while (socket.bytesToWrite() > 0) {
        const int remaining = static_cast<int>((std::max<qint64>)(1, deadline.remainingTime()));
        if (!socket.waitForBytesWritten(remaining)) {
            if (socket.bytesToWrite() == 0) break;
            if (error) *error = socket.errorString();
            return false;
        }
        if (deadline.hasExpired() && socket.bytesToWrite() > 0) {
            if (error) *error = QStringLiteral("Timed out writing to session socket.");
            return false;
        }
    }
    return true;
}

} // namespace

bool sendSessionRequest(const QString& socketName, const QJsonObject& request,
                        QJsonObject* response, QString* error, int timeoutMs) {
    std::unique_ptr<QLocalSocket> socketPtr;
    if (!connectLocalSocket(&socketPtr, socketName, timeoutMs, error)) return false;
    QLocalSocket& socket = *socketPtr;

    const QByteArray payload = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    QString writeErr;
    if (!writeAllToLocalSocket(socket, payload, 2000, &writeErr)) {
        if (error) *error = QStringLiteral("Failed to send request: %1").arg(writeErr);
        return false;
    }

    QByteArray buffer;
    QDeadlineTimer deadline((std::max)(1000, timeoutMs));
    while (!deadline.hasExpired()) {
        const int slice = static_cast<int>(
            (std::min<qint64>)(200, (std::max<qint64>)(1, deadline.remainingTime())));
        if (socket.bytesAvailable() > 0 || socket.waitForReadyRead(slice)) {
            buffer.append(socket.readAll());
            const qsizetype nl = buffer.indexOf('\n');
            if (nl >= 0) {
                QJsonParseError parseErr;
                const QJsonDocument doc = QJsonDocument::fromJson(buffer.left(nl), &parseErr);
                if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
                    if (error)
                        *error = QStringLiteral("Malformed daemon response: %1")
                                     .arg(parseErr.errorString());
                    return false;
                }
                if (response) *response = doc.object();
                return true;
            }
        }
        if (socket.state() == QLocalSocket::UnconnectedState) {
            buffer.append(socket.readAll());
            const qsizetype nl = buffer.indexOf('\n');
            if (nl >= 0) {
                const QJsonDocument doc = QJsonDocument::fromJson(buffer.left(nl));
                if (doc.isObject()) {
                    if (response) *response = doc.object();
                    return true;
                }
            }
            if (error)
                *error = QStringLiteral("Session daemon closed the connection unexpectedly.");
            return false;
        }
    }

    if (error) *error = QStringLiteral("Timed out waiting for session daemon response.");
    return false;
}

QList<SessionInfo> listActiveSessions() {
    QList<SessionInfo> active;
    const QString regDirPath = sessionRegistryDir();
    QDir regDir(regDirPath);
    if (!regDir.exists()) return active;

    const QString defaultId = readTextTrimmed(regDir.filePath(QStringLiteral("default")));
    const QStringList files = regDir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& fileName : files) {
        const QString metaPath = regDir.filePath(fileName);
        const QJsonObject meta = readJsonObjectFile(metaPath);
        const QString id = meta.value(QStringLiteral("id")).toString();
        const QString sock = meta.value(QStringLiteral("socketName")).toString();
        if (id.isEmpty() || sock.isEmpty()) {
            QFile::remove(metaPath);
            continue;
        }

        QJsonObject pingReply;
        QString pingErr;
        if (!sendSessionRequest(
                sock,
                QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ping")},
                            {QStringLiteral("args"), QJsonObject{{QStringLiteral("peek"), true}}}},
                &pingReply, &pingErr, 1500) ||
            !pingReply.value(QStringLiteral("ok")).toBool()) {
            // Stale session metadata left behind by a crashed or killed daemon.
            QFile::remove(metaPath);
            QLocalServer::removeServer(sock);
            continue;
        }

        SessionInfo info;
        info.id = id;
        info.socketName = sock;
        info.pid = pingReply.value(QStringLiteral("pid"))
                       .toInteger(meta.value(QStringLiteral("pid")).toInteger());
        info.daemonPid = meta.value(QStringLiteral("daemonPid")).toInteger();
        info.program = meta.value(QStringLiteral("program")).toString();
        info.clock = pingReply.value(QStringLiteral("clock"))
                         .toString(meta.value(QStringLiteral("clock")).toString());
        info.mode = pingReply.value(QStringLiteral("mode"))
                        .toString(meta.value(QStringLiteral("mode")).toString());
        info.artifacts = meta.value(QStringLiteral("artifacts")).toString();
        info.viewport = pingReply.value(QStringLiteral("viewport")).toObject();
        if (info.viewport.isEmpty())
            info.viewport = meta.value(QStringLiteral("viewport")).toObject();
        info.isDefault = (id == defaultId);
        active.append(info);
    }

    // If the recorded default session died, clear the stale default pointer.
    if (!defaultId.isEmpty()) {
        const bool defaultAlive =
            std::any_of(active.cbegin(), active.cend(),
                        [&](const SessionInfo& s) { return s.id == defaultId; });
        if (!defaultAlive) QFile::remove(regDir.filePath(QStringLiteral("default")));
    }
    return active;
}

bool resolveActiveSession(const QString& requestedId, SessionInfo* out, QString* error) {
    const QList<SessionInfo> sessions = listActiveSessions();
    QString effectiveId = requestedId.trimmed();
    bool fromEnv = false;
    if (effectiveId.isEmpty()) {
        effectiveId = qEnvironmentVariable("QMLTUI_RUNNER_SESSION").trimmed();
        fromEnv = !effectiveId.isEmpty();
    }
    if (!effectiveId.isEmpty()) {
        for (const SessionInfo& s : sessions) {
            if (s.id == effectiveId) {
                if (out) *out = s;
                return true;
            }
        }
        if (error) {
            *error =
                fromEnv
                    ? QStringLiteral("No active session named \"%1\" (from QMLTUI_RUNNER_SESSION). "
                                     "Run `qmltui-runner session list`.")
                          .arg(effectiveId)
                    : QStringLiteral(
                          "No active session named \"%1\". Run `qmltui-runner session list`.")
                          .arg(effectiveId);
        }
        return false;
    }

    if (sessions.isEmpty()) {
        if (error) {
            *error = QStringLiteral(
                "No active sessions. Start one with `qmltui-runner session start -- <app>`.");
        }
        return false;
    }
    for (const SessionInfo& s : sessions) {
        if (s.isDefault) {
            if (out) *out = s;
            return true;
        }
    }
    if (sessions.size() == 1) {
        if (out) *out = sessions.constFirst();
        return true;
    }
    QStringList names;
    for (const SessionInfo& s : sessions)
        names << s.id;
    if (error) {
        *error = QStringLiteral("Multiple sessions are active (%1); specify --session <name>.")
                     .arg(names.join(QStringLiteral(", ")));
    }
    return false;
}

namespace {

bool enterLiveScreen(const QString& title) {
    QByteArray seq("\033[?1049h\033[?25l\033[2J\033[H");
    if (!title.isEmpty()) seq += "\033]0;" + title.toUtf8() + "\033\\";
    return writeLiveStdoutBytes(seq);
}

void leaveLiveScreen() {
    writeLiveStdoutBestEffort(QByteArrayLiteral("\033[0m\033[?7h\033[?25h\033[?1049l"));
}

bool paintLiveFrameEvent(const QJsonObject& ev, const QSize& maxViewport = {},
                         const QString& footerNotice = {}) {
    const QByteArray ansi =
        QByteArray::fromBase64(ev.value(QStringLiteral("ansi")).toString().toLatin1());
    if (ansi.isEmpty()) return !isLiveStopRequested();
    const QByteArray sbAnsi =
        QByteArray::fromBase64(ev.value(QStringLiteral("scrollbackAnsi")).toString().toLatin1());
    return writeLiveStdoutBytes(renderLiveAnsiFrame(ansi, sbAnsi, maxViewport, footerNotice));
}

// Owns the session daemon's event loop, child process, local-socket server,
// watchers, and serialized request queue. Declares m_server last so peer
// sockets are torn down before any controller state they reference.
class SessionDaemonController final : public QObject {
public:
    ~SessionDaemonController() override {
        m_server.disconnect(this);
        if (m_server.isListening()) m_server.close();
        if (m_screenEntered) {
            leaveLiveScreen();
            m_screenEntered = false;
        }
    }

    int run(const QJsonObject& spec, bool foregroundLive) {
        m_foregroundLive = foregroundLive;
        m_sessionId = spec.value(QStringLiteral("id")).toString();
        m_socketName = spec.value(QStringLiteral("socketName")).toString();
        m_regDirPath = spec.value(QStringLiteral("sessionDir")).toString();
        m_readyFile = spec.value(QStringLiteral("readyFile")).toString();
        m_idleTimeoutMs =
            spec.value(QStringLiteral("idleTimeoutMs")).toInt(foregroundLive ? 0 : 300000);

        m_server.setSocketOptions(QLocalServer::UserAccessOption);
        m_server.setMaxPendingConnections(64);
        QLocalServer::removeServer(m_socketName);
        if (!m_server.listen(m_socketName)) {
            return failStartup(QStringLiteral("Cannot listen on session socket %1: %2")
                                   .arg(m_socketName, m_server.errorString()));
        }

        ChildSession::LaunchConfig cfg;
        cfg.program = spec.value(QStringLiteral("program")).toString();
        for (const QJsonValue& arg : spec.value(QStringLiteral("arguments")).toArray())
            cfg.arguments.append(arg.toString());
        cfg.workingDirectory = spec.value(QStringLiteral("workingDirectory")).toString();
        cfg.clock = spec.value(QStringLiteral("clock")).toString(QStringLiteral("real"));
        cfg.columns = spec.value(QStringLiteral("columns")).toInt(80);
        cfg.rows = spec.value(QStringLiteral("rows")).toInt(24);
        cfg.operationTimeoutMs = spec.value(QStringLiteral("operationTimeoutMs")).toInt(2000);
        cfg.startupTimeoutMs = spec.value(QStringLiteral("startupTimeoutMs")).toInt(5000);
        cfg.artifactDir = spec.value(QStringLiteral("artifactDir")).toString();
        cfg.recordPath = spec.value(QStringLiteral("recordPath")).toString();
        cfg.recordMaxIdleMs = spec.value(QStringLiteral("recordMaxIdleMs")).toInt(0);
        cfg.liveStream = foregroundLive;

        m_program = cfg.program;
        m_operationTimeoutMs = cfg.operationTimeoutMs;

        QJsonObject readyInfo;
        QString startError;
        if (!m_child.start(cfg, &readyInfo, &startError)) {
            m_server.close();
            QLocalServer::removeServer(m_socketName);
            return failStartup(startError);
        }

        // If startup requested optional styled/scrollback/tree views, fetch them once now.
        const QJsonObject startInclude = spec.value(QStringLiteral("include")).toObject();
        if (!foregroundLive && (startInclude.value(QStringLiteral("styled")).toBool() ||
                                startInclude.value(QStringLiteral("scrollback")).toBool() ||
                                startInclude.value(QStringLiteral("tree")).toBool())) {
            const QJsonObject extra = m_child.executeCommand(QStringLiteral("frame"), {},
                                                             startInclude, cfg.operationTimeoutMs);
            for (const auto& key : {QStringLiteral("styled"), QStringLiteral("scrollback"),
                                    QStringLiteral("scrollbackStyled"),
                                    QStringLiteral("scrollbackRowCount"), QStringLiteral("tree")}) {
                if (extra.contains(key)) readyInfo.insert(key, extra.value(key));
            }
        }

        ensureSessionRegistryDir(m_regDirPath);
        m_metaPath = QDir(m_regDirPath).filePath(m_sessionId + QStringLiteral(".json"));
        m_defaultPath = QDir(m_regDirPath).filePath(QStringLiteral("default"));

        const QJsonObject metadata{
            {QStringLiteral("id"), m_sessionId},
            {QStringLiteral("socketName"), m_socketName},
            {QStringLiteral("pid"), m_child.pid()},
            {QStringLiteral("daemonPid"), QCoreApplication::applicationPid()},
            {QStringLiteral("program"), cfg.program},
            {QStringLiteral("clock"), m_child.clock()},
            {QStringLiteral("mode"), m_child.mode()},
            {QStringLiteral("viewport"), m_child.viewport()},
            {QStringLiteral("artifacts"), m_child.artifactDirectory()},
            {QStringLiteral("live"), foregroundLive},
            {QStringLiteral("idleTimeoutMs"), m_idleTimeoutMs},
            {QStringLiteral("startedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
        writeJsonFileAtomic(m_metaPath, metadata);
        writeTextFileAtomic(m_defaultPath, m_sessionId);

        readyInfo.insert(QStringLiteral("session"), m_sessionId);
        readyInfo.insert(QStringLiteral("daemonPid"), QCoreApplication::applicationPid());
        writeReadyIfPresent(readyInfo);

        if (foregroundLive) {
            installLiveStopSignalHandlers();
            (void)enterLiveScreen(QStringLiteral("qmltui-runner session: %1").arg(m_sessionId));
            m_screenEntered = true;
            if (!m_child.lastLiveFrameEvent().isEmpty())
                (void)paintLiveFrameEvent(m_child.lastLiveFrameEvent());
        }

        m_childLiveStreamEnabled = foregroundLive;
        m_desiredLiveStream = foregroundLive;
        m_explicitCols = spec.value(QStringLiteral("explicitColumns")).toBool(false);
        m_explicitRows = spec.value(QStringLiteral("explicitRows")).toBool(false);
        m_followHostResize = foregroundLive && (!m_explicitCols || !m_explicitRows);
        m_lastHostSize = QSize(cfg.columns, cfg.rows);

        connect(&m_child, &ChildSession::liveFrameReceived, this, [this](const QJsonObject& ev) {
            if (m_foregroundLive && m_screenEntered) {
                if (!paintLiveFrameEvent(ev) && isLiveStopRequested()) {
                    m_stopRequested = true;
                    if (!m_handlingRequest) {
                        (void)m_child.stop();
                        cleanupAndQuit();
                        return;
                    }
                }
            }
            broadcastToWatchers(ev);
        });

        connect(&m_child, &ChildSession::childExited, this, [this](int, QProcess::ExitStatus) {
            if (!m_handlingRequest) cleanupAndQuit();
        });

        m_idleTimer.setSingleShot(true);
        connect(&m_idleTimer, &QTimer::timeout, this, [this] {
            if (m_handlingRequest) {
                if (m_idleTimeoutMs > 0) m_idleTimer.start(m_idleTimeoutMs);
                return;
            }
            (void)m_child.stop();
            cleanupAndQuit();
        });
        if (m_idleTimeoutMs > 0) m_idleTimer.start(m_idleTimeoutMs);

        if (foregroundLive) {
            m_signalTimer.setInterval(50);
            connect(&m_signalTimer, &QTimer::timeout, this, [this] { onSignalTick(); });
            m_signalTimer.start();
        }

        connect(&m_server, &QLocalServer::newConnection, this, [this] { onNewConnection(); });

        m_loop.exec();
        if (m_screenEntered) {
            leaveLiveScreen();
            m_screenEntered = false;
        }
        return 0;
    }

private:
    struct PendingRequest {
        QPointer<QLocalSocket> client;
        QJsonObject request;
    };

    void writeReadyIfPresent(const QJsonObject& obj) const {
        if (m_readyFile.isEmpty()) return;
        // If `session start` already timed out and destroyed its bootstrap
        // directory, do not recreate it as an orphaned temp folder.
        if (!QFileInfo(QFileInfo(m_readyFile).absolutePath()).isDir()) return;
        writeJsonFileAtomic(m_readyFile, obj);
    }

    int failStartup(const QString& msg) const {
        if (!m_readyFile.isEmpty()) {
            writeReadyIfPresent(
                QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), msg}});
        } else {
            QTextStream(stderr) << "qmltui-runner session: " << msg << '\n';
        }
        return m_foregroundLive ? 2 : 1;
    }

    static void sendReply(QLocalSocket* client, const QJsonObject& reply,
                          bool waitForClientClose = false) {
        if (!client) return;
        if (client->state() != QLocalSocket::ConnectedState) {
            client->deleteLater();
            return;
        }
        const QByteArray out = QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n';
        (void)writeAllToLocalSocket(*client, out, 2000, nullptr);
        if (waitForClientClose) {
            // On Windows named pipes, closing the server end before the client
            // drains the buffer can discard unread reply bytes; wait briefly
            // for the client to disconnect after reading '\n'.
            if (client->state() == QLocalSocket::ConnectedState)
                (void)client->waitForDisconnected(500);
            if (client->state() != QLocalSocket::UnconnectedState) client->disconnectFromServer();
            client->deleteLater();
            return;
        }
        if (client->state() == QLocalSocket::UnconnectedState) {
            client->deleteLater();
            return;
        }
        // Let the client close first once it reads the '\n'-terminated reply,
        // reaping immediately on disconnect or after a fallback timeout.
        QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        auto* closeGuard = new QTimer(client);
        closeGuard->setSingleShot(true);
        QObject::connect(closeGuard, &QTimer::timeout, client, [client] {
            if (client->state() != QLocalSocket::UnconnectedState) client->disconnectFromServer();
            client->deleteLater();
        });
        closeGuard->start(2000);
    }

    void broadcastToWatchers(const QJsonObject& ev) {
        if (m_watchers.isEmpty()) return;
        const QByteArray line = QJsonDocument(ev).toJson(QJsonDocument::Compact) + '\n';
        for (QLocalSocket* w : std::as_const(m_watchers)) {
            if (w && w->state() == QLocalSocket::ConnectedState) {
                w->write(line);
                w->flush();
            }
        }
    }

    void cleanupAndQuit() {
        if (m_shuttingDown) return;
        m_shuttingDown = true;
        m_idleTimer.stop();
        m_signalTimer.stop();
        m_server.disconnect(this);

        while (!m_pendingRequests.isEmpty()) {
            PendingRequest leftover = m_pendingRequests.takeFirst();
            sendReply(leftover.client,
                      QJsonObject{{QStringLiteral("ok"), false},
                                  {QStringLiteral("exited"), true},
                                  {QStringLiteral("error"), QStringLiteral("Session has ended.")}},
                      /*waitForClientClose=*/true);
        }
        broadcastToWatchers(QJsonObject{{QStringLiteral("event"), QStringLiteral("exited")},
                                        {QStringLiteral("session"), m_sessionId}});
        for (QLocalSocket* w : std::as_const(m_watchers)) {
            if (w) {
                w->disconnect(this);
                QDeadlineTimer drainDeadline(500);
                while (w->bytesToWrite() > 0 && !drainDeadline.hasExpired()) {
                    const int rem =
                        static_cast<int>((std::max<qint64>)(1, drainDeadline.remainingTime()));
                    if (!w->waitForBytesWritten((std::min)(rem, 200))) break;
                }
                if (w->state() == QLocalSocket::ConnectedState) (void)w->waitForDisconnected(300);
                if (w->state() != QLocalSocket::UnconnectedState) w->disconnectFromServer();
                w->deleteLater();
            }
        }
        m_watchers.clear();
        if (m_screenEntered) {
            leaveLiveScreen();
            m_screenEntered = false;
            QTextStream(stderr) << "qmltui-runner session: live session \"" << m_sessionId
                                << "\" ended (artifacts: " << m_child.artifactDirectory() << ")\n";
        }
        QFile::remove(m_metaPath);
        if (readTextTrimmed(m_defaultPath) == m_sessionId) QFile::remove(m_defaultPath);
        m_server.close();
        QLocalServer::removeServer(m_socketName);
        QTimer::singleShot(0, &m_loop, &QEventLoop::quit);
    }

    // Serializes all child-process IPC commands one at a time so concurrent
    // CLI invocations never re-enter ChildSession::executeCommand()'s event loop.
    // Always dispatch via a queued invocation so no QLocalSocket
    // readyRead/newConnection frame is on the call stack when a nested
    // QEventLoop runs and deletes a disconnected peer socket.
    void scheduleProcessQueue() {
        if (m_handlingRequest || m_shuttingDown || m_queueScheduled) return;
        m_queueScheduled = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_queueScheduled = false;
                processQueue();
            },
            Qt::QueuedConnection);
    }

    void processQueue() {
        if (m_handlingRequest || m_shuttingDown) return;
        m_handlingRequest = true;

        while (!m_shuttingDown) {
            if (m_stopRequested) {
                m_handlingRequest = false;
                (void)m_child.stop();
                cleanupAndQuit();
                return;
            }

            if (!m_foregroundLive && m_desiredLiveStream != m_childLiveStreamEnabled &&
                m_child.isRunning()) {
                const bool target = m_desiredLiveStream;
                m_childLiveStreamEnabled = target;
                (void)m_child.executeCommand(QStringLiteral("setLiveStream"),
                                             QJsonObject{{QStringLiteral("enabled"), target}}, {},
                                             3000);
                if (target && !m_child.lastLiveFrameEvent().isEmpty()) {
                    broadcastToWatchers(m_child.lastLiveFrameEvent());
                }
                continue;
            }

            if (m_pendingHostResize.isValid() && m_followHostResize && m_child.isRunning()) {
                const QSize target = m_pendingHostResize;
                m_pendingHostResize = QSize();
                m_lastHostSize = target;
                (void)m_child.executeCommand(
                    QStringLiteral("resize"),
                    QJsonObject{{QStringLiteral("columns"), target.width()},
                                {QStringLiteral("rows"), target.height()},
                                {QStringLiteral("record"), false}},
                    QJsonObject{{QStringLiteral("frame"), false}}, m_operationTimeoutMs);
                continue;
            }

            if (m_pendingRequests.isEmpty()) break;
            PendingRequest item = m_pendingRequests.takeFirst();
            if (!item.client) continue;
            if (item.client->state() != QLocalSocket::ConnectedState) {
                item.client->deleteLater();
                continue;
            }

            const QJsonObject& req = item.request;
            const QString cmd = req.value(QStringLiteral("cmd")).toString();
            const QJsonObject args = req.value(QStringLiteral("args")).toObject();
            const QJsonObject include = req.value(QStringLiteral("include")).toObject();
            const int timeoutMs = req.value(QStringLiteral("timeoutMs")).toInt(-1);

            if (m_idleTimeoutMs > 0) m_idleTimer.start(m_idleTimeoutMs);

            QJsonObject reply;
            bool shouldQuit = false;
            if (cmd == QLatin1String("stop")) {
                const QString exportPath = args.value(QStringLiteral("exportPath")).toString();
                if (!exportPath.isEmpty()) {
                    const QString exportedScript = m_child.exportScenarioJs();
                    QString writeErr;
                    if (!writeTextFileAtomic(exportPath, exportedScript, &writeErr)) {
                        reply = QJsonObject{{QStringLiteral("ok"), false},
                                            {QStringLiteral("error"),
                                             QStringLiteral("Cannot write exported scenario %1: %2")
                                                 .arg(exportPath, writeErr)}};
                    }
                }
                if (!reply.contains(QStringLiteral("ok"))) {
                    reply = m_child.stop();
                    reply.insert(QStringLiteral("session"), m_sessionId);
                    if (!exportPath.isEmpty()) reply.insert(QStringLiteral("exported"), exportPath);
                    shouldQuit = true;
                }
            } else {
                if (cmd == QLatin1String("resize")) {
                    m_followHostResize = false;
                    m_pendingHostResize = QSize();
                }
                reply = m_child.executeCommand(cmd, args, include, timeoutMs);
                reply.insert(QStringLiteral("session"), m_sessionId);
                reply.insert(QStringLiteral("artifacts"), m_child.artifactDirectory());
                if (reply.value(QStringLiteral("exited")).toBool()) shouldQuit = true;
            }

            if (m_idleTimeoutMs > 0 && !shouldQuit) m_idleTimer.start(m_idleTimeoutMs);

            const bool exiting = shouldQuit || !m_child.isRunning();
            sendReply(item.client, reply, /*waitForClientClose=*/exiting);

            if (exiting) {
                m_handlingRequest = false;
                cleanupAndQuit();
                return;
            }
        }

        m_handlingRequest = false;
        if (m_stopRequested) {
            (void)m_child.stop();
            cleanupAndQuit();
        } else if (!m_child.isRunning()) {
            cleanupAndQuit();
        }
    }

    void onSignalTick() {
        if (isLiveStopRequested()) {
            m_signalTimer.stop();
            m_stopRequested = true;
            if (!m_handlingRequest) {
                (void)m_child.stop();
                cleanupAndQuit();
            }
            return;
        }
        if (m_followHostResize && !m_shuttingDown && m_child.isRunning() &&
            (++m_resizePollTicks % 3 == 0)) {
            const QSize host = queryHostTerminalSize();
            if (host.isValid()) {
                const QSize target(m_explicitCols ? m_lastHostSize.width() : host.width(),
                                   m_explicitRows ? m_lastHostSize.height() : host.height());
                if (target != m_lastHostSize && target != m_pendingHostResize) {
                    m_pendingHostResize = target;
                    scheduleProcessQueue();
                }
            }
        }
    }

    void dispatchClientRequest(QLocalSocket* client, const QByteArray& rawLine) {
        if (m_shuttingDown) {
            sendReply(client,
                      QJsonObject{{QStringLiteral("ok"), false},
                                  {QStringLiteral("exited"), true},
                                  {QStringLiteral("error"), QStringLiteral("Session has ended.")}},
                      /*waitForClientClose=*/true);
            return;
        }

        QJsonParseError parseErr;
        const QJsonDocument doc = QJsonDocument::fromJson(rawLine.trimmed(), &parseErr);
        if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
            sendReply(
                client,
                QJsonObject{
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"),
                     QStringLiteral("Invalid request JSON: %1").arg(parseErr.errorString())}});
            return;
        }

        const QJsonObject req = doc.object();
        const QString cmd = req.value(QStringLiteral("cmd")).toString();
        const QJsonObject args = req.value(QStringLiteral("args")).toObject();

        // `ping` reads cached daemon/child metadata with zero child IPC so
        // `session list` stays instant even while another command is running.
        if (cmd == QLatin1String("ping")) {
            const bool isPeekPing = args.value(QStringLiteral("peek")).toBool(false);
            if (!isPeekPing && m_idleTimeoutMs > 0) m_idleTimer.start(m_idleTimeoutMs);
            QJsonObject reply = m_child.executeCommand(QStringLiteral("info"));
            reply.insert(QStringLiteral("session"), m_sessionId);
            reply.insert(QStringLiteral("daemonPid"), QCoreApplication::applicationPid());
            reply.insert(QStringLiteral("program"), m_program);
            reply.insert(QStringLiteral("live"), m_foregroundLive);
            reply.insert(QStringLiteral("watchers"), static_cast<int>(m_watchers.size()));
            reply.insert(QStringLiteral("idleTimeoutMs"), m_idleTimeoutMs);
            sendReply(client, reply);
            return;
        }

        if (cmd == QLatin1String("watch")) {
            m_watchers.append(client);
            connect(client, &QLocalSocket::disconnected, this, [this, client] {
                m_watchers.removeAll(client);
                client->deleteLater();
                if (m_watchers.isEmpty() && !m_foregroundLive && m_child.isRunning() &&
                    !m_shuttingDown) {
                    m_desiredLiveStream = false;
                    scheduleProcessQueue();
                }
            });
            m_desiredLiveStream = true;
            if (m_childLiveStreamEnabled) {
                const QJsonObject initial = m_child.lastLiveFrameEvent();
                if (!initial.isEmpty()) {
                    const QByteArray bytes =
                        QJsonDocument(initial).toJson(QJsonDocument::Compact) + '\n';
                    client->write(bytes);
                    client->flush();
                }
            } else {
                scheduleProcessQueue();
            }
            return;
        }

        m_pendingRequests.append(PendingRequest{QPointer<QLocalSocket>(client), req});
        scheduleProcessQueue();
    }

    void onNewConnection() {
        while (QLocalSocket* client = m_server.nextPendingConnection()) {
            auto buffer = std::make_shared<QByteArray>();
            auto handled = std::make_shared<bool>(false);
            auto* readTimeout = new QTimer(client);
            readTimeout->setSingleShot(true);

            const auto finishRead = [this, client, buffer, handled,
                                     readTimeout](bool fromDisconnect) {
                if (*handled) return;
                buffer->append(client->readAll());
                const qsizetype nl = buffer->indexOf('\n');
                if (nl < 0 && !fromDisconnect) return;
                *handled = true;
                readTimeout->stop();
                const QByteArray line = nl >= 0 ? buffer->left(nl) : *buffer;
                if (line.trimmed().isEmpty() && fromDisconnect) {
                    client->deleteLater();
                    return;
                }
                dispatchClientRequest(client, line);
            };

            connect(client, &QLocalSocket::readyRead, this, [finishRead] { finishRead(false); });
            connect(client, &QLocalSocket::disconnected, this, [finishRead] { finishRead(true); });
            connect(readTimeout, &QTimer::timeout, this, [client, handled] {
                if (*handled) return;
                *handled = true;
                sendReply(client,
                          QJsonObject{{QStringLiteral("ok"), false},
                                      {QStringLiteral("error"),
                                       QStringLiteral("Timed out reading request from client.")}});
            });
            readTimeout->start(3000);
            if (client->bytesAvailable() > 0) finishRead(false);
        }
    }

    QString m_sessionId;
    QString m_socketName;
    QString m_regDirPath;
    QString m_metaPath;
    QString m_defaultPath;
    QString m_readyFile;
    QString m_program;
    int m_idleTimeoutMs = 0;
    int m_operationTimeoutMs = 2000;
    bool m_foregroundLive = false;
    bool m_explicitCols = false;
    bool m_explicitRows = false;
    bool m_followHostResize = false;
    bool m_screenEntered = false;
    bool m_shuttingDown = false;
    bool m_handlingRequest = false;
    bool m_stopRequested = false;
    bool m_childLiveStreamEnabled = false;
    bool m_desiredLiveStream = false;
    bool m_queueScheduled = false;
    int m_resizePollTicks = 0;
    QSize m_lastHostSize;
    QSize m_pendingHostResize;
    QList<QLocalSocket*> m_watchers;
    QList<PendingRequest> m_pendingRequests;

    QEventLoop m_loop;
    QTimer m_idleTimer;
    QTimer m_signalTimer;
    ChildSession m_child;
    // Declared last so it (and any child QLocalSockets) are destroyed first.
    QLocalServer m_server;
};

int runSessionDaemonCore(const QJsonObject& spec, bool foregroundLive) {
    SessionDaemonController controller;
    return controller.run(spec, foregroundLive);
}

} // namespace

int runSessionDaemon(const QString& launchSpecPath) {
    const QJsonObject spec = readJsonObjectFile(launchSpecPath);
    QFile::remove(launchSpecPath);
    if (spec.isEmpty()) {
        QTextStream(stderr) << "qmltui-runner: invalid session daemon launch specification.\n";
        return 2;
    }
    return runSessionDaemonCore(spec, /*foregroundLive=*/false);
}

int runLiveSessionDaemon(const QJsonObject& launchSpec) {
    return runSessionDaemonCore(launchSpec, /*foregroundLive=*/true);
}

int runSessionWatch(const SessionInfo& session, bool fitToTerminal) {
    int sessionCols = session.viewport.value(QStringLiteral("columns")).toInt(0);
    int sessionRows = session.viewport.value(QStringLiteral("rows")).toInt(0);
    QSize lastHostSize = queryHostTerminalSize();

    const auto requestFitResize = [&](const QSize& targetSize) {
        QJsonObject resizeReply;
        QString resizeErr;
        const QJsonObject resizeReq{
            {QStringLiteral("cmd"), QStringLiteral("resize")},
            {QStringLiteral("args"), QJsonObject{{QStringLiteral("columns"), targetSize.width()},
                                                 {QStringLiteral("rows"), targetSize.height()},
                                                 {QStringLiteral("record"), false}}},
            {QStringLiteral("include"), QJsonObject{{QStringLiteral("frame"), false}}}};
        if (sendSessionRequest(session.socketName, resizeReq, &resizeReply, &resizeErr, 3000) &&
            resizeReply.value(QStringLiteral("ok")).toBool()) {
            sessionCols = targetSize.width();
            sessionRows = targetSize.height();
        } else {
            const QString reason = !resizeErr.isEmpty()
                                       ? resizeErr
                                       : resizeReply.value(QStringLiteral("error"))
                                             .toString(QStringLiteral("resize request failed"));
            QTextStream errOut(stderr);
            errOut << "qmltui-runner session: warning: --fit resize to " << targetSize.width()
                   << 'x' << targetSize.height() << " failed: " << reason << '\n';
            errOut.flush();
        }
    };

    if (fitToTerminal) {
        if (lastHostSize.isValid()) {
            if (lastHostSize.width() != sessionCols || lastHostSize.height() != sessionRows)
                requestFitResize(lastHostSize);
        } else {
            QTextStream errOut(stderr);
            errOut << "qmltui-runner session: warning: --fit ignored because terminal dimensions "
                      "could not be queried.\n";
            errOut.flush();
        }
    } else if (lastHostSize.isValid() && sessionCols > 0 && sessionRows > 0 &&
               (lastHostSize.width() < sessionCols || lastHostSize.height() < sessionRows)) {
        QTextStream errOut(stderr);
        errOut << "qmltui-runner session: warning: session viewport is " << sessionCols << 'x'
               << sessionRows << ", current terminal is " << lastHostSize.width() << 'x'
               << lastHostSize.height()
               << " -- resize terminal (or pass --fit) for unclipped output\n";
        errOut.flush();
    }

    std::unique_ptr<QLocalSocket> socketPtr;
    QString connErr;
    if (!connectLocalSocket(&socketPtr, session.socketName, 2000, &connErr)) {
        QTextStream(stderr) << "qmltui-runner session: cannot attach to \"" << session.id
                            << "\": " << connErr << '\n';
        return 2;
    }
    QLocalSocket& socket = *socketPtr;
    const QByteArray req = QByteArrayLiteral("{\"cmd\":\"watch\"}\n");
    QString writeErr;
    if (!writeAllToLocalSocket(socket, req, 2000, &writeErr)) {
        QTextStream(stderr) << "qmltui-runner session: failed to subscribe to \"" << session.id
                            << "\": " << writeErr << '\n';
        return 2;
    }

    installLiveStopSignalHandlers();
    (void)enterLiveScreen(QStringLiteral("qmltui-runner watch: %1").arg(session.id));

    QJsonObject lastFrameEvent;
    const auto paintWatchedFrame = [&](const QJsonObject& ev, const QSize& ttySize) -> bool {
        const QJsonObject vp = ev.value(QStringLiteral("viewport")).toObject();
        const int frameCols = vp.value(QStringLiteral("columns")).toInt(sessionCols);
        const int frameRows = vp.value(QStringLiteral("rows")).toInt(sessionRows);
        if (ttySize.isValid() && frameCols > 0 && frameRows > 0 &&
            (ttySize.width() < frameCols || ttySize.height() < frameRows)) {
            const QString notice =
                QStringLiteral(" Session viewport is %1x%2, current terminal is %3x%4 -- "
                               "resize terminal or pass --fit ")
                    .arg(frameCols)
                    .arg(frameRows)
                    .arg(ttySize.width())
                    .arg(ttySize.height());
            return paintLiveFrameEvent(ev, ttySize, notice);
        }
        return paintLiveFrameEvent(ev);
    };

    QEventLoop loop;
    QByteArray buffer;
    QObject::connect(&socket, &QLocalSocket::readyRead, &loop, [&] {
        buffer.append(socket.readAll());
        qsizetype nl = -1;
        while ((nl = buffer.indexOf('\n')) >= 0) {
            const QByteArray line = buffer.left(nl).trimmed();
            buffer.remove(0, nl + 1);
            if (line.isEmpty()) continue;
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (!doc.isObject()) continue;
            const QJsonObject obj = doc.object();
            const QString ev = obj.value(QStringLiteral("event")).toString();
            if (ev == QLatin1String("frame")) {
                lastFrameEvent = obj;
                if (!paintWatchedFrame(obj, lastHostSize) && isLiveStopRequested()) {
                    loop.quit();
                    return;
                }
            } else if (ev == QLatin1String("exited")) {
                loop.quit();
                return;
            }
        }
    });
    QObject::connect(&socket, &QLocalSocket::disconnected, &loop, &QEventLoop::quit);

    QTimer signalTimer;
    signalTimer.setInterval(50);
    int resizePollTicks = 0;
    QObject::connect(&signalTimer, &QTimer::timeout, &loop, [&] {
        if (isLiveStopRequested()) {
            loop.quit();
            return;
        }
        if (++resizePollTicks % 2 == 0) {
            const QSize currentHost = queryHostTerminalSize();
            if (currentHost.isValid() && currentHost != lastHostSize) {
                lastHostSize = currentHost;
                if (fitToTerminal) {
                    requestFitResize(currentHost);
                } else if (!lastFrameEvent.isEmpty() &&
                           !paintWatchedFrame(lastFrameEvent, lastHostSize) &&
                           isLiveStopRequested()) {
                    loop.quit();
                    return;
                }
            }
        }
    });
    signalTimer.start();

    if (!isLiveStopRequested()) loop.exec();
    signalTimer.stop();
    socket.disconnectFromServer();
    leaveLiveScreen();
    return 0;
}

#endif // QMLTUI_RUNNER_HAS_SESSION_DAEMON

} // namespace qmltui::runner_cli
