#pragma once

#include <QString>
#include <QStringList>

namespace qmltui::runner_cli {

struct SessionInfo;

// Handles `qmltui-runner session <verb> [args...]`.
int runSessionCli(const QStringList& args);

#if QMLTUI_RUNNER_HAS_SESSION_DAEMON
// Shared session management verb executors used by both one-shot `session`
// commands and the interactive `session connect` / `session batch` loop.
// Return codes: 0 = ok, 1 = daemon reported ok=false, 2 = transport/IO error.
int executeSessionStatus(const SessionInfo& session, bool json,
                         const QString& errorPrefix = QStringLiteral("qmltui-runner session: "));
void executeSessionList(bool json, const QString& markedSessionId = {},
                        bool printEmptyMessage = true);
int executeSessionExport(const SessionInfo& session, const QString& outputPath, bool json,
                         const QString& errorPrefix = QStringLiteral("qmltui-runner session: "));
int executeSessionStop(const SessionInfo& session, const QString& exportPath, bool quiet, bool json,
                       const QString& errorPrefix = QStringLiteral("qmltui-runner session: "));
#endif

} // namespace qmltui::runner_cli
