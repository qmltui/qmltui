#include "CliUtils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTextStream>

namespace qmltui::runner_cli {

QJsonObject readJsonObjectFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString readTextFile(const QString& path) {
    // Runner writes text artifacts with QIODevice::Text (CRLF on Windows).
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(file.readAll());
}

bool writeTextFileAtomic(const QString& path, const QString& text, QString* error) {
    const QString abs = QFileInfo(path).absoluteFilePath();
    if (!QDir().mkpath(QFileInfo(abs).absolutePath())) {
        if (error) *error = QStringLiteral("Cannot create parent directory for %1").arg(abs);
        return false;
    }
    QSaveFile file(abs);
    const QByteArray bytes = text.toUtf8();
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text) || file.write(bytes) != bytes.size() ||
        !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

bool writeJsonFileAtomic(const QString& path, const QJsonObject& object, QString* error) {
    const QString abs = QFileInfo(path).absoluteFilePath();
    if (!QDir().mkpath(QFileInfo(abs).absolutePath())) {
        if (error) *error = QStringLiteral("Cannot create parent directory for %1").arg(abs);
        return false;
    }
    QSaveFile file(abs);
    const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

void writeCompactJsonLine(const QJsonObject& object) {
    QTextStream(stdout) << QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact))
                        << '\n';
}

int printCliError(const QString& message, bool json, const QString& prefix) {
    if (json) {
        writeCompactJsonLine(
            QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), message}});
    } else {
        QTextStream(stderr) << prefix << message << '\n';
    }
    return 2;
}

void terminateProcess(QProcess& process, bool closeWriteChannel) {
    if (process.state() == QProcess::NotRunning) return;
    if (closeWriteChannel) {
        process.closeWriteChannel();
        if (process.waitForFinished(500)) return;
    }
    process.terminate();
    if (!process.waitForFinished(1000)) {
        process.kill();
        process.waitForFinished(1000);
    }
}

void scrubRunnerEnvironment(QProcessEnvironment& env) {
    for (const QString& key : env.keys()) {
        if (key.startsWith(QLatin1String("QMLTUI_RUNNER_"))) env.remove(key);
    }
}

void applyCommonRunnerEnvironment(QProcessEnvironment& env, const CommonRunnerEnv& config) {
    scrubRunnerEnvironment(env);
    const auto set = [&](const QString& key, const QString& value) {
        env.insert(QStringLiteral("QMLTUI_RUNNER_") + key, value);
    };
    if (config.setColumns) set(QStringLiteral("COLUMNS"), QString::number(config.columns));
    if (config.setRows) set(QStringLiteral("ROWS"), QString::number(config.rows));
    set(QStringLiteral("CLOCK"), config.clock);
    set(QStringLiteral("OPERATION_TIMEOUT_MS"), QString::number(config.operationTimeoutMs));
    set(QStringLiteral("ARTIFACT_DIR"), config.artifactDir);
    set(QStringLiteral("HANDSHAKE_PATH"), config.handshakePath);
    set(QStringLiteral("HANDSHAKE_TOKEN"), config.handshakeToken);
    set(QStringLiteral("LIVE"), config.live ? QStringLiteral("1") : QStringLiteral("0"));
    if (!config.recordPath.isEmpty()) {
        set(QStringLiteral("RECORD"), QDir(config.artifactDir).filePath(config.recordPath));
        if (config.recordMaxIdleMs > 0) {
            set(QStringLiteral("RECORD_MAX_IDLE_MS"), QString::number(config.recordMaxIdleMs));
        }
    }
    env.insert(QStringLiteral("QT_FORCE_STDERR_LOGGING"), QStringLiteral("1"));
    if (config.enableDirtyPaintDebug && !env.contains(QStringLiteral("QMLTUI_DEBUG_PAINT_DIRTY")))
        env.insert(QStringLiteral("QMLTUI_DEBUG_PAINT_DIRTY"), QStringLiteral("1"));
}

bool validateHandshakeAck(const QJsonObject& ack, const QString& expectedToken,
                          qint64 expectedPid) {
    return ack.value(QStringLiteral("protocolVersion")).toInt(-1) == 1 &&
           ack.value(QStringLiteral("token")).toString() == expectedToken &&
           ack.value(QStringLiteral("pid")).toInteger(-1) == expectedPid;
}

bool validateRelativeRecordPath(const QString& rawPath, QString* normalizedPath, QString* error) {
    const QString normalized = QDir::fromNativeSeparators(rawPath);
    if (normalized.isEmpty() || QDir::isAbsolutePath(normalized) ||
        normalized.startsWith(QLatin1Char(':')) ||
        normalized.split(QLatin1Char('/')).contains(QStringLiteral(".."))) {
        if (error)
            *error = QStringLiteral("--record must be a relative path without parent traversal.");
        return false;
    }
    if (normalizedPath) *normalizedPath = normalized;
    return true;
}

bool prepareArtifactDirectory(bool hasExplicitDir, const QString& requestedDir, bool cleanExisting,
                              const QString& tempPrefix, QString* outDir, QString* error) {
    if (!hasExplicitDir) {
        QTemporaryDir dir(QDir::tempPath() + QLatin1Char('/') + tempPrefix +
                          QStringLiteral("-XXXXXX"));
        if (!dir.isValid()) {
            if (error) *error = QStringLiteral("Cannot create artifact directory.");
            return false;
        }
        dir.setAutoRemove(false);
        if (outDir) *outDir = dir.path();
        return true;
    }

    if (requestedDir.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("--artifacts must not be empty.");
        return false;
    }
    const QString artifacts = QFileInfo(requestedDir).absoluteFilePath();
    QDir directory(artifacts);
    if (QFileInfo::exists(artifacts)) {
        if (!QFileInfo(artifacts).isDir()) {
            if (error)
                *error = QStringLiteral("Artifact directory must be new or empty: ") + artifacts;
            return false;
        }
        const bool nonEmpty =
            !directory
                 .entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)
                 .isEmpty();
        if (nonEmpty) {
            if (!cleanExisting) {
                if (error)
                    *error =
                        QStringLiteral("Artifact directory must be new or empty: ") + artifacts;
                return false;
            }
            if (!QFileInfo::exists(directory.filePath(QStringLiteral("result.json")))) {
                if (error) {
                    *error = QStringLiteral(
                                 "Refusing to clean non-Runner directory (missing result.json): ") +
                             artifacts;
                }
                return false;
            }
            if (!directory.removeRecursively()) {
                if (error) *error = QStringLiteral("Cannot clean artifact directory: ") + artifacts;
                return false;
            }
        }
    }
    if (!QDir().mkpath(artifacts)) {
        if (error) *error = QStringLiteral("Cannot create artifact directory: ") + artifacts;
        return false;
    }
    if (outDir) *outDir = artifacts;
    return true;
}

} // namespace qmltui::runner_cli
