#include "LiveConsole.h"

#include <csignal>
#include <cstdio>

namespace qmltui::runner_cli {

namespace {

volatile std::sig_atomic_t g_liveStopRequested = 0;

void handleLiveStopSignal(int) {
    g_liveStopRequested = 1;
}

} // namespace

void installLiveStopSignalHandlers() {
    g_liveStopRequested = 0;
    std::signal(SIGINT, handleLiveStopSignal);
    std::signal(SIGTERM, handleLiveStopSignal);
}

bool isLiveStopRequested() {
    return g_liveStopRequested != 0;
}

bool writeLiveStdoutBytes(const QByteArray& bytes) {
    if (isLiveStopRequested()) return false;
    if (bytes.isEmpty()) return true;
    const size_t total = static_cast<size_t>(bytes.size());
    const size_t written = std::fwrite(bytes.constData(), 1, total, stdout);
    std::fflush(stdout);
    return written == total && !isLiveStopRequested();
}

void writeLiveStdoutBestEffort(const QByteArray& bytes, int) {
    if (bytes.isEmpty()) return;
    std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
    std::fflush(stdout);
}

} // namespace qmltui::runner_cli
