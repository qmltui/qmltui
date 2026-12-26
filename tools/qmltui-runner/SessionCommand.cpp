#include "SessionCommand.h"
#include "CliUtils.h"
#include "Formatters.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QTextStream>

namespace qmltui::runner_cli {

namespace {

bool isSignedIntLiteral(const QString& token) {
    static const QRegularExpression re(QStringLiteral("^-?\\d+$"));
    return re.match(token).hasMatch();
}

QJsonArray modifiersArray(const QString& spec) {
    QJsonArray arr;
    for (const QString& part : spec.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) arr.append(trimmed);
    }
    return arr;
}

} // namespace

bool parseIntValue(const QString& raw, const QString& label, int minVal, int maxVal, int* out,
                   QString* error) {
    bool ok = false;
    const int value = raw.toInt(&ok);
    if (!ok || value < minVal || value > maxVal) {
        *error = QStringLiteral("Invalid %1 '%2': expected integer in %3..%4.")
                     .arg(label, raw)
                     .arg(minVal)
                     .arg(maxVal);
        return false;
    }
    *out = value;
    return true;
}

bool splitCommandLine(const QString& line, QStringList* tokens, QString* error) {
    tokens->clear();
    QString current;
    bool inToken = false;
    QChar quote;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (!quote.isNull()) {
            if (quote == QLatin1Char('"') && ch == QLatin1Char('\\') && i + 1 < line.size()) {
                const QChar next = line.at(++i);
                if (next == QLatin1Char('n'))
                    current.append(QLatin1Char('\n'));
                else if (next == QLatin1Char('t'))
                    current.append(QLatin1Char('\t'));
                else
                    current.append(next);
            } else if (ch == quote) {
                quote = QChar();
            } else {
                current.append(ch);
            }
            continue;
        }
        if (ch == QLatin1Char('#') && !inToken) break;
        if (ch.isSpace()) {
            if (inToken) {
                tokens->append(current);
                current.clear();
                inToken = false;
            }
            continue;
        }
        if (ch == QLatin1Char('\'') || ch == QLatin1Char('"')) {
            quote = ch;
            inToken = true;
            continue;
        }
        if (ch == QLatin1Char('\\') && i + 1 < line.size()) {
            current.append(line.at(++i));
            inToken = true;
            continue;
        }
        current.append(ch);
        inToken = true;
    }
    if (!quote.isNull()) {
        if (error) *error = QStringLiteral("Unterminated %1 quote.").arg(quote);
        return false;
    }
    if (inToken) tokens->append(current);
    return true;
}

bool hasJsonFlag(const QStringList& rawArgs) {
    for (const QString& arg : rawArgs) {
        if (arg == QLatin1String("--")) break;
        if (arg == QLatin1String("--json")) return true;
    }
    return false;
}

bool validateAllowedFlags(const QString& verb, const QStringList& explicitFlags,
                          const QStringList& allowed, QString* error) {
    for (const QString& flag : explicitFlags) {
        if (!allowed.contains(flag)) {
            if (error) {
                *error = QStringLiteral("Option %1 is not valid for \"%2\".").arg(flag, verb);
            }
            return false;
        }
    }
    return true;
}

bool parseStepArgs(const QStringList& rawArgs, StepOptions* opts, QStringList* positional,
                   QString* error) {
    opts->explicitFlags.clear();
    opts->diffFlagExplicit = false;
    if (hasJsonFlag(rawArgs)) opts->json = true;

    const auto recordFlag = [&](const QString& canonical) {
        if (!opts->explicitFlags.contains(canonical)) opts->explicitFlags.append(canonical);
    };

    bool endOfOptions = false;
    for (int i = 0; i < rawArgs.size(); ++i) {
        const QString& arg = rawArgs.at(i);
        if (endOfOptions || arg == QLatin1String("-") || !arg.startsWith(QLatin1Char('-')) ||
            isSignedIntLiteral(arg)) {
            positional->append(arg);
            continue;
        }
        if (arg == QLatin1String("--")) {
            endOfOptions = true;
            continue;
        }

        QString flag = arg;
        QString inlineValue;
        bool hasInline = false;
        const qsizetype eq = flag.indexOf(QLatin1Char('='));
        if (eq > 0) {
            inlineValue = flag.mid(eq + 1);
            flag = flag.left(eq);
            hasInline = true;
        }

        const auto takeValue = [&](QString* out) -> bool {
            if (hasInline) {
                *out = inlineValue;
                return true;
            }
            if (i + 1 >= rawArgs.size()) {
                *error = QStringLiteral("Option %1 requires a value.").arg(flag);
                return false;
            }
            *out = rawArgs.at(++i);
            return true;
        };

        const auto rejectInline = [&]() -> bool {
            if (hasInline) {
                *error = QStringLiteral("Option %1 does not take a value.").arg(flag);
                return false;
            }
            return true;
        };

        if (flag == QLatin1String("--session") || flag == QLatin1String("-s")) {
            if (!takeValue(&opts->sessionId)) return false;
            recordFlag(QStringLiteral("--session"));
        } else if (flag == QLatin1String("--ruler")) {
            if (!rejectInline()) return false;
            opts->showRuler = true;
            opts->includeFrame = true;
            opts->frameFlagExplicit = true;
            recordFlag(QStringLiteral("--ruler"));
        } else if (flag == QLatin1String("--no-ruler") || flag == QLatin1String("--plain")) {
            if (!rejectInline()) return false;
            opts->showRuler = false;
            recordFlag(flag);
        } else if (flag == QLatin1String("--no-frame")) {
            if (!rejectInline()) return false;
            opts->includeFrame = false;
            opts->frameFlagExplicit = true;
            recordFlag(QStringLiteral("--no-frame"));
        } else if (flag == QLatin1String("--diff")) {
            if (!rejectInline()) return false;
            opts->showDiff = true;
            opts->diffFlagExplicit = true;
            recordFlag(QStringLiteral("--diff"));
        } else if (flag == QLatin1String("--styled")) {
            if (!rejectInline()) return false;
            opts->showStyled = true;
            recordFlag(QStringLiteral("--styled"));
        } else if (flag == QLatin1String("--scrollback")) {
            if (!rejectInline()) return false;
            opts->showScrollback = true;
            recordFlag(QStringLiteral("--scrollback"));
        } else if (flag == QLatin1String("--tree")) {
            if (!rejectInline()) return false;
            opts->showTree = true;
            recordFlag(QStringLiteral("--tree"));
        } else if (flag == QLatin1String("--include-hidden")) {
            if (!rejectInline()) return false;
            opts->includeHidden = true;
            recordFlag(QStringLiteral("--include-hidden"));
        } else if (flag == QLatin1String("--no-record")) {
            if (!rejectInline()) return false;
            opts->noRecord = true;
            recordFlag(QStringLiteral("--no-record"));
        } else if (flag == QLatin1String("--quiet") || flag == QLatin1String("-q")) {
            if (!rejectInline()) return false;
            opts->quiet = true;
            recordFlag(QStringLiteral("--quiet"));
        } else if (flag == QLatin1String("--fit")) {
            if (!rejectInline()) return false;
            opts->fit = true;
            recordFlag(QStringLiteral("--fit"));
        } else if (flag == QLatin1String("--json")) {
            if (!rejectInline()) return false;
            opts->json = true;
            recordFlag(QStringLiteral("--json"));
        } else if (flag == QLatin1String("--batch")) {
            if (!rejectInline()) return false;
            opts->batch = true;
            recordFlag(QStringLiteral("--batch"));
        } else if (flag == QLatin1String("--continue-on-error")) {
            if (!rejectInline()) return false;
            opts->continueOnError = true;
            recordFlag(QStringLiteral("--continue-on-error"));
        } else if (flag == QLatin1String("--all")) {
            if (!rejectInline()) return false;
            opts->allLogs = true;
            opts->stopAll = true;
            recordFlag(QStringLiteral("--all"));
        } else if (flag == QLatin1String("--button")) {
            if (!takeValue(&opts->button)) return false;
            recordFlag(QStringLiteral("--button"));
        } else if (flag == QLatin1String("--modifiers")) {
            if (!takeValue(&opts->modifiers)) return false;
            recordFlag(QStringLiteral("--modifiers"));
        } else if (flag == QLatin1String("--occurrence")) {
            QString raw;
            if (!takeValue(&raw) || !parseIntValue(raw, QStringLiteral("--occurrence"), 0, 100000,
                                                   &opts->occurrence, error))
                return false;
            recordFlag(QStringLiteral("--occurrence"));
        } else if (flag == QLatin1String("--from-row")) {
            QString raw;
            if (!takeValue(&raw) || !parseIntValue(raw, QStringLiteral("--from-row"), 0, 10000000,
                                                   &opts->fromRow, error))
                return false;
            recordFlag(QStringLiteral("--from-row"));
        } else if (flag == QLatin1String("--timeout")) {
            QString raw;
            if (!takeValue(&raw) || !parseIntValue(raw, QStringLiteral("--timeout"), 1, 300000,
                                                   &opts->timeoutMs, error))
                return false;
            recordFlag(QStringLiteral("--timeout"));
        } else if (flag == QLatin1String("--max-idle-ms")) {
            QString raw;
            if (!takeValue(&raw) || !parseIntValue(raw, QStringLiteral("--max-idle-ms"), 0, 300000,
                                                   &opts->maxIdleMs, error))
                return false;
            recordFlag(QStringLiteral("--max-idle-ms"));
        } else if (flag == QLatin1String("-o") || flag == QLatin1String("--output")) {
            if (!takeValue(&opts->outputPath)) return false;
            recordFlag(QStringLiteral("-o"));
        } else if (flag == QLatin1String("--export")) {
            if (!takeValue(&opts->exportPath)) return false;
            recordFlag(QStringLiteral("--export"));
        } else {
            *error = QStringLiteral("Unknown option: %1").arg(flag);
            return false;
        }
    }
    return true;
}

namespace {

struct LoweredStep {
    QString cmd;
    QJsonObject cmdArgs;
    bool defaultIncludeFrame = true;
    bool showTree = false;
    bool showStyled = false;
    bool showScrollback = false;
};

QStringList baseCommonFlags() {
    return {QStringLiteral("--session"), QStringLiteral("--json"), QStringLiteral("--quiet")};
}

QStringList frameOutputFlags(bool allowFromRow) {
    QStringList flags = baseCommonFlags();
    flags << QStringLiteral("--ruler") << QStringLiteral("--no-ruler") << QStringLiteral("--plain")
          << QStringLiteral("--no-frame") << QStringLiteral("--diff") << QStringLiteral("--styled")
          << QStringLiteral("--scrollback") << QStringLiteral("--tree")
          << QStringLiteral("--include-hidden");
    if (allowFromRow) flags << QStringLiteral("--from-row");
    return flags;
}

bool requirePositionalCount(const QString& verb, const QStringList& pos, int expected,
                            const QString& usage, QString* error) {
    if (pos.size() != expected) {
        *error = QStringLiteral("Usage: %1 %2").arg(verb, usage);
        return false;
    }
    return true;
}

bool validateWaitTimeout(const StepOptions& opts, QString* error) {
    if (opts.timeoutMs > 30000) {
        *error = QStringLiteral("Invalid --timeout '%1': expected integer in 1..30000.")
                     .arg(opts.timeoutMs);
        return false;
    }
    return true;
}

int lowerInputVerb(const QString& verb, const StepOptions& opts, const QStringList& pos,
                   LoweredStep* out, QString* error) {
    QStringList allowedFlags = frameOutputFlags(opts.showScrollback);
    if (verb == QLatin1String("press") || verb == QLatin1String("inject-key")) {
        allowedFlags << QStringLiteral("--modifiers") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<key> [--modifiers Shift,Ctrl]"),
                                    error)) {
            return -1;
        }
        out->cmd = (verb == QLatin1String("press")) ? QStringLiteral("press")
                                                    : QStringLiteral("injectKey");
        out->cmdArgs.insert(QStringLiteral("key"), pos.at(0));
        if (!opts.modifiers.isEmpty())
            out->cmdArgs.insert(QStringLiteral("modifiers"), modifiersArray(opts.modifiers));
        return 1;
    }
    if (verb == QLatin1String("type") || verb == QLatin1String("inject-text") ||
        verb == QLatin1String("paste") || verb == QLatin1String("inject-paste")) {
        allowedFlags << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<text>"), error)) {
            return -1;
        }
        if (verb == QLatin1String("type"))
            out->cmd = QStringLiteral("typeText");
        else if (verb == QLatin1String("inject-text"))
            out->cmd = QStringLiteral("injectText");
        else if (verb == QLatin1String("paste"))
            out->cmd = QStringLiteral("paste");
        else
            out->cmd = QStringLiteral("injectPaste");
        out->cmdArgs.insert(QStringLiteral("text"), pos.at(0));
        return 1;
    }
    if (verb == QLatin1String("click") || verb == QLatin1String("double-click") ||
        verb == QLatin1String("mouse-down") || verb == QLatin1String("mouse-up")) {
        allowedFlags << QStringLiteral("--button") << QStringLiteral("--modifiers")
                     << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(
                verb, pos, 2,
                QStringLiteral("<x> <y> [--button left|middle|right] [--modifiers ...]"), error)) {
            return -1;
        }
        int x = 0;
        int y = 0;
        if (!parseIntValue(pos.at(0), QStringLiteral("x"), 0, 10000, &x, error) ||
            !parseIntValue(pos.at(1), QStringLiteral("y"), 0, 10000, &y, error)) {
            return -1;
        }
        if (verb == QLatin1String("click"))
            out->cmd = QStringLiteral("click");
        else if (verb == QLatin1String("double-click"))
            out->cmd = QStringLiteral("doubleClick");
        else if (verb == QLatin1String("mouse-down"))
            out->cmd = QStringLiteral("mouseDown");
        else
            out->cmd = QStringLiteral("mouseUp");
        out->cmdArgs.insert(QStringLiteral("x"), x);
        out->cmdArgs.insert(QStringLiteral("y"), y);
        out->cmdArgs.insert(QStringLiteral("button"), opts.button);
        if (!opts.modifiers.isEmpty())
            out->cmdArgs.insert(QStringLiteral("modifiers"), modifiersArray(opts.modifiers));
        return 1;
    }
    if (verb == QLatin1String("hover")) {
        allowedFlags << QStringLiteral("--modifiers") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 2, QStringLiteral("<x> <y> [--modifiers ...]"),
                                    error)) {
            return -1;
        }
        int x = 0;
        int y = 0;
        if (!parseIntValue(pos.at(0), QStringLiteral("x"), 0, 10000, &x, error) ||
            !parseIntValue(pos.at(1), QStringLiteral("y"), 0, 10000, &y, error)) {
            return -1;
        }
        out->cmd = QStringLiteral("hover");
        out->cmdArgs.insert(QStringLiteral("x"), x);
        out->cmdArgs.insert(QStringLiteral("y"), y);
        if (!opts.modifiers.isEmpty())
            out->cmdArgs.insert(QStringLiteral("modifiers"), modifiersArray(opts.modifiers));
        return 1;
    }
    if (verb == QLatin1String("drag")) {
        allowedFlags << QStringLiteral("--button") << QStringLiteral("--modifiers")
                     << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(
                verb, pos, 4,
                QStringLiteral("<x1> <y1> <x2> <y2> [--button ...] [--modifiers ...]"), error)) {
            return -1;
        }
        int x1 = 0;
        int y1 = 0;
        int x2 = 0;
        int y2 = 0;
        if (!parseIntValue(pos.at(0), QStringLiteral("x1"), 0, 10000, &x1, error) ||
            !parseIntValue(pos.at(1), QStringLiteral("y1"), 0, 10000, &y1, error) ||
            !parseIntValue(pos.at(2), QStringLiteral("x2"), 0, 10000, &x2, error) ||
            !parseIntValue(pos.at(3), QStringLiteral("y2"), 0, 10000, &y2, error)) {
            return -1;
        }
        out->cmd = QStringLiteral("drag");
        out->cmdArgs.insert(QStringLiteral("startX"), x1);
        out->cmdArgs.insert(QStringLiteral("startY"), y1);
        out->cmdArgs.insert(QStringLiteral("endX"), x2);
        out->cmdArgs.insert(QStringLiteral("endY"), y2);
        out->cmdArgs.insert(QStringLiteral("button"), opts.button);
        if (!opts.modifiers.isEmpty())
            out->cmdArgs.insert(QStringLiteral("modifiers"), modifiersArray(opts.modifiers));
        return 1;
    }
    if (verb == QLatin1String("scroll")) {
        allowedFlags << QStringLiteral("--modifiers") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 4,
                                    QStringLiteral("<x> <y> <deltaX> <deltaY> [--modifiers ...]"),
                                    error)) {
            return -1;
        }
        int x = 0;
        int y = 0;
        int dx = 0;
        int dy = 0;
        if (!parseIntValue(pos.at(0), QStringLiteral("x"), 0, 10000, &x, error) ||
            !parseIntValue(pos.at(1), QStringLiteral("y"), 0, 10000, &y, error) ||
            !parseIntValue(pos.at(2), QStringLiteral("deltaX"), -1000, 1000, &dx, error) ||
            !parseIntValue(pos.at(3), QStringLiteral("deltaY"), -1000, 1000, &dy, error)) {
            return -1;
        }
        out->cmd = QStringLiteral("scroll");
        out->cmdArgs.insert(QStringLiteral("x"), x);
        out->cmdArgs.insert(QStringLiteral("y"), y);
        out->cmdArgs.insert(QStringLiteral("deltaX"), dx);
        out->cmdArgs.insert(QStringLiteral("deltaY"), dy);
        if (!opts.modifiers.isEmpty())
            out->cmdArgs.insert(QStringLiteral("modifiers"), modifiersArray(opts.modifiers));
        return 1;
    }
    if (verb == QLatin1String("click-text") || verb == QLatin1String("hover-text")) {
        allowedFlags << QStringLiteral("--occurrence") << QStringLiteral("--modifiers")
                     << QStringLiteral("--no-record");
        const bool isClick = (verb == QLatin1String("click-text"));
        if (isClick) allowedFlags << QStringLiteral("--button");
        const QString usage =
            isClick ? QStringLiteral("<text> [--occurrence N] [--button ...] [--modifiers ...]")
                    : QStringLiteral("<text> [--occurrence N] [--modifiers ...]");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, usage, error)) {
            return -1;
        }
        out->cmd = isClick ? QStringLiteral("clickText") : QStringLiteral("hoverText");
        out->cmdArgs.insert(QStringLiteral("text"), pos.at(0));
        out->cmdArgs.insert(QStringLiteral("occurrence"), opts.occurrence);
        if (isClick) out->cmdArgs.insert(QStringLiteral("button"), opts.button);
        if (!opts.modifiers.isEmpty())
            out->cmdArgs.insert(QStringLiteral("modifiers"), modifiersArray(opts.modifiers));
        return 1;
    }
    if (verb == QLatin1String("click-item")) {
        allowedFlags << QStringLiteral("--button") << QStringLiteral("--modifiers")
                     << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1,
                                    QStringLiteral("<objectName> [--button ...] [--modifiers ...]"),
                                    error)) {
            return -1;
        }
        out->cmd = QStringLiteral("clickItem");
        out->cmdArgs.insert(QStringLiteral("objectName"), pos.at(0));
        out->cmdArgs.insert(QStringLiteral("button"), opts.button);
        if (!opts.modifiers.isEmpty())
            out->cmdArgs.insert(QStringLiteral("modifiers"), modifiersArray(opts.modifiers));
        return 1;
    }
    return 0;
}

int lowerTimingOrWaitVerb(const QString& verb, const StepOptions& opts, const QStringList& pos,
                          LoweredStep* out, QString* error) {
    QStringList allowedFlags = frameOutputFlags(opts.showScrollback);
    if (verb == QLatin1String("resize")) {
        allowedFlags << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 2, QStringLiteral("<columns> <rows>"), error)) {
            return -1;
        }
        int cols = 0;
        int rows = 0;
        if (!parseIntValue(pos.at(0), QStringLiteral("columns"), 1, 1000, &cols, error) ||
            !parseIntValue(pos.at(1), QStringLiteral("rows"), 1, 1000, &rows, error)) {
            return -1;
        }
        out->cmd = QStringLiteral("resize");
        out->cmdArgs.insert(QStringLiteral("columns"), cols);
        out->cmdArgs.insert(QStringLiteral("rows"), rows);
        return 1;
    }
    if (verb == QLatin1String("advance") || verb == QLatin1String("sleep")) {
        allowedFlags << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<ms>"), error)) {
            return -1;
        }
        int ms = 0;
        if (!parseIntValue(pos.at(0), QStringLiteral("ms"), 1, 30000, &ms, error)) return -1;
        out->cmd = (verb == QLatin1String("advance")) ? QStringLiteral("advanceTime")
                                                      : QStringLiteral("sleep");
        out->cmdArgs.insert(QStringLiteral("durationMs"), ms);
        return 1;
    }
    if (verb == QLatin1String("wait-frame") || verb == QLatin1String("expect-repaint")) {
        allowedFlags << QStringLiteral("--timeout") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 0, QStringLiteral("[--timeout <ms>]"), error) ||
            !validateWaitTimeout(opts, error)) {
            return -1;
        }
        out->cmd = (verb == QLatin1String("wait-frame")) ? QStringLiteral("waitForFrame")
                                                         : QStringLiteral("expectRepaint");
        if (opts.timeoutMs > 0) out->cmdArgs.insert(QStringLiteral("timeoutMs"), opts.timeoutMs);
        return 1;
    }
    if (verb == QLatin1String("wait-text") || verb == QLatin1String("expect-text") ||
        verb == QLatin1String("expect-no-text") || verb == QLatin1String("wait-scrollback") ||
        verb == QLatin1String("expect-scrollback") ||
        verb == QLatin1String("expect-no-scrollback")) {
        allowedFlags << QStringLiteral("--timeout") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<text> [--timeout <ms>]"),
                                    error) ||
            !validateWaitTimeout(opts, error)) {
            return -1;
        }
        if (verb == QLatin1String("wait-text"))
            out->cmd = QStringLiteral("waitForText");
        else if (verb == QLatin1String("expect-text"))
            out->cmd = QStringLiteral("expectText");
        else if (verb == QLatin1String("expect-no-text"))
            out->cmd = QStringLiteral("expectNoText");
        else if (verb == QLatin1String("wait-scrollback"))
            out->cmd = QStringLiteral("waitForScrollbackText");
        else if (verb == QLatin1String("expect-scrollback"))
            out->cmd = QStringLiteral("expectScrollbackText");
        else
            out->cmd = QStringLiteral("expectNoScrollbackText");
        out->cmdArgs.insert(QStringLiteral("text"), pos.at(0));
        if (opts.timeoutMs > 0) out->cmdArgs.insert(QStringLiteral("timeoutMs"), opts.timeoutMs);
        return 1;
    }
    if (verb == QLatin1String("wait-regex") || verb == QLatin1String("expect-regex")) {
        allowedFlags << QStringLiteral("--timeout") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<pattern> [--timeout <ms>]"),
                                    error) ||
            !validateWaitTimeout(opts, error)) {
            return -1;
        }
        out->cmd = (verb == QLatin1String("wait-regex")) ? QStringLiteral("waitForRegex")
                                                         : QStringLiteral("expectRegex");
        out->cmdArgs.insert(QStringLiteral("pattern"), pos.at(0));
        if (opts.timeoutMs > 0) out->cmdArgs.insert(QStringLiteral("timeoutMs"), opts.timeoutMs);
        return 1;
    }
    if (verb == QLatin1String("wait-item")) {
        allowedFlags << QStringLiteral("--timeout") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<objectName> [--timeout <ms>]"),
                                    error) ||
            !validateWaitTimeout(opts, error)) {
            return -1;
        }
        out->cmd = QStringLiteral("waitForItem");
        out->cmdArgs.insert(QStringLiteral("objectName"), pos.at(0));
        if (opts.timeoutMs > 0) out->cmdArgs.insert(QStringLiteral("timeoutMs"), opts.timeoutMs);
        return 1;
    }
    return 0;
}

int lowerInspectionOrControlVerb(const QString& verb, StepOptions& opts, const QStringList& pos,
                                 LoweredStep* out, QString* error) {
    if (verb == QLatin1String("frame")) {
        QStringList allowedFlags = frameOutputFlags(/*allowFromRow=*/true);
        allowedFlags.removeAll(QStringLiteral("--no-frame"));
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(
                verb, pos, 0,
                QStringLiteral("[--ruler|--no-ruler|--plain] [--diff] [--styled] [--scrollback] "
                               "[--from-row N] [--tree]"),
                error)) {
            return -1;
        }
        out->cmd = QStringLiteral("frame");
        if (opts.diffFlagExplicit) {
            opts.showDiff = true;
        } else {
            // An explicit `frame` command without `--diff` always shows the full
            // frame even if the console default is `mode off` or `mode diff`.
            opts.includeFrame = true;
            opts.showDiff = false;
        }
        return 1;
    }
    if (verb == QLatin1String("scrollback")) {
        QStringList allowedFlags = baseCommonFlags();
        allowedFlags << QStringLiteral("--from-row") << QStringLiteral("--styled");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 0, QStringLiteral("[--from-row N] [--styled]"),
                                    error)) {
            return -1;
        }
        out->cmd = QStringLiteral("scrollback");
        out->cmdArgs.insert(QStringLiteral("fromRow"), opts.fromRow);
        out->defaultIncludeFrame = false;
        out->showScrollback = true;
        return 1;
    }
    if (verb == QLatin1String("tree")) {
        QStringList allowedFlags = baseCommonFlags();
        allowedFlags << QStringLiteral("--include-hidden");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 0, QStringLiteral("[--include-hidden]"), error)) {
            return -1;
        }
        out->cmd = QStringLiteral("itemTree");
        out->cmdArgs.insert(QStringLiteral("includeHidden"), opts.includeHidden);
        out->defaultIncludeFrame = false;
        out->showTree = true;
        return 1;
    }
    if (verb == QLatin1String("cell")) {
        if (!validateAllowedFlags(verb, opts.explicitFlags, baseCommonFlags(), error) ||
            !requirePositionalCount(verb, pos, 2, QStringLiteral("<x> <y>"), error)) {
            return -1;
        }
        int x = 0;
        int y = 0;
        if (!parseIntValue(pos.at(0), QStringLiteral("x"), 0, 10000, &x, error) ||
            !parseIntValue(pos.at(1), QStringLiteral("y"), 0, 10000, &y, error)) {
            return -1;
        }
        out->cmd = QStringLiteral("cell");
        out->cmdArgs.insert(QStringLiteral("x"), x);
        out->cmdArgs.insert(QStringLiteral("y"), y);
        out->defaultIncludeFrame = false;
        return 1;
    }
    if (verb == QLatin1String("find-text")) {
        if (!validateAllowedFlags(verb, opts.explicitFlags, baseCommonFlags(), error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<text>"), error)) {
            return -1;
        }
        out->cmd = QStringLiteral("findText");
        out->cmdArgs.insert(QStringLiteral("text"), pos.at(0));
        out->defaultIncludeFrame = false;
        return 1;
    }
    if (verb == QLatin1String("item-rect")) {
        if (!validateAllowedFlags(verb, opts.explicitFlags, baseCommonFlags(), error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<objectName>"), error)) {
            return -1;
        }
        out->cmd = QStringLiteral("itemRect");
        out->cmdArgs.insert(QStringLiteral("objectName"), pos.at(0));
        out->defaultIncludeFrame = false;
        return 1;
    }
    if (verb == QLatin1String("stats")) {
        if (!validateAllowedFlags(verb, opts.explicitFlags, baseCommonFlags(), error) ||
            !requirePositionalCount(verb, pos, 0, QString(), error)) {
            return -1;
        }
        out->cmd = QStringLiteral("frameStats");
        out->defaultIncludeFrame = false;
        return 1;
    }
    if (verb == QLatin1String("logs")) {
        QStringList allowedFlags = baseCommonFlags();
        allowedFlags << QStringLiteral("--all");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 0, QStringLiteral("[--all]"), error)) {
            return -1;
        }
        out->cmd = QStringLiteral("logs");
        out->cmdArgs.insert(QStringLiteral("all"), opts.allLogs);
        out->defaultIncludeFrame = false;
        return 1;
    }
    if (verb == QLatin1String("eval")) {
        QStringList allowedFlags = frameOutputFlags(opts.showScrollback);
        allowedFlags << QStringLiteral("--timeout") << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error)) return -1;
        if (pos.isEmpty()) {
            *error = QStringLiteral("Usage: eval <js-code> [--timeout <ms>] [--no-record]");
            return -1;
        }
        out->cmd = QStringLiteral("eval");
        out->cmdArgs.insert(QStringLiteral("code"), pos.join(QLatin1Char(' ')));
        return 1;
    }
    if (verb == QLatin1String("marker")) {
        QStringList allowedFlags = baseCommonFlags();
        allowedFlags << QStringLiteral("--no-record");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error) ||
            !requirePositionalCount(verb, pos, 1, QStringLiteral("<label>"), error)) {
            return -1;
        }
        out->cmd = QStringLiteral("marker");
        out->cmdArgs.insert(QStringLiteral("label"), pos.at(0));
        out->defaultIncludeFrame = false;
        return 1;
    }
    if (verb == QLatin1String("record")) {
        QStringList allowedFlags = baseCommonFlags();
        allowedFlags << QStringLiteral("--no-record") << QStringLiteral("--max-idle-ms");
        if (!validateAllowedFlags(verb, opts.explicitFlags, allowedFlags, error)) return -1;
        if (pos.size() == 2 && pos.at(0) == QLatin1String("start")) {
            out->cmd = QStringLiteral("startRecording");
            out->cmdArgs.insert(QStringLiteral("path"), pos.at(1));
            if (opts.maxIdleMs > 0)
                out->cmdArgs.insert(QStringLiteral("maxIdleMs"), opts.maxIdleMs);
            out->defaultIncludeFrame = false;
            return 1;
        }
        if (pos.size() == 1 &&
            (pos.at(0) == QLatin1String("pause") || pos.at(0) == QLatin1String("resume") ||
             pos.at(0) == QLatin1String("stop"))) {
            if (opts.explicitFlags.contains(QStringLiteral("--max-idle-ms"))) {
                *error = QStringLiteral("Option --max-idle-ms is only valid with `record start`.");
                return -1;
            }
            if (pos.at(0) == QLatin1String("pause"))
                out->cmd = QStringLiteral("pauseRecording");
            else if (pos.at(0) == QLatin1String("resume"))
                out->cmd = QStringLiteral("resumeRecording");
            else
                out->cmd = QStringLiteral("stopRecording");
            out->defaultIncludeFrame = false;
            return 1;
        }
        *error = QStringLiteral(
            "Usage: record start <rel.cast> [--max-idle-ms <ms>] | pause | resume | stop");
        return -1;
    }
    return 0;
}

} // namespace

bool buildSessionStepRequest(const QString& verb, const QStringList& rawArgs,
                             const StepOptions& defaults, ParsedSessionStep* out, QString* error) {
    StepOptions opts = defaults;
    opts.frameFlagExplicit = false;
    opts.diffFlagExplicit = false;
    opts.noRecord = false;
    opts.maxIdleMs = 0;
    opts.explicitFlags.clear();
    QStringList pos;
    const bool parsedOk = parseStepArgs(rawArgs, &opts, &pos, error);
    // Always propagate parsed options (notably `--json`) to `out` so callers
    // can format CLI parse/usage errors in the requested output format.
    const bool quietExplicit = opts.explicitFlags.contains(QStringLiteral("--quiet"));
    const bool jsonExplicit = opts.explicitFlags.contains(QStringLiteral("--json"));
    // In `session batch --quiet` / `session connect --quiet`, an explicit
    // per-command `--json` overrides inherited `--quiet`, while passing both on
    // the same command remains an error.
    if (jsonExplicit && !quietExplicit) opts.quiet = false;
    out->options = opts;
    if (!parsedOk) return false;
    if (opts.quiet && opts.json) {
        *error = QStringLiteral("--quiet cannot be combined with --json.");
        return false;
    }

    LoweredStep lowered;
    lowered.showTree = opts.showTree;
    lowered.showStyled = opts.showStyled;
    lowered.showScrollback = opts.showScrollback;

    int status = lowerInputVerb(verb, opts, pos, &lowered, error);
    if (status == 0) status = lowerTimingOrWaitVerb(verb, opts, pos, &lowered, error);
    if (status == 0) status = lowerInspectionOrControlVerb(verb, opts, pos, &lowered, error);
    if (status < 0) return false;
    if (status == 0) {
        *error =
            QStringLiteral("Unknown session command \"%1\". Run `qmltui-runner session --help`.")
                .arg(verb);
        return false;
    }

    if (opts.noRecord) lowered.cmdArgs.insert(QStringLiteral("record"), false);

    const bool isInspectionVerb =
        (verb == QLatin1String("frame") || verb == QLatin1String("scrollback") ||
         verb == QLatin1String("tree") || verb == QLatin1String("cell") ||
         verb == QLatin1String("find-text") || verb == QLatin1String("item-rect") ||
         verb == QLatin1String("stats") || verb == QLatin1String("logs"));
    const bool hasExplicitOutputFlag =
        opts.explicitFlags.contains(QStringLiteral("--ruler")) ||
        opts.explicitFlags.contains(QStringLiteral("--no-ruler")) ||
        opts.explicitFlags.contains(QStringLiteral("--plain")) ||
        opts.explicitFlags.contains(QStringLiteral("--diff")) ||
        opts.explicitFlags.contains(QStringLiteral("--styled")) ||
        opts.explicitFlags.contains(QStringLiteral("--scrollback")) ||
        opts.explicitFlags.contains(QStringLiteral("--tree"));
    const bool suppressOutput =
        opts.quiet && !hasExplicitOutputFlag && (!isInspectionVerb || quietExplicit);

    const bool wantFullFrame = !suppressOutput && lowered.defaultIncludeFrame &&
                               opts.includeFrame && (!opts.showDiff || opts.frameFlagExplicit);

    QJsonObject include;
    include.insert(QStringLiteral("frame"), wantFullFrame);
    if (!suppressOutput && opts.showDiff && lowered.defaultIncludeFrame)
        include.insert(QStringLiteral("diff"), true);
    if (lowered.showStyled) include.insert(QStringLiteral("styled"), true);
    if (lowered.showScrollback) {
        include.insert(QStringLiteral("scrollback"), true);
        if (opts.fromRow > 0) include.insert(QStringLiteral("fromRow"), opts.fromRow);
    }
    if (lowered.showTree) {
        include.insert(QStringLiteral("tree"), true);
        include.insert(QStringLiteral("includeHidden"), opts.includeHidden);
    }

    QJsonObject request{{QStringLiteral("cmd"), lowered.cmd},
                        {QStringLiteral("args"), lowered.cmdArgs},
                        {QStringLiteral("include"), include}};
    if (opts.timeoutMs > 0) request.insert(QStringLiteral("timeoutMs"), opts.timeoutMs);

    out->verb = verb;
    out->cmd = lowered.cmd;
    out->request = request;
    out->options = opts;
    out->showStyled = lowered.showStyled;
    out->showScrollback = lowered.showScrollback;
    out->showTree = lowered.showTree;
    out->suppressOutput = suppressOutput;
    return true;
}

void printStepReply(const ParsedSessionStep& step, const QJsonObject& reply) {
    if (step.options.json) {
        writeCompactJsonLine(reply);
        return;
    }
    if (step.suppressOutput) {
        if (!reply.value(QStringLiteral("ok")).toBool()) {
            const QString errMsg = reply.value(QStringLiteral("error")).toString();
            if (!errMsg.isEmpty()) QTextStream(stderr) << "Error: " << errMsg << '\n';
        } else {
            const QString dirtyWarning = formatDirtyDuringPaintWarning(
                reply.value(QStringLiteral("frameStats")).toObject(), /*includeTotal=*/false);
            if (!dirtyWarning.isEmpty()) QTextStream(stderr) << dirtyWarning << '\n';
        }
        return;
    }
    if (step.verb == QLatin1String("tree") && reply.value(QStringLiteral("ok")).toBool()) {
        QTextStream(stdout) << formatItemTree(reply.value(QStringLiteral("tree")).toObject())
                            << '\n';
        return;
    }
    if (step.verb == QLatin1String("logs") && reply.value(QStringLiteral("ok")).toBool()) {
        const QJsonArray logs = reply.value(QStringLiteral("logs")).toArray();
        QTextStream out(stdout);
        if (logs.isEmpty()) {
            out << "(no logs)\n";
        } else {
            for (const QJsonValue& entry : logs)
                out << entry.toString() << '\n';
        }
        return;
    }
    QTextStream(stdout) << formatInteractiveResponse(reply, step.options.showRuler, step.showStyled,
                                                     step.showScrollback, step.showTree);
}

} // namespace qmltui::runner_cli
