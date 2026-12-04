#include "Formatters.h"

#include <QChar>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>
#include <QTextBoundaryFinder>
#include <algorithm>

namespace qmltui::runner_cli {

namespace {

bool isWideCodePoint(char32_t cp) {
    if (cp < 0x1100) return false;
    return (cp <= 0x115F) || (cp == 0x2329 || cp == 0x232A) || (cp >= 0x231A && cp <= 0x231B) ||
           (cp >= 0x23E9 && cp <= 0x23EC) || (cp == 0x23F0 || cp == 0x23F3) ||
           (cp >= 0x25FD && cp <= 0x25FE) || (cp >= 0x2614 && cp <= 0x2615) ||
           (cp >= 0x2648 && cp <= 0x2653) || (cp == 0x267F || cp == 0x2693 || cp == 0x26A1) ||
           (cp >= 0x26AA && cp <= 0x26AB) || (cp >= 0x26BD && cp <= 0x26BE) ||
           (cp >= 0x26C4 && cp <= 0x26C5) || (cp == 0x26CE || cp == 0x26D4 || cp == 0x26EA) ||
           (cp >= 0x26F2 && cp <= 0x26F3) || (cp == 0x26F5 || cp == 0x26FA || cp == 0x26FD) ||
           (cp == 0x2705) || (cp >= 0x270A && cp <= 0x270B) ||
           (cp == 0x2728 || cp == 0x274C || cp == 0x274E) || (cp >= 0x2753 && cp <= 0x2755) ||
           (cp == 0x2757) || (cp >= 0x2795 && cp <= 0x2797) || (cp == 0x27B0 || cp == 0x27BF) ||
           (cp >= 0x2B1B && cp <= 0x2B1C) || (cp == 0x2B50 || cp == 0x2B55) ||
           (cp >= 0x2E80 && cp <= 0x303E) || (cp >= 0x3040 && cp <= 0xA4CF && cp != 0x303F) ||
           (cp >= 0xA960 && cp <= 0xA97F) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
           (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE10 && cp <= 0xFE19) ||
           (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF01 && cp <= 0xFF60) ||
           (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x16FE0 && cp <= 0x16FFF) ||
           (cp >= 0x17000 && cp <= 0x187F7) || (cp >= 0x18800 && cp <= 0x18CD5) ||
           (cp >= 0x18D00 && cp <= 0x18D08) || (cp >= 0x1AFF0 && cp <= 0x1B2FF) ||
           (cp >= 0x1CF00 && cp <= 0x1CFCF) || (cp == 0x1F004 || cp == 0x1F0CF || cp == 0x1F18E) ||
           (cp >= 0x1F191 && cp <= 0x1F19A) || (cp >= 0x1F200 && cp <= 0x1F2FF) ||
           (cp >= 0x1F300 && cp <= 0x1F64F) || (cp >= 0x1F680 && cp <= 0x1F6FF) ||
           (cp >= 0x1F7E0 && cp <= 0x1F7EB) || (cp >= 0x1F900 && cp <= 0x1FAFF) ||
           (cp >= 0x20000 && cp <= 0x3FFFD);
}

int graphemeDisplayWidth(QStringView cluster) {
    if (cluster.isEmpty()) return 0;
    if (cluster.size() == 1) {
        const char16_t u = cluster.at(0).unicode();
        if (u >= 0x20 && u < 0x7F) return 1;
    }
    int width = 0;
    bool emojiPresentation = false;
    bool regionalIndicator = false;
    bool keycap = false;
    for (qsizetype i = 0; i < cluster.size(); ++i) {
        char32_t cp = cluster.at(i).unicode();
        if (QChar::isHighSurrogate(static_cast<char16_t>(cp)) && i + 1 < cluster.size() &&
            QChar::isLowSurrogate(cluster.at(i + 1).unicode())) {
            cp = QChar::surrogateToUcs4(static_cast<char16_t>(cp), cluster.at(++i).unicode());
        }
        if (cp == 0xFE0F) {
            emojiPresentation = true;
            continue;
        }
        if (cp >= 0x1F1E6 && cp <= 0x1F1FF) {
            regionalIndicator = true;
            continue;
        }
        if (cp == 0x20E3) {
            keycap = true;
            continue;
        }
        if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) continue;
        if ((cp >= 0x1160 && cp <= 0x11FF) || (cp >= 0xD7B0 && cp <= 0xD7FF)) continue;
        const QChar::Category cat = QChar::category(cp);
        if (cat == QChar::Mark_NonSpacing || cat == QChar::Mark_Enclosing ||
            cat == QChar::Other_Format) {
            continue;
        }
        width = (std::max)(width, isWideCodePoint(cp) ? 2 : 1);
    }
    if (emojiPresentation || regionalIndicator || keycap) return 2;
    return width;
}

} // namespace

QByteArray truncateAnsiLine(const QByteArray& line, int maxCols) {
    if (maxCols <= 0 || line.isEmpty()) return {};
    QByteArray out;
    out.reserve(line.size());
    const qsizetype n = line.size();
    qsizetype i = 0;
    int usedCols = 0;
    bool inOsc8 = false;
    bool reachedLimit = false;

    while (i < n) {
        if (line.at(i) == '\x1b') {
            if (i + 1 >= n) break;
            const char next = line.at(i + 1);
            if (next == '[') {
                qsizetype j = i + 2;
                while (j < n && static_cast<unsigned char>(line.at(j)) >= 0x30 &&
                       static_cast<unsigned char>(line.at(j)) <= 0x3F) {
                    ++j;
                }
                while (j < n && static_cast<unsigned char>(line.at(j)) >= 0x20 &&
                       static_cast<unsigned char>(line.at(j)) <= 0x2F) {
                    ++j;
                }
                if (j < n && static_cast<unsigned char>(line.at(j)) >= 0x40 &&
                    static_cast<unsigned char>(line.at(j)) <= 0x7E) {
                    ++j;
                }
                out.append(line.constData() + i, j - i);
                i = j;
                continue;
            }
            if (next == ']') {
                const qsizetype payloadStart = i + 2;
                qsizetype j = payloadStart;
                qsizetype payloadEnd = n;
                while (j < n) {
                    if (line.at(j) == '\x07') {
                        payloadEnd = j;
                        ++j;
                        break;
                    }
                    if (line.at(j) == '\x1b' && j + 1 < n && line.at(j + 1) == '\\') {
                        payloadEnd = j;
                        j += 2;
                        break;
                    }
                    ++j;
                }
                if (payloadEnd - payloadStart >= 2 && line.at(payloadStart) == '8' &&
                    line.at(payloadStart + 1) == ';') {
                    const qsizetype secondSemi = line.indexOf(';', payloadStart + 2);
                    if (secondSemi >= 0 && secondSemi < payloadEnd)
                        inOsc8 = (payloadEnd - (secondSemi + 1)) > 0;
                }
                out.append(line.constData() + i, j - i);
                i = j;
                continue;
            }
            qsizetype j = i + 1;
            while (j < n && static_cast<unsigned char>(line.at(j)) >= 0x20 &&
                   static_cast<unsigned char>(line.at(j)) <= 0x2F) {
                ++j;
            }
            if (j < n) ++j;
            out.append(line.constData() + i, j - i);
            i = j;
            continue;
        }

        const qsizetype nextEsc = line.indexOf('\x1b', i);
        const qsizetype spanEnd = nextEsc < 0 ? n : nextEsc;
        bool allPrintableAscii = true;
        for (qsizetype k = i; k < spanEnd; ++k) {
            const unsigned char ch = static_cast<unsigned char>(line.at(k));
            if (ch < 0x20 || ch >= 0x7F) {
                allPrintableAscii = false;
                break;
            }
        }
        if (allPrintableAscii) {
            const qsizetype remaining = static_cast<qsizetype>(maxCols - usedCols);
            const qsizetype take = (std::min)(spanEnd - i, remaining);
            out.append(line.constData() + i, take);
            usedCols += static_cast<int>(take);
            i += take;
            if (usedCols >= maxCols) {
                reachedLimit = true;
                break;
            }
            continue;
        }

        const QString segment = QString::fromUtf8(line.constData() + i, spanEnd - i);
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, segment);
        qsizetype pos = 0;
        while (pos < segment.size()) {
            qsizetype nextBoundary = finder.toNextBoundary();
            if (nextBoundary <= pos || nextBoundary > segment.size()) nextBoundary = segment.size();
            const QStringView cluster(segment.constData() + pos, nextBoundary - pos);
            const int width = graphemeDisplayWidth(cluster);
            if (usedCols + width > maxCols) {
                reachedLimit = true;
                break;
            }
            out.append(cluster.toUtf8());
            usedCols += width;
            pos = nextBoundary;
            if (usedCols >= maxCols) {
                reachedLimit = true;
                break;
            }
        }
        if (reachedLimit) break;
        i = spanEnd;
    }

    if (inOsc8) out.append("\033]8;;\033\\");
    return out;
}

QByteArray renderLiveAnsiFrame(const QByteArray& ansiFrame, const QByteArray& scrollbackAnsi,
                               const QSize& maxViewport, const QString& footerNotice) {
    QByteArray out;
    out.reserve(ansiFrame.size() + scrollbackAnsi.size() + 256);
    if (maxViewport.isValid() && !footerNotice.isEmpty()) {
        const int hostCols = (std::max)(1, maxViewport.width());
        const int hostRows = (std::max)(1, maxViewport.height());
        QList<QByteArray> allLines;
        if (!scrollbackAnsi.isEmpty()) allLines.append(scrollbackAnsi.split('\n'));
        allLines.append(ansiFrame.split('\n'));
        const qsizetype visibleRows =
            (std::min)(allLines.size(), static_cast<qsizetype>((std::max)(0, hostRows - 1)));
        // Truncate each row to hostCols visible cells so columns past the right
        // edge never overwrite the final column; keep ?7l as a belt-and-suspenders
        // guard against terminal width disagreement.
        out.append("\033[?2026h\033[?7l\033[H");
        for (qsizetype i = 0; i < visibleRows; ++i) {
            out.append(truncateAnsiLine(allLines.at(i), hostCols));
            out.append("\033[0m\033[K");
            if (i + 1 < visibleRows) out.append("\r\n");
        }
        out.append("\033[0m\033[J\033[");
        out.append(QByteArray::number(hostRows));
        out.append(";1H\033[7m");
        out.append(footerNotice.left(hostCols).toUtf8());
        out.append("\033[K\033[0m\033[?7h\033[?2026l");
        return out;
    }

    // Synchronized update (?2026h) + cursor home (H) keeps frames tear-free.
    out.append("\033[?2026h\033[H");
    const auto appendClearedLines = [&](const QByteArray& block) {
        const QList<QByteArray> lines = block.split('\n');
        for (qsizetype i = 0; i < lines.size(); ++i) {
            out.append(lines.at(i));
            out.append("\033[0m\033[K");
            if (i + 1 < lines.size()) out.append("\r\n");
        }
    };
    if (!scrollbackAnsi.isEmpty()) {
        appendClearedLines(scrollbackAnsi);
        out.append("\r\n");
    }
    appendClearedLines(ansiFrame);
    out.append("\033[0m\033[J\033[?2026l");
    return out;
}

QString formatSessionStatus(const QJsonObject& status) {
    QStringList out;
    const QString id = status.value(QStringLiteral("session")).toString();
    const qint64 pid = status.value(QStringLiteral("pid")).toInteger();
    const qint64 daemonPid = status.value(QStringLiteral("daemonPid")).toInteger();
    const QString program = status.value(QStringLiteral("program")).toString();
    QString header = QStringLiteral("Session: %1 (pid=%2").arg(id).arg(pid);
    if (daemonPid > 0) header += QStringLiteral(", daemonPid=%1").arg(daemonPid);
    if (!program.isEmpty()) header += QStringLiteral(", program=%1").arg(program);
    header += QLatin1Char(')');
    out << header;

    const QJsonObject vp = status.value(QStringLiteral("viewport")).toObject();
    const int cols = vp.value(QStringLiteral("columns")).toInt();
    const int rows = vp.value(QStringLiteral("rows")).toInt();
    const bool live = status.value(QStringLiteral("live")).toBool(false);
    const int watchers = status.value(QStringLiteral("watchers")).toInt(0);
    const int steps = status.value(QStringLiteral("stepCount")).toInt(0);
    const int idleTimeoutMs = status.value(QStringLiteral("idleTimeoutMs")).toInt(0);
    out << QStringLiteral(
               "Mode: %1  Clock: %2  Viewport: %3x%4  Live: %5  Watchers: %6  Steps: %7  "
               "IdleTimeout: %8")
               .arg(status.value(QStringLiteral("mode")).toString(),
                    status.value(QStringLiteral("clock")).toString())
               .arg(cols)
               .arg(rows)
               .arg(live ? QStringLiteral("on") : QStringLiteral("off"))
               .arg(watchers)
               .arg(steps)
               .arg(idleTimeoutMs > 0 ? QStringLiteral("%1ms").arg(idleTimeoutMs)
                                      : QStringLiteral("disabled"));

    const QJsonObject rec = status.value(QStringLiteral("recording")).toObject();
    if (rec.value(QStringLiteral("active")).toBool()) {
        const bool paused = rec.value(QStringLiteral("paused")).toBool();
        QString recLine = QStringLiteral("Recording: %1 (%2)")
                              .arg(paused ? QStringLiteral("paused") : QStringLiteral("active"),
                                   rec.value(QStringLiteral("path")).toString());
        const int maxIdle = rec.value(QStringLiteral("maxIdleMs")).toInt(0);
        if (maxIdle > 0) recLine += QStringLiteral(" [maxIdleMs=%1]").arg(maxIdle);
        out << recLine;
    } else {
        out << QStringLiteral("Recording: off");
    }

    const QString artifacts = status.value(QStringLiteral("artifacts")).toString();
    if (!artifacts.isEmpty()) out << QStringLiteral("Artifacts: %1").arg(artifacts);

    const QString statsLine =
        formatFrameStatsLine(status.value(QStringLiteral("frameStats")).toObject());
    if (!statsLine.isEmpty()) out << statsLine;
    return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString formatSessionListLine(const QString& id, bool isMarked, qint64 pid,
                              const QJsonObject& viewport, const QString& clock,
                              const QString& mode, const QString& program) {
    const int cols = viewport.value(QStringLiteral("columns")).toInt();
    const int rows = viewport.value(QStringLiteral("rows")).toInt();
    return QStringLiteral("%1%2  pid=%3  %4x%5  %6  %7  %8\n")
        .arg(isMarked ? QStringLiteral("* ") : QStringLiteral("  "), id)
        .arg(pid)
        .arg(cols)
        .arg(rows)
        .arg(clock, mode, program);
}

QString formatRulerFrame(const QString& text, int cols, int rows, bool showRuler) {
    QString trimmed = text;
    if (trimmed.endsWith(QLatin1Char('\n'))) trimmed.chop(1);
    QStringList rawLines = trimmed.isEmpty() ? QStringList{} : trimmed.split(QLatin1Char('\n'));
    if (!showRuler) return rawLines.join(QLatin1Char('\n'));

    const int displayRows = (std::max)(rows, static_cast<int>(rawLines.size()));
    while (rawLines.size() < displayRows)
        rawLines.append(QString());

    const int rowWidth =
        (std::max)(2, static_cast<int>(QString::number((std::max)(0, displayRows - 1)).size()));
    const QString gutterPad(rowWidth + 2, QLatin1Char(' '));
    QString tens;
    QString ones;
    tens.reserve(cols);
    ones.reserve(cols);
    for (int x = 0; x < cols; ++x) {
        tens.append(x % 10 == 0 ? QChar('0' + ((x / 10) % 10)) : QChar(' '));
        ones.append(QChar('0' + (x % 10)));
    }

    QStringList out;
    out << (gutterPad + tens);
    out << (gutterPad + ones);
    out << (QString(rowWidth, QLatin1Char(' ')) + QStringLiteral(" ┌") +
            QString(cols, QChar(0x2500)));
    for (int y = 0; y < displayRows; ++y) {
        out << QStringLiteral("%1 │%2").arg(y, rowWidth, 10, QChar('0')).arg(rawLines.at(y));
    }
    return out.join(QLatin1Char('\n'));
}

QString extractStylesSection(const QString& styledText) {
    const QString marker = QStringLiteral("\n--- styles\n");
    const int idx = styledText.indexOf(marker);
    if (idx >= 0) return styledText.mid(idx + marker.size()).trimmed();
    const QString head = QStringLiteral("--- styles\n");
    if (styledText.startsWith(head)) return styledText.mid(head.size()).trimmed();
    return {};
}

QString formatFrameStatsLine(const QJsonObject& stats) {
    if (stats.isEmpty()) return {};
    return QStringLiteral(
               "FrameStats: frames=%1 paintAvg=%2us paintMax=%3us diffBytes=%4 bytesTotal=%5 "
               "dirtyDuringPaint=%6 skippedBackpressure=%7")
        .arg(stats.value(QStringLiteral("frames")).toInt())
        .arg(stats.value(QStringLiteral("paintMicrosAvg")).toInt())
        .arg(stats.value(QStringLiteral("paintMicrosMax")).toInt())
        .arg(stats.value(QStringLiteral("diffBytes")).toInt())
        .arg(stats.value(QStringLiteral("bytesTotal")).toInteger())
        .arg(stats.value(QStringLiteral("dirtyDuringPaintTotal")).toInt())
        .arg(stats.value(QStringLiteral("skippedForBackpressure")).toInt());
}

QString formatItemTree(const QJsonObject& node, int indent) {
    if (node.isEmpty()) return {};
    QStringList lines;
    QString line(indent * 2, QLatin1Char(' '));
    line += node.value(QStringLiteral("type")).toString(QStringLiteral("Item"));
    const QString objectName = node.value(QStringLiteral("objectName")).toString();
    if (!objectName.isEmpty()) line += QStringLiteral(" #%1").arg(objectName);
    line += QStringLiteral(" (%1,%2 %3x%4)")
                .arg(node.value(QStringLiteral("x")).toInt())
                .arg(node.value(QStringLiteral("y")).toInt())
                .arg(node.value(QStringLiteral("width")).toInt())
                .arg(node.value(QStringLiteral("height")).toInt());

    if (node.value(QStringLiteral("activeFocus")).toBool())
        line += QStringLiteral(" [ACTIVE FOCUS]");
    else if (node.value(QStringLiteral("focus")).toBool())
        line += QStringLiteral(" [focus]");
    if (!node.value(QStringLiteral("visible")).toBool(true)) line += QStringLiteral(" [hidden]");
    if (!node.value(QStringLiteral("enabled")).toBool(true)) line += QStringLiteral(" [disabled]");
    if (!node.value(QStringLiteral("inViewport")).toBool(true))
        line += QStringLiteral(" [offscreen]");
    if (node.value(QStringLiteral("clip")).toBool()) line += QStringLiteral(" [clip]");

    const auto escapeQuoted = [](QString s) {
        s.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        return s;
    };

    const QString focusPolicy = node.value(QStringLiteral("focusPolicy")).toString();
    if (!focusPolicy.isEmpty()) line += QStringLiteral(" focusPolicy=%1").arg(focusPolicy);
    const QString state = node.value(QStringLiteral("state")).toString();
    if (!state.isEmpty()) line += QStringLiteral(" state=\"%1\"").arg(escapeQuoted(state));
    const QString text = node.value(QStringLiteral("text")).toString();
    if (!text.isEmpty()) line += QStringLiteral(" text=\"%1\"").arg(escapeQuoted(text));
    const QString title = node.value(QStringLiteral("title")).toString();
    if (!title.isEmpty()) line += QStringLiteral(" title=\"%1\"").arg(escapeQuoted(title));
    const QString placeholder = node.value(QStringLiteral("placeholderText")).toString();
    if (!placeholder.isEmpty())
        line += QStringLiteral(" placeholder=\"%1\"").arg(escapeQuoted(placeholder));
    if (node.contains(QStringLiteral("checked")))
        line += QStringLiteral(" checked=%1")
                    .arg(node.value(QStringLiteral("checked")).toBool() ? QStringLiteral("true")
                                                                        : QStringLiteral("false"));
    if (node.contains(QStringLiteral("currentIndex")))
        line += QStringLiteral(" currentIndex=%1")
                    .arg(node.value(QStringLiteral("currentIndex")).toInt());
    if (node.contains(QStringLiteral("value"))) {
        const QJsonValue v = node.value(QStringLiteral("value"));
        if (v.isString())
            line += QStringLiteral(" value=\"%1\"").arg(escapeQuoted(v.toString()));
        else if (v.isBool())
            line += QStringLiteral(" value=%1")
                        .arg(v.toBool() ? QStringLiteral("true") : QStringLiteral("false"));
        else if (v.isDouble())
            line += QStringLiteral(" value=%1").arg(v.toDouble());
    }

    lines << line;
    const QJsonArray children = node.value(QStringLiteral("children")).toArray();
    for (const QJsonValue& child : children) {
        if (child.isObject()) lines << formatItemTree(child.toObject(), indent + 1);
    }
    return lines.join(QLatin1Char('\n'));
}

QString formatInteractiveResponse(const QJsonObject& response, bool showRuler, bool showStyled,
                                  bool showScrollback, bool showTree) {
    QStringList out;
    const QString sessionId = response.value(QStringLiteral("session")).toString();
    if (!sessionId.isEmpty() && response.value(QStringLiteral("started")).toBool()) {
        out << QStringLiteral("Session: %1 (pid=%2, clock=%3, mode=%4, artifacts=%5)")
                   .arg(sessionId)
                   .arg(response.value(QStringLiteral("pid")).toInteger())
                   .arg(response.value(QStringLiteral("clock")).toString(),
                        response.value(QStringLiteral("mode")).toString(),
                        response.value(QStringLiteral("artifacts")).toString());
    }
    if (!response.value(QStringLiteral("ok")).toBool(true)) {
        const QString err = response.value(QStringLiteral("error")).toString();
        if (!err.isEmpty()) out << QStringLiteral("Error: %1").arg(err);
    }
    if (response.value(QStringLiteral("exited")).toBool()) {
        out << QStringLiteral("Application exited (status=%1, exitCode=%2)")
                   .arg(response.value(QStringLiteral("exitStatus"))
                            .toString(QStringLiteral("normal")))
                   .arg(response.value(QStringLiteral("exitCode")).toInt());
    }
    if (response.contains(QStringLiteral("result")) &&
        !response.value(QStringLiteral("result")).isNull() &&
        !response.value(QStringLiteral("result")).isUndefined()) {
        const QJsonValue res = response.value(QStringLiteral("result"));
        if (res.isString()) {
            out << QStringLiteral("Result: %1").arg(res.toString());
        } else if (res.isBool()) {
            out << QStringLiteral("Result: %1")
                       .arg(res.toBool() ? QStringLiteral("true") : QStringLiteral("false"));
        } else if (res.isDouble()) {
            out << QStringLiteral("Result: %1").arg(res.toDouble());
        } else if (res.isObject()) {
            out << QStringLiteral("Result: %1")
                       .arg(QString::fromUtf8(
                           QJsonDocument(res.toObject()).toJson(QJsonDocument::Compact)));
        } else if (res.isArray()) {
            out << QStringLiteral("Result: %1")
                       .arg(QString::fromUtf8(
                           QJsonDocument(res.toArray()).toJson(QJsonDocument::Compact)));
        }
    }

    const QJsonObject stats = response.value(QStringLiteral("frameStats")).toObject();
    const QString statsLine = formatFrameStatsLine(stats);
    if (!statsLine.isEmpty()) {
        QString line = statsLine;
        if (response.contains(QStringLiteral("virtualTimeMs"))) {
            line += QStringLiteral(" virtualTime=%1ms")
                        .arg(response.value(QStringLiteral("virtualTimeMs")).toInteger());
        }
        out << line;
        const int dirty = stats.value(QStringLiteral("dirtyDuringPaint")).toInt();
        const int dirtyTotal = stats.value(QStringLiteral("dirtyDuringPaintTotal")).toInt();
        if (dirty > 0 || dirtyTotal > 0) {
            out << QStringLiteral("WARNING: dirtyDuringPaint detected (frame=%1, total=%2)")
                       .arg(dirty)
                       .arg(dirtyTotal);
        }
    }

    const QJsonArray logs = response.value(QStringLiteral("logs")).toArray();
    if (!logs.isEmpty()) {
        out << QStringLiteral("--- Logs ---");
        for (const QJsonValue& entry : logs)
            out << entry.toString();
    }

    if (response.contains(QStringLiteral("frameDiff"))) {
        const QJsonArray diff = response.value(QStringLiteral("frameDiff")).toArray();
        if (diff.isEmpty()) {
            out << QStringLiteral("\n=== Frame Diff (no visual changes) ===");
        } else {
            int maxRow = 0;
            for (const QJsonValue& entry : diff) {
                maxRow = (std::max)(maxRow, entry.toObject().value(QStringLiteral("row")).toInt());
            }
            const int rowWidth = (std::max)(2, static_cast<int>(QString::number(maxRow).size()));
            out << QStringLiteral("\n=== Frame Diff (%1 changed row(s)) ===").arg(diff.size());
            for (const QJsonValue& entry : diff) {
                const QJsonObject rowObj = entry.toObject();
                const int row = rowObj.value(QStringLiteral("row")).toInt();
                out << QStringLiteral("- %1 │%2")
                           .arg(row, rowWidth, 10, QChar('0'))
                           .arg(rowObj.value(QStringLiteral("before")).toString());
                out << QStringLiteral("+ %1 │%2")
                           .arg(row, rowWidth, 10, QChar('0'))
                           .arg(rowObj.value(QStringLiteral("after")).toString());
            }
        }
    }

    if (response.contains(QStringLiteral("frame"))) {
        const QJsonObject vp = response.value(QStringLiteral("viewport")).toObject();
        const int cols = vp.value(QStringLiteral("columns")).toInt(80);
        const int rows = vp.value(QStringLiteral("rows")).toInt(24);
        const int frameCount = response.value(QStringLiteral("frameCount")).toInt(-1);
        QString header = QStringLiteral("\n=== Viewport %1x%2").arg(cols).arg(rows);
        if (frameCount >= 0) {
            header += QStringLiteral(" (frame %1").arg(frameCount);
            if (response.contains(QStringLiteral("frameDelta"))) {
                const int delta = response.value(QStringLiteral("frameDelta")).toInt();
                header += QStringLiteral(", +%1").arg(delta);
            }
            header += QLatin1Char(')');
        }
        header += QStringLiteral(" ===");
        out << header;
        out << formatRulerFrame(response.value(QStringLiteral("frame")).toString(), cols, rows,
                                showRuler);
    }

    if (showStyled && response.contains(QStringLiteral("styled"))) {
        const QString styles =
            extractStylesSection(response.value(QStringLiteral("styled")).toString());
        out << QStringLiteral("--- Styles ---");
        out << (styles.isEmpty() ? QStringLiteral("(all default styles)") : styles);
    }

    if (showScrollback && response.contains(QStringLiteral("scrollback"))) {
        const QString sb = response.value(QStringLiteral("scrollback")).toString();
        const int rowCount = response.value(QStringLiteral("scrollbackRowCount")).toInt(0);
        out << QStringLiteral("\n=== Inline Scrollback (%1 rows) ===").arg(rowCount);
        out << (sb.trimmed().isEmpty() ? QStringLiteral("(empty scrollback)")
                                       : (sb.endsWith(QLatin1Char('\n')) ? sb.chopped(1) : sb));
        if (showStyled && response.contains(QStringLiteral("scrollbackStyled"))) {
            const QString styles =
                extractStylesSection(response.value(QStringLiteral("scrollbackStyled")).toString());
            out << QStringLiteral("--- Scrollback Styles ---");
            out << (styles.isEmpty() ? QStringLiteral("(all default styles)") : styles);
        }
    }

    if (showTree && response.contains(QStringLiteral("tree")) &&
        response.value(QStringLiteral("tree")).isObject()) {
        out << QStringLiteral("\n=== Item Tree ===");
        out << formatItemTree(response.value(QStringLiteral("tree")).toObject());
    }

    return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

} // namespace qmltui::runner_cli
