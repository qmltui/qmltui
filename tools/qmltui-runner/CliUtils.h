#pragma once

#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>

namespace qmltui::runner_cli {

// Reads a JSON object from disk; returns an empty object if the file cannot be
// opened or does not contain a JSON object.
QJsonObject readJsonObjectFile(const QString& path);

// Reads a UTF-8 text file; returns an empty string if the file cannot be opened.
QString readTextFile(const QString& path);

// Atomically writes UTF-8 text to disk, creating parent directories if needed.
bool writeTextFileAtomic(const QString& path, const QString& text, QString* error = nullptr);

// Atomically writes a compact JSON object to disk, creating parent directories
// if needed.
bool writeJsonFileAtomic(const QString& path, const QJsonObject& object, QString* error = nullptr);

// Writes a compact JSON object followed by a newline to stdout.
void writeCompactJsonLine(const QJsonObject& object);

// Emits a CLI error either as compact JSON {"ok":false,"error":...} on stdout
// or as "<prefix><message>" on stderr, returning exit code 2.
int printCliError(const QString& message, bool json = false,
                  const QString& prefix = QStringLiteral("qmltui-runner session: "));

// Gracefully stops a running child QProcess, escalating to terminate() and
// kill() if it does not exit promptly.
void terminateProcess(QProcess& process, bool closeWriteChannel = true);

// Shared QMLTUI_RUNNER_* environment fields populated for both single-shot and
// interactive child launches.
struct CommonRunnerEnv {
    int columns = 80;
    int rows = 24;
    bool setColumns = true;
    bool setRows = true;
    QString clock = QStringLiteral("real");
    int operationTimeoutMs = 2000;
    QString artifactDir;
    QString handshakePath;
    QString handshakeToken;
    bool live = false;
    QString recordPath;
    int recordMaxIdleMs = 0;
    bool enableDirtyPaintDebug = true;
};

// Removes any inherited QMLTUI_RUNNER_* variables from env.
void scrubRunnerEnvironment(QProcessEnvironment& env);

// Scrubs inherited QMLTUI_RUNNER_* variables from env and inserts the common
// Runner launch configuration, handshake fields, and logging settings.
void applyCommonRunnerEnvironment(QProcessEnvironment& env, const CommonRunnerEnv& config);

// Verifies that an activation handshake JSON object matches protocolVersion 1,
// the expected random token, and the launched child PID.
bool validateHandshakeAck(const QJsonObject& ack, const QString& expectedToken, qint64 expectedPid);

// Validates that rawPath is a non-empty relative path without parent traversal
// or Qt resource prefix, writing the /-normalized path to normalizedPath.
bool validateRelativeRecordPath(const QString& rawPath, QString* normalizedPath, QString* error);

// Resolves and prepares an artifact directory (creating a retained temp dir
// with tempPrefix when hasExplicitDir is false, or validating/optionally
// cleaning an explicit directory containing result.json).
bool prepareArtifactDirectory(bool hasExplicitDir, const QString& requestedDir, bool cleanExisting,
                              const QString& tempPrefix, QString* outDir, QString* error);

} // namespace qmltui::runner_cli
