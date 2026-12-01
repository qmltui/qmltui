#pragma once

#include <QByteArray>

namespace qmltui::runner_cli {

// Installs SIGINT/SIGTERM stop handlers for foreground live/watch terminals.
// On POSIX, uses sigaction without SA_RESTART so blocking stdout writes unwind
// immediately on Ctrl+C even when terminal output is stalled (e.g. XOFF).
void installLiveStopSignalHandlers();

// Returns true once SIGINT or SIGTERM has been received since installation.
bool isLiveStopRequested();

// Writes all bytes to stdout, aborting promptly and returning false if a stop
// signal interrupts the write or stdout closes/errors.
bool writeLiveStdoutBytes(const QByteArray& bytes);

// Writes short teardown sequences (such as leaving alternate screen) without
// blocking indefinitely if stdout is stalled.
void writeLiveStdoutBestEffort(const QByteArray& bytes, int timeoutMs = 100);

} // namespace qmltui::runner_cli
