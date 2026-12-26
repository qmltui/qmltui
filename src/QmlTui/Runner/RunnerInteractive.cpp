#include <QmlTui/Runner/Runner.h>
#include <QmlTui/Runner/CastRecorder_p.h>
#include <QmlTui/Runner/RunnerInteractive_p.h>
#include <QmlTui/Runner/RunnerSnapshot_p.h>

#include <QmlTui/Core/Engine/Clock_p.h>
#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMetaObject>
#include <QQmlEngine>

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <string>

namespace qmltui {

namespace {

QStringList stringListArg(const QJsonObject& args, const QString& key) {
    QStringList result;
    const QJsonValue value = args.value(key);
    if (value.isArray()) {
        for (const QJsonValue& entry : value.toArray())
            result.append(entry.toString());
    } else if (value.isString() && !value.toString().trimmed().isEmpty()) {
        for (const QString& part : value.toString().split(QLatin1Char(','), Qt::SkipEmptyParts))
            result.append(part.trimmed());
    }
    return result;
}

bool requireStringArg(const QJsonObject& args, const QString& key, QString* out, QString* error) {
    if (!args.contains(key) || !args.value(key).isString()) {
        *error = QStringLiteral("Missing required string argument \"%1\"").arg(key);
        return false;
    }
    *out = args.value(key).toString();
    return true;
}

bool requireIntArg(const QJsonObject& args, const QString& key, int* out, QString* error) {
    const QJsonValue value = args.value(key);
    if (!value.isDouble()) {
        *error = QStringLiteral("Missing required integer argument \"%1\"").arg(key);
        return false;
    }
    const double number = value.toDouble();
    const int integer = static_cast<int>(number);
    if (static_cast<double>(integer) != number) {
        *error = QStringLiteral("Argument \"%1\" must be an integer").arg(key);
        return false;
    }
    *out = integer;
    return true;
}

bool optionalIntArg(const QJsonObject& args, const QString& key, int fallback, int* out,
                    QString* error) {
    if (!args.contains(key) || args.value(key).isUndefined() || args.value(key).isNull()) {
        *out = fallback;
        return true;
    }
    return requireIntArg(args, key, out, error);
}

QString optionalStringArg(const QJsonObject& args, const QString& key, const QString& fallback) {
    const QJsonValue value = args.value(key);
    return value.isString() ? value.toString() : fallback;
}

QJsonValue jsValueToJson(const QJSValue& value) {
    if (value.isUndefined() || value.isNull()) return QJsonValue::Null;
    if (value.isBool()) return value.toBool();
    if (value.isNumber()) return value.toNumber();
    if (value.isString()) return value.toString();
    const QVariant variant = value.toVariant();
    if (variant.isValid()) return QJsonValue::fromVariant(variant);
    return value.toString();
}

} // namespace

RunnerInteractiveReader::RunnerInteractiveReader(Runner* runner)
    : m_stopped(std::make_shared<std::atomic<bool>>(false)) {
    QPointer<Runner> guarded(runner);
    std::shared_ptr<std::atomic<bool>> stopped = m_stopped;
    m_thread = std::thread([guarded, stopped] {
        std::string line;
        while (!stopped->load(std::memory_order_acquire) && std::getline(std::cin, line)) {
            if (stopped->load(std::memory_order_acquire)) break;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            QByteArray bytes(line.data(), static_cast<qsizetype>(line.size()));
            if (QCoreApplication* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(
                    app,
                    [guarded, stopped, bytes = std::move(bytes)] {
                        if (!stopped->load(std::memory_order_acquire) && guarded)
                            guarded->handleInteractiveLine(bytes);
                    },
                    Qt::QueuedConnection);
            }
        }
        if (!stopped->load(std::memory_order_acquire)) {
            if (QCoreApplication* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(
                    app,
                    [guarded, stopped] {
                        if (!stopped->load(std::memory_order_acquire) && guarded)
                            guarded->handleInteractiveEof();
                    },
                    Qt::QueuedConnection);
            }
        }
    });
}

RunnerInteractiveReader::~RunnerInteractiveReader() {
    stop(/*detachIfBlocked=*/true);
}

void RunnerInteractiveReader::stop(bool detachIfBlocked) {
    if (m_stopped) m_stopped->store(true, std::memory_order_release);
    if (!m_thread.joinable()) return;
    if (detachIfBlocked)
        m_thread.detach();
    else
        m_thread.join();
}

void Runner::emitInteractiveMessage(const QJsonObject& message) const {
    QByteArray line;
    if (m_interactive && !m_interactive->ipcPrefix.isEmpty()) line.append(m_interactive->ipcPrefix);
    line.append(QJsonDocument(message).toJson(QJsonDocument::Compact));
    line.append('\n');
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
}

QJsonObject Runner::viewportJson() const {
    return QJsonObject{
        {QStringLiteral("columns"), m_terminalEngine ? m_terminalEngine->terminalWidth() : 0},
        {QStringLiteral("rows"), m_terminalEngine ? m_terminalEngine->terminalHeight() : 0}};
}

void Runner::appendLiveAnsiFields(QJsonObject& object) const {
    const QByteArray ansi = currentAnsiFrameBytes();
    if (!ansi.isEmpty())
        object.insert(QStringLiteral("ansi"), QString::fromLatin1(ansi.toBase64()));
    const QByteArray sbAnsi = currentScrollbackAnsiBytes();
    if (!sbAnsi.isEmpty())
        object.insert(QStringLiteral("scrollbackAnsi"), QString::fromLatin1(sbAnsi.toBase64()));
}

QByteArray Runner::currentAnsiFrameBytes() const {
    if (!m_terminalEngine) return {};
    const std::optional<TextGridBuffer> frame = m_terminalEngine->currentFrame();
    if (!frame || frame->width() <= 0 || frame->height() <= 0) return {};
    const std::string ansi = frame->toAnsiString();
    return QByteArray(ansi.data(), static_cast<qsizetype>(ansi.size()));
}

QByteArray Runner::currentScrollbackAnsiBytes() const {
    if (!m_terminal || m_terminal->mode() != Terminal::Mode::Inline || !m_terminalEngine ||
        !m_terminalEngine->scrollbackHistoryEnabled()) {
        return {};
    }
    const quint64 total = m_terminalEngine->committedScrollbackTotal();
    if (total == 0) return {};
    const std::optional<TextGridBuffer> live = m_terminalEngine->currentFrame();
    const int liveHeight = live ? live->height() : 1;
    const int termHeight = (std::max)(1, m_terminalEngine->terminalHeight());
    const quint64 maxRows = static_cast<quint64>((std::max)(1, termHeight - liveHeight));
    const quint64 fromRow = total > maxRows ? (total - maxRows) : 0;
    const TextGridBuffer rows = m_terminalEngine->committedScrollback(fromRow);
    if (rows.height() <= 0) return {};
    const std::string ansi = rows.toAnsiString();
    return QByteArray(ansi.data(), static_cast<qsizetype>(ansi.size()));
}

void Runner::emitLiveFrameEvent() {
    const QByteArray ansi = currentAnsiFrameBytes();
    if (ansi.isEmpty()) return;
    QJsonObject ev;
    ev.insert(QStringLiteral("event"), QStringLiteral("frame"));
    ev.insert(QStringLiteral("frameCount"), frameCount());
    ev.insert(QStringLiteral("viewport"), viewportJson());
    ev.insert(QStringLiteral("ansi"), QString::fromLatin1(ansi.toBase64()));
    const QByteArray sbAnsi = currentScrollbackAnsiBytes();
    if (!sbAnsi.isEmpty())
        ev.insert(QStringLiteral("scrollbackAnsi"), QString::fromLatin1(sbAnsi.toBase64()));
    emitInteractiveMessage(ev);
}

void Runner::startInteractiveSession() {
    // Detach std::cin from C stdio locking before writing the ready line or
    // spawning the background stdin reader thread.
    std::ios::sync_with_stdio(false);

    QString frameError;
    const QString initialFrame = currentFrameText(&frameError);
    m_interactive->lastSentFrame = initialFrame;

    QJsonObject ready;
    ready.insert(QStringLiteral("event"), QStringLiteral("ready"));
    ready.insert(QStringLiteral("protocolVersion"), 1);
    ready.insert(QStringLiteral("pid"), QCoreApplication::applicationPid());
    ready.insert(QStringLiteral("mode"),
                 (m_terminal && m_terminal->mode() == Terminal::Mode::Inline)
                     ? QStringLiteral("Inline")
                     : QStringLiteral("AltScreen"));
    ready.insert(QStringLiteral("clock"),
                 Clock::isVirtual() ? QStringLiteral("virtual") : QStringLiteral("real"));
    ready.insert(QStringLiteral("viewport"), viewportJson());
    ready.insert(QStringLiteral("frame"), initialFrame);
    ready.insert(QStringLiteral("frameCount"), frameCount());
    ready.insert(QStringLiteral("frameStats"), QJsonObject::fromVariantMap(frameStats()));
    if (Clock::isVirtual())
        ready.insert(QStringLiteral("virtualTimeMs"), Clock::instance()->elapsed());
    const QJsonObject rec = recordingStateJson();
    if (!rec.isEmpty()) ready.insert(QStringLiteral("recording"), rec);
    if (m_interactive->liveStream) appendLiveAnsiFields(ready);
    emitInteractiveMessage(ready);

    m_interactive->reader = std::make_unique<RunnerInteractiveReader>(this);
}

void Runner::handleInteractiveEof() {
    if (!m_interactive || m_interactive->closing || m_state != State::Running) return;
    m_interactive->eofPending = true;
    if (!m_interactive->inCommand && !m_interactive->drainingQueue) drainInteractiveQueue();
}

void Runner::handleInteractiveLine(const QByteArray& rawLine) {
    if (!m_interactive || m_interactive->closing || m_state != State::Running) return;
    m_interactive->pendingLines.append(rawLine);
    if (!m_interactive->inCommand && !m_interactive->drainingQueue) drainInteractiveQueue();
}

void Runner::drainInteractiveQueue() {
    if (!m_interactive || m_interactive->drainingQueue || m_interactive->inCommand ||
        m_interactive->closing || m_state != State::Running) {
        return;
    }
    m_interactive->drainingQueue = true;
    while (!m_interactive->pendingLines.isEmpty() && !m_interactive->closing &&
           m_state == State::Running) {
        const QByteArray nextLine = m_interactive->pendingLines.takeFirst();
        processInteractiveLine(nextLine);
    }
    m_interactive->drainingQueue = false;
    if (m_interactive->eofPending && !m_interactive->closing && m_state == State::Running) {
        m_interactive->eofPending = false;
        m_interactive->closing = true;
        if (m_interactive->reader) m_interactive->reader->stop(/*detachIfBlocked=*/false);
        m_state = State::Passed;
        m_watchdog.stop();
        stopHardWatchdog();
        scheduleExit(0);
    }
}

void Runner::processInteractiveLine(const QByteArray& rawLine) {
    if (!m_interactive || m_interactive->closing || m_state != State::Running) return;

    const QByteArray trimmed = rawLine.trimmed();
    if (trimmed.isEmpty()) return;

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        emitInteractiveMessage(QJsonObject{
            {QStringLiteral("id"), QJsonValue::Null},
            {QStringLiteral("ok"), false},
            {QStringLiteral("error"),
             QStringLiteral("Invalid JSON request: %1").arg(parseError.errorString())}});
        return;
    }

    const QJsonObject request = doc.object();
    const QJsonValue id = request.value(QStringLiteral("id"));
    const QString cmd = request.value(QStringLiteral("cmd")).toString().trimmed();
    const QJsonObject args = request.value(QStringLiteral("args")).toObject();
    const QJsonObject include = request.value(QStringLiteral("include")).toObject();

    if (cmd == QLatin1String("ping")) {
        emitInteractiveMessage(
            QJsonObject{{QStringLiteral("id"), id},
                        {QStringLiteral("ok"), true},
                        {QStringLiteral("pid"), QCoreApplication::applicationPid()},
                        {QStringLiteral("frameCount"), frameCount()}});
        return;
    }

    if (cmd == QLatin1String("setLiveStream")) {
        m_interactive->liveStream = args.value(QStringLiteral("enabled")).toBool(true);
        QJsonObject reply{{QStringLiteral("id"), id},
                          {QStringLiteral("ok"), true},
                          {QStringLiteral("liveStream"), m_interactive->liveStream},
                          {QStringLiteral("frameCount"), frameCount()},
                          {QStringLiteral("viewport"), viewportJson()}};
        if (m_interactive->liveStream) appendLiveAnsiFields(reply);
        emitInteractiveMessage(reply);
        return;
    }

    if (cmd == QLatin1String("close")) {
        m_interactive->closing = true;
        if (m_cast && m_cast->isOpen()) {
            if (m_terminalEngine) m_terminalEngine->setTerminalOutputEnabled(false);
            closeCast();
        }
        QString frameError;
        const QString finalFrame = currentFrameText(&frameError);
        QJsonObject reply{{QStringLiteral("id"), id},
                          {QStringLiteral("ok"), true},
                          {QStringLiteral("closed"), true},
                          {QStringLiteral("frame"), finalFrame},
                          {QStringLiteral("frameCount"), frameCount()},
                          {QStringLiteral("frameStats"), QJsonObject::fromVariantMap(frameStats())},
                          {QStringLiteral("viewport"), viewportJson()}};
        if (Clock::isVirtual())
            reply.insert(QStringLiteral("virtualTimeMs"), Clock::instance()->elapsed());
        emitInteractiveMessage(reply);

        if (m_interactive->reader) m_interactive->reader->stop(/*detachIfBlocked=*/true);
        m_state = State::Passed;
        m_watchdog.stop();
        stopHardWatchdog();
        scheduleExit(0);
        return;
    }

    int commandTimeoutMs = (std::max)(m_operationTimeoutMs + 5000, 30000);
    if (request.contains(QStringLiteral("timeoutMs"))) {
        int requested = -1;
        QString timeoutErr;
        if (!requireIntArg(request, QStringLiteral("timeoutMs"), &requested, &timeoutErr) ||
            requested < runner_detail::minimumTimeoutMs ||
            requested > runner_detail::maximumScenarioTimeoutMs) {
            emitInteractiveMessage(QJsonObject{
                {QStringLiteral("id"), id},
                {QStringLiteral("ok"), false},
                {QStringLiteral("error"),
                 timeoutErr.isEmpty() ? QStringLiteral("timeoutMs must be between %1 and %2")
                                            .arg(runner_detail::minimumTimeoutMs)
                                            .arg(runner_detail::maximumScenarioTimeoutMs)
                                      : timeoutErr}});
            return;
        }
        commandTimeoutMs = requested;
    }

    int scrollbackFromRow = 0;
    if (include.contains(QStringLiteral("fromRow"))) {
        QString fromRowErr;
        if (!optionalIntArg(include, QStringLiteral("fromRow"), 0, &scrollbackFromRow,
                            &fromRowErr) ||
            scrollbackFromRow < 0) {
            emitInteractiveMessage(
                QJsonObject{{QStringLiteral("id"), id},
                            {QStringLiteral("ok"), false},
                            {QStringLiteral("error"),
                             fromRowErr.isEmpty() ? QStringLiteral("fromRow must not be negative")
                                                  : fromRowErr}});
            return;
        }
    } else if (args.contains(QStringLiteral("fromRow"))) {
        QString fromRowErr;
        if (!optionalIntArg(args, QStringLiteral("fromRow"), 0, &scrollbackFromRow, &fromRowErr) ||
            scrollbackFromRow < 0) {
            emitInteractiveMessage(
                QJsonObject{{QStringLiteral("id"), id},
                            {QStringLiteral("ok"), false},
                            {QStringLiteral("error"),
                             fromRowErr.isEmpty() ? QStringLiteral("fromRow must not be negative")
                                                  : fromRowErr}});
            return;
        }
    }

    const int frameCountBefore = frameCount();

    m_interactive->inCommand = true;
    m_interactive->commandError.clear();
    // Give the inner command timeout a 1000 ms grace margin so specific wait /
    // expect timeout diagnostics always fire before the outer watchdog.
    m_watchdog.start(commandTimeoutMs + 1000);

    InteractiveCommandOutput output;
    dispatchInteractiveCommand(cmd, args, commandTimeoutMs, &output);

    m_watchdog.stop();

    const bool ok = m_interactive->commandError.isEmpty();
    const QString errorMessage = m_interactive->commandError;
    m_interactive->inCommand = false;
    m_interactive->commandError.clear();

    QString frameAfter;
    bool updateLastFrame = false;
    const QJsonObject reply =
        buildInteractiveReply(id, cmd, args, include, frameCountBefore, ok, errorMessage, output,
                              scrollbackFromRow, &frameAfter, &updateLastFrame);

    if (updateLastFrame) m_interactive->lastSentFrame = frameAfter;
    emitInteractiveMessage(reply);

    if (m_interactive->appQuitRequested) {
        m_interactive->closing = true;
        finalizeInteractiveArtifacts();
        if (m_interactive->reader) m_interactive->reader->stop(/*detachIfBlocked=*/true);
    }
}

bool Runner::dispatchInteractiveInput(const QString& cmd, const QJsonObject& args,
                                      QString* argError) {
    if (cmd == QLatin1String("press") || cmd == QLatin1String("injectKey")) {
        QString key;
        if (requireStringArg(args, QStringLiteral("key"), &key, argError)) {
            const QStringList modifiers = stringListArg(args, QStringLiteral("modifiers"));
            if (cmd == QLatin1String("press"))
                press(key, modifiers);
            else
                injectKey(key, modifiers);
        }
        return true;
    }
    if (cmd == QLatin1String("typeText") || cmd == QLatin1String("injectText")) {
        QString text;
        if (requireStringArg(args, QStringLiteral("text"), &text, argError)) {
            if (cmd == QLatin1String("typeText"))
                typeText(text);
            else
                injectText(text);
        }
        return true;
    }
    if (cmd == QLatin1String("paste") || cmd == QLatin1String("injectPaste")) {
        QString text;
        if (requireStringArg(args, QStringLiteral("text"), &text, argError)) {
            if (cmd == QLatin1String("paste"))
                paste(text);
            else
                injectPaste(text);
        }
        return true;
    }
    if (cmd == QLatin1String("click") || cmd == QLatin1String("doubleClick") ||
        cmd == QLatin1String("mouseDown") || cmd == QLatin1String("mouseUp")) {
        int x = 0;
        int y = 0;
        if (requireIntArg(args, QStringLiteral("x"), &x, argError) &&
            requireIntArg(args, QStringLiteral("y"), &y, argError)) {
            const QString button =
                optionalStringArg(args, QStringLiteral("button"), QStringLiteral("left"));
            const QStringList modifiers = stringListArg(args, QStringLiteral("modifiers"));
            if (cmd == QLatin1String("click"))
                click(x, y, button, modifiers);
            else if (cmd == QLatin1String("doubleClick"))
                doubleClick(x, y, button, modifiers);
            else if (cmd == QLatin1String("mouseDown"))
                mouseDown(x, y, button, modifiers);
            else
                mouseUp(x, y, button, modifiers);
        }
        return true;
    }
    if (cmd == QLatin1String("hover")) {
        int x = 0;
        int y = 0;
        if (requireIntArg(args, QStringLiteral("x"), &x, argError) &&
            requireIntArg(args, QStringLiteral("y"), &y, argError)) {
            hover(x, y, stringListArg(args, QStringLiteral("modifiers")));
        }
        return true;
    }
    if (cmd == QLatin1String("drag")) {
        int startX = 0;
        int startY = 0;
        int endX = 0;
        int endY = 0;
        if (requireIntArg(args, QStringLiteral("startX"), &startX, argError) &&
            requireIntArg(args, QStringLiteral("startY"), &startY, argError) &&
            requireIntArg(args, QStringLiteral("endX"), &endX, argError) &&
            requireIntArg(args, QStringLiteral("endY"), &endY, argError)) {
            const QString button =
                optionalStringArg(args, QStringLiteral("button"), QStringLiteral("left"));
            drag(startX, startY, endX, endY, button,
                 stringListArg(args, QStringLiteral("modifiers")));
        }
        return true;
    }
    if (cmd == QLatin1String("scroll")) {
        int x = 0;
        int y = 0;
        int dx = 0;
        int dy = 0;
        if (requireIntArg(args, QStringLiteral("x"), &x, argError) &&
            requireIntArg(args, QStringLiteral("y"), &y, argError) &&
            requireIntArg(args, QStringLiteral("deltaX"), &dx, argError) &&
            requireIntArg(args, QStringLiteral("deltaY"), &dy, argError)) {
            scroll(x, y, dx, dy, stringListArg(args, QStringLiteral("modifiers")));
        }
        return true;
    }
    if (cmd == QLatin1String("clickText")) {
        QString text;
        int occurrence = 0;
        if (requireStringArg(args, QStringLiteral("text"), &text, argError) &&
            optionalIntArg(args, QStringLiteral("occurrence"), 0, &occurrence, argError)) {
            const QString button =
                optionalStringArg(args, QStringLiteral("button"), QStringLiteral("left"));
            clickText(text, occurrence, button, stringListArg(args, QStringLiteral("modifiers")));
        }
        return true;
    }
    if (cmd == QLatin1String("hoverText")) {
        QString text;
        int occurrence = 0;
        if (requireStringArg(args, QStringLiteral("text"), &text, argError) &&
            optionalIntArg(args, QStringLiteral("occurrence"), 0, &occurrence, argError)) {
            hoverText(text, occurrence, stringListArg(args, QStringLiteral("modifiers")));
        }
        return true;
    }
    if (cmd == QLatin1String("clickItem")) {
        QString objectName;
        if (requireStringArg(args, QStringLiteral("objectName"), &objectName, argError)) {
            QRect rect;
            QString locateError;
            if (!locateItem(objectName, &rect, &locateError)) {
                failScenario(locateError, false);
            } else {
                const QString button =
                    optionalStringArg(args, QStringLiteral("button"), QStringLiteral("left"));
                clickFrame(rect.x() + (std::max)(0, rect.width() - 1) / 2,
                           rect.y() + (std::max)(0, rect.height() - 1) / 2, button,
                           stringListArg(args, QStringLiteral("modifiers")));
            }
        }
        return true;
    }
    return false;
}

bool Runner::dispatchInteractiveWaitOrExpect(const QString& cmd, const QJsonObject& args,
                                             QString* argError) {
    if (cmd == QLatin1String("resize")) {
        int columns = 0;
        int rows = 0;
        if (requireIntArg(args, QStringLiteral("columns"), &columns, argError) &&
            requireIntArg(args, QStringLiteral("rows"), &rows, argError)) {
            resize(columns, rows);
        }
        return true;
    }
    if (cmd == QLatin1String("advanceTime")) {
        int durationMs = 0;
        if (requireIntArg(args, QStringLiteral("durationMs"), &durationMs, argError))
            advanceTime(durationMs);
        return true;
    }
    if (cmd == QLatin1String("sleep")) {
        int durationMs = 0;
        if (requireIntArg(args, QStringLiteral("durationMs"), &durationMs, argError))
            sleep(durationMs);
        return true;
    }
    if (cmd == QLatin1String("waitForFrame") || cmd == QLatin1String("expectRepaint")) {
        int timeoutMs = 0;
        if (optionalIntArg(args, QStringLiteral("timeoutMs"), m_operationTimeoutMs, &timeoutMs,
                           argError)) {
            if (cmd == QLatin1String("waitForFrame"))
                waitForFrame(timeoutMs);
            else
                expectRepaint(timeoutMs);
        }
        return true;
    }
    if (cmd == QLatin1String("waitForText") || cmd == QLatin1String("waitForScrollbackText")) {
        QString text;
        int timeoutMs = 0;
        if (requireStringArg(args, QStringLiteral("text"), &text, argError) &&
            optionalIntArg(args, QStringLiteral("timeoutMs"), m_operationTimeoutMs, &timeoutMs,
                           argError)) {
            if (cmd == QLatin1String("waitForText"))
                waitForText(text, timeoutMs);
            else
                waitForScrollbackText(text, timeoutMs);
        }
        return true;
    }
    if (cmd == QLatin1String("waitForRegex")) {
        QString pattern;
        int timeoutMs = 0;
        if (requireStringArg(args, QStringLiteral("pattern"), &pattern, argError) &&
            optionalIntArg(args, QStringLiteral("timeoutMs"), m_operationTimeoutMs, &timeoutMs,
                           argError)) {
            waitForRegex(pattern, timeoutMs);
        }
        return true;
    }
    if (cmd == QLatin1String("waitForItem")) {
        QString objectName;
        int timeoutMs = 0;
        if (requireStringArg(args, QStringLiteral("objectName"), &objectName, argError) &&
            optionalIntArg(args, QStringLiteral("timeoutMs"), m_operationTimeoutMs, &timeoutMs,
                           argError)) {
            waitForItem(objectName, timeoutMs);
        }
        return true;
    }
    if (cmd == QLatin1String("expectText") || cmd == QLatin1String("expectNoText") ||
        cmd == QLatin1String("expectScrollbackText") ||
        cmd == QLatin1String("expectNoScrollbackText")) {
        QString text;
        int timeoutMs = -1;
        if (requireStringArg(args, QStringLiteral("text"), &text, argError) &&
            optionalIntArg(args, QStringLiteral("timeoutMs"), -1, &timeoutMs, argError)) {
            if (cmd == QLatin1String("expectText"))
                expectText(text, timeoutMs);
            else if (cmd == QLatin1String("expectNoText"))
                expectNoText(text, timeoutMs);
            else if (cmd == QLatin1String("expectScrollbackText"))
                expectScrollbackText(text, timeoutMs);
            else
                expectNoScrollbackText(text, timeoutMs);
        }
        return true;
    }
    if (cmd == QLatin1String("expectRegex")) {
        QString pattern;
        int timeoutMs = -1;
        if (requireStringArg(args, QStringLiteral("pattern"), &pattern, argError) &&
            optionalIntArg(args, QStringLiteral("timeoutMs"), -1, &timeoutMs, argError)) {
            expectRegex(pattern, timeoutMs);
        }
        return true;
    }
    return false;
}

bool Runner::dispatchInteractiveQueryOrControl(const QString& cmd, const QJsonObject& args,
                                               int commandTimeoutMs,
                                               InteractiveCommandOutput* output,
                                               QString* argError) {
    if (cmd == QLatin1String("frame") || cmd == QLatin1String("styled") ||
        cmd == QLatin1String("frameStats")) {
        return true;
    }
    if (cmd == QLatin1String("scrollback")) {
        int fromRow = 0;
        if (optionalIntArg(args, QStringLiteral("fromRow"), 0, &fromRow, argError) &&
            ensureScrollbackSession("scrollback")) {
            QString sbError;
            output->precomputedScrollback = scrollbackTextFrom(fromRow, false, &sbError);
            if (!sbError.isEmpty()) {
                failScenario(sbError, false);
            } else {
                output->precomputedScrollbackFromRow = fromRow;
                output->hasPrecomputedScrollback = true;
            }
        }
        return true;
    }
    if (cmd == QLatin1String("cell")) {
        int x = 0;
        int y = 0;
        if (requireIntArg(args, QStringLiteral("x"), &x, argError) &&
            requireIntArg(args, QStringLiteral("y"), &y, argError)) {
            const QVariantMap map = cell(x, y);
            if (m_interactive->commandError.isEmpty())
                output->resultValue = QJsonObject::fromVariantMap(map);
        }
        return true;
    }
    if (cmd == QLatin1String("findText")) {
        QString text;
        if (requireStringArg(args, QStringLiteral("text"), &text, argError)) {
            const QVariantList matches = findText(text);
            if (m_interactive->commandError.isEmpty())
                output->resultValue = QJsonArray::fromVariantList(matches);
        }
        return true;
    }
    if (cmd == QLatin1String("regionText")) {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        if (requireIntArg(args, QStringLiteral("x"), &x, argError) &&
            requireIntArg(args, QStringLiteral("y"), &y, argError) &&
            requireIntArg(args, QStringLiteral("width"), &w, argError) &&
            requireIntArg(args, QStringLiteral("height"), &h, argError)) {
            const QString text = regionText(x, y, w, h);
            if (m_interactive->commandError.isEmpty()) output->resultValue = text;
        }
        return true;
    }
    if (cmd == QLatin1String("itemRect")) {
        QString objectName;
        if (requireStringArg(args, QStringLiteral("objectName"), &objectName, argError)) {
            const QVariantMap rect = itemRect(objectName);
            if (m_interactive->commandError.isEmpty())
                output->resultValue = QJsonObject::fromVariantMap(rect);
        }
        return true;
    }
    if (cmd == QLatin1String("itemTree")) {
        const bool includeHidden = args.value(QStringLiteral("includeHidden")).toBool(false);
        const QVariantMap tree = itemTree(includeHidden);
        if (m_interactive->commandError.isEmpty())
            output->computedTree = QJsonObject::fromVariantMap(tree);
        return true;
    }
    if (cmd == QLatin1String("size")) {
        const QVariantMap sz = size();
        if (m_interactive->commandError.isEmpty())
            output->resultValue = QJsonObject::fromVariantMap(sz);
        return true;
    }
    if (cmd == QLatin1String("now")) {
        output->resultValue = now();
        return true;
    }
    if (cmd == QLatin1String("frameCount")) {
        output->resultValue = frameCount();
        return true;
    }
    if (cmd == QLatin1String("startRecording")) {
        QString path;
        int maxIdleMs = 0;
        if (requireStringArg(args, QStringLiteral("path"), &path, argError) &&
            optionalIntArg(args, QStringLiteral("maxIdleMs"), 0, &maxIdleMs, argError)) {
            startRecording(path, maxIdleMs);
        }
        return true;
    }
    if (cmd == QLatin1String("pauseRecording")) {
        QString recError;
        if (!pauseRecordingImpl(&recError))
            failScenario(QStringLiteral("Cannot pause recording: %1").arg(recError), false);
        return true;
    }
    if (cmd == QLatin1String("resumeRecording")) {
        QString recError;
        if (!resumeRecordingImpl(&recError))
            failScenario(QStringLiteral("Cannot resume recording: %1").arg(recError), false);
        return true;
    }
    if (cmd == QLatin1String("stopRecording")) {
        QString recError;
        if (!stopRecordingImpl(&recError))
            failScenario(QStringLiteral("Cannot stop recording: %1").arg(recError), false);
        return true;
    }
    if (cmd == QLatin1String("marker")) {
        QString label;
        if (requireStringArg(args, QStringLiteral("label"), &label, argError)) {
            QString recError;
            if (!markerImpl(label, &recError)) {
                failScenario(QStringLiteral("Cannot write marker \"%1\": %2").arg(label, recError),
                             false);
            }
        }
        return true;
    }
    if (cmd == QLatin1String("eval")) {
        QString code;
        if (requireStringArg(args, QStringLiteral("code"), &code, argError)) {
            if (code.trimmed().isEmpty()) {
                failScenario(QStringLiteral("eval requires non-empty code"), false);
            } else if (!m_qmlEngine) {
                failScenario(QStringLiteral("QQmlEngine is no longer available"), false);
            } else {
                m_evaluating = true;
                startHardWatchdog(commandTimeoutMs);
                // Try compiling as a single returnable expression first so
                // queries like `app.frameCount()` return their value directly;
                // fall back to a statement block for multi-statement scripts.
                QJSValue fn = m_qmlEngine->evaluate(
                    QStringLiteral("(function(app) { return (\n%1\n); })").arg(code),
                    QStringLiteral("qmltui-interactive-eval.js"));
                if (fn.isError()) {
                    fn = m_qmlEngine->evaluate(QStringLiteral("(function(app) {\n%1\n})").arg(code),
                                               QStringLiteral("qmltui-interactive-eval.js"));
                }
                QJSValue evalResult;
                if (fn.isError()) {
                    failScenario(formatJsError(fn), false);
                } else {
                    evalResult = fn.call({m_terminalFacade});
                }
                const bool interrupted = stopHardWatchdog();
                m_evaluating = false;
                if (interrupted) {
                    if (m_interactive->commandError.isEmpty()) {
                        m_interactive->commandError =
                            QStringLiteral("Command did not yield to the event loop within %1 ms; "
                                           "JavaScript execution was interrupted")
                                .arg(commandTimeoutMs);
                    }
                } else if (m_interactive->commandError.isEmpty()) {
                    if (evalResult.isError())
                        failScenario(formatJsError(evalResult), false);
                    else if (!evalResult.isUndefined())
                        output->resultValue = jsValueToJson(evalResult);
                }
            }
        }
        return true;
    }
    return false;
}

void Runner::dispatchInteractiveCommand(const QString& cmd, const QJsonObject& args,
                                        int commandTimeoutMs, InteractiveCommandOutput* output) {
    QString argError;
    const bool handled =
        dispatchInteractiveInput(cmd, args, &argError) ||
        dispatchInteractiveWaitOrExpect(cmd, args, &argError) ||
        dispatchInteractiveQueryOrControl(cmd, args, commandTimeoutMs, output, &argError);
    if (!handled) {
        m_interactive->commandError = QStringLiteral("Unknown interactive command: %1").arg(cmd);
    } else if (!argError.isEmpty() && m_interactive->commandError.isEmpty()) {
        m_interactive->commandError = argError;
    }
}

QJsonObject Runner::buildInteractiveReply(const QJsonValue& id, const QString& cmd,
                                          const QJsonObject& args, const QJsonObject& include,
                                          int frameCountBefore, bool ok,
                                          const QString& errorMessage,
                                          const InteractiveCommandOutput& output,
                                          int scrollbackFromRow, QString* frameAfterOut,
                                          bool* updateLastFrameOut) {
    const int frameCountAfter = frameCount();

    const bool includeDiff = include.value(QStringLiteral("diff")).toBool(false);
    // When a command fails while the caller requested a diff instead of a full
    // frame, fall back to the full current frame so the failure is immediately
    // diagnosable instead of showing "(no visual changes)".
    const bool emitDiff = includeDiff && ok;
    const bool includeFrame =
        include.value(QStringLiteral("frame")).toBool(true) || (!ok && includeDiff);
    const bool includeStyled =
        include.value(QStringLiteral("styled")).toBool(false) || cmd == QLatin1String("styled");
    const bool includeScrollback = include.value(QStringLiteral("scrollback")).toBool(false) ||
                                   cmd == QLatin1String("scrollback");
    const bool includeTree =
        include.value(QStringLiteral("tree")).toBool(false) || cmd == QLatin1String("itemTree");
    const bool includeHidden =
        include.value(QStringLiteral("includeHidden"))
            .toBool(args.value(QStringLiteral("includeHidden")).toBool(false));

    QString frameError;
    QString frameAfter;
    if (includeFrame || emitDiff) frameAfter = currentFrameText(&frameError);

    QJsonObject reply;
    reply.insert(QStringLiteral("id"), id);
    reply.insert(QStringLiteral("ok"), ok);
    if (!ok) reply.insert(QStringLiteral("error"), errorMessage);
    if (!output.resultValue.isUndefined())
        reply.insert(QStringLiteral("result"), output.resultValue);

    reply.insert(QStringLiteral("viewport"), viewportJson());
    reply.insert(QStringLiteral("frameCount"), frameCountAfter);
    reply.insert(QStringLiteral("frameDelta"), frameCountAfter - frameCountBefore);
    reply.insert(QStringLiteral("changed"), frameCountAfter != frameCountBefore);
    reply.insert(QStringLiteral("frameStats"), QJsonObject::fromVariantMap(frameStats()));
    reply.insert(QStringLiteral("clock"),
                 Clock::isVirtual() ? QStringLiteral("virtual") : QStringLiteral("real"));
    if (Clock::isVirtual())
        reply.insert(QStringLiteral("virtualTimeMs"), Clock::instance()->elapsed());
    const QJsonObject rec = recordingStateJson();
    if (!rec.isEmpty()) reply.insert(QStringLiteral("recording"), rec);
    if (m_interactive->appQuitRequested) reply.insert(QStringLiteral("exiting"), true);

    if (includeFrame && frameError.isEmpty()) reply.insert(QStringLiteral("frame"), frameAfter);
    if (emitDiff && frameError.isEmpty()) {
        auto splitRows = [](QString text) {
            if (text.endsWith(QLatin1Char('\n'))) text.chop(1);
            return text.isEmpty() ? QStringList{} : text.split(QLatin1Char('\n'));
        };
        const QStringList beforeRows = splitRows(m_interactive->lastSentFrame);
        const QStringList afterRows = splitRows(frameAfter);
        const qsizetype count = (std::max)(beforeRows.size(), afterRows.size());
        QJsonArray diffRows;
        for (qsizetype row = 0; row < count; ++row) {
            const QString b = row < beforeRows.size() ? beforeRows.at(row) : QString();
            const QString a = row < afterRows.size() ? afterRows.at(row) : QString();
            if (b != a) {
                diffRows.append(QJsonObject{{QStringLiteral("row"), static_cast<int>(row)},
                                            {QStringLiteral("before"), b},
                                            {QStringLiteral("after"), a}});
            }
        }
        reply.insert(QStringLiteral("frameDiff"), diffRows);
    }
    if (includeStyled) {
        QString styledError;
        const QString styled = currentStyledFrameText(&styledError);
        if (styledError.isEmpty()) reply.insert(QStringLiteral("styled"), styled);
    }
    if (includeScrollback && m_terminal && m_terminal->mode() == Terminal::Mode::Inline &&
        m_terminalEngine && m_terminalEngine->scrollbackHistoryEnabled()) {
        QString sbError;
        const QString sb = (output.hasPrecomputedScrollback &&
                            scrollbackFromRow == output.precomputedScrollbackFromRow)
                               ? output.precomputedScrollback
                               : scrollbackTextFrom(scrollbackFromRow, false, &sbError);
        if (sbError.isEmpty()) {
            reply.insert(QStringLiteral("scrollback"), sb);
            reply.insert(QStringLiteral("scrollbackRowCount"),
                         static_cast<int>(m_terminalEngine->committedScrollbackTotal()));
            if (includeStyled) {
                QString sbStyledError;
                const QString sbStyled =
                    scrollbackTextFrom(scrollbackFromRow, true, &sbStyledError);
                if (sbStyledError.isEmpty())
                    reply.insert(QStringLiteral("scrollbackStyled"), sbStyled);
            }
        }
    }
    if (includeTree) {
        if (cmd == QLatin1String("itemTree") && !output.computedTree.isEmpty()) {
            reply.insert(QStringLiteral("tree"), output.computedTree);
        } else if (m_terminal && m_terminalEngine) {
            reply.insert(QStringLiteral("tree"),
                         QJsonObject::fromVariantMap(itemTree(includeHidden)));
        }
    }

    if (updateLastFrameOut)
        *updateLastFrameOut = (includeFrame || emitDiff) && frameError.isEmpty();
    if (frameAfterOut) *frameAfterOut = std::move(frameAfter);
    return reply;
}

} // namespace qmltui
