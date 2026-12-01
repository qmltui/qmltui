#include "LiveConsole.h"

#include <QDeadlineTimer>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace qmltui::runner_cli {

namespace {

volatile std::sig_atomic_t g_liveStopRequested = 0;

void handleLiveStopSignal(int) {
    g_liveStopRequested = 1;
}

} // namespace

void installLiveStopSignalHandlers() {
    g_liveStopRequested = 0;
    struct sigaction sa{};
    sa.sa_handler = handleLiveStopSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; // Omit SA_RESTART so blocking stdout writes return EINTR on SIGINT/SIGTERM.
    (void)::sigaction(SIGINT, &sa, nullptr);
    (void)::sigaction(SIGTERM, &sa, nullptr);
    (void)::signal(SIGPIPE, SIG_IGN);
}

bool isLiveStopRequested() {
    return g_liveStopRequested != 0;
}

bool writeLiveStdoutBytes(const QByteArray& bytes) {
    if (bytes.isEmpty()) return !isLiveStopRequested();
    const char* data = bytes.constData();
    size_t written = 0;
    const size_t total = static_cast<size_t>(bytes.size());
    while (written < total) {
        if (isLiveStopRequested()) return false;
        const ssize_t n = ::write(STDOUT_FILENO, data + written, total - written);
        if (n > 0) {
            written += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            if (isLiveStopRequested()) return false;
            continue;
        }
        return false;
    }
    return true;
}

void writeLiveStdoutBestEffort(const QByteArray& bytes, int timeoutMs) {
    if (bytes.isEmpty()) return;
    const char* data = bytes.constData();
    size_t written = 0;
    const size_t total = static_cast<size_t>(bytes.size());
    const int oldFlags = ::fcntl(STDOUT_FILENO, F_GETFL, 0);
    const bool toggledNonBlock = (oldFlags >= 0 && (oldFlags & O_NONBLOCK) == 0 &&
                                  ::fcntl(STDOUT_FILENO, F_SETFL, oldFlags | O_NONBLOCK) == 0);
    QDeadlineTimer deadline((std::max)(1, timeoutMs));
    while (written < total) {
        const ssize_t n = ::write(STDOUT_FILENO, data + written, total - written);
        if (n > 0) {
            written += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            const int remaining = static_cast<int>(deadline.remainingTime());
            if (remaining <= 0) break;
            pollfd pfd{};
            pfd.fd = STDOUT_FILENO;
            pfd.events = POLLOUT;
            const int rc = ::poll(&pfd, 1, remaining);
            if (rc <= 0 || (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
            continue;
        }
        break;
    }
    if (toggledNonBlock) (void)::fcntl(STDOUT_FILENO, F_SETFL, oldFlags);
}

} // namespace qmltui::runner_cli
