#pragma once

// Internal: interactive NDJSON stdio reader and session state for Runner.

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QPointer>
#include <QString>
#include <atomic>
#include <memory>
#include <thread>

namespace qmltui {

class Runner;

// Carries side outputs produced while dispatching one interactive command
// (return value, precomputed item tree, or precomputed scrollback text).
struct InteractiveCommandOutput {
    QJsonValue resultValue = QJsonValue::Undefined;
    QJsonObject computedTree;
    QString precomputedScrollback;
    int precomputedScrollbackFromRow = 0;
    bool hasPrecomputedScrollback = false;
};

// Reads newline-delimited commands from standard input on a background thread
// and forwards each complete line (and EOF) onto Runner on the Qt main thread.
class RunnerInteractiveReader final {
public:
    explicit RunnerInteractiveReader(Runner* runner);
    ~RunnerInteractiveReader();

    // Stops delivery of further lines. When detachIfBlocked is true (for
    // example during QCoreApplication::aboutToQuit while stdin may still be
    // open), detaches the blocking reader thread so process exit never stalls.
    void stop(bool detachIfBlocked);

private:
    std::shared_ptr<std::atomic<bool>> m_stopped;
    std::thread m_thread;
};

// State owned by Runner only while running an interactive NDJSON session.
struct RunnerInteractiveState {
    bool liveStream = false;
    bool inCommand = false;
    bool drainingQueue = false;
    bool eofPending = false;
    bool appQuitRequested = false;
    bool closing = false;
    QString commandError;
    QByteArray ipcPrefix;
    QString lastSentFrame;
    QList<QByteArray> pendingLines;
    std::unique_ptr<RunnerInteractiveReader> reader;
};

} // namespace qmltui
