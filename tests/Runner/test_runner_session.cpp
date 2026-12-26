#include "Formatters.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <cstdio>
#include <iostream>
#include <string>

namespace {

QString launcherBinary() {
    return qEnvironmentVariable("QMLTUI_TEST_LAUNCHER",
                                QStringLiteral(QMLTUI_DEFAULT_TEST_LAUNCHER));
}

QString fixtureBinary() {
    return qEnvironmentVariable("QMLTUI_TEST_FIXTURE", QStringLiteral(QMLTUI_DEFAULT_TEST_FIXTURE));
}

QProcessEnvironment baseEnv(const QString& sessionDir) {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString importPath = QStringLiteral(QMLTUI_DEFAULT_QML_IMPORT_PATH);
    if (!env.contains(QStringLiteral("QML_IMPORT_PATH")))
        env.insert(QStringLiteral("QML_IMPORT_PATH"), importPath);
    if (!env.contains(QStringLiteral("QML2_IMPORT_PATH")))
        env.insert(QStringLiteral("QML2_IMPORT_PATH"), importPath);
    if (!sessionDir.isEmpty()) env.insert(QStringLiteral("QMLTUI_RUNNER_SESSION_DIR"), sessionDir);
    return env;
}

QJsonObject parseLastJsonLine(const QByteArray& output) {
    const QList<QByteArray> lines = output.trimmed().split('\n');
    for (qsizetype i = lines.size() - 1; i >= 0; --i) {
        const QJsonDocument doc = QJsonDocument::fromJson(lines.at(i).trimmed());
        if (doc.isObject()) return doc.object();
    }
    return {};
}

bool readJsonLineFromProcess(QProcess& process, QByteArray& buffer, QJsonObject* out,
                             int timeoutMs = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        const qsizetype nl = buffer.indexOf('\n');
        if (nl >= 0) {
            const QByteArray line = buffer.left(nl).trimmed();
            buffer.remove(0, nl + 1);
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (doc.isObject()) {
                if (out) *out = doc.object();
                return true;
            }
            continue;
        }
        if (process.bytesAvailable() > 0 || process.waitForReadyRead(100)) {
            buffer.append(process.readAllStandardOutput());
            continue;
        }
        if (process.state() == QProcess::NotRunning) {
            buffer.append(process.readAllStandardOutput());
            const qsizetype nlAfter = buffer.indexOf('\n');
            if (nlAfter >= 0) {
                const QByteArray line = buffer.left(nlAfter).trimmed();
                buffer.remove(0, nlAfter + 1);
                const QJsonDocument doc = QJsonDocument::fromJson(line);
                if (doc.isObject()) {
                    if (out) *out = doc.object();
                    return true;
                }
            }
            return false;
        }
    }
    return false;
}

int runSessionPeer(const QStringList& args) {
    const QString behavior = args.value(2);
    if (behavior == QLatin1String("early-exit")) return 42;
    if (behavior == QLatin1String("legacy-ansi")) {
        const QByteArray seq = QByteArrayLiteral("\x1b[?1049h\x1b[?25l\x1b[c");
        std::fwrite(seq.constData(), 1, static_cast<size_t>(seq.size()), stdout);
        std::fflush(stdout);
        QThread::sleep(5);
        return 0;
    }
    if (behavior == QLatin1String("non-interactive-ack") ||
        behavior == QLatin1String("legacy-ack")) {
        QSaveFile ack(qEnvironmentVariable("QMLTUI_RUNNER_HANDSHAKE_PATH"));
        QJsonObject payload{
            {QStringLiteral("protocolVersion"), 1},
            {QStringLiteral("token"), qEnvironmentVariable("QMLTUI_RUNNER_HANDSHAKE_TOKEN")},
            {QStringLiteral("pid"), QCoreApplication::applicationPid()}};
        if (behavior == QLatin1String("non-interactive-ack")) {
            payload.insert(QStringLiteral("mode"), QStringLiteral("embedded"));
            payload.insert(QStringLiteral("interactive"), false);
        }
        if (!ack.open(QIODevice::WriteOnly)) return 99;
        ack.write(QJsonDocument(payload).toJson(QJsonDocument::Compact));
        if (!ack.commit()) return 99;
        if (behavior == QLatin1String("non-interactive-ack")) QThread::sleep(5);
        return 0;
    }
    if (behavior == QLatin1String("dirty-startup")) {
        QSaveFile ack(qEnvironmentVariable("QMLTUI_RUNNER_HANDSHAKE_PATH"));
        const QJsonObject payload{
            {QStringLiteral("protocolVersion"), 1},
            {QStringLiteral("token"), qEnvironmentVariable("QMLTUI_RUNNER_HANDSHAKE_TOKEN")},
            {QStringLiteral("pid"), QCoreApplication::applicationPid()},
            {QStringLiteral("mode"), QStringLiteral("interactive")},
            {QStringLiteral("interactive"), true}};
        if (!ack.open(QIODevice::WriteOnly)) return 99;
        ack.write(QJsonDocument(payload).toJson(QJsonDocument::Compact));
        if (!ack.commit()) return 99;

        const QByteArray prefix =
            QByteArrayLiteral("QMLTUI_IPC_") + qgetenv("QMLTUI_RUNNER_SESSION_TOKEN") + ':';
        const auto send = [&](const QJsonObject& obj) {
            const QByteArray line =
                prefix + QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
            std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
            std::fflush(stdout);
        };
        send(QJsonObject{{QStringLiteral("event"), QStringLiteral("ready")},
                         {QStringLiteral("protocolVersion"), 1},
                         {QStringLiteral("pid"), QCoreApplication::applicationPid()},
                         {QStringLiteral("mode"), QStringLiteral("AltScreen")},
                         {QStringLiteral("clock"), QStringLiteral("virtual")},
                         {QStringLiteral("viewport"), QJsonObject{{QStringLiteral("columns"), 80},
                                                                  {QStringLiteral("rows"), 24}}},
                         {QStringLiteral("frame"), QStringLiteral("DIRTY STARTUP")},
                         {QStringLiteral("frameCount"), 1},
                         {QStringLiteral("frameStats"),
                          QJsonObject{{QStringLiteral("frames"), 1},
                                      {QStringLiteral("dirtyDuringPaint"), 2},
                                      {QStringLiteral("dirtyDuringPaintTotal"), 2}}}});
        std::string line;
        while (std::getline(std::cin, line)) {
            const QJsonObject req =
                QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
            const QString cmd = req.value(QStringLiteral("cmd")).toString();
            const QJsonValue id = req.value(QStringLiteral("id"));
            if (cmd == QLatin1String("close")) {
                send(QJsonObject{{QStringLiteral("id"), id},
                                 {QStringLiteral("ok"), true},
                                 {QStringLiteral("closed"), true}});
                break;
            }
            send(QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("ok"), true}});
        }
        return 0;
    }
    return 98;
}

#if QMLTUI_RUNNER_HAS_SESSION_DAEMON
// Keep the raw Python harness out of RunnerSessionTest's class body so Qt 6.12's
// moc does not trip on unbalanced '[' inside raw string escape sequences.
QString ptyWatchScript() {
    return QStringLiteral(R"PY(
import fcntl, os, pty, select, signal, struct, subprocess, sys, termios, time

launcher, session_dir, session_id = sys.argv[1], sys.argv[2], sys.argv[3]
mode = sys.argv[4]
init_cols, init_rows = int(sys.argv[5]), int(sys.argv[6])
next_cols, next_rows = int(sys.argv[7]), int(sys.argv[8])

master, slave = pty.openpty()
def set_size(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))

set_size(slave, init_rows, init_cols)
env = os.environ.copy()
env["QMLTUI_RUNNER_SESSION_DIR"] = session_dir
cmd = [launcher, "session", "watch", "--session", session_id]
if mode == "fit":
    cmd.append("--fit")

proc = subprocess.Popen(cmd, stdin=slave, stdout=slave, stderr=slave, env=env, close_fds=True)
os.close(slave)

def read_until(needle, timeout=4.0):
    buf = b""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        r, _, _ = select.select([master], [], [], 0.05)
        if r:
            try:
                chunk = os.read(master, 65536)
                if not chunk:
                    break
                buf += chunk
                # Drain through the end of the synchronized frame (?2026l) so smaller
                # PTY read chunks (e.g. 1024 bytes on macOS) cannot split a frame mid-way.
                idx = buf.find(needle)
                if idx >= 0 and b"\x1b[?2026l" in buf[idx:]:
                    return buf
            except OSError:
                break
    return buf

if mode == "warn":
    phase1 = read_until(b"Session viewport is 100x30, current terminal is 60x16")
    set_size(master, next_rows, next_cols)
    phase2 = read_until(b"EDGE")
    proc.send_signal(signal.SIGINT)
    proc.wait(timeout=4)
    os.close(master)
    assert b"warning: session viewport is 100x30, current terminal is 60x16" in phase1, phase1
    assert b"Session viewport is 100x30, current terminal is 60x16" in phase1, phase1
    assert b"TESTRUNNER FIXTURE" in phase1, phase1
    assert b"EDGE" not in phase1, phase1
    assert b"\x1b[?7l" in phase1, phase1
    assert b"SIZE: 100x30" in phase2 and b"EDGE" in phase2 and b"current terminal is" not in phase2, phase2
elif mode == "fit":
    phase1 = read_until(b"SIZE: 72x20")
    set_size(master, next_rows, next_cols)
    phase2 = read_until(b"SIZE: 84x22")
    proc.send_signal(signal.SIGINT)
    proc.wait(timeout=4)
    os.close(master)
    assert b"SIZE: 72x20" in phase1, phase1
    assert b"SIZE: 84x22" in phase2, phase2
elif mode == "stalled_sigint":
    # Do not drain `master` while pushing multiple full ANSI frames so the PTY
    # buffer fills and write(STDOUT_FILENO) blocks; SIGINT must still unwind cleanly.
    time.sleep(0.15)
    for step in (["press", "k"], ["resize", "100", "31"], ["resize", "100", "30"],
                 ["press", "h"], ["resize", "100", "31"], ["resize", "100", "30"]):
        subprocess.run([launcher, "session", *step, "--session", session_id, "--quiet"],
                       env=env, check=True)
    time.sleep(0.15)
    proc.send_signal(signal.SIGINT)
    rc = proc.wait(timeout=3)
    os.close(master)
    assert rc == 0, f"expected clean SIGINT exit 0, got {rc}"
)PY");
}
#endif

} // namespace

class RunnerSessionTest : public QObject {
    Q_OBJECT

    struct CmdResult {
        int code = -1;
        QByteArray out;
        QByteArray err;
    };

    CmdResult runLauncher(const QStringList& args, const QString& sessionDir,
                          const QMap<QString, QString>& extraEnv = {}) {
        QProcess proc;
        QProcessEnvironment env = baseEnv(sessionDir);
        for (auto it = extraEnv.cbegin(); it != extraEnv.cend(); ++it)
            env.insert(it.key(), it.value());
        proc.setProcessEnvironment(env);
        proc.start(launcherBinary(), args);
        if (!proc.waitForStarted(5000)) return {-100, {}, proc.errorString().toUtf8()};
        if (!proc.waitForFinished(20000)) {
            proc.kill();
            proc.waitForFinished(1000);
            return {-101, proc.readAllStandardOutput(), proc.readAllStandardError()};
        }
        return {proc.exitStatus() == QProcess::NormalExit ? proc.exitCode() : -102,
                proc.readAllStandardOutput(), proc.readAllStandardError()};
    }

    bool waitForSessionCount(const QString& sessionDir, int expected, int timeoutMs = 5000) {
        QDeadlineTimer deadline(timeoutMs);
        while (!deadline.hasExpired()) {
            const auto listed = runLauncher(
                {QStringLiteral("session"), QStringLiteral("list"), QStringLiteral("--json")},
                sessionDir);
            if (listed.code == 0 &&
                parseLastJsonLine(listed.out).value(QStringLiteral("sessions")).toArray().size() ==
                    expected) {
                return true;
            }
            QThread::msleep(25);
        }
        return false;
    }

    bool waitForWatcherCount(const QString& sessionDir, const QString& session, int expected,
                             int timeoutMs = 5000) {
        QDeadlineTimer deadline(timeoutMs);
        while (!deadline.hasExpired()) {
            const auto st =
                runLauncher({QStringLiteral("s"), QStringLiteral("status"),
                             QStringLiteral("--session"), session, QStringLiteral("--json")},
                            sessionDir);
            if (st.code == 0 &&
                parseLastJsonLine(st.out).value(QStringLiteral("watchers")).toInt(-1) == expected) {
                return true;
            }
            QThread::msleep(25);
        }
        return false;
    }

    bool waitForProcessOutput(QProcess& proc, QByteArray& buffer, QByteArrayView needle,
                              bool readStderr = false, int timeoutMs = 5000) {
        QDeadlineTimer deadline(timeoutMs);
        auto drain = [&] {
            buffer.append(readStderr ? proc.readAllStandardError() : proc.readAllStandardOutput());
        };
        drain();
        while (!deadline.hasExpired() && !buffer.contains(needle)) {
            proc.waitForReadyRead(100);
            drain();
        }
        return buffer.contains(needle);
    }

private slots:
    void interactiveStdioProtocol() {
        QTemporaryDir artifactParent;
        QVERIFY(artifactParent.isValid());
        const QString artifacts = artifactParent.filePath(QStringLiteral("stdio-artifacts"));

        QProcess proc;
        proc.setProcessEnvironment(baseEnv({}));
        proc.start(launcherBinary(),
                   {QStringLiteral("--interactive"), QStringLiteral("--clock"),
                    QStringLiteral("virtual"), QStringLiteral("--columns"), QStringLiteral("80"),
                    QStringLiteral("--rows"), QStringLiteral("24"), QStringLiteral("--artifacts"),
                    artifacts, QStringLiteral("--"), fixtureBinary()});
        QVERIFY2(proc.waitForStarted(5000), qPrintable(proc.errorString()));

        QByteArray buf;
        QJsonObject ready;
        QVERIFY2(readJsonLineFromProcess(proc, buf, &ready, 8000),
                 qPrintable(QString::fromUtf8(proc.readAllStandardError())));
        QCOMPARE(ready.value(QStringLiteral("event")).toString(), QStringLiteral("ready"));
        QCOMPARE(ready.value(QStringLiteral("protocolVersion")).toInt(), 1);
        QVERIFY(ready.value(QStringLiteral("frame"))
                    .toString()
                    .contains(QStringLiteral("TESTRUNNER FIXTURE")));

        const auto sendCmd = [&](const QJsonObject& req, QJsonObject* reply,
                                 int timeoutMs = 5000) -> bool {
            const QByteArray payload = QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n';
            if (proc.write(payload) != payload.size()) return false;
            return readJsonLineFromProcess(proc, buf, reply, timeoutMs);
        };

        // 1. Mutating key press
        QJsonObject reply;
        QVERIFY(sendCmd(QJsonObject{{QStringLiteral("id"), 1},
                                    {QStringLiteral("cmd"), QStringLiteral("press")},
                                    {QStringLiteral("args"),
                                     QJsonObject{{QStringLiteral("key"), QStringLiteral("k")}}}},
                        &reply));
        QCOMPARE(reply.value(QStringLiteral("id")).toInt(), 1);
        QVERIFY(reply.value(QStringLiteral("ok")).toBool());
        QVERIFY(reply.value(QStringLiteral("frame"))
                    .toString()
                    .contains(QStringLiteral("STATUS: KEY K")));

        // 2. Recoverable command failure must NOT kill the app
        QVERIFY(sendCmd(QJsonObject{{QStringLiteral("id"), 2},
                                    {QStringLiteral("cmd"), QStringLiteral("clickText")},
                                    {QStringLiteral("args"),
                                     QJsonObject{{QStringLiteral("text"),
                                                  QStringLiteral("NONEXISTENT_LABEL")}}}},
                        &reply));
        QCOMPARE(reply.value(QStringLiteral("id")).toInt(), 2);
        QVERIFY(!reply.value(QStringLiteral("ok")).toBool());
        QVERIFY(reply.value(QStringLiteral("error"))
                    .toString()
                    .contains(QStringLiteral("was not found")));

        // 3. Hard JS watchdog interrupts runaway loop and keeps app alive
        QVERIFY(sendCmd(
            QJsonObject{{QStringLiteral("id"), 3},
                        {QStringLiteral("cmd"), QStringLiteral("eval")},
                        {QStringLiteral("timeoutMs"), 300},
                        {QStringLiteral("args"),
                         QJsonObject{{QStringLiteral("code"), QStringLiteral("while (true) {}")}}}},
            &reply, 6000));
        QCOMPARE(reply.value(QStringLiteral("id")).toInt(), 3);
        QVERIFY(!reply.value(QStringLiteral("ok")).toBool());
        QVERIFY(reply.value(QStringLiteral("error"))
                    .toString()
                    .contains(QStringLiteral("interrupted")));

        // 4. App still responds after hard watchdog interruption
        QVERIFY(sendCmd(QJsonObject{{QStringLiteral("id"), 4},
                                    {QStringLiteral("cmd"), QStringLiteral("eval")},
                                    {QStringLiteral("args"),
                                     QJsonObject{{QStringLiteral("code"),
                                                  QStringLiteral("app.size().columns")}}}},
                        &reply));
        QVERIFY(reply.value(QStringLiteral("ok")).toBool());
        QCOMPARE(reply.value(QStringLiteral("result")).toInt(), 80);

        // 5. Clean close writes result.json
        QVERIFY(sendCmd(QJsonObject{{QStringLiteral("id"), 5},
                                    {QStringLiteral("cmd"), QStringLiteral("close")}},
                        &reply));
        QVERIFY(reply.value(QStringLiteral("ok")).toBool());
        QVERIFY(proc.waitForFinished(5000));
        QCOMPARE(proc.exitCode(), 0);

        QFile resultFile(QDir(artifacts).filePath(QStringLiteral("result.json")));
        QVERIFY(resultFile.open(QIODevice::ReadOnly));
        const QJsonObject resultJson = QJsonDocument::fromJson(resultFile.readAll()).object();
        QCOMPARE(resultJson.value(QStringLiteral("mode")).toString(),
                 QStringLiteral("interactive"));
        QCOMPARE(resultJson.value(QStringLiteral("status")).toString(), QStringLiteral("passed"));
    }

#if QMLTUI_RUNNER_HAS_SESSION_DAEMON
    void sessionFullWorkflowAndExport() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));

        // Start session
        const auto started = runLauncher(
            {QStringLiteral("session"), QStringLiteral("start"), QStringLiteral("--name"),
             QStringLiteral("work"), QStringLiteral("--clock"), QStringLiteral("virtual"),
             QStringLiteral("--columns"), QStringLiteral("80"), QStringLiteral("--rows"),
             QStringLiteral("24"), QStringLiteral("--"), fixtureBinary()},
            sessionDir);
        QCOMPARE(started.code, 0);
        QVERIFY2(started.out.contains("Session: work"), qPrintable(QString::fromUtf8(started.out)));
        QVERIFY(started.out.contains("TESTRUNNER FIXTURE"));
        QVERIFY(started.out.contains("0123456789")); // default ruler ON

        // List shows work as default
        const auto listed = runLauncher(
            {QStringLiteral("session"), QStringLiteral("list"), QStringLiteral("--json")},
            sessionDir);
        QCOMPARE(listed.code, 0);
        const QJsonObject listJson = parseLastJsonLine(listed.out);
        QCOMPARE(listJson.value(QStringLiteral("sessions")).toArray().size(), 1);
        QCOMPARE(listJson.value(QStringLiteral("sessions"))
                     .toArray()
                     .at(0)
                     .toObject()
                     .value(QStringLiteral("id"))
                     .toString(),
                 QStringLiteral("work"));

        // Inspect QML item tree (hidden omitted by default, shown with --include-hidden)
        const auto treeDefault =
            runLauncher({QStringLiteral("session"), QStringLiteral("tree")}, sessionDir);
        QCOMPARE(treeDefault.code, 0);
        QVERIFY(treeDefault.out.contains("#statusText"));
        QVERIFY(!treeDefault.out.contains("#hiddenMarker"));

        const auto treeHidden = runLauncher(
            {QStringLiteral("session"), QStringLiteral("tree"), QStringLiteral("--include-hidden")},
            sessionDir);
        QCOMPARE(treeHidden.code, 0);
        QVERIFY(treeHidden.out.contains("#hiddenMarker"));
        QVERIFY(treeHidden.out.contains("[hidden]"));

        // Press key + virtual clock animation (while root has focus before focusing TextInput)
        QCOMPARE(
            runLauncher({QStringLiteral("session"), QStringLiteral("press"), QStringLiteral("k")},
                        sessionDir)
                .code,
            0);
        QCOMPARE(
            runLauncher({QStringLiteral("session"), QStringLiteral("press"), QStringLiteral("a")},
                        sessionDir)
                .code,
            0);
        const auto advanced = runLauncher(
            {QStringLiteral("session"), QStringLiteral("advance"), QStringLiteral("450")},
            sessionDir);
        QCOMPARE(advanced.code, 0);
        QVERIFY(advanced.out.contains("virtualTime=450ms"));

        const auto barRect = runLauncher({QStringLiteral("session"), QStringLiteral("item-rect"),
                                          QStringLiteral("bar"), QStringLiteral("--json")},
                                         sessionDir);
        QCOMPARE(barRect.code, 0);
        QCOMPARE(parseLastJsonLine(barRect.out)
                     .value(QStringLiteral("result"))
                     .toObject()
                     .value(QStringLiteral("width"))
                     .toInt(),
                 24);

        // Focus TextInput + type text
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("click"),
                              QStringLiteral("5"), QStringLiteral("5")},
                             sessionDir)
                     .code,
                 0);
        const auto typed = runLauncher(
            {QStringLiteral("session"), QStringLiteral("type"), QStringLiteral("hello")},
            sessionDir);
        QCOMPARE(typed.code, 0);
        QVERIFY(typed.out.contains("INPUT: hello"));

        // Tree reflects ACTIVE FOCUS on TextInput
        const auto focusedTree =
            runLauncher({QStringLiteral("session"), QStringLiteral("tree")}, sessionDir);
        QCOMPARE(focusedTree.code, 0);
        QVERIFY(focusedTree.out.contains("TextInput"));
        QVERIFY(focusedTree.out.contains("[ACTIVE FOCUS]"));

        // Recoverable error exits 1 but keeps the session alive
        const auto badClick = runLauncher({QStringLiteral("session"), QStringLiteral("click-text"),
                                           QStringLiteral("DOES_NOT_EXIST")},
                                          sessionDir);
        QCOMPARE(badClick.code, 1);
        QVERIFY(badClick.out.contains("Error:"));
        QVERIFY(badClick.out.contains("INPUT: hello"));

        // Negative delta argument on scroll parses cleanly (not rejected as flag)
        const auto scrolled =
            runLauncher({QStringLiteral("session"), QStringLiteral("scroll"), QStringLiteral("10"),
                         QStringLiteral("5"), QStringLiteral("0"), QStringLiteral("-1")},
                        sessionDir);
        QCOMPARE(scrolled.code, 0);

        // Resize viewport
        const auto resized = runLauncher({QStringLiteral("session"), QStringLiteral("resize"),
                                          QStringLiteral("90"), QStringLiteral("26")},
                                         sessionDir);
        QCOMPARE(resized.code, 0);
        QVERIFY(resized.out.contains("SIZE: 90x26"));

        // Styled frame inspection
        const auto styled = runLauncher(
            {QStringLiteral("session"), QStringLiteral("frame"), QStringLiteral("--styled")},
            sessionDir);
        QCOMPARE(styled.code, 0);
        QVERIFY(styled.out.contains("--- Styles ---"));
        QVERIFY(styled.out.contains("fg=#"));

        // Eval expression returns result
        const auto evalRes =
            runLauncher({QStringLiteral("session"), QStringLiteral("eval"),
                         QStringLiteral("app.expectText(\"INPUT: hello\"); app.size().columns;"),
                         QStringLiteral("--json")},
                        sessionDir);
        QCOMPARE(evalRes.code, 0);
        const QJsonObject evalObj = parseLastJsonLine(evalRes.out);
        QVERIFY(evalObj.value(QStringLiteral("ok")).toBool());

        // Export scenario to .js and verify failed/read-only steps are excluded
        const QString exportedPath = temp.filePath(QStringLiteral("exported_flow.js"));
        const auto exported = runLauncher({QStringLiteral("session"), QStringLiteral("export"),
                                           QStringLiteral("-o"), exportedPath},
                                          sessionDir);
        QCOMPARE(exported.code, 0);
        QFile exportedFile(exportedPath);
        QVERIFY(exportedFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString script = QString::fromUtf8(exportedFile.readAll());
        QVERIFY(script.contains(QStringLiteral("/** @param {Runner} app */")));
        QVERIFY(script.contains(QStringLiteral("app.press(\"k\");")));
        QVERIFY(script.contains(QStringLiteral("app.typeText(\"hello\");")));
        QVERIFY(script.contains(QStringLiteral("app.advanceTime(450);")));
        QVERIFY(script.contains(QStringLiteral("app.resize(90, 26);")));
        QVERIFY(!script.contains(QStringLiteral("DOES_NOT_EXIST")));

        // Stop session
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("stop")}, sessionDir).code,
                 0);

        // Replay the exported .js script via batch qmltui-runner to prove it passes!
        const QString replayArtifacts = temp.filePath(QStringLiteral("replay-artifacts"));
        const auto replay =
            runLauncher({QStringLiteral("--clock"), QStringLiteral("virtual"),
                         QStringLiteral("--script"), exportedPath, QStringLiteral("--artifacts"),
                         replayArtifacts, QStringLiteral("--"), fixtureBinary()},
                        sessionDir);
        QCOMPARE(replay.code, 0);
        QFile finalFrame(QDir(replayArtifacts).filePath(QStringLiteral("final.txt")));
        QVERIFY(finalFrame.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString finalText = QString::fromUtf8(finalFrame.readAll());
        QVERIFY(finalText.contains(QStringLiteral("INPUT: hello")));
        QVERIFY(finalText.contains(QStringLiteral("SIZE: 90x26")));
    }

    void sessionSelfQuit() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));

        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("start"),
                              QStringLiteral("--name"), QStringLiteral("quitter"),
                              QStringLiteral("--clock"), QStringLiteral("virtual"),
                              QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 0);

        // Pressing 'q' triggers Qt.quit() in Fixture.qml.
        const auto quitRes = runLauncher({QStringLiteral("session"), QStringLiteral("press"),
                                          QStringLiteral("q"), QStringLiteral("--json")},
                                         sessionDir);
        QCOMPARE(quitRes.code, 0);
        const QJsonObject obj = parseLastJsonLine(quitRes.out);
        QVERIFY(obj.value(QStringLiteral("ok")).toBool());
        QVERIFY(obj.value(QStringLiteral("exited")).toBool());
        QCOMPARE(obj.value(QStringLiteral("exitCode")).toInt(), 0);
        QCOMPARE(obj.value(QStringLiteral("exitStatus")).toString(), QStringLiteral("normal"));

        // Daemon cleans up automatically after child exits.
        QVERIFY(waitForSessionCount(sessionDir, 0));
    }

    void sessionInlineScrollback() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));

        const auto started = runLauncher(
            {QStringLiteral("session"), QStringLiteral("start"), QStringLiteral("--name"),
             QStringLiteral("inline"), QStringLiteral("--clock"), QStringLiteral("virtual"),
             QStringLiteral("--columns"), QStringLiteral("80"), QStringLiteral("--rows"),
             QStringLiteral("12"), QStringLiteral("--"), fixtureBinary(),
             QStringLiteral("--fixture=inline")},
            sessionDir);
        QCOMPARE(started.code, 0);
        QVERIFY(started.out.contains("mode=Inline"));

        QCOMPARE(
            runLauncher({QStringLiteral("session"), QStringLiteral("press"), QStringLiteral("F1")},
                        sessionDir)
                .code,
            0);
        QCOMPARE(
            runLauncher({QStringLiteral("session"), QStringLiteral("press"), QStringLiteral("F3")},
                        sessionDir)
                .code,
            0);

        const auto sb = runLauncher(
            {QStringLiteral("session"), QStringLiteral("scrollback"), QStringLiteral("--styled")},
            sessionDir);
        QCOMPARE(sb.code, 0);
        QVERIFY(sb.out.contains("MODEL ROW 0"));
        QVERIFY(sb.out.contains("STYLED ROW"));
        QVERIFY(sb.out.contains("bold"));

        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("stop")}, sessionDir).code,
                 0);
    }

    void sessionRecordingCast() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        const QString artifacts = temp.filePath(QStringLiteral("cast-artifacts"));

        QCOMPARE(runLauncher(
                     {QStringLiteral("session"), QStringLiteral("start"), QStringLiteral("--name"),
                      QStringLiteral("rec"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                      QStringLiteral("--artifacts"), artifacts, QStringLiteral("--record"),
                      QStringLiteral("interactive.cast"), QStringLiteral("--"), fixtureBinary()},
                     sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher(
                     {QStringLiteral("session"), QStringLiteral("marker"), QStringLiteral("start")},
                     sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("click"),
                              QStringLiteral("5"), QStringLiteral("5")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(
            runLauncher({QStringLiteral("session"), QStringLiteral("type"), QStringLiteral("cast")},
                        sessionDir)
                .code,
            0);
        QCOMPARE(runLauncher(
                     {QStringLiteral("session"), QStringLiteral("advance"), QStringLiteral("150")},
                     sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher(
                     {QStringLiteral("session"), QStringLiteral("marker"), QStringLiteral("done")},
                     sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("stop")}, sessionDir).code,
                 0);

        QFile castFile(QDir(artifacts).filePath(QStringLiteral("interactive.cast")));
        QVERIFY(castFile.exists());
        QVERIFY(castFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QByteArray raw = castFile.readAll();
        const QList<QByteArray> lines = raw.trimmed().split('\n');
        QVERIFY(lines.size() >= 3);
        const QJsonObject header = QJsonDocument::fromJson(lines.first()).object();
        QCOMPARE(header.value(QStringLiteral("version")).toInt(), 2);
        QVERIFY(raw.contains("\"m\",\"start\""));
        QVERIFY(raw.contains("\"m\",\"done\""));
        QVERIFY(raw.contains("TESTRUNNER FIXTURE"));
        QVERIFY(raw.contains("cast"));
    }

    void sessionConcurrentAndIdleTimeout() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));

        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("start"),
                              QStringLiteral("--name"), QStringLiteral("alpha"),
                              QStringLiteral("--clock"), QStringLiteral("virtual"),
                              QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("start"),
                              QStringLiteral("--name"), QStringLiteral("beta"),
                              QStringLiteral("--clock"), QStringLiteral("virtual"),
                              QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 0);

        // Duplicate name rejected
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("start"),
                              QStringLiteral("--name"), QStringLiteral("alpha"),
                              QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 2);

        // Target alpha explicitly while beta is default
        const auto pressAlpha =
            runLauncher({QStringLiteral("session"), QStringLiteral("press"),
                         QStringLiteral("--session"), QStringLiteral("alpha"), QStringLiteral("k")},
                        sessionDir);
        QCOMPARE(pressAlpha.code, 0);
        QVERIFY(pressAlpha.out.contains("STATUS: KEY K"));

        // Beta still has STATUS: READY
        const auto betaFrame = runLauncher({QStringLiteral("session"), QStringLiteral("frame"),
                                            QStringLiteral("--session"), QStringLiteral("beta")},
                                           sessionDir);
        QCOMPARE(betaFrame.code, 0);
        QVERIFY(betaFrame.out.contains("STATUS: READY"));

        // Stop all
        QCOMPARE(runLauncher(
                     {QStringLiteral("session"), QStringLiteral("stop"), QStringLiteral("--all")},
                     sessionDir)
                     .code,
                 0);
        const auto afterStopAll = runLauncher(
            {QStringLiteral("session"), QStringLiteral("list"), QStringLiteral("--json")},
            sessionDir);
        QCOMPARE(
            parseLastJsonLine(afterStopAll.out).value(QStringLiteral("sessions")).toArray().size(),
            0);

        // Idle timeout auto-reaps orphaned daemon
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("start"),
                              QStringLiteral("--name"), QStringLiteral("ephemeral"),
                              QStringLiteral("--idle-timeout-ms"), QStringLiteral("350"),
                              QStringLiteral("--clock"), QStringLiteral("virtual"),
                              QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 0);
        QVERIFY(waitForSessionCount(sessionDir, 0));
    }

    void sessionLiveForegroundAndWatch() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));

        // --live cannot be combined with --json
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("start"),
                              QStringLiteral("--live"), QStringLiteral("--json"),
                              QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 2);

        // 1. Start a live foreground session (Terminal 1)
        QProcess liveTerm;
        liveTerm.setProcessEnvironment(baseEnv(sessionDir));
        liveTerm.start(launcherBinary(),
                       {QStringLiteral("session"), QStringLiteral("start"),
                        QStringLiteral("--name"), QStringLiteral("live-demo"),
                        QStringLiteral("--live"), QStringLiteral("--clock"),
                        QStringLiteral("virtual"), QStringLiteral("--columns"),
                        QStringLiteral("70"), QStringLiteral("--rows"), QStringLiteral("24"),
                        QStringLiteral("--"), fixtureBinary()});
        QVERIFY2(liveTerm.waitForStarted(5000), qPrintable(liveTerm.errorString()));

        // Wait until the live daemon registers itself
        QVERIFY2(waitForSessionCount(sessionDir, 1),
                 qPrintable(QString::fromUtf8(liveTerm.readAllStandardError())));

        // Drive the live session from Terminal 2
        const auto pressed = runLauncher({QStringLiteral("session"), QStringLiteral("press"),
                                          QStringLiteral("--session"), QStringLiteral("live-demo"),
                                          QStringLiteral("k")},
                                         sessionDir);
        QCOMPARE(pressed.code, 0);
        QVERIFY(pressed.out.contains("STATUS: KEY K"));

        // Stop from Terminal 2 and verify Terminal 1 rendered both frames and restored the screen
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("stop"),
                              QStringLiteral("--session"), QStringLiteral("live-demo")},
                             sessionDir)
                     .code,
                 0);
        QVERIFY(liveTerm.waitForFinished(5000));
        QCOMPARE(liveTerm.exitCode(), 0);
        const QByteArray liveOut = liveTerm.readAllStandardOutput();
        QVERIFY(liveOut.contains("\033[?1049h"));
        QVERIFY(liveOut.contains("TESTRUNNER FIXTURE"));
        QVERIFY(liveOut.contains("STATUS: KEY K"));
        QVERIFY(liveOut.contains("\033[?25h\033[?1049l"));

        // 2. Attach `session watch` to a normal headless background session
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("start"),
                              QStringLiteral("--name"), QStringLiteral("watched"),
                              QStringLiteral("--clock"), QStringLiteral("virtual"),
                              QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 0);

        QProcess watcher;
        watcher.setProcessEnvironment(baseEnv(sessionDir));
        watcher.start(launcherBinary(), {QStringLiteral("session"), QStringLiteral("watch"),
                                         QStringLiteral("--session"), QStringLiteral("watched")});
        QVERIFY2(watcher.waitForStarted(5000), qPrintable(watcher.errorString()));

        QByteArray watchOut;
        QVERIFY2(waitForProcessOutput(watcher, watchOut, "TESTRUNNER FIXTURE"),
                 qPrintable(QString::fromUtf8(watcher.readAllStandardError())));

        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("press"),
                              QStringLiteral("--session"), QStringLiteral("watched"),
                              QStringLiteral("k")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("session"), QStringLiteral("stop"),
                              QStringLiteral("--session"), QStringLiteral("watched")},
                             sessionDir)
                     .code,
                 0);
        QVERIFY(watcher.waitForFinished(5000));
        QCOMPARE(watcher.exitCode(), 0);
        watchOut.append(watcher.readAllStandardOutput());
        QVERIFY(watchOut.contains("\033[?1049h"));
        QVERIFY(watchOut.contains("STATUS: KEY K"));
        QVERIFY(watchOut.contains("\033[?25h\033[?1049l"));
    }

    void sessionConnectBatchDiffAndClickItem() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        const QString exportedPath = temp.filePath(QStringLiteral("connect_flow.js"));

        // Start via `s` shorthand alias
        bool stoppedRepl = false;
        const auto cleanupRepl = qScopeGuard([&] {
            if (!stoppedRepl) {
                (void)runLauncher({QStringLiteral("s"), QStringLiteral("stop"),
                                   QStringLiteral("--session"), QStringLiteral("repl")},
                                  sessionDir);
            }
        });
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("repl"), QStringLiteral("--clock"),
                         QStringLiteral("virtual"), QStringLiteral("--"), fixtureBinary()},
                        sessionDir)
                .code,
            0);

        // --diff prints only changed rows instead of full 24-row ruled viewport
        const auto diff1 = runLauncher({QStringLiteral("s"), QStringLiteral("press"),
                                        QStringLiteral("k"), QStringLiteral("--diff")},
                                       sessionDir);
        QCOMPARE(diff1.code, 0);
        QVERIFY(diff1.out.contains("=== Frame Diff (1 changed row(s)) ==="));
        QVERIFY(diff1.out.contains("- 03 │ STATUS: READY"));
        QVERIFY(diff1.out.contains("+ 03 │ STATUS: KEY K"));
        QVERIFY(!diff1.out.contains("=== Viewport"));

        // Pressing 'k' again produces no visual diff
        const auto diffNone = runLauncher({QStringLiteral("s"), QStringLiteral("press"),
                                           QStringLiteral("k"), QStringLiteral("--diff")},
                                          sessionDir);
        QCOMPARE(diffNone.code, 0);
        QVERIFY(diffNone.out.contains("=== Frame Diff (no visual changes) ==="));

        // click-item clicks center of probeArea by objectName
        const auto clickedItem =
            runLauncher({QStringLiteral("s"), QStringLiteral("click-item"),
                         QStringLiteral("probeArea"), QStringLiteral("--diff")},
                        sessionDir);
        QCOMPARE(clickedItem.code, 0);
        QVERIFY2(clickedItem.out.contains("MOUSE: UP"),
                 qPrintable(QString::fromUtf8(clickedItem.out)));

        // Piped batch session script with comments, quoted text, mode switch, export, and detach
        QProcess batchProc;
        batchProc.setProcessEnvironment(baseEnv(sessionDir));
        batchProc.start(launcherBinary(),
                        {QStringLiteral("s"), QStringLiteral("batch"), QStringLiteral("repl")});
        QVERIFY(batchProc.waitForStarted(5000));
        const QByteArray scriptInput = QStringLiteral("# focus TextInput and type a quoted phrase\n"
                                                      "mode off\n"
                                                      "click 5 5\n"
                                                      "type \"hi there\"\n"
                                                      "frame --no-ruler\n"
                                                      "export -o \"%1\"\n"
                                                      "detach\n")
                                           .arg(exportedPath)
                                           .toUtf8();
        QCOMPARE(batchProc.write(scriptInput), scriptInput.size());
        batchProc.closeWriteChannel();
        QVERIFY(batchProc.waitForFinished(10000));
        const QByteArray batchOut = batchProc.readAllStandardOutput();
        const QByteArray batchErr = batchProc.readAllStandardError();
        QVERIFY2(batchProc.exitCode() == 0,
                 qPrintable(QStringLiteral("batchProc exited %1; stderr:\n%2\nstdout:\n%3")
                                .arg(batchProc.exitCode())
                                .arg(QString::fromUtf8(batchErr), QString::fromUtf8(batchOut))));
        QVERIFY(batchOut.contains("INPUT: hi there"));

        // Batch stops on first recoverable error with exit code 1, leaving session alive
        QProcess failingBatch;
        failingBatch.setProcessEnvironment(baseEnv(sessionDir));
        failingBatch.start(launcherBinary(),
                           {QStringLiteral("s"), QStringLiteral("batch"), QStringLiteral("repl")});
        QVERIFY(failingBatch.waitForStarted(5000));
        failingBatch.write("click-text \"MISSING_ITEM\"\npress q\n");
        failingBatch.closeWriteChannel();
        QVERIFY(failingBatch.waitForFinished(10000));
        QVERIFY2(failingBatch.exitCode() == 1,
                 qPrintable(QStringLiteral("failingBatch exited %1; stderr:\n%2")
                                .arg(failingBatch.exitCode())
                                .arg(QString::fromUtf8(failingBatch.readAllStandardError()))));

        // Session is still alive after failed batch -> connect and stop cleanly
        QProcess connectProc;
        connectProc.setProcessEnvironment(baseEnv(sessionDir));
        connectProc.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("connect"),
                                             QStringLiteral("repl"), QStringLiteral("--no-frame")});
        QVERIFY(connectProc.waitForStarted(5000));
        connectProc.write("stats\nstop\n");
        connectProc.closeWriteChannel();
        QVERIFY(connectProc.waitForFinished(10000));
        stoppedRepl = true;
        QVERIFY2(connectProc.exitCode() == 0,
                 qPrintable(QStringLiteral("connectProc exited %1; stderr:\n%2")
                                .arg(connectProc.exitCode())
                                .arg(QString::fromUtf8(connectProc.readAllStandardError()))));

        // Verify exported script includes click-item as app.item(...).click() and replays cleanly
        QFile exportedFile(exportedPath);
        QVERIFY(exportedFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString exportedJs = QString::fromUtf8(exportedFile.readAll());
        QVERIFY(exportedJs.contains(QStringLiteral("app.item(\"probeArea\").click();")));
        QVERIFY(exportedJs.contains(QStringLiteral("app.typeText(\"hi there\");")));

        const QString replayArtifacts = temp.filePath(QStringLiteral("replay-connect"));
        const auto replay =
            runLauncher({QStringLiteral("--clock"), QStringLiteral("virtual"),
                         QStringLiteral("--script"), exportedPath, QStringLiteral("--artifacts"),
                         replayArtifacts, QStringLiteral("--"), fixtureBinary()},
                        sessionDir);
        QCOMPARE(replay.code, 0);
        QFile finalFrame(QDir(replayArtifacts).filePath(QStringLiteral("final.txt")));
        QVERIFY(finalFrame.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString finalText = QString::fromUtf8(finalFrame.readAll());
        QVERIFY(finalText.contains(QStringLiteral("MOUSE: UP")));
        QVERIFY(finalText.contains(QStringLiteral("INPUT: hi there")));
    }

    void sessionConcurrentRequestsAndErrorRecovery() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool stoppedAll = false;
        const auto cleanupConc = qScopeGuard([&] {
            if (!stoppedAll) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        // 1. Start with --idle-timeout-ms 0 and --plain (no ruler)
        const auto started =
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("conc"), QStringLiteral("--clock"), QStringLiteral("real"),
                         QStringLiteral("--idle-timeout-ms"), QStringLiteral("0"),
                         QStringLiteral("--plain"), QStringLiteral("--"), fixtureBinary()},
                        sessionDir);
        QCOMPARE(started.code, 0);
        QVERIFY(started.out.contains("TESTRUNNER FIXTURE"));
        QVERIFY(!started.out.contains("0123456789"));

        // 2. Concurrent requests serialize cleanly and `list` does not stall.
        // Issue `stats` before `sleep 600` over one batch connection so we observe
        // the socket handshake deterministically before running concurrent requests.
        QProcess sleepProc;
        sleepProc.setProcessEnvironment(baseEnv(sessionDir));
        sleepProc.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("batch"),
                                           QStringLiteral("conc"), QStringLiteral("--no-frame")});
        QVERIFY(sleepProc.waitForStarted(5000));
        sleepProc.write("stats\nsleep 600\n");
        sleepProc.closeWriteChannel();
        QByteArray sleepOut;
        QVERIFY2(waitForProcessOutput(sleepProc, sleepOut, "FrameStats:"),
                 qPrintable(QString::fromUtf8(sleepProc.readAllStandardError())));

        const auto listDuringSleep = runLauncher(
            {QStringLiteral("s"), QStringLiteral("list"), QStringLiteral("--json")}, sessionDir);
        QCOMPARE(listDuringSleep.code, 0);
        QCOMPARE(parseLastJsonLine(listDuringSleep.out)
                     .value(QStringLiteral("sessions"))
                     .toArray()
                     .size(),
                 1);
        QVERIFY(sleepProc.state() == QProcess::Running);

        const auto pressDuringSleep =
            runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("k"),
                         QStringLiteral("--diff"), QStringLiteral("--json")},
                        sessionDir);
        QVERIFY(sleepProc.waitForFinished(5000));
        QCOMPARE(sleepProc.exitCode(), 0);
        QCOMPARE(pressDuringSleep.code, 0);
        const QJsonObject pressObj = parseLastJsonLine(pressDuringSleep.out);
        QVERIFY2(pressObj.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QString::fromUtf8(pressDuringSleep.out)));
        QVERIFY(!pressObj.value(QStringLiteral("frameDiff")).toArray().isEmpty());

        // 3. `eval app.finish()` fails cleanly without wedging subsequent commands
        const auto finishEval = runLauncher(
            {QStringLiteral("s"), QStringLiteral("eval"), QStringLiteral("app.finish()"),
             QStringLiteral("--no-frame"), QStringLiteral("--json")},
            sessionDir);
        QVERIFY2(finishEval.code == 1,
                 qPrintable(QStringLiteral("finishEval exited %1; stdout:\n%2\nstderr:\n%3")
                                .arg(finishEval.code)
                                .arg(QString::fromUtf8(finishEval.out),
                                     QString::fromUtf8(finishEval.err))));
        const QJsonObject finishObj = parseLastJsonLine(finishEval.out);
        QVERIFY(!finishObj.value(QStringLiteral("ok")).toBool());
        QVERIFY(finishObj.value(QStringLiteral("error"))
                    .toString()
                    .contains(QStringLiteral("not supported in interactive sessions")));

        // Follow-up command succeeds immediately
        const auto afterFinish = runLauncher(
            {QStringLiteral("s"), QStringLiteral("frame"), QStringLiteral("--no-ruler")},
            sessionDir);
        QVERIFY2(afterFinish.code == 0,
                 qPrintable(QStringLiteral("afterFinish exited %1; stdout:\n%2\nstderr:\n%3")
                                .arg(afterFinish.code)
                                .arg(QString::fromUtf8(afterFinish.out),
                                     QString::fromUtf8(afterFinish.err))));
        QVERIFY(afterFinish.out.contains("STATUS: KEY K"));

        // 4. Failing `--diff` falls back to full frame instead of "(no visual changes)"
        const auto failDiff =
            runLauncher({QStringLiteral("s"), QStringLiteral("click-text"),
                         QStringLiteral("NO_SUCH_BUTTON"), QStringLiteral("--diff")},
                        sessionDir);
        QCOMPARE(failDiff.code, 1);
        QVERIFY(failDiff.out.contains("Error:"));
        QVERIFY(failDiff.out.contains("=== Viewport"));
        QVERIFY(failDiff.out.contains("STATUS: KEY K"));
        QVERIFY(!failDiff.out.contains("Frame Diff (no visual changes)"));

        // 5. `frame --diff` reports changes since last seen frame (after --no-frame)
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("click"), QStringLiteral("5"),
                              QStringLiteral("5"), QStringLiteral("--no-frame")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("type"), QStringLiteral("abc"),
                              QStringLiteral("--no-frame")},
                             sessionDir)
                     .code,
                 0);
        const auto frameDiff = runLauncher(
            {QStringLiteral("s"), QStringLiteral("frame"), QStringLiteral("--diff")}, sessionDir);
        QCOMPARE(frameDiff.code, 0);
        QVERIFY2(frameDiff.out.contains("INPUT: abc"),
                 qPrintable(QString::fromUtf8(frameDiff.out)));

        stoppedAll = true;
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                             sessionDir)
                     .code,
                 0);
    }

    void sessionInspectionCliValidationAndExport() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool stoppedAll = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stoppedAll) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("insp"), QStringLiteral("--clock"), QStringLiteral("real"),
                         QStringLiteral("--"), fixtureBinary()},
                        sessionDir)
                .code,
            0);

        // 1. `tree --json` does not duplicate tree in `result`, and text tree shows focusPolicy
        const auto treeJson = runLauncher(
            {QStringLiteral("s"), QStringLiteral("tree"), QStringLiteral("--json")}, sessionDir);
        QCOMPARE(treeJson.code, 0);
        const QJsonObject treeReply = parseLastJsonLine(treeJson.out);
        QVERIFY(treeReply.contains(QStringLiteral("tree")));
        QVERIFY(!treeReply.contains(QStringLiteral("result")));
        const auto treeText =
            runLauncher({QStringLiteral("s"), QStringLiteral("tree")}, sessionDir);
        QCOMPARE(treeText.code, 0);
        QVERIFY(treeText.out.contains("focusPolicy="));

        // 2. `--json` is honored on CLI usage / invalid-option errors
        const auto badArityJson = runLauncher({QStringLiteral("s"), QStringLiteral("click"),
                                               QStringLiteral("1"), QStringLiteral("--json")},
                                              sessionDir);
        QCOMPARE(badArityJson.code, 2);
        const QJsonObject badArityObj = parseLastJsonLine(badArityJson.out);
        QVERIFY(!badArityObj.isEmpty());
        QCOMPARE(badArityObj.value(QStringLiteral("ok")).toBool(true), false);

        // Irrelevant option rejected cleanly for the verb
        const auto badFlag = runLauncher({QStringLiteral("s"), QStringLiteral("press"),
                                          QStringLiteral("k"), QStringLiteral("--button"),
                                          QStringLiteral("right"), QStringLiteral("--json")},
                                         sessionDir);
        QCOMPARE(badFlag.code, 2);
        QVERIFY(parseLastJsonLine(badFlag.out)
                    .value(QStringLiteral("error"))
                    .toString()
                    .contains(QStringLiteral("--button")));

        // 3. Multi-token eval + --no-record + export header
        const auto multiEval = runLauncher(
            {QStringLiteral("s"), QStringLiteral("eval"), QStringLiteral("app.size().columns"),
             QStringLiteral("+"), QStringLiteral("1"), QStringLiteral("--no-record"),
             QStringLiteral("--no-frame"), QStringLiteral("--json")},
            sessionDir);
        QCOMPARE(multiEval.code, 0);
        QCOMPARE(parseLastJsonLine(multiEval.out).value(QStringLiteral("result")).toInt(), 81);

        const auto exported =
            runLauncher({QStringLiteral("s"), QStringLiteral("export")}, sessionDir);
        QCOMPARE(exported.code, 0);
        QVERIFY(
            exported.out.contains("// Recorded from qmltui-runner session (80x24, clock=real)"));
        QVERIFY(!exported.out.contains("app.size().columns"));

        // 4. `batch` rejects invalid `mode` with exit code 2
        QProcess badModeBatch;
        badModeBatch.setProcessEnvironment(baseEnv(sessionDir));
        badModeBatch.start(launcherBinary(),
                           {QStringLiteral("s"), QStringLiteral("batch"), QStringLiteral("insp")});
        QVERIFY(badModeBatch.waitForStarted(5000));
        badModeBatch.write("mode bogus\nstats\n");
        badModeBatch.closeWriteChannel();
        QVERIFY(badModeBatch.waitForFinished(10000));
        QCOMPARE(badModeBatch.exitCode(), 2);

        // 5. `connect` `stop --export` failure reports error without claiming stop, then stops
        // cleanly
        const QString blockerFile = temp.filePath(QStringLiteral("blocker"));
        QFile blocker(blockerFile);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.write("x");
        blocker.close();
        const QString badExportPath = blockerFile + QStringLiteral("/nested/out.js");

        QProcess connectStop;
        connectStop.setProcessEnvironment(baseEnv(sessionDir));
        connectStop.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("connect"),
                                             QStringLiteral("insp"), QStringLiteral("--no-frame")});
        QVERIFY(connectStop.waitForStarted(5000));
        connectStop.write(
            QStringLiteral("stop --export \"%1\"\nstop\n").arg(badExportPath).toUtf8());
        connectStop.closeWriteChannel();
        QVERIFY(connectStop.waitForFinished(10000));
        QCOMPARE(connectStop.exitCode(), 0);
        const QByteArray connOut = connectStop.readAllStandardOutput();
        const QByteArray connErr = connectStop.readAllStandardError();
        QVERIFY2(connErr.contains("Error:"), qPrintable(QString::fromUtf8(connErr)));
        QCOMPARE(connOut.count("Stopped session insp"), 1);
        stoppedAll = true;
    }

    void sessionInlineScrollbackAssertionsAndSelfQuitArtifacts() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool stoppedAll = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stoppedAll) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        // 1. Inline `scrollback` prints once (no duplicate `Result:`) and supports
        // expect-scrollback
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("in2"), QStringLiteral("--clock"),
                         QStringLiteral("virtual"), QStringLiteral("--columns"),
                         QStringLiteral("80"), QStringLiteral("--rows"), QStringLiteral("12"),
                         QStringLiteral("--"), fixtureBinary(), QStringLiteral("--fixture=inline")},
                        sessionDir)
                .code,
            0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("F1"),
                              QStringLiteral("--no-frame")},
                             sessionDir)
                     .code,
                 0);
        const auto sbText =
            runLauncher({QStringLiteral("s"), QStringLiteral("scrollback")}, sessionDir);
        QCOMPARE(sbText.code, 0);
        QVERIFY(!sbText.out.contains("Result:"));
        QCOMPARE(sbText.out.count("MODEL ROW 0"), 1);
        const auto sbJson = runLauncher(
            {QStringLiteral("s"), QStringLiteral("scrollback"), QStringLiteral("--json")},
            sessionDir);
        QCOMPARE(sbJson.code, 0);
        const QJsonObject sbObj = parseLastJsonLine(sbJson.out);
        QVERIFY(sbObj.contains(QStringLiteral("scrollback")));
        QVERIFY(!sbObj.contains(QStringLiteral("result")));
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("expect-scrollback"),
                              QStringLiteral("MODEL ROW 0"), QStringLiteral("--no-frame")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("expect-no-scrollback"),
                              QStringLiteral("MODEL ROW 0"), QStringLiteral("--no-frame")},
                             sessionDir)
                     .code,
                 1);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("expect-no-scrollback"),
                              QStringLiteral("NOT_IN_SCROLLBACK"), QStringLiteral("--no-frame")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("stop"),
                              QStringLiteral("--session"), QStringLiteral("in2")},
                             sessionDir)
                     .code,
                 0);

        // 2. Self-quit with --record writes result.json & final.txt so --clean-artifacts works
        const QString selfQuitArt = temp.filePath(QStringLiteral("selfquit-art"));
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("sq"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                         QStringLiteral("--artifacts"), selfQuitArt, QStringLiteral("--record"),
                         QStringLiteral("sq.cast"), QStringLiteral("--"), fixtureBinary()},
                        sessionDir)
                .code,
            0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("q"),
                              QStringLiteral("--no-frame")},
                             sessionDir)
                     .code,
                 0);
        QVERIFY(QFileInfo::exists(QDir(selfQuitArt).filePath(QStringLiteral("sq.cast"))));
        QVERIFY(QFileInfo::exists(QDir(selfQuitArt).filePath(QStringLiteral("final.txt"))));
        QVERIFY(QFileInfo::exists(QDir(selfQuitArt).filePath(QStringLiteral("result.json"))));
        // Reusing the same directory with --clean-artifacts must succeed
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("start"),
                              QStringLiteral("--name"), QStringLiteral("sq2"),
                              QStringLiteral("--clock"), QStringLiteral("virtual"),
                              QStringLiteral("--clean-artifacts"), QStringLiteral("--artifacts"),
                              selfQuitArt, QStringLiteral("--"), fixtureBinary()},
                             sessionDir)
                     .code,
                 0);
        stoppedAll = true;
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                             sessionDir)
                     .code,
                 0);
    }

    void sessionStartClosesStdoutPipeOnExit() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));

        // Pipe `session start` stdout into `cmake -E cat -`, which exits only
        // once every writer to the pipe closes it. If the detached daemon
        // inherited stdout, `catProc` would hang for the daemon's lifetime.
        QProcess startProc;
        QProcess catProc;
        bool stoppedDaemon = false;
        const auto cleanup = qScopeGuard([&] {
            if (startProc.state() != QProcess::NotRunning) {
                startProc.kill();
                startProc.waitForFinished(2000);
            }
            if (catProc.state() != QProcess::NotRunning) {
                catProc.kill();
                catProc.waitForFinished(2000);
            }
            if (!stoppedDaemon) {
                (void)runLauncher({QStringLiteral("s"), QStringLiteral("stop"),
                                   QStringLiteral("--session"), QStringLiteral("pipeeof")},
                                  sessionDir);
            }
        });

        startProc.setProcessEnvironment(baseEnv(sessionDir));
        startProc.setStandardOutputProcess(&catProc);

        QByteArray pipedOut;
        QObject::connect(&catProc, &QProcess::readyReadStandardOutput, &catProc,
                         [&] { pipedOut.append(catProc.readAllStandardOutput()); });

        // Start the upstream writer before the downstream reader so Qt closes
        // the parent's copy of the pipe write end before spawning `catProc`
        // (on Windows, starting the sink first lets `catProc` inherit its own
        // stdin write end).
        startProc.start(launcherBinary(),
                        {QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("pipeeof"), QStringLiteral("--clock"),
                         QStringLiteral("virtual"), QStringLiteral("--"), fixtureBinary()});
        QVERIFY2(startProc.waitForStarted(5000), qPrintable(startProc.errorString()));

        catProc.start(QStringLiteral(QMLTUI_CMAKE_COMMAND),
                      {QStringLiteral("-E"), QStringLiteral("cat"), QStringLiteral("-")});
        QVERIFY2(catProc.waitForStarted(5000), qPrintable(catProc.errorString()));

        QElapsedTimer startTimer;
        startTimer.start();
        while (startProc.state() != QProcess::NotRunning && startTimer.elapsed() < 10000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(10);
        }
        QVERIFY2(startProc.state() == QProcess::NotRunning, qPrintable(startProc.errorString()));
        QCOMPARE(startProc.exitStatus(), QProcess::NormalExit);
        QCOMPARE(startProc.exitCode(), 0);
        if (catProc.state() != QProcess::NotRunning) {
            QVERIFY2(
                catProc.waitForFinished(3000),
                "Detached session daemon kept caller stdout pipe open after session start exited");
        }
        QCOMPARE(catProc.exitStatus(), QProcess::NormalExit);
        QCOMPARE(catProc.exitCode(), 0);
        pipedOut.append(catProc.readAllStandardOutput());
        QVERIFY2(pipedOut.contains("Session: pipeeof"), qPrintable(QString::fromUtf8(pipedOut)));
        QVERIFY(pipedOut.contains("TESTRUNNER FIXTURE"));

        stoppedDaemon = true;
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("stop"),
                              QStringLiteral("--session"), QStringLiteral("pipeeof")},
                             sessionDir)
                     .code,
                 0);
    }

    void sessionRecordPauseResumeLifecycle() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        const QString artifacts = temp.filePath(QStringLiteral("pause-artifacts"));
        bool stopped = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stopped) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        QCOMPARE(runLauncher(
                     {QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                      QStringLiteral("prec"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                      QStringLiteral("--columns"), QStringLiteral("80"), QStringLiteral("--rows"),
                      QStringLiteral("24"), QStringLiteral("--artifacts"), artifacts,
                      QStringLiteral("--"), fixtureBinary()},
                     sessionDir)
                     .code,
                 0);

        // Invalid recording transitions before recording starts fail cleanly (even under --quiet)
        // and must not pollute `session export`.
        const auto pauseBeforeStart = runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                                                   QStringLiteral("pause"), QStringLiteral("-q")},
                                                  sessionDir);
        QCOMPARE(pauseBeforeStart.code, 1);
        QVERIFY(pauseBeforeStart.out.isEmpty());
        QVERIFY2(pauseBeforeStart.err.contains("no recording is in progress"),
                 qPrintable(QString::fromUtf8(pauseBeforeStart.err)));

        const auto resumeBeforeStart = runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                                                    QStringLiteral("resume"), QStringLiteral("-q")},
                                                   sessionDir);
        QCOMPARE(resumeBeforeStart.code, 1);
        QVERIFY(resumeBeforeStart.out.isEmpty());
        QVERIFY(resumeBeforeStart.err.contains("no recording is in progress"));

        const auto stopBeforeStart = runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                                                  QStringLiteral("stop"), QStringLiteral("-q")},
                                                 sessionDir);
        QCOMPARE(stopBeforeStart.code, 1);
        QVERIFY(stopBeforeStart.err.contains("no recording is in progress"));

        const auto markerBeforeStart = runLauncher({QStringLiteral("s"), QStringLiteral("marker"),
                                                    QStringLiteral("orphan"), QStringLiteral("-q")},
                                                   sessionDir);
        QCOMPARE(markerBeforeStart.code, 1);
        QVERIFY(markerBeforeStart.err.contains("no recording is in progress"));

        // Start mid-session recording and verify `status` reports active recording.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                              QStringLiteral("start"), QStringLiteral("paused_flow.cast")},
                             sessionDir)
                     .code,
                 0);
        // Resuming an active (non-paused) recording fails cleanly and is not exported.
        const auto resumeWhileActive = runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                                                    QStringLiteral("resume"), QStringLiteral("-q")},
                                                   sessionDir);
        QCOMPARE(resumeWhileActive.code, 1);
        QVERIFY(resumeWhileActive.out.isEmpty());
        QVERIFY(resumeWhileActive.err.contains("recording is not paused"));
        const auto statusActive = runLauncher(
            {QStringLiteral("s"), QStringLiteral("status"), QStringLiteral("--json")}, sessionDir);
        QCOMPARE(statusActive.code, 0);
        const QJsonObject activeRec =
            parseLastJsonLine(statusActive.out).value(QStringLiteral("recording")).toObject();
        QVERIFY(activeRec.value(QStringLiteral("active")).toBool());
        QVERIFY(!activeRec.value(QStringLiteral("paused")).toBool());
        QCOMPARE(activeRec.value(QStringLiteral("path")).toString(),
                 QStringLiteral("paused_flow.cast"));

        // Arm the 100ms repeating timer and advance before pausing.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("t"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("advance"), QStringLiteral("250"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("marker"),
                              QStringLiteral("before-pause"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);

        // Pause recording and confirm status reflects paused state.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                              QStringLiteral("pause"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        // Pausing an already-paused recording fails cleanly and is not exported.
        const auto pauseTwice = runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                                             QStringLiteral("pause"), QStringLiteral("-q")},
                                            sessionDir);
        QCOMPARE(pauseTwice.code, 1);
        QVERIFY(pauseTwice.out.isEmpty());
        QVERIFY(pauseTwice.err.contains("recording is already paused"));
        const auto statusPaused =
            runLauncher({QStringLiteral("s"), QStringLiteral("status")}, sessionDir);
        QCOMPARE(statusPaused.code, 0);
        QVERIFY2(statusPaused.out.contains("Recording: paused (paused_flow.cast)"),
                 qPrintable(QString::fromUtf8(statusPaused.out)));

        // While paused, advance 2000ms of live timer churn, resize, and type into input.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("advance"),
                              QStringLiteral("2000"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("resize"), QStringLiteral("100"),
                              QStringLiteral("26"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("click"), QStringLiteral("5"),
                              QStringLiteral("5"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("type"), QStringLiteral("hidden"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("marker"),
                              QStringLiteral("at-seam"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);

        // Resume recording -> emits resize + full repaint at the paused timestamp seam.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("record"),
                              QStringLiteral("resume"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("type"), QStringLiteral("after"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("advance"), QStringLiteral("150"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("marker"), QStringLiteral("end"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("record"), QStringLiteral("stop"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);

        // Verify exported script includes only valid pause/resume/start calls (no failed no-ops).
        const auto exported =
            runLauncher({QStringLiteral("s"), QStringLiteral("export")}, sessionDir);
        QCOMPARE(exported.code, 0);
        QVERIFY(exported.out.contains("app.startRecording(\"paused_flow.cast\");"));
        QCOMPARE(exported.out.count("app.pauseRecording();"), 1);
        QCOMPARE(exported.out.count("app.resumeRecording();"), 1);
        QVERIFY(!exported.out.contains("orphan"));

        stopped = true;
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--quiet")},
                        sessionDir)
                .code,
            0);

        // Audit paused_flow.cast: monotonic timestamps, < 0.8s total despite 2s pause,
        // before-pause and at-seam at identical timestamp, resize 100x26 synced, text present.
        QFile pausedCast(QDir(artifacts).filePath(QStringLiteral("paused_flow.cast")));
        QVERIFY(pausedCast.open(QIODevice::ReadOnly | QIODevice::Text));
        const QList<QByteArray> pausedLines = pausedCast.readAll().trimmed().split('\n');
        QVERIFY(pausedLines.size() >= 5);
        double lastTs = -1.0;
        double beforePauseTs = -1.0;
        double seamTs = -1.0;
        bool sawResize = false;
        QByteArray allOutput;
        for (qsizetype i = 1; i < pausedLines.size(); ++i) {
            const QJsonArray ev = QJsonDocument::fromJson(pausedLines.at(i)).array();
            QCOMPARE(ev.size(), 3);
            const double ts = ev.at(0).toDouble();
            QVERIFY2(ts >= lastTs, "Cast timestamp went backwards");
            lastTs = ts;
            const QString code = ev.at(1).toString();
            const QString data = ev.at(2).toString();
            if (code == QLatin1String("o")) allOutput.append(data.toUtf8());
            if (code == QLatin1String("r") && data == QLatin1String("100x26")) sawResize = true;
            if (code == QLatin1String("m") && data == QLatin1String("before-pause"))
                beforePauseTs = ts;
            if (code == QLatin1String("m") && data == QLatin1String("at-seam")) seamTs = ts;
        }
        QVERIFY(sawResize);
        QVERIFY(beforePauseTs >= 0.0);
        QVERIFY(seamTs >= 0.0);
        QVERIFY2(qAbs(seamTs - beforePauseTs) <= 0.05,
                 qPrintable(QStringLiteral("Pause leaked time: before=%1 seam=%2")
                                .arg(beforePauseTs)
                                .arg(seamTs)));
        QVERIFY2(lastTs < 0.8,
                 qPrintable(QStringLiteral("Expected paused cast < 0.8s, got %1s").arg(lastTs)));
        // Post-resume full repaint writes "INPUT: hidden"; subsequent diff writes "after".
        QVERIFY(allOutput.contains("INPUT: hidden"));
        QVERIFY(allOutput.contains("after"));
    }

    void sessionRecordMaxIdleClamping() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        const QString artifacts = temp.filePath(QStringLiteral("maxidle-artifacts"));
        bool stopped = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stopped) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        // --max-idle-ms without --record is rejected at startup.
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("badrec"), QStringLiteral("--max-idle-ms"),
                         QStringLiteral("500"), QStringLiteral("--"), fixtureBinary()},
                        sessionDir)
                .code,
            2);

        QCOMPARE(runLauncher(
                     {QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                      QStringLiteral("cprec"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                      QStringLiteral("--columns"), QStringLiteral("80"), QStringLiteral("--rows"),
                      QStringLiteral("24"), QStringLiteral("--artifacts"), artifacts,
                      QStringLiteral("--"), fixtureBinary()},
                     sessionDir)
                     .code,
                 0);

        // --max-idle-ms is rejected on pause/resume/stop.
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("record"), QStringLiteral("resume"),
                         QStringLiteral("--max-idle-ms"), QStringLiteral("200")},
                        sessionDir)
                .code,
            2);

        // Recording with --max-idle-ms 200 collapses a 1500ms idle gap.
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("record"), QStringLiteral("start"),
                         QStringLiteral("capped.cast"), QStringLiteral("--max-idle-ms"),
                         QStringLiteral("200"), QStringLiteral("--quiet")},
                        sessionDir)
                .code,
            0);
        const auto statusCapped =
            runLauncher({QStringLiteral("s"), QStringLiteral("status")}, sessionDir);
        QCOMPARE(statusCapped.code, 0);
        QVERIFY(statusCapped.out.contains("Recording: active (capped.cast) [maxIdleMs=200]"));

        // Advance past the initial 75ms startup timer so the 1500ms advance is a true idle gap.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("advance"), QStringLiteral("100"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("marker"), QStringLiteral("m1"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("advance"),
                              QStringLiteral("1500"), QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("marker"), QStringLiteral("m2"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("record"), QStringLiteral("stop"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);

        const auto exported =
            runLauncher({QStringLiteral("s"), QStringLiteral("export")}, sessionDir);
        QCOMPARE(exported.code, 0);
        QVERIFY(exported.out.contains("app.startRecording(\"capped.cast\", { maxIdleMs: 200 });"));

        stopped = true;
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--quiet")},
                        sessionDir)
                .code,
            0);

        // Audit capped.cast: 1500ms gap between m1 and m2 clamped to <= 200ms.
        QFile cappedCast(QDir(artifacts).filePath(QStringLiteral("capped.cast")));
        QVERIFY(cappedCast.open(QIODevice::ReadOnly | QIODevice::Text));
        const QList<QByteArray> cappedLines = cappedCast.readAll().trimmed().split('\n');
        QVERIFY(cappedLines.size() >= 3);
        double m1Ts = -1.0;
        double m2Ts = -1.0;
        for (qsizetype i = 1; i < cappedLines.size(); ++i) {
            const QJsonArray ev = QJsonDocument::fromJson(cappedLines.at(i)).array();
            QCOMPARE(ev.size(), 3);
            if (ev.at(1).toString() == QLatin1String("m") &&
                ev.at(2).toString() == QLatin1String("m1"))
                m1Ts = ev.at(0).toDouble();
            if (ev.at(1).toString() == QLatin1String("m") &&
                ev.at(2).toString() == QLatin1String("m2"))
                m2Ts = ev.at(0).toDouble();
        }
        QVERIFY(m1Ts >= 0.0 && m2Ts >= m1Ts);
        QVERIFY2((m2Ts - m1Ts) <= 0.25,
                 qPrintable(QStringLiteral("Expected m2-m1 <= 0.25s, got %1s").arg(m2Ts - m1Ts)));
    }

    void sessionEnvQuietStatusAndBatch() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool cleaned = false;
        const auto cleanup = qScopeGuard([&] {
            if (!cleaned) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        // Help mentions batch workflow, env var, record pause/resume, status, --quiet, and --fit.
        const auto helpRes =
            runLauncher({QStringLiteral("s"), QStringLiteral("--help")}, sessionDir);
        QCOMPARE(helpRes.code, 0);
        QVERIFY(helpRes.out.contains("QMLTUI_RUNNER_SESSION"));
        QVERIFY(helpRes.out.contains("session batch --quiet"));
        QVERIFY(helpRes.out.contains("pause | resume | stop"));
        QVERIFY(helpRes.out.contains("--quiet"));
        QVERIFY(helpRes.out.contains("--fit"));
        QVERIFY(helpRes.out.contains("status "));

        // `session start --quiet` still reports initial-frame dirtyDuringPaint warnings on stderr.
        const auto dirtyStart =
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("dirtystart"), QStringLiteral("--quiet"),
                         QStringLiteral("--"), QCoreApplication::applicationFilePath(),
                         QStringLiteral("--peer"), QStringLiteral("dirty-startup")},
                        sessionDir);
        QCOMPARE(dirtyStart.code, 0);
        QVERIFY2(dirtyStart.out.isEmpty(), qPrintable(QString::fromUtf8(dirtyStart.out)));
        QVERIFY2(dirtyStart.err.contains("WARNING: dirtyDuringPaint detected (frame=2, total=2)"),
                 qPrintable(QString::fromUtf8(dirtyStart.err)));
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--session"),
                         QStringLiteral("dirtystart"), QStringLiteral("--quiet")},
                        sessionDir)
                .code,
            0);

        // Start s1 normally and s2 with --quiet (s2 becomes default, stdout must be empty).
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("s1"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                         QStringLiteral("--"), fixtureBinary()},
                        sessionDir)
                .code,
            0);
        const auto s2Start =
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("s2"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                         QStringLiteral("--quiet"), QStringLiteral("--"), fixtureBinary()},
                        sessionDir);
        QCOMPARE(s2Start.code, 0);
        QVERIFY2(s2Start.out.isEmpty(), qPrintable(QString::fromUtf8(s2Start.out)));

        // --quiet + --json is rejected cleanly across verbs.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("k"),
                              QStringLiteral("--quiet"), QStringLiteral("--json")},
                             sessionDir)
                     .code,
                 2);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("stop"),
                              QStringLiteral("--quiet"), QStringLiteral("--json")},
                             sessionDir)
                     .code,
                 2);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("batch"),
                              QStringLiteral("--quiet"), QStringLiteral("--json")},
                             sessionDir)
                     .code,
                 2);

        // QMLTUI_RUNNER_SESSION=s1 targets s1 even though s2 is default.
        const QMap<QString, QString> envS1{
            {QStringLiteral("QMLTUI_RUNNER_SESSION"), QStringLiteral("s1")}};
        const auto pressQuiet = runLauncher({QStringLiteral("s"), QStringLiteral("press"),
                                             QStringLiteral("k"), QStringLiteral("-q")},
                                            sessionDir, envS1);
        QCOMPARE(pressQuiet.code, 0);
        QVERIFY2(pressQuiet.out.isEmpty(), qPrintable(QString::fromUtf8(pressQuiet.out)));

        const auto statusS1 =
            runLauncher({QStringLiteral("s"), QStringLiteral("status")}, sessionDir, envS1);
        QCOMPARE(statusS1.code, 0);
        QVERIFY(statusS1.out.contains("Session: s1"));
        QVERIFY(statusS1.out.contains("Recording: off"));
        QVERIFY(statusS1.out.contains("FrameStats:"));

        // Explicit --session s2 overrides QMLTUI_RUNNER_SESSION=s1; s2 is still READY.
        const auto s2Frame =
            runLauncher({QStringLiteral("s"), QStringLiteral("frame"), QStringLiteral("--session"),
                         QStringLiteral("s2"), QStringLiteral("--plain")},
                        sessionDir, envS1);
        QCOMPARE(s2Frame.code, 0);
        QVERIFY(s2Frame.out.contains("STATUS: READY"));

        // Nonexistent QMLTUI_RUNNER_SESSION names the environment variable in its error.
        const auto badEnv =
            runLauncher({QStringLiteral("s"), QStringLiteral("status")}, sessionDir,
                        {{QStringLiteral("QMLTUI_RUNNER_SESSION"), QStringLiteral("ghost")}});
        QCOMPARE(badEnv.code, 2);
        QVERIFY(badEnv.err.contains("QMLTUI_RUNNER_SESSION"));

        // Quiet failure exits 1 with Error on stderr and empty stdout.
        const auto quietFail =
            runLauncher({QStringLiteral("s"), QStringLiteral("click-text"),
                         QStringLiteral("NO_SUCH_TEXT"), QStringLiteral("--quiet")},
                        sessionDir, envS1);
        QCOMPARE(quietFail.code, 1);
        QVERIFY(quietFail.out.isEmpty());
        QVERIFY(quietFail.err.contains("Error:"));

        // `session batch --quiet` inherits QMLTUI_RUNNER_SESSION, suppresses action noise,
        // and still prints explicit `frame --plain` and `status` outputs.
        QProcess batch;
        QProcessEnvironment batchEnv = baseEnv(sessionDir);
        batchEnv.insert(QStringLiteral("QMLTUI_RUNNER_SESSION"), QStringLiteral("s1"));
        batch.setProcessEnvironment(batchEnv);
        batch.start(launcherBinary(),
                    {QStringLiteral("s"), QStringLiteral("batch"), QStringLiteral("--quiet")});
        QVERIFY(batch.waitForStarted(5000));
        batch.write(
            "click 5 5\ntype \"quiet-batch\"\nsleep 20\nframe --plain\nstatus\nstop --quiet\n");
        batch.closeWriteChannel();
        QVERIFY(batch.waitForFinished(10000));
        QCOMPARE(batch.exitCode(), 0);
        const QByteArray batchOut = batch.readAllStandardOutput();
        QVERIFY(batchOut.contains("INPUT: quiet-batch"));
        QVERIFY(batchOut.contains("Session: s1"));
        QVERIFY(!batchOut.contains("Stopped session s1"));
        // Only `frame --plain` and `status` emitted FrameStats (not click/type/sleep).
        QCOMPARE(batchOut.count("FrameStats:"), 2);

        cleaned = true;
        const auto stopAllQuiet = runLauncher({QStringLiteral("s"), QStringLiteral("stop"),
                                               QStringLiteral("--all"), QStringLiteral("--quiet")},
                                              sessionDir);
        QCOMPARE(stopAllQuiet.code, 0);
        QVERIFY(stopAllQuiet.out.isEmpty());
    }

    void sessionWatchIdleReattach() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool stopped = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stopped) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        // Start a 100% idle headless session (virtual clock -> zero timer ticks).
        QCOMPARE(runLauncher(
                     {QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                      QStringLiteral("idlew"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                      QStringLiteral("--columns"), QStringLiteral("100"), QStringLiteral("--rows"),
                      QStringLiteral("30"), QStringLiteral("--"), fixtureBinary()},
                     sessionDir)
                     .code,
                 0);

        // 1. First watcher attaches to idle session -> gets initial frame immediately.
        QProcess w1;
        w1.setProcessEnvironment(baseEnv(sessionDir));
        w1.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("watch"),
                                    QStringLiteral("--session"), QStringLiteral("idlew")});
        QVERIFY(w1.waitForStarted(5000));
        QByteArray w1Out;
        QVERIFY2(waitForProcessOutput(w1, w1Out, "SIZE: 100x30"),
                 qPrintable(QString::fromUtf8(w1Out)));

        // Status reports 1 attached watcher.
        QVERIFY(waitForWatcherCount(sessionDir, QStringLiteral("idlew"), 1));

        // Detach w1 and wait until daemon observes disconnect and disables liveStream.
        w1.terminate();
        if (!w1.waitForFinished(3000)) {
            w1.kill();
            w1.waitForFinished(1000);
        }
        QVERIFY(waitForWatcherCount(sessionDir, QStringLiteral("idlew"), 0));

        // Mutate while unwatched.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("k"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);

        // 2. Second watcher attaches to the now-idle mutated session:
        // must immediately see STATUS: KEY K and NEVER flash stale STATUS: READY.
        QProcess w2;
        w2.setProcessEnvironment(baseEnv(sessionDir));
        w2.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("watch"),
                                    QStringLiteral("--session"), QStringLiteral("idlew")});
        QVERIFY(w2.waitForStarted(5000));
        QByteArray w2Out;
        QVERIFY2(waitForProcessOutput(w2, w2Out, "STATUS: KEY K"),
                 qPrintable(QString::fromUtf8(w2Out)));
        QVERIFY2(!w2Out.contains("STATUS: READY"),
                 "Watcher 2 received stale pre-mutation frame from Watcher 1");

        w2.kill();
        w2.waitForFinished(2000);
        stopped = true;
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
    }

    void sessionWatchReattachDuringInFlightCommand() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool stopped = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stopped) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("racew"), QStringLiteral("--clock"), QStringLiteral("real"),
                         QStringLiteral("--"), fixtureBinary()},
                        sessionDir)
                .code,
            0);
        QProcess rw1;
        rw1.setProcessEnvironment(baseEnv(sessionDir));
        rw1.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("watch"),
                                     QStringLiteral("--session"), QStringLiteral("racew")});
        QVERIFY(rw1.waitForStarted(5000));
        QByteArray rw1Out;
        QVERIFY(waitForProcessOutput(rw1, rw1Out, "TESTRUNNER FIXTURE"));

        // Issue `stats` before `sleep 450` over one batch connection so the sleep is
        // queued on the daemon before disconnecting rw1 and attaching rw2.
        QProcess sleepCmd;
        sleepCmd.setProcessEnvironment(baseEnv(sessionDir));
        sleepCmd.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("batch"),
                                          QStringLiteral("racew"), QStringLiteral("--no-frame")});
        QVERIFY(sleepCmd.waitForStarted(5000));
        sleepCmd.write("stats\nsleep 450\n");
        sleepCmd.closeWriteChannel();
        QByteArray sleepOut;
        QVERIFY2(waitForProcessOutput(sleepCmd, sleepOut, "FrameStats:"),
                 qPrintable(QString::fromUtf8(sleepCmd.readAllStandardError())));

        rw1.kill();
        rw1.waitForFinished(2000);

        QProcess rw2;
        rw2.setProcessEnvironment(baseEnv(sessionDir));
        rw2.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("watch"),
                                     QStringLiteral("--session"), QStringLiteral("racew")});
        QVERIFY(rw2.waitForStarted(5000));
        QVERIFY(sleepCmd.waitForFinished(5000));
        QCOMPARE(sleepCmd.exitCode(), 0);

        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("k"),
                              QStringLiteral("--session"), QStringLiteral("racew"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
        QByteArray rw2Out;
        QVERIFY2(waitForProcessOutput(rw2, rw2Out, "STATUS: KEY K"),
                 "Watcher attached during in-flight command lost liveStream subscription");
        rw2.kill();
        rw2.waitForFinished(2000);

        stopped = true;
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--session"),
                         QStringLiteral("racew"), QStringLiteral("--quiet")},
                        sessionDir)
                .code,
            0);
    }

    void sessionWatchFitAndPtySizing() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool stopped = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stopped) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        QCOMPARE(runLauncher(
                     {QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                      QStringLiteral("ptyw"), QStringLiteral("--clock"), QStringLiteral("virtual"),
                      QStringLiteral("--columns"), QStringLiteral("100"), QStringLiteral("--rows"),
                      QStringLiteral("30"), QStringLiteral("--"), fixtureBinary()},
                     sessionDir)
                     .code,
                 0);

        // 1. Non-TTY `watch --fit` emits a non-fatal warning and still streams frames.
        QProcess fitNonTty;
        fitNonTty.setProcessEnvironment(baseEnv(sessionDir));
        fitNonTty.start(launcherBinary(),
                        {QStringLiteral("s"), QStringLiteral("watch"), QStringLiteral("--fit"),
                         QStringLiteral("--session"), QStringLiteral("ptyw")});
        QVERIFY(fitNonTty.waitForStarted(5000));
        QByteArray fitErr;
        QVERIFY2(waitForProcessOutput(fitNonTty, fitErr, "--fit ignored", true, 3000),
                 qPrintable(QString::fromUtf8(fitErr)));
        fitNonTty.kill();
        fitNonTty.waitForFinished(2000);

        // 2. Real PTY test (Unix): verify smaller-TTY warning, non-wrapping notice bar,
        // live clearance on PTY grow, and `--fit` auto-resizing on attach + resize.
        const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
        if (!python.isEmpty()) {
            const QString ptyScript = ptyWatchScript();

            QProcess checkPty;
            checkPty.start(python, {QStringLiteral("-c"), QStringLiteral("import pty, termios")});
            if (checkPty.waitForFinished(3000) && checkPty.exitCode() == 0) {
                QProcess warnPty;
                warnPty.setProcessEnvironment(baseEnv(sessionDir));
                warnPty.start(python,
                              {QStringLiteral("-c"), ptyScript, launcherBinary(), sessionDir,
                               QStringLiteral("ptyw"), QStringLiteral("warn"), QStringLiteral("60"),
                               QStringLiteral("16"), QStringLiteral("110"), QStringLiteral("34")});
                QVERIFY(warnPty.waitForFinished(12000));
                QVERIFY2(warnPty.exitCode() == 0,
                         qPrintable(QString::fromUtf8(warnPty.readAllStandardError())));

                QProcess stalledPty;
                stalledPty.setProcessEnvironment(baseEnv(sessionDir));
                stalledPty.start(python,
                                 {QStringLiteral("-c"), ptyScript, launcherBinary(), sessionDir,
                                  QStringLiteral("ptyw"), QStringLiteral("stalled_sigint"),
                                  QStringLiteral("100"), QStringLiteral("30"),
                                  QStringLiteral("100"), QStringLiteral("30")});
                QVERIFY(stalledPty.waitForFinished(12000));
                QVERIFY2(stalledPty.exitCode() == 0,
                         qPrintable(QString::fromUtf8(stalledPty.readAllStandardError())));

                QProcess fitPty;
                fitPty.setProcessEnvironment(baseEnv(sessionDir));
                fitPty.start(python,
                             {QStringLiteral("-c"), ptyScript, launcherBinary(), sessionDir,
                              QStringLiteral("ptyw"), QStringLiteral("fit"), QStringLiteral("72"),
                              QStringLiteral("20"), QStringLiteral("84"), QStringLiteral("22")});
                QVERIFY(fitPty.waitForFinished(12000));
                QVERIFY2(fitPty.exitCode() == 0,
                         qPrintable(QString::fromUtf8(fitPty.readAllStandardError())));

                const auto stFit = runLauncher({QStringLiteral("s"), QStringLiteral("status"),
                                                QStringLiteral("--session"), QStringLiteral("ptyw"),
                                                QStringLiteral("--json")},
                                               sessionDir);
                QCOMPARE(stFit.code, 0);
                const QJsonObject vp =
                    parseLastJsonLine(stFit.out).value(QStringLiteral("viewport")).toObject();
                QCOMPARE(vp.value(QStringLiteral("columns")).toInt(), 84);
                QCOMPARE(vp.value(QStringLiteral("rows")).toInt(), 22);
            }
        }

        stopped = true;
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all"),
                              QStringLiteral("--quiet")},
                             sessionDir)
                     .code,
                 0);
    }

    void sessionCapabilityMismatchDiagnostics() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        const QString selfBin = QCoreApplication::applicationFilePath();

        // 1. Legacy binary writing raw AltScreen/DA1 ANSI without handshake fails
        // fast.
        QElapsedTimer legacyTimer;
        legacyTimer.start();
        const auto legacyAnsi = runLauncher(
            {QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--startup-timeout-ms"),
             QStringLiteral("4000"), QStringLiteral("--"), selfBin, QStringLiteral("--peer"),
             QStringLiteral("legacy-ansi")},
            sessionDir);
        QCOMPARE(legacyAnsi.code, 2);
        QVERIFY2(legacyTimer.elapsed() < 2500,
                 qPrintable(QStringLiteral("Expected fast legacy ANSI detection, took %1 ms")
                                .arg(legacyTimer.elapsed())));
        QVERIFY2(legacyAnsi.err.contains("raw terminal control sequences"),
                 qPrintable(QString::fromUtf8(legacyAnsi.err)));
        QVERIFY2(legacyAnsi.err.contains("QmlTui >= 0.7"),
                 qPrintable(QString::fromUtf8(legacyAnsi.err)));

        // 2. Non-interactive Runner handshake (explicit interactive:false) fails fast.
        QElapsedTimer nonIntTimer;
        nonIntTimer.start();
        const auto nonInteractive = runLauncher(
            {QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--startup-timeout-ms"),
             QStringLiteral("4000"), QStringLiteral("--"), selfBin, QStringLiteral("--peer"),
             QStringLiteral("non-interactive-ack")},
            sessionDir);
        QCOMPARE(nonInteractive.code, 2);
        QVERIFY2(
            nonIntTimer.elapsed() < 2500,
            qPrintable(QStringLiteral("Expected fast non-interactive handshake failure, took %1 ms")
                           .arg(nonIntTimer.elapsed())));
        QVERIFY2(nonInteractive.err.contains("non-interactive Runner handshake"),
                 qPrintable(QString::fromUtf8(nonInteractive.err)));
        QVERIFY2(nonInteractive.err.contains("mode=embedded"),
                 qPrintable(QString::fromUtf8(nonInteractive.err)));

        // 3. Legacy handshake lacking `interactive` capability field and `ready` event.
        const auto legacyAck = runLauncher({QStringLiteral("s"), QStringLiteral("start"),
                                            QStringLiteral("--startup-timeout-ms"),
                                            QStringLiteral("2000"), QStringLiteral("--"), selfBin,
                                            QStringLiteral("--peer"), QStringLiteral("legacy-ack")},
                                           sessionDir);
        QCOMPARE(legacyAck.code, 2);
        QVERIFY2(legacyAck.err.contains("without interactive session support"),
                 qPrintable(QString::fromUtf8(legacyAck.err)));

        // 4. Child exiting early before handshake gives explicit exit code diagnostic.
        const auto earlyExit = runLauncher({QStringLiteral("s"), QStringLiteral("start"),
                                            QStringLiteral("--startup-timeout-ms"),
                                            QStringLiteral("2000"), QStringLiteral("--"), selfBin,
                                            QStringLiteral("--peer"), QStringLiteral("early-exit")},
                                           sessionDir);
        QCOMPARE(earlyExit.code, 2);
        QVERIFY2(earlyExit.err.contains("exitCode=42"),
                 qPrintable(QString::fromUtf8(earlyExit.err)));
    }

    void sessionCliHardeningRegressions() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sessionDir = temp.filePath(QStringLiteral("sessions"));
        bool stopped = false;
        const auto cleanup = qScopeGuard([&] {
            if (!stopped) {
                (void)runLauncher(
                    {QStringLiteral("s"), QStringLiteral("stop"), QStringLiteral("--all")},
                    sessionDir);
            }
        });

        // 1. Boolean flags reject `--flag=value` forms across verbs.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("k"),
                              QStringLiteral("--quiet=false")},
                             sessionDir)
                     .code,
                 2);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("frame"),
                              QStringLiteral("--styled=true")},
                             sessionDir)
                     .code,
                 2);
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("tree"),
                              QStringLiteral("--include-hidden=1")},
                             sessionDir)
                     .code,
                 2);

        // 2. Irrelevant output flags are rejected on `frame --no-frame` and `logs --styled`.
        QCOMPARE(runLauncher(
                     {QStringLiteral("s"), QStringLiteral("frame"), QStringLiteral("--no-frame")},
                     sessionDir)
                     .code,
                 2);
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("logs"), QStringLiteral("--styled")},
                        sessionDir)
                .code,
            2);

        // 3. `connect --session x strayPos` rejects stray positional argument alongside --session.
        QCOMPARE(runLauncher({QStringLiteral("s"), QStringLiteral("connect"),
                              QStringLiteral("--session"), QStringLiteral("missing"),
                              QStringLiteral("extra")},
                             sessionDir)
                     .code,
                 2);

        // 4. `export -o <path>` failing on missing session must NOT clobber an existing file.
        const QString sentinelPath = temp.filePath(QStringLiteral("keep.js"));
        {
            QFile sentinel(sentinelPath);
            QVERIFY(sentinel.open(QIODevice::WriteOnly | QIODevice::Text));
            sentinel.write("/* original */\n");
        }
        const auto badExport =
            runLauncher({QStringLiteral("s"), QStringLiteral("export"), QStringLiteral("--session"),
                         QStringLiteral("nonexistent"), QStringLiteral("-o"), sentinelPath},
                        sessionDir);
        QVERIFY(badExport.code != 0);
        {
            QFile sentinel(sentinelPath);
            QVERIFY(sentinel.open(QIODevice::ReadOnly | QIODevice::Text));
            QCOMPARE(sentinel.readAll(), QByteArray("/* original */\n"));
        }

        // Start a real-clock session to verify wait-text timeout preservation, batch --quiet +
        // per-command --json, and buildArguments(undefined).
        QCOMPARE(
            runLauncher({QStringLiteral("s"), QStringLiteral("start"), QStringLiteral("--name"),
                         QStringLiteral("hard"), QStringLiteral("--clock"), QStringLiteral("real"),
                         QStringLiteral("--"), fixtureBinary()},
                        sessionDir)
                .code,
            0);

        // 5. `wait-text --timeout 100` surfaces the inner timeout error (not watchdog interrupt).
        const auto waitFail = runLauncher(
            {QStringLiteral("s"), QStringLiteral("wait-text"), QStringLiteral("NEVER_PRESENT"),
             QStringLiteral("--timeout"), QStringLiteral("100"), QStringLiteral("--json")},
            sessionDir);
        QCOMPARE(waitFail.code, 1);
        const QJsonObject waitObj = parseLastJsonLine(waitFail.out);
        QCOMPARE(waitObj.value(QStringLiteral("ok")).toBool(true), false);
        const QString waitErr = waitObj.value(QStringLiteral("error")).toString();
        QVERIFY2(waitErr.contains(QStringLiteral("Timed out")) &&
                     !waitErr.contains(QStringLiteral("interrupted")),
                 qPrintable(waitErr));

        // 6. `batch --quiet` allows a per-command `--json` override without conflicting.
        QProcess batchJson;
        batchJson.setProcessEnvironment(baseEnv(sessionDir));
        batchJson.start(launcherBinary(), {QStringLiteral("s"), QStringLiteral("batch"),
                                           QStringLiteral("hard"), QStringLiteral("--quiet")});
        QVERIFY(batchJson.waitForStarted(5000));
        batchJson.write("stats --json\n");
        batchJson.closeWriteChannel();
        QVERIFY(batchJson.waitForFinished(10000));
        QCOMPARE(batchJson.exitCode(), 0);
        const QJsonObject statsObj = parseLastJsonLine(batchJson.readAllStandardOutput());
        QVERIFY(statsObj.value(QStringLiteral("ok")).toBool());
        QVERIFY(statsObj.contains(QStringLiteral("frameStats")));

        // 7. JS facade `buildArguments` accepts explicit `undefined` trailing optional args.
        const auto undefEval = runLauncher(
            {QStringLiteral("s"), QStringLiteral("eval"),
             QStringLiteral("app.expectText(\"TESTRUNNER FIXTURE\", undefined); return 123;"),
             QStringLiteral("--no-record"), QStringLiteral("--json")},
            sessionDir);
        QCOMPARE(undefEval.code, 0);
        QCOMPARE(parseLastJsonLine(undefEval.out).value(QStringLiteral("result")).toInt(), 123);

        // 8. `--no-record` works even on a command that cleanly exits the app.
        const auto quitNoRec =
            runLauncher({QStringLiteral("s"), QStringLiteral("press"), QStringLiteral("q"),
                         QStringLiteral("--no-record"), QStringLiteral("--json")},
                        sessionDir);
        QCOMPARE(quitNoRec.code, 0);
        QVERIFY(parseLastJsonLine(quitNoRec.out).value(QStringLiteral("exited")).toBool());
        stopped = true;
        QVERIFY(waitForSessionCount(sessionDir, 0));
    }
#endif

    void rawInteractivePipelinedStdin() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString artifacts = temp.filePath(QStringLiteral("raw-pipelined"));

        QProcess child;
        QProcessEnvironment env = baseEnv({});
        env.insert(QStringLiteral("QMLTUI_RUNNER_INTERACTIVE"), QStringLiteral("1"));
        env.insert(QStringLiteral("QMLTUI_RUNNER_CLOCK"), QStringLiteral("real"));
        env.insert(QStringLiteral("QMLTUI_RUNNER_ARTIFACT_DIR"), artifacts);
        child.setProcessEnvironment(env);
        child.start(fixtureBinary(), {});
        QVERIFY2(child.waitForStarted(5000), qPrintable(child.errorString()));

        QByteArray buf;
        QJsonObject ready;
        QVERIFY(readJsonLineFromProcess(child, buf, &ready, 5000));
        QCOMPARE(ready.value(QStringLiteral("event")).toString(), QStringLiteral("ready"));

        // Write three commands back-to-back without waiting for replies so the
        // second arrives while the first is blocked in sleep()'s event loop.
        const QByteArray pipelined = QByteArrayLiteral(
            "{\"id\":1,\"cmd\":\"sleep\",\"args\":{\"durationMs\":250},\"include\":{\"frame\":"
            "false}}\n"
            "{\"id\":2,\"cmd\":\"press\",\"args\":{\"key\":\"k\"},\"include\":{\"frame\":false}}\n"
            "{\"id\":3,\"cmd\":\"close\"}\n");
        QCOMPARE(child.write(pipelined), pipelined.size());
        child.closeWriteChannel();

        QJsonObject r1;
        QJsonObject r2;
        QJsonObject r3;
        QVERIFY(readJsonLineFromProcess(child, buf, &r1, 5000));
        QVERIFY(readJsonLineFromProcess(child, buf, &r2, 5000));
        QVERIFY(readJsonLineFromProcess(child, buf, &r3, 5000));
        QCOMPARE(r1.value(QStringLiteral("id")).toInt(), 1);
        QVERIFY2(r1.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QString::fromUtf8(QJsonDocument(r1).toJson())));
        QCOMPARE(r2.value(QStringLiteral("id")).toInt(), 2);
        QVERIFY2(r2.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QString::fromUtf8(QJsonDocument(r2).toJson())));
        QCOMPARE(r3.value(QStringLiteral("id")).toInt(), 3);
        QVERIFY(r3.value(QStringLiteral("ok")).toBool());
        QVERIFY(r3.value(QStringLiteral("closed")).toBool());
        QVERIFY(
            r3.value(QStringLiteral("frame")).toString().contains(QStringLiteral("STATUS: KEY K")));

        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(child.exitCode(), 0);
    }

    void ansiLineTruncationUnit() {
        using qmltui::runner_cli::truncateAnsiLine;

        // 1. SGR-styled bordered header truncated at 12 cols preserves prefix styles and drops
        // right corner.
        const QByteArray bordered =
            QByteArrayLiteral("\033[38;2;127;219;202m\xe2\x95\xad\xe2\x94\x80 Title ") +
            QByteArray(40, '-') +
            QByteArrayLiteral(" [\xe2\x97\x8f Ready] \xe2\x94\x80\xe2\x95\xae\033[0m");
        const QByteArray cut = truncateAnsiLine(bordered, 12);
        QCOMPARE(cut,
                 QByteArrayLiteral("\033[38;2;127;219;202m\xe2\x95\xad\xe2\x94\x80 Title ---"));
        QVERIFY(!cut.contains("\xe2\x95\xae")); // no right-edge ╮ overwrite
        QVERIFY(!cut.contains("Ready"));

        // 2. Wide CJK grapheme straddling the cut boundary is omitted rather than overflowing.
        const QByteArray cjk = QByteArrayLiteral("abc\xe7\x95\x8cZ"); // "abc界Z" (widths 1,1,1,2,1)
        QCOMPARE(truncateAnsiLine(cjk, 4), QByteArrayLiteral("abc"));
        QCOMPARE(truncateAnsiLine(cjk, 5), QByteArrayLiteral("abc\xe7\x95\x8c"));

        // 3. Wide emoji (surrogate pair) and combining accent clusters respect cell widths.
        const QByteArray emoji = QByteArrayLiteral("ab\xf0\x9f\x9a\x80"
                                                   "cd"); // "ab🚀cd"
        QCOMPARE(truncateAnsiLine(emoji, 3), QByteArrayLiteral("ab"));
        QCOMPARE(truncateAnsiLine(emoji, 4), QByteArrayLiteral("ab\xf0\x9f\x9a\x80"));

        const QByteArray combining = QByteArrayLiteral("cafe\xcc\x81x"); // "caféx"
        QCOMPARE(truncateAnsiLine(combining, 4), QByteArrayLiteral("cafe\xcc\x81"));

        // 4. Truncating inside an OSC 8 hyperlink cleanly closes the hyperlink sequence.
        const QByteArray linked =
            QByteArrayLiteral("hi \033]8;;https://example.com\033\\click-here\033]8;;\033\\!");
        QCOMPARE(truncateAnsiLine(linked, 8),
                 QByteArrayLiteral("hi \033]8;;https://example.com\033\\click\033]8;;\033\\"));
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().value(1) == QLatin1String("--peer")) return runSessionPeer(app.arguments());
    RunnerSessionTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_runner_session.moc"
