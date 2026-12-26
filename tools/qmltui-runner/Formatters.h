#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QSize>
#include <QString>

namespace qmltui::runner_cli {

// Truncates a single ANSI-styled line to at most maxCols visible terminal cells,
// preserving CSI/OSC escape sequences prior to the cut point and closing any
// open OSC 8 hyperlink before returning.
QByteArray truncateAnsiLine(const QByteArray& line, int maxCols);

// Wraps ANSI frame rows (and optional Inline scrollback rows) with synchronized
// output bracketing, cursor homing, and per-line/end-of-screen clearing so live
// viewers paint cleanly even across viewport shrinks. When maxViewport is valid
// and footerNotice is non-empty, truncates each row to maxViewport.width() cells,
// disables auto-wrap while painting up to maxViewport.height() - 1 rows, and
// renders footerNotice on the bottom row.
QByteArray renderLiveAnsiFrame(const QByteArray& ansiFrame, const QByteArray& scrollbackAnsi = {},
                               const QSize& maxViewport = {}, const QString& footerNotice = {});

// Formats a concise human-readable summary for `qmltui-runner session status`.
QString formatSessionStatus(const QJsonObject& status);

// Formats one human-readable line for `qmltui-runner session list`.
QString formatSessionListLine(const QString& id, bool isMarked, qint64 pid,
                              const QJsonObject& viewport, const QString& clock,
                              const QString& mode, const QString& program);

// Renders a committed text grid with optional 0-based (x, y) column and row rulers.
QString formatRulerFrame(const QString& text, int cols, int rows, bool showRuler);

// Extracts the lines following "--- styles" from styledText() output.
QString extractStylesSection(const QString& styledText);

// Formats a single-line summary of Runner frameStats().
QString formatFrameStatsLine(const QJsonObject& stats);

// Returns a formatted dirtyDuringPaint warning when stats report paint-phase
// invalidations (checking dirtyDuringPaint and, when includeTotal is true,
// dirtyDuringPaintTotal); returns an empty string otherwise.
QString formatDirtyDuringPaintWarning(const QJsonObject& stats, bool includeTotal = true);

// Formats a recursive itemTree() object as an indented, agent-readable tree.
QString formatItemTree(const QJsonObject& node, int indent = 0);

// Formats an interactive step or inspection response for terminal/agent stdout.
QString formatInteractiveResponse(const QJsonObject& response, bool showRuler, bool showStyled,
                                  bool showScrollback, bool showTree);

} // namespace qmltui::runner_cli
