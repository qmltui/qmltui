// Non-blocking terminal output and synchronized-output frame bracketing,
// exercised against pipes and real pseudo-terminal pairs.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QTest>
#include <QSignalSpy>
#include <fcntl.h>
#include <cerrno>
#include <cstdlib>
#include <QScopeGuard>
#include <string>
#include <atomic>
#include <thread>
#include <termios.h>
#include <unistd.h>

#include <QmlTui/Core/Primitives/Color.h>
#include <QmlTui/Core/Primitives/TerminalBackend.h>
#include <QmlTui/Core/Engine/AltScreenRenderer.h>
#include <QmlTui/Core/Engine/InlineRenderer.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Primitives/TerminalCapabilities.h>
#include <QmlTui/Core/Primitives/TerminalDevice.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Engine/RenderPhase_p.h>
#include <QmlTui/Core/Items/Column.h>
#include <QmlTui/Core/Items/Row.h>
#include <QmlTui/Core/Items/Scrollback.h>
#include <QmlTui/Core/Items/Text.h>

using namespace qmltui;

namespace {

struct Pipe {
    int readEnd = -1;
    int writeEnd = -1;
    bool open() {
        int fds[2];
        if (::pipe(fds) != 0) return false;
        readEnd = fds[0];
        writeEnd = fds[1];
#ifdef F_SETPIPE_SZ
        ::fcntl(writeEnd, F_SETPIPE_SZ, 4096); // keep the kernel buffer small
#endif
        return true;
    }
    bool openPty() {
        readEnd = ::posix_openpt(O_RDWR | O_NOCTTY);
        if (readEnd < 0 || ::grantpt(readEnd) != 0 || ::unlockpt(readEnd) != 0) return false;
        const char* name = ::ptsname(readEnd);
        if (!name) return false;
        writeEnd = ::open(name, O_RDWR | O_NOCTTY);
        if (writeEnd < 0) return false;
        termios mode;
        if (::tcgetattr(writeEnd, &mode) != 0) return false;
        ::cfmakeraw(&mode);
        return ::tcsetattr(writeEnd, TCSANOW, &mode) == 0;
    }
    ~Pipe() {
        if (readEnd >= 0) ::close(readEnd);
        if (writeEnd >= 0) ::close(writeEnd);
    }
};

std::string payloadOf(size_t size) {
    std::string payload(size, 'x');
    for (size_t i = 0; i < size; ++i)
        payload[i] = static_cast<char>('a' + i % 26);
    return payload;
}

// Reads whatever is available without blocking.
std::string readAvailable(int fd) {
    const int flags = ::fcntl(fd, F_GETFL);
    ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    std::string data;
    char buffer[65536];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof buffer);
        if (count <= 0) break;
        data.append(buffer, static_cast<size_t>(count));
    }
    ::fcntl(fd, F_SETFL, flags);
    return data;
}

} // namespace

class TestTerminalDevice : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void testBlockingWriteUnchanged();
    void testAsyncWriteQueuesAndDrainsFromEventLoop();
    void testFlushBlockingCompletesQueue();
    void testSyncOutputBracketsFrame();
    void testDisableTimeoutPreservesQueue_data();
    void testDisableTimeoutPreservesQueue();
    void testFinishTimeoutRestoresFlags_data();
    void testFinishTimeoutRestoresFlags();
    void testFlushDeadlineWithSlowReader();
    void testStreamPrintLaysOutPrompt();
    void testPtyShutdownRestoresRawMode();
    void testDestructorUsesBoundedShutdown();
    void testScrollbackAcrossModes();
    void testScrollbackHistoryRows();
    void testScrollbackQueueLimit();
    void testOsc11BackgroundOutput();
    void testOsc11InlineBackgroundOutput();
    void testResizeRepaint();
    void testInlineHeadlessDiffBytes();
    void testScrollbackCompositeLayoutClean();
    void testScrollbackWrapAndResizePooledDelegate();
    void testInlineRecordingSuppressesCursorQuery();
    void testFlushBlockingNegativeTimeout();
};

void TestTerminalDevice::initTestCase() {
    qputenv("QMLTUI_RUNNER_CAPTURE_AFTER_MS",
            "0"); // a test-session variable keeps Terminal off stdout
}

void TestTerminalDevice::testBlockingWriteUnchanged() {
    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    QVERIFY(!device.asyncOutput());
    QVERIFY(device.write("hello"));
    QCOMPARE(device.pendingBytes(), size_t(0));
    QCOMPARE(readAvailable(pipe.readEnd), std::string("hello"));
}

void TestTerminalDevice::testAsyncWriteQueuesAndDrainsFromEventLoop() {
    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    device.setAsyncOutput(true);
    QVERIFY(device.asyncOutput());
    int drained = 0;
    device.setDrainedCallback([&] { ++drained; });

    const std::string payload = payloadOf(1 << 20);
    QElapsedTimer timer;
    timer.start();
    QVERIFY(device.write(payload));
    QVERIFY2(timer.elapsed() < 500, "write() must not block on a full pipe");
    QVERIFY(device.pendingBytes() > 0);
    QVERIFY(device.write("tail")); // ordering is preserved behind the queue
    QCOMPARE(drained, 0);

    std::string received;
    QElapsedTimer guard;
    guard.start();
    while (received.size() < payload.size() + 4 && guard.elapsed() < 5000) {
        received += readAvailable(pipe.readEnd);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    QCOMPARE(received.size(), payload.size() + 4);
    QVERIFY(received.compare(0, payload.size(), payload) == 0);
    QCOMPARE(received.substr(payload.size()), std::string("tail"));
    QTRY_COMPARE(device.pendingBytes(), size_t(0));
    QCOMPARE(drained, 1);

    device.setAsyncOutput(false);
    QVERIFY(!device.asyncOutput());
    QVERIFY((::fcntl(pipe.writeEnd, F_GETFL) & O_NONBLOCK) == 0); // flags restored
}

void TestTerminalDevice::testFlushBlockingCompletesQueue() {
    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    device.setAsyncOutput(true);
    const std::string payload = payloadOf(512 * 1024);
    QVERIFY(device.write(payload));
    QVERIFY(device.pendingBytes() > 0);

    std::string received;
    std::thread reader([&] {
        char buffer[65536];
        while (received.size() < payload.size()) {
            const ssize_t count = ::read(pipe.readEnd, buffer, sizeof buffer);
            if (count <= 0) break;
            received.append(buffer, static_cast<size_t>(count));
        }
    });
    QVERIFY(device.flushBlocking(5000));
    QCOMPARE(device.pendingBytes(), size_t(0));
    reader.join();
    QVERIFY(received == payload);
}

void TestTerminalDevice::testDisableTimeoutPreservesQueue_data() {
    QTest::addColumn<bool>("pty");
    QTest::newRow("pipe") << false;
    QTest::newRow("pty") << true;
}

void TestTerminalDevice::testDisableTimeoutPreservesQueue() {
    QFETCH(bool, pty);
    Pipe pipe;
    QVERIFY(pty ? pipe.openPty() : pipe.open());
    TerminalDevice device(pipe.writeEnd);
    const int originalFlags = ::fcntl(pipe.writeEnd, F_GETFL);
    QVERIFY(device.setAsyncOutput(true));
    const std::string payload = payloadOf(512 * 1024);
    QVERIFY(device.write(payload));
    const size_t pending = device.pendingBytes();
    QVERIFY(pending > 0);
    QVERIFY(!device.setAsyncOutput(false, 10));
    QVERIFY(device.asyncOutput());
    QVERIFY(device.pendingBytes() > 0);
    QVERIFY(::fcntl(pipe.writeEnd, F_GETFL) & O_NONBLOCK);
    QVERIFY(device.write("tail"));
    std::string received;
    QElapsedTimer guard;
    guard.start();
    while (device.pendingBytes() && guard.elapsed() < 5000) {
        received += readAvailable(pipe.readEnd);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    received += readAvailable(pipe.readEnd);
    QCOMPARE(received, payload + "tail");
    QVERIFY(device.setAsyncOutput(false, 10));
    const int restoredFlags = ::fcntl(pipe.writeEnd, F_GETFL);
    QVERIFY(restoredFlags != -1);
    QCOMPARE(restoredFlags & O_NONBLOCK, originalFlags & O_NONBLOCK);
    QVERIFY(device.write("blocking"));
    QCOMPARE(readAvailable(pipe.readEnd), std::string("blocking"));
    QVERIFY(device.finishOutput(100));
    QVERIFY(QByteArray::fromStdString(readAvailable(pipe.readEnd)).endsWith("\033[?25h\033[0m"));
}

void TestTerminalDevice::testFinishTimeoutRestoresFlags_data() {
    testDisableTimeoutPreservesQueue_data();
}

void TestTerminalDevice::testFinishTimeoutRestoresFlags() {
    QFETCH(bool, pty);
    Pipe pipe;
    QVERIFY(pty ? pipe.openPty() : pipe.open());
    const int originalFlags = ::fcntl(pipe.writeEnd, F_GETFL);
    QElapsedTimer timer;
    {
        TerminalDevice device(pipe.writeEnd);
        QVERIFY(device.setAsyncOutput(true));
        QVERIFY(device.write(payloadOf(512 * 1024)));
        QVERIFY(device.pendingBytes() > 0);
        // Also handle a descriptor whose owner restored blocking mode early.
        QVERIFY(::fcntl(pipe.writeEnd, F_SETFL, originalFlags) == 0);
        timer.start();
        QVERIFY(!device.finishOutput(20));
        QVERIFY(timer.elapsed() < 1000);
        QCOMPARE(device.pendingBytes(), size_t(0));
        QVERIFY(!device.asyncOutput());
        const int restoredFlags = ::fcntl(pipe.writeEnd, F_GETFL);
        QVERIFY(restoredFlags != -1);
        QCOMPARE(restoredFlags & O_NONBLOCK, originalFlags & O_NONBLOCK);
        QVERIFY(!device.write("must not block"));
        QVERIFY(!device.finishOutput(20));
    }
    QVERIFY(timer.elapsed() < 1000); // no second blocking write in the destructor
}

void TestTerminalDevice::testFlushDeadlineWithSlowReader() {
    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    QVERIFY(device.setAsyncOutput(true));
    QVERIFY(device.write(payloadOf(1 << 20)));
    std::atomic<bool> stop{false};
    std::thread reader([&]() {
        const int flags = ::fcntl(pipe.readEnd, F_GETFL);
        ::fcntl(pipe.readEnd, F_SETFL, flags | O_NONBLOCK);
        char buffer[4096];
        while (!stop.load()) {
            const ssize_t count = ::read(pipe.readEnd, buffer, sizeof buffer);
            if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    QElapsedTimer timer;
    timer.start();
    const bool flushed = device.flushBlocking(40);
    const qint64 elapsed = timer.elapsed();
    stop = true;
    reader.join();
    // Explicitly finish to avoid spending the default shutdown deadline here.
    (void)device.finishOutput(0);
    QVERIFY(!flushed);
    QVERIFY2(elapsed < 500, "the timeout must apply to the entire flush, not each poll");
}

void TestTerminalDevice::testStreamPrintLaysOutPrompt() {
    class Prompt final : public Item {
    public:
        explicit Prompt(Item* parent) : Item(parent) { setImplicitHeight(1); }

    protected:
        void updateLayout() override { setImplicitHeight(3); }
        void paint(TextGridBuffer& buffer, int x, int y, const ClipRect&) const override {
            buffer.writeText(x, y + 2, QStringLiteral("THIRD ROW"));
        }
    };
    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    Terminal terminal;
    terminal.setMode(Terminal::Mode::Inline);
    new Prompt(&terminal);
    InlineRenderer renderer;
    renderer.resize(30, 8);
    renderer.start(&terminal, device);
    QVERIFY(renderer.renderFrame(&terminal, device, "message\r\n"));
    const std::string output = readAvailable(pipe.readEnd);
    QVERIFY(output.find("message\r\n") != std::string::npos);
    QVERIFY(output.find("THIRD ROW") != std::string::npos);
    QCOMPARE(renderer.currentBuffer()->height(), 3);
}

void TestTerminalDevice::testPtyShutdownRestoresRawMode() {
    Pipe pty;
    QVERIFY(pty.openPty());
    termios original;
    QVERIFY(::tcgetattr(pty.writeEnd, &original) == 0);
    original.c_lflag |= ECHO | ICANON | ISIG;
    QVERIFY(::tcsetattr(pty.writeEnd, TCSANOW, &original) == 0);
    const int savedInput = ::dup(STDIN_FILENO);
    QVERIFY(savedInput >= 0);
    const auto restoreInput = qScopeGuard([&] {
        ::dup2(savedInput, STDIN_FILENO);
        ::close(savedInput);
    });
    QVERIFY(::dup2(pty.writeEnd, STDIN_FILENO) >= 0);
    TerminalDevice device(pty.writeEnd);
    QVERIFY(device.setAsyncOutput(true));
    QVERIFY(device.enableRawMode());
    QVERIFY(device.write(payloadOf(512 * 1024)));
    QVERIFY(!device.finishOutput(20));
    QVERIFY(device.disableRawMode());
    termios restored;
    QVERIFY(::tcgetattr(pty.writeEnd, &restored) == 0);
    tcflag_t transientLflagMask = 0;
#ifdef PENDIN
    // BSD/macOS sets PENDIN in c_lflag internally when toggling canonical mode.
    transientLflagMask |= static_cast<tcflag_t>(PENDIN);
#endif
    QCOMPARE(restored.c_lflag & ~transientLflagMask, original.c_lflag & ~transientLflagMask);
    QCOMPARE(restored.c_iflag, original.c_iflag);
    QCOMPARE(restored.c_oflag, original.c_oflag);
    QCOMPARE(restored.c_cflag, original.c_cflag);
}

void TestTerminalDevice::testDestructorUsesBoundedShutdown() {
    Pipe pty;
    QVERIFY(pty.openPty());
    const int originalFlags = ::fcntl(pty.writeEnd, F_GETFL);
    QElapsedTimer timer;
    {
        TerminalDevice device(pty.writeEnd);
        QVERIFY(device.setAsyncOutput(true));
        QVERIFY(device.write(payloadOf(512 * 1024)));
        QVERIFY(device.pendingBytes() > 0);
        timer.start();
    }
    QVERIFY2(timer.elapsed() < 4000, "destruction must honor the 2 s default flush deadline");
    const int restoredFlags = ::fcntl(pty.writeEnd, F_GETFL);
    QVERIFY(restoredFlags != -1);
    QCOMPARE(restoredFlags & O_NONBLOCK, originalFlags & O_NONBLOCK);
}

void TestTerminalDevice::testSyncOutputBracketsFrame() {
    Terminal terminal;
    terminal.setColor(Color("#123456"));
    terminal.engine()->setTestViewportSize(QSize(8, 1));

    for (const bool synchronize : {true, false}) {
        Pipe pipe;
        QVERIFY(pipe.open());
        TerminalDevice device(pipe.writeEnd);
        AltScreenRenderer renderer;
        renderer.setOutputEnabled(true);
        TerminalCapabilities capabilities;
        capabilities.syncOutput = synchronize;
        renderer.setCapabilities(capabilities);
        renderer.resize(8, 1);
        renderer.start(&terminal, device);
        (void)readAvailable(pipe.readEnd); // discard the clear-screen prologue

        QVERIFY(renderer.renderFrame(&terminal, device));
        const std::string frame = readAvailable(pipe.readEnd);
        QVERIFY(!frame.empty());
        QCOMPARE(QByteArray::fromStdString(frame).startsWith("\033[?2026h"), synchronize);
        QCOMPARE(QByteArray::fromStdString(frame).endsWith("\033[?2026l"), synchronize);
        QVERIFY(frame.find("48;2;18;52;86") != std::string::npos);

        // An unchanged frame writes nothing, not even the bracketing.
        QVERIFY(renderer.renderFrame(&terminal, device));
        QVERIFY(readAvailable(pipe.readEnd).empty());
        QCOMPARE(renderer.lastFrameStats().diffBytes, qint64(0));
    }
}

void TestTerminalDevice::testScrollbackAcrossModes() {
    Pipe pipe;
    QVERIFY(pipe.open());
    const int savedOutput = ::dup(STDOUT_FILENO);
    QVERIFY(savedOutput >= 0);
    const auto restoreOutput = qScopeGuard([&] {
        ::dup2(savedOutput, STDOUT_FILENO);
        ::close(savedOutput);
    });
    QVERIFY(::dup2(pipe.writeEnd, STDOUT_FILENO) >= 0);
    Terminal terminal;
    auto* engine = terminal.engine();
    engine->setTestViewportSize(QSize(30, 8));
    engine->setTerminalOutputEnabled(true);
    auto commit = [&] {
        return QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection);
    };
    QVERIFY(commit());
    QVERIFY(readAvailable(pipe.readEnd).find("\033[?1049h") != std::string::npos);

    {
        Scrollback history(&terminal);
        QVERIFY(history.print(QString::fromUtf8("first café\n")));
        QVERIFY(history.print(QStringLiteral("second")));
        QSignalSpy rejected(&history, &Scrollback::outputRejected);
        QTest::ignoreMessage(
            QtWarningMsg, QRegularExpression(QStringLiteral(
                              "Scrollback queue limit \\(1 MiB\\) exceeded; submission rejected")));
        QVERIFY(!history.print(QString(TerminalEngine::ScrollbackQueueLimit, 'x')));
        QCOMPARE(rejected.count(), 1);
    } // Accepted bytes belong to the session, not the output object.
    QVERIFY(commit());
    QVERIFY(readAvailable(pipe.readEnd).find("first") == std::string::npos);
    QVERIFY(engine->pendingScrollbackBytes() > 0);

    terminal.setMode(Terminal::Mode::Inline);
    QVERIFY(commit());
    const std::string resumed = readAvailable(pipe.readEnd);
    const auto exit = resumed.find("\033[?1049l");
    const auto first = resumed.find("first café\r\n");
    const auto second = resumed.find("second\r\n");
    QVERIFY(exit != std::string::npos);
    QVERIFY(first != std::string::npos);
    QVERIFY(second != std::string::npos);
    QVERIFY(exit < first && first < second);
    QCOMPARE(engine->pendingScrollbackBytes(), size_t(0));
    QCOMPARE(terminal.engine(), engine);
    QVERIFY(commit());
    QVERIFY(readAvailable(pipe.readEnd).find("first") == std::string::npos);

    terminal.setMode(Terminal::Mode::AltScreen);
    QVERIFY(commit());
    (void)readAvailable(pipe.readEnd);
    Scrollback history(&terminal);
    QVERIFY(history.print(QStringLiteral("shutdown output")));
    engine->stop();
    const std::string stopped = readAvailable(pipe.readEnd);
    QVERIFY(stopped.find("\033[?1049l") < stopped.find("shutdown output\r\n"));
    QVERIFY(stopped.find("shutdown output\r\n") != std::string::npos);
    engine->stop();
    QVERIFY(readAvailable(pipe.readEnd).empty());
}

void TestTerminalDevice::testScrollbackHistoryRows() {
    // The test-session variable from initTestCase keeps output off and turns
    // history recording on: rows commit with their bytes, without a terminal.
    Terminal terminal;
    auto* engine = terminal.engine();
    engine->setTestViewportSize(QSize(30, 8));
    QVERIFY(engine->testSession());
    QVERIFY(!engine->terminalOutputEnabled());
    QVERIFY(engine->scrollbackHistoryEnabled());
    auto commit = [&] {
        return QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection);
    };
    const auto rowText = [](const TextGridBuffer& rows, int y) {
        QString text;
        for (int x = 0; x < rows.width(); ++x) {
            const Cell& cell = rows.cellAt(x, y);
            if (cell.continuation) continue;
            text += cell.character().isEmpty() ? QStringLiteral(" ")
                                               : QString::fromUtf8(cell.character());
        }
        while (text.endsWith(QLatin1Char(' ')))
            text.chop(1);
        return text;
    };
    QSignalSpy committed(engine, &TerminalEngine::scrollbackCommitted);

    Scrollback history(&terminal);
    QVERIFY(history.print(
        QStringLiteral("\033[1;31mred\033[0m\tx\n"))); // escapes dropped, tab expanded, one row
    QVERIFY(history.print(QStringLiteral("a\nb")));    // two rows
    TextGridBuffer painted;
    QVERIFY(painted.resize(12, 2));
    painted.writeText(0, 0, QString::fromUtf8("wide 世界"));
    painted.fillRect(0, 1, 3, 1, " ", uint32_t(0), 0xFF0000FFu); // coloured blanks are content
    QVERIFY(engine->submitScrollback(painted));
    QCOMPARE(engine->pendingScrollbackRowCount(), size_t(5));
    QCOMPARE(engine->committedScrollbackTotal(), quint64(0));

    QVERIFY(commit()); // AltScreen keeps rows pending
    QCOMPARE(committed.count(), 0);
    QCOMPARE(engine->committedScrollbackTotal(), quint64(0));

    terminal.setMode(Terminal::Mode::Inline);
    QVERIFY(commit());
    QCOMPARE(committed.count(), 1);
    QCOMPARE(committed.first().first().toULongLong(), qulonglong(5));
    QCOMPARE(engine->committedScrollbackTotal(), quint64(5));
    QCOMPARE(engine->committedScrollbackRowCount(), 5);
    QCOMPARE(engine->pendingScrollbackRowCount(), size_t(0));

    const TextGridBuffer rows = engine->committedScrollback();
    QCOMPARE(rows.height(), 5);
    QCOMPARE(rowText(rows, 0), QStringLiteral("red     x"));
    QCOMPARE(rowText(rows, 1), QStringLiteral("a"));
    QCOMPARE(rowText(rows, 2), QStringLiteral("b"));
    QCOMPARE(rowText(rows, 3), QString::fromUtf8("wide 世界"));
    QCOMPARE(rowText(rows, 4), QString());
    QCOMPARE(rows.cellAt(2, 4).bgColor, uint32_t(0xFF0000FF));
    QCOMPARE(rows.cellAt(3, 4).bgColor, uint32_t(0)); // the row was stored trimmed

    QCOMPARE(engine->committedScrollback(3).height(), 2); // from a total-row mark
    QCOMPARE(engine->committedScrollback(99).height(), 0);

    engine->setScrollbackHistoryLimit(2); // retention drops the oldest rows
    QCOMPARE(engine->committedScrollbackRowCount(), 2);
    QCOMPARE(engine->committedScrollbackTotal(), quint64(5));
    QCOMPARE(engine->committedScrollback(0).height(), 2); // clamped to the oldest retained row
    QCOMPARE(rowText(engine->committedScrollback(0), 0), QString::fromUtf8("wide 世界"));

    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QStringLiteral(
                             "Scrollback queue limit \\(1 MiB\\) exceeded; submission rejected")));
    QVERIFY(!history.print(QString(TerminalEngine::ScrollbackQueueLimit, 'x')));
    QCOMPARE(engine->pendingScrollbackRowCount(), size_t(0)); // rejected as one unit
    QCOMPARE(engine->pendingScrollbackBytes(), size_t(0));

    engine->setScrollbackHistoryEnabled(false);
    QVERIFY(history.print(QStringLiteral("unrecorded")));
    QVERIFY(commit());
    QCOMPARE(engine->committedScrollbackTotal(), quint64(5));
    QCOMPARE(engine->committedScrollbackRowCount(), 0);
}

void TestTerminalDevice::testScrollbackQueueLimit() {
    const auto restoreEnv = qScopeGuard([] { qunsetenv("QMLTUI_SCROLLBACK_QUEUE_LIMIT"); });

    {
        Terminal terminal;
        auto* engine = terminal.engine();
        QCOMPARE(engine->scrollbackQueueLimit(), TerminalEngine::DefaultScrollbackQueueLimit);
        QCOMPARE(TerminalEngine::DefaultScrollbackQueueLimit, size_t(1024 * 1024));
        QCOMPARE(TerminalEngine::ScrollbackQueueLimit, TerminalEngine::DefaultScrollbackQueueLimit);

        Scrollback history(&terminal);
        QSignalSpy rejected(&history, &Scrollback::outputRejected);

        engine->setScrollbackQueueLimit(16);
        QCOMPARE(engine->scrollbackQueueLimit(), size_t(16));
        QVERIFY(history.print(QStringLiteral("hello"))); // "hello\r\n" = 7 bytes
        QCOMPARE(engine->pendingScrollbackBytes(), size_t(7));
        QCOMPARE(engine->pendingScrollbackRowCount(), size_t(1));

        QTest::ignoreMessage(
            QtWarningMsg, QRegularExpression(QStringLiteral(
                              "Scrollback queue limit \\(16 B\\) exceeded; submission rejected")));
        QVERIFY(!history.print(QStringLiteral("0123456789"))); // +12 bytes > 16
        QCOMPARE(rejected.count(), 1);
        QCOMPARE(rejected.takeFirst().first().toString(),
                 QStringLiteral("Scrollback queue limit (16 B) exceeded; submission rejected"));
        // Already-accepted bytes and rows remain intact on overflow.
        QCOMPARE(engine->pendingScrollbackBytes(), size_t(7));
        QCOMPARE(engine->pendingScrollbackRowCount(), size_t(1));

        // Lowering the limit below pending bytes retains accepted output and rejects new writes.
        engine->setScrollbackQueueLimit(4);
        QCOMPARE(engine->pendingScrollbackBytes(), size_t(7));
        QTest::ignoreMessage(
            QtWarningMsg, QRegularExpression(QStringLiteral(
                              "Scrollback queue limit \\(4 B\\) exceeded; submission rejected")));
        QVERIFY(!history.print(QStringLiteral("a")));
        QCOMPARE(rejected.count(), 1);
        rejected.clear();
        QCOMPARE(engine->pendingScrollbackBytes(), size_t(7));

        // Raising the limit unlocks new submissions; KiB formatting applies on exact KiB multiples.
        engine->setScrollbackQueueLimit(2048);
        QVERIFY(history.print(QStringLiteral("0123456789")));
        QCOMPARE(engine->pendingScrollbackBytes(), size_t(19));

        QTest::ignoreMessage(
            QtWarningMsg, QRegularExpression(QStringLiteral(
                              "Scrollback queue limit \\(2 KiB\\) exceeded; submission rejected")));
        QVERIFY(!history.print(QString(2048, QLatin1Char('z'))));
        QCOMPARE(rejected.count(), 1);
        rejected.clear();

        // Styled spans / painted rows serialize ANSI SGR bytes and obey the same limit.
        Span styledSpan;
        styledSpan.setText(QString(2048, QLatin1Char('s')));
        styledSpan.setBold(true);
        QTest::ignoreMessage(
            QtWarningMsg, QRegularExpression(QStringLiteral(
                              "Scrollback queue limit \\(2 KiB\\) exceeded; submission rejected")));
        QVERIFY(!history.print(styledSpan));
        QCOMPARE(rejected.count(), 1);
    }

    qputenv("QMLTUI_SCROLLBACK_QUEUE_LIMIT", "24");
    {
        Terminal terminal;
        auto* engine = terminal.engine();
        QCOMPARE(engine->scrollbackQueueLimit(), size_t(24));
        Scrollback history(&terminal);
        QVERIFY(history.print(QStringLiteral("fits")));
        QTest::ignoreMessage(
            QtWarningMsg, QRegularExpression(QStringLiteral(
                              "Scrollback queue limit \\(24 B\\) exceeded; submission rejected")));
        QVERIFY(!history.print(QString(24, QLatin1Char('x'))));
    }

    qputenv("QMLTUI_SCROLLBACK_QUEUE_LIMIT", "-1");
    {
        Terminal terminal;
        QCOMPARE(terminal.engine()->scrollbackQueueLimit(),
                 TerminalEngine::DefaultScrollbackQueueLimit);
    }

    qputenv("QMLTUI_SCROLLBACK_QUEUE_LIMIT", "invalid");
    {
        Terminal terminal;
        QCOMPARE(terminal.engine()->scrollbackQueueLimit(),
                 TerminalEngine::DefaultScrollbackQueueLimit);
    }
}

void TestTerminalDevice::testOsc11BackgroundOutput() {
    Pipe pipe;
    QVERIFY(pipe.open());
    const int savedOutput = ::dup(STDOUT_FILENO);
    QVERIFY(savedOutput >= 0);
    const auto restoreOutput = qScopeGuard([&] {
        ::dup2(savedOutput, STDOUT_FILENO);
        ::close(savedOutput);
    });
    QVERIFY(::dup2(pipe.writeEnd, STDOUT_FILENO) >= 0);

    Terminal terminal;
    terminal.setColor(Color("#123456"));
    auto* engine = terminal.engine();
    engine->setTestViewportSize(QSize(20, 5));
    engine->setTerminalOutputEnabled(true);

    auto commit = [&] {
        return QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection);
    };
    QVERIFY(commit());

    const std::string startOutput = readAvailable(pipe.readEnd);
    // Verify OSC 11 was sent with the formatted hex color
    QVERIFY(startOutput.find("\033]11;#123456\a") != std::string::npos);

    // Dynamic color change writes new OSC 11 sequence
    terminal.setColor(Color("#654321"));
    const std::string colorChangeOutput = readAvailable(pipe.readEnd);
    QVERIFY(colorChangeOutput.find("\033]11;#654321\a") != std::string::npos);

    // Changing to transparent writes OSC 111 reset sequence
    terminal.setColor(Color("transparent"));
    const std::string transparentOutput = readAvailable(pipe.readEnd);
    QVERIFY(transparentOutput.find("\033]111\a") != std::string::npos);

    // Setting color again and stopping writes OSC 111 on exit
    terminal.setColor(Color("#abcdef"));
    (void)readAvailable(pipe.readEnd);
    engine->feedInput("\033]11;rgb:1313/1313/1313\033\\");
    engine->stop();
    const std::string stopOutput = readAvailable(pipe.readEnd);
    QVERIFY(stopOutput.find("\033]11;#131313\a") != std::string::npos);
    QVERIFY(stopOutput.find("\033]111\a") != std::string::npos);
}

void TestTerminalDevice::testOsc11InlineBackgroundOutput() {
    Pipe pipe;
    QVERIFY(pipe.open());
    const int savedOutput = ::dup(STDOUT_FILENO);
    QVERIFY(savedOutput >= 0);
    const auto restoreOutput = qScopeGuard([&] {
        ::dup2(savedOutput, STDOUT_FILENO);
        ::close(savedOutput);
    });
    QVERIFY(::dup2(pipe.writeEnd, STDOUT_FILENO) >= 0);

    Terminal terminal;
    terminal.setMode(Terminal::Mode::Inline);
    terminal.setColor(Color("#1a1b26"));
    auto* engine = terminal.engine();
    engine->setTestViewportSize(QSize(20, 5));
    engine->setTerminalOutputEnabled(true);

    auto commit = [&] {
        return QMetaObject::invokeMethod(engine, "renderFrame", Qt::DirectConnection);
    };
    QVERIFY(commit());

    const std::string startOutput = readAvailable(pipe.readEnd);
    QVERIFY(startOutput.find("\033]11;#1a1b26\a") != std::string::npos);

    // Dynamic color change in Inline mode immediately writes the new OSC 11 sequence
    terminal.setColor(Color("#eff1f5"));
    const std::string colorChangeOutput = readAvailable(pipe.readEnd);
    QVERIFY(colorChangeOutput.find("\033]11;#eff1f5\a") != std::string::npos);

    // Returning to terminal default writes OSC 111 reset immediately
    terminal.setColor(Color("default"));
    const std::string defaultOutput = readAvailable(pipe.readEnd);
    QVERIFY(defaultOutput.find("\033]111\a") != std::string::npos);

    // Setting color again and stopping restores original background and writes OSC 111
    terminal.setColor(Color("#2e3440"));
    (void)readAvailable(pipe.readEnd);
    engine->feedInput("\033]11;rgb:1313/1313/1313\033\\");
    engine->stop();
    const std::string stopOutput = readAvailable(pipe.readEnd);
    QVERIFY(stopOutput.find("\033]11;#131313\a") != std::string::npos);
    QVERIFY(stopOutput.find("\033]111\a") != std::string::npos);
}

void TestTerminalDevice::testResizeRepaint() {
    Terminal terminal;
    terminal.setColor(Color("#123456"));
    terminal.engine()->setTestViewportSize(QSize(8, 1));

    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    AltScreenRenderer renderer;
    renderer.setOutputEnabled(true);
    renderer.resize(8, 1);
    renderer.start(&terminal, device);
    (void)readAvailable(pipe.readEnd); // discard clear-screen prologue

    // Initial frame renders content and clear prologue
    QVERIFY(renderer.renderFrame(&terminal, device));
    std::string frame = readAvailable(pipe.readEnd);
    QVERIFY(!frame.empty());
    QVERIFY(frame.find("\033[2J\033[H") != std::string::npos);

    // Second render with unchanged scene writes nothing
    QVERIFY(renderer.renderFrame(&terminal, device));
    QVERIFY(readAvailable(pipe.readEnd).empty());
    QCOMPARE(renderer.lastFrameStats().diffBytes, qint64(0));

    // Resizing to identical dimensions must not clear buffer or trigger repaint
    renderer.resize(8, 1);
    QVERIFY(renderer.renderFrame(&terminal, device));
    QVERIFY(readAvailable(pipe.readEnd).empty());
    QCOMPARE(renderer.lastFrameStats().diffBytes, qint64(0));

    // Resizing to new dimensions must emit clear sequence and redraw frame
    renderer.resize(12, 1);
    QVERIFY(renderer.renderFrame(&terminal, device));
    frame = readAvailable(pipe.readEnd);
    QVERIFY(!frame.empty());
    QVERIFY(frame.find("\033[2J\033[H") != std::string::npos);
    QVERIFY(frame.find("48;2;18;52;86") != std::string::npos);

    // Resizing with an empty scene must still emit the clear sequence
    Terminal emptyTerminal;
    emptyTerminal.engine()->setTestViewportSize(QSize(10, 2));
    AltScreenRenderer blankRenderer;
    blankRenderer.setOutputEnabled(true);
    blankRenderer.resize(10, 2);
    blankRenderer.start(&emptyTerminal, device);
    (void)readAvailable(pipe.readEnd);

    QVERIFY(blankRenderer.renderFrame(&emptyTerminal, device));
    frame = readAvailable(pipe.readEnd);
    QVERIFY(frame.find("\033[2J\033[H") != std::string::npos);

    // Unchanged blank frame writes nothing
    QVERIFY(blankRenderer.renderFrame(&emptyTerminal, device));
    QVERIFY(readAvailable(pipe.readEnd).empty());

    // Resizing blank frame to new size must emit clear sequence
    blankRenderer.resize(14, 2);
    QVERIFY(blankRenderer.renderFrame(&emptyTerminal, device));
    frame = readAvailable(pipe.readEnd);
    QVERIFY(!frame.empty());
    QVERIFY(frame.find("\033[2J\033[H") != std::string::npos);
}

void TestTerminalDevice::testInlineHeadlessDiffBytes() {
    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    Terminal terminal;
    terminal.setMode(Terminal::Mode::Inline);
    auto* label = new Text(&terminal);
    label->setText(QStringLiteral("Inline headless telemetry"));

    InlineRenderer renderer;
    renderer.setOutputEnabled(false);
    renderer.resize(40, 10);
    renderer.start(&terminal, device);

    // First headless inline frame encodes ANSI diff bytes without writing to the device.
    QVERIFY(renderer.renderFrame(&terminal, device));
    QVERIFY(readAvailable(pipe.readEnd).empty());
    QVERIFY(renderer.lastFrameStats().diffBytes > 0);
    QCOMPARE(renderer.lastFrameStats().bytesWritten, qint64(0));

    // Unchanged frame diffs to zero bytes.
    QVERIFY(renderer.renderFrame(&terminal, device));
    QCOMPARE(renderer.lastFrameStats().diffBytes, qint64(0));

    // Updating the text produces non-zero diff bytes again.
    label->setText(QStringLiteral("Updated inline row"));
    QVERIFY(renderer.renderFrame(&terminal, device));
    QVERIFY(renderer.lastFrameStats().diffBytes > 0);
    QCOMPARE(renderer.lastFrameStats().bytesWritten, qint64(0));
}

void TestTerminalDevice::testScrollbackCompositeLayoutClean() {
    Terminal terminal;
    terminal.setMode(Terminal::Mode::Inline);
    terminal.engine()->setTestViewportSize(QSize(60, 12));
    terminal.engine()->setTerminalOutputEnabled(false);

    Scrollback sb(&terminal);
    Row row;
    row.setHeight(2);
    Column col(&row);
    Text line1(&col);
    line1.setText(QStringLiteral("Line one"));
    Text line2(&col);
    line2.setText(QStringLiteral("Line two"));

    sb.append(QVariant::fromValue(&row));
    QCOMPARE(RenderPhase::dirtyDuringPaintCount(), 0);
    QVERIFY(terminal.engine()->pendingScrollbackRowCount() > 0);
}

void TestTerminalDevice::testScrollbackWrapAndResizePooledDelegate() {
    QQmlEngine qmlEngine;
    qmlEngine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../QmlTui"));
    QQmlComponent delegate(&qmlEngine);
    delegate.setData(R"(
        import QtQml
        import QmlTui
        Text {
            required property string msg
            wrapMode: Text.WordWrap
            text: msg
        }
    )",
                     QUrl());
    QVERIFY2(delegate.isReady(), qPrintable(delegate.errorString()));

    Terminal terminal;
    terminal.setMode(Terminal::Mode::Inline);
    terminal.engine()->setTestViewportSize(QSize(20, 10));
    terminal.engine()->setTerminalOutputEnabled(false);

    Scrollback sb(&terminal);
    QQmlEngine::setContextForObject(&sb, qmlEngine.rootContext());
    sb.setDelegate(&delegate);

    // 30-column text wraps onto 2 rows at terminal width 20.
    const QString text = QStringLiteral("alpha beta gamma delta epsilon");
    sb.append(QVariantMap{{QStringLiteral("msg"), text}});
    const int rowsAt20 = terminal.engine()->pendingScrollbackRowCount();
    QVERIFY2(rowsAt20 >= 2,
             qPrintable(QStringLiteral("expected wrap >= 2 rows, got %1").arg(rowsAt20)));

    // Resize terminal to 40: pooled delegate adopts new terminal width and fits on 1 row.
    terminal.engine()->setTestViewportSize(QSize(40, 10));
    sb.append(QVariantMap{{QStringLiteral("msg"), text}});
    const int addedAt40 = terminal.engine()->pendingScrollbackRowCount() - rowsAt20;
    QCOMPARE(addedAt40, 1);

    // Caller-owned unset-width item passed to append(Item*) restores unset width after commit,
    // so re-appending after resize adopts the new terminal width instead of staying frozen.
    Text reusable;
    reusable.setWrapMode(Text::WordWrap);
    reusable.setText(text);
    QVERIFY(!reusable.hasExplicitWidth());
    terminal.engine()->setTestViewportSize(QSize(20, 10));
    const int before20 = terminal.engine()->pendingScrollbackRowCount();
    sb.append(&reusable);
    QVERIFY(!reusable.hasExplicitWidth());
    QVERIFY(terminal.engine()->pendingScrollbackRowCount() - before20 >= 2);
    terminal.engine()->setTestViewportSize(QSize(40, 10));
    const int before40 = terminal.engine()->pendingScrollbackRowCount();
    sb.append(&reusable);
    QVERIFY(!reusable.hasExplicitWidth());
    QCOMPARE(terminal.engine()->pendingScrollbackRowCount() - before40, 1);

    // Explicitly zero-width item keeps width == 0 instead of being stretched to terminal width.
    Text emptyBadge;
    emptyBadge.setWidth(0);
    emptyBadge.setBackgroundColor(Color::fromString(QStringLiteral("blue")));
    emptyBadge.setText(QString());
    QVERIFY(emptyBadge.hasExplicitWidth());
    QCOMPARE(emptyBadge.width(), 0);
    sb.append(&emptyBadge);
    QCOMPARE(emptyBadge.width(), 0);
}

void TestTerminalDevice::testInlineRecordingSuppressesCursorQuery() {
    class InteractiveStubBackend final : public TerminalBackend {
    public:
        explicit InteractiveStubBackend(std::string* sink) : m_sink(sink) {}
        bool enterRawMode() override { return true; }
        bool leaveRawMode() override { return true; }
        WriteStatus writeSome(const char* data, size_t size, size_t& offset) override {
            if (m_sink && offset < size) m_sink->append(data + offset, size - offset);
            offset = size;
            return WriteStatus::Done;
        }
        bool writeAll(std::string& pending, int) override {
            if (m_sink) m_sink->append(pending);
            pending.clear();
            return true;
        }
        bool supportsAsyncOutput() const override { return false; }
        bool setNonBlockingOutput(bool) override { return true; }
        void setWritableNotifications(bool) override {}
        QSize size() const override { return QSize(40, 10); }
        bool isInteractive() const override { return true; }
        bool isInputInteractive() const override { return true; }
        void startInput() override {}
        void stopInput() override {}

    private:
        std::string* m_sink = nullptr;
    };

    const bool hadTerm = qEnvironmentVariableIsSet("TERM");
    const QByteArray savedTerm = qgetenv("TERM");
    const bool hadQueryTimeout = qEnvironmentVariableIsSet("QMLTUI_QUERY_TIMEOUT_MS");
    const QByteArray savedQueryTimeout = qgetenv("QMLTUI_QUERY_TIMEOUT_MS");
    qputenv("TERM", "xterm-256color");
    qunsetenv("QMLTUI_QUERY_TIMEOUT_MS");
    auto resetEnv = qScopeGuard([=] {
        if (hadTerm)
            qputenv("TERM", savedTerm);
        else
            qunsetenv("TERM");
        if (hadQueryTimeout)
            qputenv("QMLTUI_QUERY_TIMEOUT_MS", savedQueryTimeout);
        else
            qunsetenv("QMLTUI_QUERY_TIMEOUT_MS");
    });

    std::string output;
    TerminalBackend::setFactory(
        [&output](int) { return std::make_unique<InteractiveStubBackend>(&output); });
    auto resetFactory = qScopeGuard([] { TerminalBackend::setFactory(nullptr); });

    TerminalDevice device;
    Terminal terminal;
    terminal.setMode(Terminal::Mode::Inline);
    auto* engine = terminal.engine();
    engine->setTerminalOutputEnabled(true);
    // Interactive backend allows terminal queries until capabilities are overridden (as in
    // Runner::armRecording()).
    QVERIFY(engine->canQueryTerminal());

    TerminalCapabilities caps = engine->capabilities();
    caps.colorDepth = ColorDepth::TrueColor;
    caps.syncOutput = false;
    engine->setCapabilities(caps);
    QVERIFY(!engine->canQueryTerminal());
    engine->setLiveOutput(true);

    auto* label = new Text(&terminal);
    label->setText(QStringLiteral("Recorded inline prompt"));

    InlineRenderer renderer;
    renderer.setOutputEnabled(true);
    renderer.resize(40, 10);
    renderer.start(&terminal, device);
    QVERIFY(renderer.renderFrame(&terminal, device));

    QVERIFY(!output.empty());
    QCOMPARE(output.find("\033[6n"), std::string::npos);
    QVERIFY(renderer.mouseRowOffset().has_value());
    QCOMPARE(renderer.lastFrameStats().queuedBytes, qint64(0));
}

void TestTerminalDevice::testFlushBlockingNegativeTimeout() {
    Pipe pipe;
    QVERIFY(pipe.open());
    TerminalDevice device(pipe.writeEnd);
    QVERIFY(device.setAsyncOutput(true));
    const std::string payload = payloadOf(64 * 1024);
    QVERIFY(device.write(payload));

    std::string received;
    std::thread reader([&]() {
        char buf[4096];
        while (received.size() < payload.size()) {
            const ssize_t n = ::read(pipe.readEnd, buf, sizeof buf);
            if (n <= 0) break;
            received.append(buf, static_cast<size_t>(n));
        }
    });
    const bool ok = device.flushBlocking(-1);
    reader.join();
    (void)device.finishOutput(0);
    QVERIFY(ok);
    QCOMPARE(received, payload);
}

QTEST_MAIN(TestTerminalDevice)
#include "test_terminal_device.moc"
