#include <QmlTui/Core/Engine/TerminalEngine.h>
#include <QmlTui/Core/Engine/Clock_p.h>
#include <QmlTui/Core/Primitives/InputDecoder.h>
#include <QmlTui/Core/Engine/Renderer.h>
#include <QmlTui/Core/Engine/AltScreenRenderer.h>
#include <QmlTui/Core/Engine/InlineRenderer.h>
#include <QmlTui/Core/Items/Item.h>
#include <QmlTui/Core/Items/Terminal.h>
#include <QmlTui/Core/Engine/InputRouter_p.h>
#include <QmlTui/Core/Engine/TerminalMessageRouter_p.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include <QmlTui/Core/Primitives/UnicodeText.h>
#include <QCoreApplication>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QProcessEnvironment>
#include <QThread>
#include <QPointer>
#include <QtGlobal>
#include <algorithm>
#include <cmath>

#include <QmlTui/Core/Primitives/TerminalBackend.h>

namespace qmltui {

// One line per committed frame. Off by default; QMLTUI_FRAME_STATS=1 enables it.
Q_LOGGING_CATEGORY(lcQmlTuiFrames, "qmltui.frames", QtWarningMsg)

static bool environmentFlagEnabled(const char* name) {
    const QByteArray value = qgetenv(name).trimmed().toLower();
    return !value.isEmpty() && value != "0" && value != "false" && value != "off";
}

static bool environmentRequestsTestSession() {
    return !qgetenv("QMLTUI_RUNNER_SCRIPT").trimmed().isEmpty() ||
           !qgetenv("QMLTUI_RUNNER_EVAL").trimmed().isEmpty() ||
           !qgetenv("QMLTUI_RUNNER_CAPTURE_AFTER_MS").trimmed().isEmpty() ||
           environmentFlagEnabled("QMLTUI_RUNNER_INTERACTIVE") ||
           environmentFlagEnabled("QMLTUI_RUNNER_EMBEDDED_SCENARIO");
}

// Set by requestTestSession() before any engine exists; the programmatic
// twin of the environment request above.
static bool s_requestedTestSession = false;
static bool s_requestedLiveOutput = false;

void TerminalEngine::requestTestSession(bool liveOutput) {
    s_requestedTestSession = true;
    s_requestedLiveOutput = s_requestedLiveOutput || liveOutput;
}

TerminalEngine::TerminalEngine(Terminal* rootWindow, QObject* parent)
    : QObject(parent), m_rootWindow(rootWindow),
      m_router(std::make_unique<InputRouter>(rootWindow)) {
    TerminalMessageRouter::registerEngine();
    m_testSession = s_requestedTestSession || environmentRequestsTestSession();
    m_liveOutput = s_requestedLiveOutput || environmentFlagEnabled("QMLTUI_RUNNER_LIVE");
    m_terminalOutputEnabled = !m_testSession || m_liveOutput;
    m_scrollbackHistoryEnabled = m_testSession;
    m_frameStatsLogging = environmentFlagEnabled("QMLTUI_FRAME_STATS");
    if (m_frameStatsLogging)
        const_cast<QLoggingCategory&>(lcQmlTuiFrames()).setEnabled(QtDebugMsg, true);

    // Frame pacing: coalesce bursts of invalidations into at most maxFrameRate
    // commits per second. Test sessions stay uncapped so latency assertions
    // measure the framework, not the pacer.
    m_paceTimer.setSingleShot(true);
    m_paceTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_paceTimer, &QTimer::timeout, this, &TerminalEngine::renderFrame);
    bool fpsValid = false;
    const int envFps = qgetenv("QMLTUI_MAX_FPS").trimmed().toInt(&fpsValid);
    m_maxFrameRateFromEnvironment = fpsValid && envFps >= 0;
    setMaxFrameRate(m_maxFrameRateFromEnvironment ? envFps : (m_testSession ? 0 : 60));
    bool limitValid = false;
    const qlonglong envLimit =
        qgetenv("QMLTUI_OUTPUT_QUEUE_LIMIT").trimmed().toLongLong(&limitValid);
    if (limitValid && envLimit >= 0) m_outputQueueLimit = static_cast<size_t>(envLimit);
    bool scrollbackLimitValid = false;
    const qlonglong envScrollbackLimit =
        qgetenv("QMLTUI_SCROLLBACK_QUEUE_LIMIT").trimmed().toLongLong(&scrollbackLimitValid);
    if (scrollbackLimitValid && envScrollbackLimit >= 0)
        m_scrollbackQueueLimit = static_cast<size_t>(envScrollbackLimit);
    bool historyValid = false;
    const int envHistoryRows =
        qgetenv("QMLTUI_SCROLLBACK_HISTORY_ROWS").trimmed().toInt(&historyValid);
    if (historyValid && envHistoryRows >= 0) m_scrollbackHistoryLimit = envHistoryRows;
    m_device.setOutputErrorCallback([this] {
        invalidateOutputSession();
        m_renderDeferredForOutput = false;
        m_renderPending = false;
        // Frames whose bytes were discarded were already committed by the
        // renderer; forget them so the next frame repaints the whole screen.
        if (m_renderer) m_renderer->discardCommittedState();
        emit renderFailed(QStringLiteral("Terminal output failed; queued bytes were discarded"));
        requestRender();
    });
    m_device.setDrainedCallback([this] {
        if (!m_renderDeferredForOutput) return;
        m_renderDeferredForOutput = false;
        QMetaObject::invokeMethod(this, &TerminalEngine::renderFrame, Qt::QueuedConnection);
    });

    m_queryTimer.setSingleShot(true);
    m_queryTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_queryTimer, &QTimer::timeout, this, &TerminalEngine::finishQueries);
    m_pixelQueryTimer.setSingleShot(true);
    // A lone ESC that no further byte follows within this window is the
    // Escape key. Terminals with the kitty flag pushed report Escape as
    // CSI 27 u, so the timer only ever matters on legacy terminals.
    m_escapeTimer = new ClockTimer(this);
    m_escapeTimer->setSingleShot(true);
    bool escapeValid = false;
    const int escapeTimeout =
        qEnvironmentVariableIntValue("QMLTUI_ESCAPE_TIMEOUT_MS", &escapeValid);
    m_escapeTimer->setInterval(escapeValid && escapeTimeout >= 0 ? escapeTimeout : 50);
    connect(m_escapeTimer, &ClockTimer::timeout, this,
            [this] { m_inputDecoder.flushPendingEscape(); });
    m_clipboardTimer = new ClockTimer(this);
    m_clipboardTimer->setSingleShot(true);
    connect(m_clipboardTimer, &ClockTimer::timeout, this,
            [this] { finishClipboardRead({}, QStringLiteral("Timeout")); });
    m_inputDecoder.setClipboardErrorCallback(
        [this] { finishClipboardRead({}, QStringLiteral("InvalidResponse")); });
    m_inputDecoder.setReplyCallback(
        [this](const InputDecoder::ControlSequence& sequence) { handleReply(sequence); });

    // Setup InputDecoder callbacks
    m_inputDecoder.setKeyEventCallback([this](int key, const QString& text, int modifiers,
                                              InputDecoder::KeyAction action) {
        if (action == InputDecoder::KeyAction::Release)
            handleKeyRelease(key, text, modifiers);
        else
            handleKeyInput(key, text, modifiers, false, action == InputDecoder::KeyAction::Repeat);
    });
    m_inputDecoder.setPasteCallback(
        [this](const QString& text) { handleKeyInput(0, text, 0, true); });
    m_inputDecoder.setDetailedMouseCallback([this](const InputDecoder::MouseInput& input) {
        handleMouseInput(input.button, input.x, input.y, input.release, input.motion,
                         input.modifiers, input.wheelDeltaX, input.wheelDeltaY);
    });
    m_inputDecoder.setFocusCallback([this](bool focused) {
        if (!focused && m_router) m_router->cancelMouseGrab();
        if (m_rootWindow) m_rootWindow->setApplicationActive(focused);
    });
    if (m_rootWindow) {
        connect(m_rootWindow, &Terminal::mouseMotionRequestedChanged, this,
                &TerminalEngine::setMouseMotionReportingEnabled);
        connect(m_rootWindow, &Terminal::colorChanged, this,
                &TerminalEngine::updateBackgroundColor);
        connect(m_rootWindow, &Terminal::modeChanged, this, &TerminalEngine::updateBackgroundColor);
    }

    if (m_terminalOutputEnabled) {
        m_device.setAsyncOutput(true);
        m_device.enableRawMode();
        m_device.hideCursor();
    }

    m_capabilities = TerminalCapabilities::detect(QProcessEnvironment::systemEnvironment(),
                                                  m_device.backend()->isInteractive());

    m_renderer = new AltScreenRenderer();
    m_renderer->setOutputEnabled(m_terminalOutputEnabled);
    m_renderer->setCapabilities(m_capabilities);

    // Enable bracketed paste, focus reporting, and palette-change notifications (?2031h),
    // then the mouse modes the root Terminal asks for.
    if (m_terminalOutputEnabled) m_device.write("\033[?2004h\033[?1004h\033[?2031h");
    m_mouseMotionReportingEnabled = m_rootWindow && m_rootWindow->hasMouseMotionRequests();
    applyMouseModes();
    if (m_rootWindow && !m_rootWindow->title().isEmpty()) {
        setTitle(m_rootWindow->title());
    }
    updateBackgroundColor();
    syncTerminalProgress();

    handleResize();

    // Raw VT bytes and geometry changes come from the platform backend; the
    // decoder and renderers never see platform details.
    TerminalBackend* backend = m_device.backend();
    connect(backend, &TerminalBackend::inputReceived, this,
            [this](const QByteArray& bytes) { feedInput(bytes); });
    connect(backend, &TerminalBackend::resized, this, &TerminalEngine::readResizeSignal);
    connect(backend, &TerminalBackend::resumed, this, &TerminalEngine::handleResume);
    backend->startInput();

    queryInitialBackgroundColor();

    requestRender();
}

TerminalEngine::~TerminalEngine() {
    stop();
    delete m_renderer;
    m_renderer = nullptr;
    TerminalMessageRouter::unregisterEngine();
}

void TerminalEngine::stop() {
    if (m_stopped) return;
    m_stopped = true;
    cancelClipboardRead();
    flushControlSequences();
    invalidateOutputSession();
    m_paceTimer.stop();
    m_escapeTimer->stop();
    popKittyKeyboard();
    if (m_terminalOutputEnabled) {
        if (m_capabilities.kittyGraphics)
            m_device.write("\033_Ga=d,d=A\033\\"); // delete every image this session uploaded
        m_device.write(
            "\033[?1000l\033[?1002l\033[?1003l\033[?1006l\033[?2004l\033[?1004l\033[?2031l");
        if (m_terminalProgressActive) {
            m_device.write("\033]9;4;0\033\\");
        }
    }
    m_terminalProgressActive = false;
    if (m_renderer && m_rendererStarted) {
        m_renderer->stop(m_rootWindow, m_device);
        m_rendererStarted = false;
    }
    if (m_backgroundOsc11Active) {
        if (m_terminalOutputEnabled) {
            if (m_originalBackgroundColor.isValid()) {
                m_device.write(osc11Sequence(m_originalBackgroundColor));
            }
            m_device.write(osc111Sequence());
        }
        m_backgroundOsc11Active = false;
        m_appliedBackgroundColor = Color::Invalid;
    }
    if (m_terminalOutputEnabled) {
        // Accepted output survives a full-screen exit even when inline mode is
        // never resumed. The renderer has already restored the normal buffer.
        if (!m_scrollback.empty() && !m_device.write(m_scrollback))
            emit renderFailed(
                QStringLiteral("Failed to commit pending scrollback during shutdown"));
        else if (!m_pendingScrollbackRows.empty())
            commitScrollbackRows(std::move(m_pendingScrollbackRows));
        m_scrollback.clear();
        m_pendingScrollbackRows.clear();
        m_device.showCursor();
        const bool flushed = m_device.finishOutput();
        m_device.disableRawMode();
        if (!flushed)
            emit renderFailed(QStringLiteral("Terminal output could not be flushed during "
                                             "shutdown; undelivered bytes were discarded"));
    }
    if (m_alternateScreenMessageSession) {
        const bool deferredStderr = m_deferredDefaultStderrSession;
        m_alternateScreenMessageSession = false;
        m_deferredDefaultStderrSession = false;
        TerminalMessageRouter::endAlternateScreenSession(deferredStderr);
    }
}

void TerminalEngine::requestRender() {
    if (m_stopped.load()) return;
    if (m_renderPending.exchange(true)) return;
    // Frame pacing is wall-clock; under the virtual clock a requested render
    // must never be withheld by a paused timeline.
    if (QThread::currentThread() == thread() && !Clock::isVirtual() && m_frameIntervalMs > 0 &&
        m_lastCommit.isValid()) {
        const qint64 sinceCommit = m_lastCommit.elapsed();
        if (sinceCommit < m_frameIntervalMs) {
            m_paceTimer.start(static_cast<int>(m_frameIntervalMs - sinceCommit));
            return;
        }
    }
    QMetaObject::invokeMethod(this, &TerminalEngine::renderFrame, Qt::QueuedConnection);
}

void TerminalEngine::setMaxFrameRate(int framesPerSecond) {
    m_maxFrameRate = (std::max)(0, framesPerSecond);
    m_frameIntervalMs = m_maxFrameRate > 0 ? (std::max)(1, 1000 / m_maxFrameRate) : 0;
    if (m_frameIntervalMs == 0 && m_paceTimer.isActive()) {
        m_paceTimer.stop();
        QMetaObject::invokeMethod(this, &TerminalEngine::renderFrame, Qt::QueuedConnection);
    }
}

int TerminalEngine::terminalWidth() const {
    return m_testViewportSize.isValid() ? m_testViewportSize.width() : m_device.width();
}

int TerminalEngine::terminalHeight() const {
    return m_testViewportSize.isValid() ? m_testViewportSize.height() : m_device.height();
}

std::optional<TextGridBuffer> TerminalEngine::currentFrame() const {
    if (!m_renderer || !m_renderer->currentBuffer()) return std::nullopt;
    return *m_renderer->currentBuffer();
}

void TerminalEngine::setTestViewportSize(const QSize& size) {
    if (!size.isValid() || size.isEmpty() || m_testViewportSize == size) return;
    m_testViewportSize = size;
    handleResize();
    requestRender();
}

bool TerminalEngine::mouseReportingWanted() const {
    return !m_rootWindow || m_rootWindow->mouseReporting();
}

void TerminalEngine::applyMouseModes() {
    if (!m_terminalOutputEnabled) return;
    if (!mouseReportingWanted()) {
        // The application declined the mouse: the terminal keeps it for
        // selection and scrollback, and hover requests change nothing.
        m_device.write("\033[?1000l\033[?1002l\033[?1003l\033[?1006l");
    } else if (m_mouseMotionReportingEnabled) {
        m_device.write("\033[?1000h\033[?1002h\033[?1006h\033[?1003h");
    } else {
        // Some terminals treat the tracking modes as mutually exclusive, so
        // leaving any-motion mode re-asserts button-held motion explicitly.
        m_device.write("\033[?1003l\033[?1000h\033[?1002h\033[?1006h");
    }
}

void TerminalEngine::setMouseMotionReportingEnabled(bool enabled) {
    if (m_mouseMotionReportingEnabled == enabled) return;
    m_mouseMotionReportingEnabled = enabled;
    applyMouseModes();
}

void TerminalEngine::setMouseReporting(bool) {
    // The value is read from the root Terminal; the argument is the same one.
    applyMouseModes();
}

void TerminalEngine::copyToClipboard(const QString& text) {
    if (m_terminalOutputEnabled) m_device.write(osc52Sequence(text));
}

QString TerminalEngine::requestClipboardText(int timeoutMs) {
    if (!m_rootWindow) return QStringLiteral("Unavailable");
    if (m_rootWindow->clipboardMode() == Terminal::ClipboardMode::Disabled)
        return QStringLiteral("Disabled");
    const auto* backend = m_device.backend();
    if (m_stopped || !m_terminalOutputEnabled || !backend || !backend->isInteractive() ||
        !backend->isInputInteractive())
        return QStringLiteral("Unavailable");
    if (m_clipboardReadPending) return {};
    m_clipboardReadPending = true;
    m_clipboardTimer->start(timeoutMs);
    if (!m_device.write("\033]52;c;?\a")) {
        m_clipboardReadPending = false;
        m_clipboardTimer->stop();
        return QStringLiteral("Unavailable");
    }
    return {};
}

void TerminalEngine::cancelClipboardRead() {
    finishClipboardRead({}, QStringLiteral("Cancelled"));
}

void TerminalEngine::finishClipboardRead(const QString& text, const QString& code) {
    if (!m_clipboardReadPending) return;
    m_clipboardReadPending = false;
    m_clipboardTimer->stop();
    emit clipboardReadFinished(text, code);
}

std::string TerminalEngine::osc52Sequence(const QString& text) {
    const QByteArray encoded = text.toUtf8().toBase64();
    return "\033]52;c;" + encoded.toStdString() + "\a";
}

void TerminalEngine::setTitle(const QString& title) {
    if (m_title == title) return;
    m_title = title;
    if (m_terminalOutputEnabled && !m_title.isEmpty()) {
        m_device.write(titleSequence(m_title));
    }
}

std::string TerminalEngine::titleSequence(const QString& text) {
    return "\033]0;" + text.toUtf8().toStdString() + "\a";
}

void TerminalEngine::reapplyBackgroundColor() {
    // Force the next updateBackgroundColor() to write even if the colour is
    // unchanged, because the terminal buffer was reset underneath us.
    m_backgroundOsc11Active = false;
    updateBackgroundColor();
}

void TerminalEngine::updateBackgroundColor() {
    syncBackgroundColor(nullptr);
}

void TerminalEngine::appendBackgroundColorUpdate(std::string& out) {
    syncBackgroundColor(&out);
}

void TerminalEngine::invalidateAppliedBackgroundColor() {
    m_appliedBackgroundColor = Color::Invalid;
}

void TerminalEngine::syncBackgroundColor(std::string* out) {
    if (m_stopped) return;

    const bool canApply = m_terminalOutputEnabled && m_rootWindow &&
                          m_rootWindow->mode() == Terminal::Mode::AltScreen;

    auto emitBytes = [&](const std::string& bytes) {
        if (bytes.empty()) return;
        if (out)
            *out += bytes;
        else
            m_device.write(bytes);
    };

    if (canApply) {
        const Color rootColor = m_rootWindow->effectiveBackgroundColor();
        const std::string osc11 = osc11Sequence(rootColor);
        if (!osc11.empty()) {
            if (!m_backgroundOsc11Active || m_appliedBackgroundColor != rootColor) {
                const bool deferToAlternateScreen = m_renderer &&
                                                    m_renderer->usesAlternateScreen(m_rootWindow) &&
                                                    !m_rendererStarted;
                if (!deferToAlternateScreen) {
                    emitBytes(osc11);
                }
                m_backgroundOsc11Active = true;
                m_appliedBackgroundColor = rootColor;
            }
            return;
        }
    }

    if (m_backgroundOsc11Active) {
        if (m_terminalOutputEnabled) {
            if (m_originalBackgroundColor.isValid()) {
                emitBytes(osc11Sequence(m_originalBackgroundColor));
            }
            emitBytes(osc111Sequence());
        }
        m_backgroundOsc11Active = false;
        m_appliedBackgroundColor = Color::Invalid;
    }
}

std::string TerminalEngine::osc11Sequence(const Color& color) {
    if (!color.isValid()) return {};
    const Color rgb = color.toRgb();
    const quint32 argb = rgb.argb32();
    const uint8_t a = (argb >> 24) & 0xff;
    if (a == 0) return {};
    const uint8_t r = (argb >> 16) & 0xff;
    const uint8_t g = (argb >> 8) & 0xff;
    const uint8_t b = argb & 0xff;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "\033]11;#%02x%02x%02x\a", r, g, b);
    return std::string(buf);
}

std::string TerminalEngine::osc111Sequence() {
    return "\033]111\a\033]111;\a\033]111;\033\\";
}

Color TerminalEngine::parseOscColorSpec(QByteArrayView value) {
    if (value.startsWith("rgb:") || value.startsWith("rgba:")) {
        const qsizetype prefixLen = value.startsWith("rgba:") ? 5 : 4;
        const QByteArrayList parts = value.sliced(prefixLen).toByteArray().split('/');
        if (parts.size() == 3 || (prefixLen == 5 && parts.size() == 4)) {
            bool okR = false, okG = false, okB = false;
            uint r = parts[0].toUInt(&okR, 16);
            uint g = parts[1].toUInt(&okG, 16);
            uint b = parts[2].toUInt(&okB, 16);
            if (okR && okG && okB && !parts[0].isEmpty() && !parts[1].isEmpty() &&
                !parts[2].isEmpty()) {
                auto scaleTo8Bit = [](uint val, qsizetype len) -> uint8_t {
                    if (len <= 0) return 0;
                    if (len == 1) return static_cast<uint8_t>((val << 4) | val);
                    if (len == 2) return static_cast<uint8_t>(val);
                    const int shift = (std::min)(static_cast<int>(len - 2) * 4, 24);
                    return static_cast<uint8_t>(val >> shift);
                };
                const uint8_t r8 = scaleTo8Bit(r, parts[0].size());
                const uint8_t g8 = scaleTo8Bit(g, parts[1].size());
                const uint8_t b8 = scaleTo8Bit(b, parts[2].size());
                return Color::fromArgb32(0xff000000U | (static_cast<quint32>(r8) << 16) |
                                         (static_cast<quint32>(g8) << 8) |
                                         static_cast<quint32>(b8));
            }
        }
    } else if (value.startsWith('#')) {
        const QByteArray hex = value.sliced(1).toByteArray();
        if (hex.size() == 6) {
            bool ok = false;
            const uint rgb = hex.toUInt(&ok, 16);
            if (ok) return Color::fromArgb32(0xff000000U | rgb);
        } else if (hex.size() == 12) {
            bool okR = false, okG = false, okB = false;
            const uint r = hex.first(4).toUInt(&okR, 16);
            const uint g = hex.sliced(4, 4).toUInt(&okG, 16);
            const uint b = hex.sliced(8, 4).toUInt(&okB, 16);
            if (okR && okG && okB) {
                return Color::fromArgb32(0xff000000U | ((r >> 8) << 16) | ((g >> 8) << 8) |
                                         (b >> 8));
            }
        }
    }
    return Color::Invalid;
}

Color TerminalEngine::parseOsc10Color(QByteArrayView payload) {
    if (!payload.startsWith("10;")) return Color::Invalid;
    return parseOscColorSpec(payload.sliced(3));
}

Color TerminalEngine::parseOsc11Color(QByteArrayView payload) {
    if (!payload.startsWith("11;")) return Color::Invalid;
    return parseOscColorSpec(payload.sliced(3));
}

bool TerminalEngine::parseOsc4Color(QByteArrayView payload, int& index, Color& color) {
    if (!payload.startsWith("4;")) return false;
    const QByteArrayView rest = payload.sliced(2);
    const qsizetype sep = rest.indexOf(';');
    if (sep <= 0) return false;
    bool ok = false;
    const int parsedIndex = rest.first(sep).toByteArray().toInt(&ok, 10);
    if (!ok || parsedIndex < 0 || parsedIndex >= 16) return false;
    const Color parsedColor = parseOscColorSpec(rest.sliced(sep + 1));
    if (!parsedColor.isValid()) return false;
    index = parsedIndex;
    color = parsedColor;
    return true;
}

void TerminalEngine::queryTerminalColors(bool includeAnsiPalette) {
    if (!canQueryTerminal()) return;
    m_initialBgQueried = true;
    std::string seq = "\033]10;?\033\\";
    if (m_backgroundOsc11Active && m_rendererStarted && m_appliedBackgroundColor.isValid()) {
        seq += osc111Sequence();
        seq += "\033]11;?\033\\";
        seq += osc11Sequence(m_appliedBackgroundColor);
    } else {
        seq += "\033]11;?\033\\";
    }
    if (includeAnsiPalette) {
        m_ansiPaletteQueried = true;
        seq += "\033]4;0;?\033\\\033]4;1;?\033\\\033]4;2;?\033\\\033]4;3;?\033\\"
               "\033]4;4;?\033\\\033]4;5;?\033\\\033]4;6;?\033\\\033]4;7;?\033\\"
               "\033]4;8;?\033\\\033]4;9;?\033\\\033]4;10;?\033\\\033]4;11;?\033\\"
               "\033]4;12;?\033\\\033]4;13;?\033\\\033]4;14;?\033\\\033]4;15;?\033\\";
    }
    m_device.write(seq);
}

void TerminalEngine::queryColors() {
    queryTerminalColors(true);
}

void TerminalEngine::queryInitialBackgroundColor() {
    if (m_initialBgQueried) return;
    queryTerminalColors(false);
}

void TerminalEngine::ringBell() {
    if (m_stopped || !m_terminalOutputEnabled) return;
    m_device.write("\a");
}

void TerminalEngine::syncTerminalProgress() {
    if (m_stopped || !m_rootWindow) return;
    const Terminal::ProgressState state = m_rootWindow->progressState();
    if (state != Terminal::ProgressNone) {
        const int percent =
            std::clamp(static_cast<int>(std::lround(m_rootWindow->progress() * 100.0)), 0, 100);
        if (m_terminalOutputEnabled) {
            const std::string seq = "\033]9;4;" + std::to_string(static_cast<int>(state)) + ";" +
                                    std::to_string(percent) + "\033\\";
            m_device.write(seq);
        }
        m_terminalProgressActive = true;
    } else if (m_terminalProgressActive) {
        if (m_terminalOutputEnabled) {
            m_device.write("\033]9;4;0\033\\");
        }
        m_terminalProgressActive = false;
    }
}

void TerminalEngine::setHardwareCursorPosition(int x, int y) {
    m_hardwareCursorPosition = QPoint(x, y);
}

void TerminalEngine::clearHardwareCursorPosition() {
    m_hardwareCursorPosition.reset();
}

void TerminalEngine::addDamageRect(const QRect& rect) {
    if (rect.isEmpty() || m_fullDamage) return;
    m_damageRect |= rect;
}

void TerminalEngine::markFullDamage() {
    m_fullDamage = true;
    m_damageRect = QRect();
}

void TerminalEngine::clearDamage() {
    m_fullDamage = false;
    m_damageRect = QRect();
}

void TerminalEngine::handleResize() {
    markFullDamage();
    int w = terminalWidth();
    int h = terminalHeight();
    if (m_renderer) {
        m_renderer->resize(w, h);
    }
    if (m_rootWindow) {
        emit m_rootWindow->terminalSizeChanged();

        emit m_rootWindow->widthChanged();
        emit m_rootWindow->heightChanged();
        m_rootWindow->markDirty();
    }
}

bool TerminalEngine::canQueryTerminal() const {
    // Replies arrive on the input channel and probes land on the output channel:
    // both must be the terminal, or the probes are printed into a pipe and the
    // replies are typed into the user's shell after exit.
    const TerminalBackend* backend = m_device.backend();
    if (!m_terminalOutputEnabled || m_stopped || m_capabilitiesOverridden || !backend ||
        !backend->isInteractive() || !backend->isInputInteractive()) {
        return false;
    }
    bool timeoutValid = false;
    const int timeout = qEnvironmentVariableIntValue("QMLTUI_QUERY_TIMEOUT_MS", &timeoutValid);
    if (timeoutValid && timeout <= 0) return false;
    const QByteArray term = qgetenv("TERM").trimmed().toLower();
    if (term == "dumb" || term == "vt100" || term == "vt102" || term == "vt52") return false;
    return true;
}

void TerminalEngine::readResizeSignal() {
    if (m_queriesStarted && !m_queriesPending && canQueryTerminal()) {
        if (m_device.write("\033[16t")) m_pixelQueryTimer.start(100);
    }
    handleResize();
    requestRender();
}

void TerminalEngine::handleResume() {
    if (m_stopped || !m_terminalOutputEnabled) return;
    // The SIGTSTP handler wrote the reset sequence and the SIGCONT handler took
    // raw mode back. Everything else the terminal held for us is gone: re-enable
    // each mode in the order the constructor uses, then repaint from scratch.
    if (m_device.backend()->needsUtf8Designation()) m_device.write("\033%G");
    m_device.hideCursor();
    m_device.write("\033[?2004h\033[?1004h\033[?2031h");
    applyMouseModes();
    if (!m_title.isEmpty()) m_device.write(titleSequence(m_title));
    if (m_renderer && m_rendererStarted) {
        m_renderer->start(m_rootWindow, m_device); // alternate screen again, cleared
        m_renderer->discardCommittedState();
    }
    m_kittyKeyboardPushed = false; // the SIGTSTP handler popped it
    updateKittyKeyboard();
    reapplyBackgroundColor(); // after the alternate screen is re-entered
    syncTerminalProgress();
    handleResize(); // the window may have been resized while stopped
    requestRender();
}

void TerminalEngine::handleKeyInput(int key, const QString& text, int modifiers, bool paste,
                                    bool autoRepeat) {
    m_router->routeKey(key, text, modifiers, paste, autoRepeat);
}

void TerminalEngine::handleKeyRelease(int key, const QString& text, int modifiers) {
    m_router->routeKeyRelease(key, text, modifiers);
}

void TerminalEngine::handleMouseInput(int button, int x, int y, bool release, bool motion,
                                      int modifiers, int wheelDeltaX, int wheelDeltaY) {
    m_router->routeMouse(button, x, y, release, motion, modifiers, wheelDeltaX, wheelDeltaY);
}

void TerminalEngine::renderFrame() {
    if (m_stopped) return;
    m_paceTimer.stop();
    if (m_device.pendingBytes() > m_outputQueueLimit) {
        // The terminal has not consumed earlier frames yet. Keep the request
        // latched; the device calls back once the queue has drained, and the next
        // frame is diffed against the last committed buffer so nothing is lost.
        m_renderPending = true;
        m_renderDeferredForOutput = true;
        ++m_frameStatsTotals.skippedForBackpressure;
        return;
    }
    m_renderPending = false;
    if (!m_rootWindow) {
        emit renderFailed(QStringLiteral("Terminal root was destroyed before rendering"));
        return;
    }

    if (!m_renderer) {
        emit renderFailed(QStringLiteral("No renderer is attached to TerminalEngine"));
        return;
    }

    QPointer<TerminalEngine> self(this);
    m_renderingFrame = true;
    const auto finishRenderPass = qScopeGuard([&self] {
        if (self) {
            self->m_renderingFrame = false;
            self->m_retiredRenderers.clear();
        }
    });

    startRenderer();
    startQueries(); // no-op once started; retried after a failed probe write
    // Snapshot before painting: bindings may submit additional output during layout.
    std::string submitted;
    std::deque<ScrollbackRow> submittedRows;
    auto* stream = dynamic_cast<InlineRenderer*>(m_renderer);
    if (stream) {
        submitted.swap(m_scrollback);
        submittedRows.swap(m_pendingScrollbackRows);
    }
    m_scrollbackInFlight = submitted.size();
    clearHardwareCursorPosition();
    Renderer* activeRenderer = m_renderer;
    const bool committed = stream ? stream->renderFrame(m_rootWindow, m_device, submitted)
                                  : activeRenderer->renderFrame(m_rootWindow, m_device);
    if (!self) return;
    if (!committed || m_renderer != activeRenderer) {
        invalidateOutputSession();
        if (stream) {
            m_scrollback.insert(0, submitted);
            m_pendingScrollbackRows.insert(m_pendingScrollbackRows.begin(), submittedRows.begin(),
                                           submittedRows.end());
        }
        m_scrollbackInFlight = 0;
        if (m_renderer == activeRenderer) {
            emit renderFailed(QStringLiteral("Renderer failed to commit the frame"));
        }
        return;
    }

    m_lastCommit.restart();
    m_scrollbackInFlight = 0;
    // Rows are committed with their bytes, whether or not those bytes reached a
    // terminal: a quiet test session commits them too.
    if (!submittedRows.empty()) {
        commitScrollbackRows(std::move(submittedRows));
        if (!self) return;
    }
    FrameStats stats = m_renderer->lastFrameStats();
    stats.sequence = ++m_frameSequence;
    m_lastFrameStats = stats;
    m_frameStatsTotals.frames += 1;
    m_frameStatsTotals.paintMicrosTotal += stats.paintMicros;
    m_frameStatsTotals.paintMicrosMax =
        (std::max)(m_frameStatsTotals.paintMicrosMax, stats.paintMicros);
    m_frameStatsTotals.diffMicrosTotal += stats.diffMicros;
    m_frameStatsTotals.writeMicrosTotal += stats.writeMicros;
    m_frameStatsTotals.bytesTotal += stats.diffBytes;
    m_frameStatsTotals.dirtyDuringPaintTotal += stats.dirtyDuringPaint;
    if (m_frameStatsLogging) {
        qCDebug(lcQmlTuiFrames,
                "frame %llu paint=%lldus diff=%lldus write=%lldus bytes=%lld dirtyDuringPaint=%d",
                static_cast<unsigned long long>(stats.sequence),
                static_cast<long long>(stats.paintMicros), static_cast<long long>(stats.diffMicros),
                static_cast<long long>(stats.writeMicros), static_cast<long long>(stats.diffBytes),
                stats.dirtyDuringPaint);
    }

    emit frameRendered(stats.sequence);
}

void TerminalEngine::setRenderer(Renderer* renderer) {
    if (m_renderer == renderer) return;
    flushControlSequences();
    invalidateOutputSession();
    popKittyKeyboard();
    if (m_renderer) {
        if (m_rendererStarted) {
            m_renderer->stop(m_rootWindow, m_device);
            m_rendererStarted = false;
            if (m_alternateScreenMessageSession) {
                // Restore normal terminal processing before replaying messages
                // accumulated by the renderer being replaced.
                if (m_terminalOutputEnabled) {
                    m_device.showCursor();
                    m_device.disableRawMode();
                }
                const bool deferredStderr = m_deferredDefaultStderrSession;
                m_alternateScreenMessageSession = false;
                m_deferredDefaultStderrSession = false;
                TerminalMessageRouter::endAlternateScreenSession(deferredStderr);
                if (m_terminalOutputEnabled) {
                    m_device.enableRawMode();
                    m_device.hideCursor();
                }
            }
        }
        if (m_renderingFrame) {
            m_retiredRenderers.emplace_back(m_renderer);
        } else {
            delete m_renderer;
        }
    }
    m_renderer = renderer;
    m_rendererStarted = false;
    if (m_renderer) {
        m_renderer->setOutputEnabled(m_terminalOutputEnabled);
        m_renderer->setCapabilities(m_capabilities);
        m_renderer->resize(terminalWidth(), terminalHeight());
        updateBackgroundColor();
        requestRender();
    }
}

void TerminalEngine::setCapabilities(const TerminalCapabilities& capabilities) {
    m_capabilitiesOverridden = true;
    m_queriesPending = false;
    m_queryTimer.stop();
    m_pixelQueryTimer.stop();
    applyCapabilities(capabilities);
}

void TerminalEngine::applyCapabilities(const TerminalCapabilities& capabilities) {
    if (m_capabilities == capabilities) {
        updateKittyKeyboard();
        return;
    }
    m_capabilities = capabilities;
    markFullDamage();
    if (m_renderer) m_renderer->setCapabilities(m_capabilities);
    updateKittyKeyboard();
    emit capabilitiesChanged();
    requestRender();
}

void TerminalEngine::updateKittyKeyboard() {
    const bool wanted =
        m_capabilities.kittyKeyboard && m_rendererStarted && m_terminalOutputEnabled && !m_stopped;
    if (wanted == m_kittyKeyboardPushed) return;
    if (!wanted) {
        popKittyKeyboard();
        return;
    }
    if (!m_device.write("\033[>3u")) return;
    m_kittyKeyboardPushed = true;
    if (TerminalBackend* backend = m_device.backend()) backend->setKeyboardProtocolActive(true);
}

void TerminalEngine::popKittyKeyboard() {
    if (!m_kittyKeyboardPushed) return;
    m_kittyKeyboardPushed = false;
    if (TerminalBackend* backend = m_device.backend()) backend->setKeyboardProtocolActive(false);
    if (m_terminalOutputEnabled) m_device.write("\033[<u");
}

void TerminalEngine::feedInput(QByteArrayView bytes) {
    m_inputDecoder.decode(bytes.constData(), static_cast<size_t>(bytes.size()));
    scheduleEscapeFlush();
}

void TerminalEngine::scheduleEscapeFlush() {
    if (m_inputDecoder.hasPendingEscape())
        m_escapeTimer->start();
    else
        m_escapeTimer->stop();
}

void TerminalEngine::setTerminalOutputEnabled(bool enabled) {
    if (m_terminalOutputEnabled == enabled) return;

    flushControlSequences(); // needs the outgoing flag
    popKittyKeyboard();      // likewise: the pop has to reach the terminal
    // Settle the flag before outputSessionInvalidated() fires so a slot that
    // enqueues cleanup sees the state its bytes will actually meet.
    if (!enabled) cancelClipboardRead();
    m_terminalOutputEnabled = enabled;
    invalidateOutputSession();
    if (m_renderer && m_rendererStarted) {
        m_renderer->stop(m_rootWindow, m_device);
        m_rendererStarted = false;
    }
    if (!enabled) {
        if (m_backgroundOsc11Active) {
            m_device.write(osc111Sequence());
            m_backgroundOsc11Active = false;
            m_appliedBackgroundColor = Color::Invalid;
        }
        if (m_terminalProgressActive) {
            m_device.write("\033]9;4;0\033\\");
            m_terminalProgressActive = false;
        }
        m_device.write(
            "\033[?1000l\033[?1002l\033[?1003l\033[?1006l\033[?2004l\033[?1004l\033[?2031l");
        m_device.showCursor();
        const bool flushed = m_device.finishOutput();
        m_device.disableRawMode();
        if (!flushed)
            emit renderFailed(QStringLiteral("Terminal output could not be flushed when disabling "
                                             "output; undelivered bytes were discarded"));
        if (m_alternateScreenMessageSession) {
            const bool deferredStderr = m_deferredDefaultStderrSession;
            m_alternateScreenMessageSession = false;
            m_deferredDefaultStderrSession = false;
            TerminalMessageRouter::endAlternateScreenSession(deferredStderr);
        }
    } else {
        if (m_alternateScreenMessageSession) {
            const bool deferredStderr = m_deferredDefaultStderrSession;
            m_alternateScreenMessageSession = false;
            m_deferredDefaultStderrSession = false;
            TerminalMessageRouter::endAlternateScreenSession(deferredStderr);
        }
        m_device.setAsyncOutput(true);
        m_device.enableRawMode();
        m_device.hideCursor();
        m_device.write("\033[?2004h\033[?1004h\033[?2031h");
        applyMouseModes();
        queryInitialBackgroundColor();
        updateBackgroundColor();
        syncTerminalProgress();
    }

    if (m_renderer) m_renderer->setOutputEnabled(enabled);
    requestRender();
}

void TerminalEngine::beginTestSession() {
    if (m_testSession) return;
    m_testSession = true;
    m_scrollbackHistoryEnabled = true;
    // An explicit QMLTUI_MAX_FPS stays authoritative, as it is for environment
    // requested sessions.
    if (!m_maxFrameRateFromEnvironment) setMaxFrameRate(0);
    applyOutputPolicy();
}

void TerminalEngine::setLiveOutput(bool live) {
    if (m_liveOutput == live) return;
    m_liveOutput = live;
    applyOutputPolicy();
}

void TerminalEngine::applyOutputPolicy() {
    setTerminalOutputEnabled(!m_testSession || m_liveOutput);
}

bool TerminalEngine::submitScrollback(const QString& text) {
    const size_t remaining =
        m_scrollbackQueueLimit -
        (std::min)(m_scrollbackQueueLimit, m_scrollback.size() + m_scrollbackInFlight);
    if (m_stopped || static_cast<size_t>(text.size()) > remaining) return false;
    const QByteArray utf8 = text.toUtf8();
    std::string bytes;
    bytes.reserve(static_cast<size_t>(utf8.size()) + 2);
    char previous = '\0';
    for (char c : utf8) {
        if (c == '\n' && previous != '\r') bytes += '\r';
        bytes += c;
        previous = c;
    }
    if (bytes.empty() || bytes.back() != '\n') {
        if (bytes.empty() || bytes.back() != '\r') bytes += '\r';
        bytes += '\n';
    }
    std::deque<ScrollbackRow> rows;
    if (m_scrollbackHistoryEnabled) rows = textToScrollbackRows(text);
    return enqueueScrollback(std::move(bytes), std::move(rows));
}

bool TerminalEngine::submitScrollback(const TextGridBuffer& painted) {
    if (m_stopped) return false;
    std::string bytes;
    std::deque<ScrollbackRow> rows;
    for (int y = 0; y < painted.height(); ++y) {
        painted.appendRowAnsi(bytes, y, m_capabilities.colorDepth);
        bytes += "\033[0m\r\n";
        if (m_scrollbackHistoryEnabled) rows.push_back(trimmedRow(painted, y));
    }
    if (bytes.size() > m_scrollbackQueueLimit) return false;
    return enqueueScrollback(std::move(bytes), std::move(rows));
}

bool TerminalEngine::enqueueScrollback(std::string&& bytes, std::deque<ScrollbackRow>&& rows) {
    // Bytes and rows are accepted or rejected together so the history never
    // drifts from what the terminal received.
    if (bytes.size() >
        m_scrollbackQueueLimit -
            (std::min)(m_scrollbackQueueLimit, m_scrollback.size() + m_scrollbackInFlight))
        return false;
    m_scrollback += bytes;
    if (m_scrollbackHistoryEnabled) {
        for (auto& row : rows)
            m_pendingScrollbackRows.push_back(std::move(row));
    }
    if (m_rootWindow && m_rootWindow->mode() == Terminal::Mode::Inline) requestRender();
    return true;
}

TerminalEngine::ScrollbackRow TerminalEngine::trimmedRow(const TextGridBuffer& buffer, int row) {
    int last = buffer.lastContentColumn(row);
    // Keep the continuation cells of a wide glyph that ends the row.
    while (last + 1 < buffer.width() && buffer.cellAt(last + 1, row).continuation)
        ++last;
    ScrollbackRow cells;
    cells.reserve(static_cast<size_t>(last + 1));
    for (int x = 0; x <= last; ++x)
        cells.push_back(buffer.cellAt(x, row));
    return cells;
}

std::deque<TerminalEngine::ScrollbackRow>
TerminalEngine::textToScrollbackRows(const QString& text) {
    // Imperative print() text: escape sequences dropped, tabs expanded, one
    // row per line. A trailing newline ends the last row rather than adding
    // an empty one, matching the bytes the terminal receives.
    QStringList lines;
    QString line;
    const qsizetype size = text.size();
    for (qsizetype i = 0; i < size; ++i) {
        const QChar c = text.at(i);
        if (c == QChar(0x1b)) {
            const QChar next = i + 1 < size ? text.at(i + 1) : QChar();
            if (next == QLatin1Char('[')) {
                i += 2;
                while (i < size && !(text.at(i).unicode() >= 0x40 && text.at(i).unicode() <= 0x7e))
                    ++i;
            } else if (next == QLatin1Char(']')) {
                i += 2;
                while (i < size && text.at(i) != QChar(0x07) &&
                       !(text.at(i) == QChar(0x1b) && i + 1 < size &&
                         text.at(i + 1) == QLatin1Char('\\')))
                    ++i;
                if (i < size && text.at(i) == QChar(0x1b)) ++i;
            } else {
                ++i;
            }
            continue;
        }
        if (c == QLatin1Char('\r')) continue;
        if (c == QLatin1Char('\n')) {
            lines.append(line);
            line.clear();
            continue;
        }
        if (c == QLatin1Char('\t')) {
            const int column = UnicodeText::displayWidth(line);
            line += QString(8 - column % 8, QLatin1Char(' '));
            continue;
        }
        line += c;
    }
    if (!line.isEmpty() || lines.isEmpty()) lines.append(line);

    std::deque<ScrollbackRow> rows;
    for (const QString& current : lines) {
        int width = 0;
        GraphemeIterator iterator(current, /*sanitizeControls=*/true);
        GraphemeRef cluster;
        while (iterator.next(cluster))
            width += cluster.width;
        ScrollbackRow row;
        if (width > 0) {
            TextGridBuffer buffer;
            buffer.resize(width, 1);
            buffer.writeText(0, 0, current);
            row.reserve(static_cast<size_t>(width));
            for (int x = 0; x < width; ++x)
                row.push_back(buffer.cellAt(x, 0));
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

void TerminalEngine::commitScrollbackRows(std::deque<ScrollbackRow>&& rows) {
    if (rows.empty()) return;
    m_committedScrollbackTotal += rows.size();
    for (auto& row : rows)
        m_committedScrollbackRows.push_back(std::move(row));
    trimScrollbackHistory();
    emit scrollbackCommitted(m_committedScrollbackTotal);
}

void TerminalEngine::trimScrollbackHistory() {
    while (static_cast<int>(m_committedScrollbackRows.size()) > m_scrollbackHistoryLimit)
        m_committedScrollbackRows.pop_front();
}

void TerminalEngine::setScrollbackHistoryEnabled(bool enabled) {
    if (m_scrollbackHistoryEnabled == enabled) return;
    m_scrollbackHistoryEnabled = enabled;
    if (!enabled) {
        m_pendingScrollbackRows.clear();
        m_committedScrollbackRows.clear();
    }
}

void TerminalEngine::setScrollbackHistoryLimit(int rows) {
    m_scrollbackHistoryLimit = (std::max)(0, rows);
    trimScrollbackHistory();
}

TextGridBuffer TerminalEngine::committedScrollback(quint64 fromTotalRow) const {
    TextGridBuffer buffer;
    const quint64 retained = m_committedScrollbackRows.size();
    const quint64 oldest = m_committedScrollbackTotal - retained;
    const quint64 start = (std::max)(fromTotalRow, oldest);
    if (start >= m_committedScrollbackTotal) return buffer;
    const size_t first = static_cast<size_t>(start - oldest);
    const int height = static_cast<int>(m_committedScrollbackRows.size() - first);
    int width = 1;
    for (size_t i = first; i < m_committedScrollbackRows.size(); ++i)
        width = (std::max)(width, static_cast<int>(m_committedScrollbackRows[i].size()));
    if (!buffer.resize(width, height)) return TextGridBuffer();
    for (int y = 0; y < height; ++y) {
        const ScrollbackRow& row = m_committedScrollbackRows[first + static_cast<size_t>(y)];
        for (size_t x = 0; x < row.size(); ++x)
            buffer.cellAt(static_cast<int>(x), y) = row[x];
    }
    return buffer;
}

void TerminalEngine::startRenderer() {
    if (!m_renderer || m_rendererStarted) return;
    if (m_renderer->usesAlternateScreen(m_rootWindow)) {
        const TerminalBackend* backend = m_device.backend();
        const bool deferDefaultStderr =
            !backend || !backend->isInteractive() || backend->isStderrInteractive();
        TerminalMessageRouter::beginAlternateScreenSession(deferDefaultStderr);
        m_alternateScreenMessageSession = true;
        m_deferredDefaultStderrSession = deferDefaultStderr;
    }
    m_renderer->start(m_rootWindow, m_device);
    m_rendererStarted = true;
    updateKittyKeyboard(); // proven in an earlier session; the new screen has its own stack
    // Entering the alternate screen resets the background on some terminals
    // (Windows Terminal), so the OSC 11 sent before startup is lost on the
    // buffer the app actually draws on. Re-assert it now.
    reapplyBackgroundColor();
}

bool TerminalEngine::enqueueControlSequence(QByteArray bytes) {
    if (m_stopped || !m_terminalOutputEnabled ||
        bytes.size() > ControlSequenceQueueLimit - m_controlSequences.size())
        return false;
    m_controlSequences += bytes;
    markFullDamage();
    requestRender();
    return true;
}

QByteArray TerminalEngine::takeControlSequences() {
    QByteArray bytes;
    bytes.swap(m_controlSequences);
    return bytes;
}

void TerminalEngine::invalidateCommittedRect(const QRect& rect) {
    if (m_stopped || !m_terminalOutputEnabled || rect.isEmpty()) return;
    markFullDamage();
    m_invalidatedCommittedRects.append(rect);
}

QList<QRect> TerminalEngine::takeInvalidatedCommittedRects() {
    QList<QRect> rects;
    rects.swap(m_invalidatedCommittedRects);
    return rects;
}

bool TerminalEngine::enqueuePostControlSequence(QByteArray bytes) {
    if (m_stopped || !m_terminalOutputEnabled ||
        bytes.size() > ControlSequenceQueueLimit - m_postControlSequences.size())
        return false;
    m_postControlSequences += bytes;
    markFullDamage();
    requestRender();
    return true;
}

QByteArray TerminalEngine::takePostControlSequences() {
    QByteArray bytes;
    bytes.swap(m_postControlSequences);
    return bytes;
}

void TerminalEngine::flushControlSequences() {
    QByteArray bytes = takeControlSequences();
    bytes += takePostControlSequences();
    m_invalidatedCommittedRects.clear();
    if (m_terminalOutputEnabled && !bytes.isEmpty() &&
        !m_device.write(std::string(bytes.constData(), bytes.size())))
        emit renderFailed(QStringLiteral("Failed to write terminal resource cleanup"));
}

void TerminalEngine::invalidateOutputSession() {
    markFullDamage();
    m_controlSequences.clear();
    m_postControlSequences.clear();
    m_invalidatedCommittedRects.clear();
    m_queryTimer.stop();
    m_pixelQueryTimer.stop();
    m_queriesPending = false;
    m_queriesStarted = false;
    emit outputSessionInvalidated(++m_outputSessionGeneration);
}

void TerminalEngine::startQueries() {
    if (m_queriesStarted || !m_rendererStarted || !canQueryTerminal()) return;
    // Seed from what is already known so a second negotiation (renderer or
    // output-session change) that times out cannot downgrade capabilities the
    // terminal has proven. Replies still refine every field.
    m_pendingCapabilities = m_capabilities;
    // The graphics probe is an APC string; a terminal that does not parse APC
    // prints it. Send it only to terminals known to implement the protocol.
    std::string queries = "\033[?u";
    if (m_capabilities.mayProbeGraphics) queries += "\033_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\033\\";
    queries += "\033[16t\033[?2026$p\033[c";
    // A failed write is reported once, by the renderer that fails right after;
    // leaving m_queriesStarted clear makes the next frame try again.
    if (!m_device.write(queries)) return;
    m_queriesStarted = true;
    m_queriesPending = true;
    bool valid = false;
    const int timeout = qEnvironmentVariableIntValue("QMLTUI_QUERY_TIMEOUT_MS", &valid);
    m_queryTimer.start(valid && timeout > 0 ? timeout : 100);
}

void TerminalEngine::finishQueries() {
    if (!m_queriesPending) return;
    m_queriesPending = false;
    m_queryTimer.stop();
    TerminalCapabilities::applyEnvironmentOverrides(m_pendingCapabilities);
    applyCapabilities(m_pendingCapabilities); // also pushes the kitty keyboard mode
}

void TerminalEngine::handleReply(const InputDecoder::ControlSequence& sequence) {
    using Sequence = InputDecoder::ControlSequence;
    if (sequence.kind == Sequence::Osc) {
        if (sequence.payload.startsWith("52;")) {
            if (!m_clipboardReadPending) return;
            const auto fields = sequence.payload.sliced(3);
            const auto separator = fields.indexOf(';');
            if (separator < 0) {
                finishClipboardRead({}, QStringLiteral("InvalidResponse"));
                return;
            }
            // The query requests CLIPBOARD only, never PRIMARY or cut buffers.
            if (fields.first(separator) != QByteArrayView("c")) return;
            const auto decoded =
                QByteArray::fromBase64Encoding(fields.sliced(separator + 1).toByteArray(),
                                               QByteArray::AbortOnBase64DecodingErrors);
            if (!decoded || decoded.decoded.size() > InputDecoder::MaxClipboardTextBytes ||
                !decoded.decoded.isValidUtf8()) {
                finishClipboardRead({}, QStringLiteral("InvalidResponse"));
                return;
            }
            finishClipboardRead(QString::fromUtf8(decoded.decoded), {});
            return;
        }
        if (m_stopped) return;
        if (sequence.payload.startsWith("10;")) {
            const Color parsed = parseOsc10Color(sequence.payload);
            if (parsed.isValid() && !m_capabilitiesOverridden) {
                if (m_queriesPending) {
                    m_pendingCapabilities.defaultForegroundColor = parsed;
                } else {
                    TerminalCapabilities updated = m_capabilities;
                    updated.defaultForegroundColor = parsed;
                    applyCapabilities(updated);
                }
            }
            return;
        }
        if (sequence.payload.startsWith("11;")) {
            const Color parsed = parseOsc11Color(sequence.payload);
            if (parsed.isValid()) {
                if (!m_backgroundOsc11Active || !m_originalBackgroundColor.isValid() ||
                    parsed != m_appliedBackgroundColor)
                    m_originalBackgroundColor = parsed;
                if (!m_capabilitiesOverridden) {
                    if (m_queriesPending) {
                        m_pendingCapabilities.defaultBackgroundColor = m_originalBackgroundColor;
                    } else {
                        TerminalCapabilities updated = m_capabilities;
                        updated.defaultBackgroundColor = m_originalBackgroundColor;
                        applyCapabilities(updated);
                    }
                }
            }
            return;
        }
        if (sequence.payload.startsWith("4;")) {
            if (m_capabilitiesOverridden) return;
            const QByteArrayList fields = sequence.payload.sliced(2).toByteArray().split(';');
            TerminalCapabilities updated =
                m_queriesPending ? m_pendingCapabilities : m_capabilities;
            bool anyValid = false;
            for (qsizetype i = 0; i + 1 < fields.size(); i += 2) {
                bool ok = false;
                const int idx = fields[i].toInt(&ok, 10);
                if (!ok || idx < 0 || idx >= 16) continue;
                const Color parsed = parseOscColorSpec(fields[i + 1]);
                if (parsed.isValid()) {
                    updated.ansiPalette[static_cast<size_t>(idx)] = parsed;
                    anyValid = true;
                }
            }
            if (anyValid) {
                if (m_queriesPending) {
                    m_pendingCapabilities = updated;
                } else {
                    applyCapabilities(updated);
                }
            }
            return;
        }
        return;
    }
    const auto scalarParams = [&] {
        for (const auto& field : sequence.params)
            if (field.size() != 1 || field[0] < 0) return false;
        return true;
    };
    if (sequence.kind == Sequence::Csi && scalarParams()) {
        if (sequence.privateMarker == 0 && sequence.intermediates.isEmpty() &&
            sequence.finalByte == 'R' && sequence.params.size() == 2 && sequence.parameter(0) > 1 &&
            sequence.parameter(1) == 1) {
            if (auto* stream = dynamic_cast<InlineRenderer*>(m_renderer))
                stream->handleCursorPosition(sequence.parameter(0) - 1, m_device);
            return;
        }
        if (sequence.privateMarker == '?' && sequence.intermediates.isEmpty() &&
            sequence.finalByte == 'c' && !sequence.params.isEmpty()) {
            // Primary device attributes: attribute 4 advertises sixel graphics.
            // The reply also closes negotiation.
            if (m_queriesPending) {
                for (const auto& field : sequence.params)
                    if (field.size() == 1 && field[0] == 4)
                        m_pendingCapabilities.sixelGraphics = true;
            }
            finishQueries();
            return;
        }
        // CSI 6 ; height ; width t answers the cell-size query. A cell is a
        // few dozen pixels a side; a terminal that answers with its window
        // size (or anything past 256 px) is not describing a cell, and
        // believing it would make every pixel placement gigantic.
        if (sequence.privateMarker == 0 && sequence.intermediates.isEmpty() &&
            sequence.finalByte == 't' && sequence.params.size() == 3 &&
            sequence.parameter(0) == 6 && sequence.parameter(1) > 0 && sequence.parameter(2) > 0 &&
            sequence.parameter(1) <= 256 && sequence.parameter(2) <= 256) {
            const QSize pixels(sequence.parameter(2), sequence.parameter(1));
            if (m_queriesPending)
                m_pendingCapabilities.cellPixelSize = pixels;
            else if (m_pixelQueryTimer.isActive()) {
                m_pixelQueryTimer.stop();
                TerminalCapabilities updated = m_capabilities;
                updated.cellPixelSize = pixels;
                applyCapabilities(updated);
            }
            return;
        }
        // DEC mode 2031 palette-update notification: CSI ? 997 ; 1 n (dark)
        // or CSI ? 997 ; 2 n (light). Re-query the host terminal colors.
        if (sequence.privateMarker == '?' && sequence.intermediates.isEmpty() &&
            sequence.finalByte == 'n' && sequence.params.size() == 2 &&
            sequence.parameter(0) == 997 &&
            (sequence.parameter(1) == 1 || sequence.parameter(1) == 2)) {
            queryTerminalColors(m_ansiPaletteQueried);
            return;
        }
        if (!m_queriesPending) return;
        if (sequence.privateMarker == '?' && sequence.intermediates.isEmpty() &&
            sequence.finalByte == 'u' && sequence.params.size() == 1) {
            // Any valid reply proves support; the flags describe the current
            // mode, not a support mask. Overrides are applied in finishQueries().
            m_pendingCapabilities.kittyKeyboard = true;
        } else if (sequence.privateMarker == '?' && sequence.intermediates == QByteArrayView("$") &&
                   sequence.finalByte == 'y' && sequence.params.size() == 2 &&
                   sequence.parameter(0) == 2026 && sequence.parameter(1) <= 4) {
            m_pendingCapabilities.syncOutput =
                sequence.parameter(1) >= 1 &&
                sequence.parameter(1) <= 3; // permanent reset cannot be enabled
        }
    } else if (m_queriesPending && sequence.kind == Sequence::Apc &&
               sequence.payload == QByteArrayView("Gi=31;OK")) {
        m_pendingCapabilities.kittyGraphics = true;
    }
}

} // namespace qmltui
