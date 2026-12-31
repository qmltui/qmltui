#pragma once

#include <QmlTui/Core/Primitives/QmlTuiExport.h>

#include <QmlTui/Core/Items/Item.h>
#include <QmlTui/Core/Primitives/TerminalCapabilities.h>
#include <QmlTui/Core/Primitives/TextGridBuffer.h>
#include <QQmlEngine>
#include <QQmlParserStatus>
#include <cstdint>
#include <memory>
#include <optional>

namespace qmltui {

class TerminalEngine;
class Clipboard;
class Popup;
struct TerminalPrivate;

// Root visual item and session coordinator for a QmlTui application.
//
// Owns the TerminalEngine, tracks terminal dimensions, manages active keyboard
// focus, hover state, and Popup / InputScope overlays, and selects between
// full-viewport alternate-screen rendering (Mode::AltScreen) and inline
// scrollback stream rendering (Mode::Inline). Does not bind Q or Escape to
// quit automatically; applications define their own quit path.
class QMLTUI_CORE_EXPORT Terminal : public Item, public QQmlParserStatus {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Terminal)
    QML_ELEMENT
    Q_INTERFACES(QQmlParserStatus)

    Q_PROPERTY(
        qmltui::TerminalCapabilities capabilities READ capabilities NOTIFY capabilitiesChanged)
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY titleChanged)
    Q_PROPERTY(qmltui::Color color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(ClipboardMode clipboardMode READ clipboardMode WRITE setClipboardMode NOTIFY
                   clipboardModeChanged)
    // Enables SGR mouse tracking (?1000h/?1002h/?1006h); any-motion (?1003h) is
    // added automatically while at least one item requests hover events.
    Q_PROPERTY(bool mouseReporting READ mouseReporting WRITE setMouseReporting NOTIFY
                   mouseReportingChanged)
    Q_PROPERTY(qmltui::Item* hoveredItem READ hoveredItem NOTIFY hoveredItemChanged)
    Q_PROPERTY(int terminalWidth READ terminalWidth NOTIFY terminalSizeChanged FINAL)
    Q_PROPERTY(int terminalHeight READ terminalHeight NOTIFY terminalSizeChanged FINAL)
    // Number of currently visible modal Popups registered on this Terminal.
    Q_PROPERTY(int activeModalCount READ activeModalCount NOTIFY activeModalCountChanged FINAL)
    // Host terminal window focus state reported via DEC mode 1004 (?1004h).
    Q_PROPERTY(bool applicationActive READ applicationActive NOTIFY applicationActiveChanged)
    // Progress value in [0.0, 1.0] and state for OSC 9;4 terminal progress reporting.
    Q_PROPERTY(qreal progress READ progress WRITE setProgress NOTIFY progressChanged)
    Q_PROPERTY(ProgressState progressState READ progressState WRITE setProgressState NOTIFY
                   progressStateChanged)

public:
    enum class Mode : uint8_t { AltScreen, Inline };
    Q_ENUM(Mode)
    enum class ClipboardMode : uint8_t { Disabled, Osc52 };
    Q_ENUM(ClipboardMode)
    enum ProgressState : uint8_t {
        ProgressNone = 0,
        ProgressNormal = 1,
        ProgressError = 2,
        ProgressIndeterminate = 3,
        ProgressWarning = 4
    };
    Q_ENUM(ProgressState)

    using RunnerHook = void (*)(QQmlEngine*, Terminal*);
    static void registerRunnerHook(RunnerHook hook);

    explicit Terminal(QObject* parent = nullptr);
    ~Terminal() override;

    void classBegin() override {}
    void componentComplete() override;

    TerminalEngine* engine() const;
    TerminalEngine* engineIfInitialized() const;
    TerminalCapabilities capabilities() const;
    void setCapabilities(const TerminalCapabilities& capabilities);
    // Framework resource commands only: preserve cursor and rendition state.
    bool enqueueControlSequence(QByteArray bytes);
    QByteArray takeControlSequences();
    bool enqueuePostControlSequence(QByteArray bytes);
    QByteArray takePostControlSequences();
    void invalidateCommittedRect(const QRect& rect);
    quint64 outputSessionGeneration() const;
    quint64 frameSequence() const;
    std::optional<TextGridBuffer> currentFrame() const;
    void setTestViewportSize(const QSize& size);
    void requestRender();
    void setTerminalOutputEnabled(bool enabled);
    bool terminalOutputEnabled() const;
    void stop();

    Q_INVOKABLE void copyToClipboard(const QString& text);
    Q_INVOKABLE void bell();
    Q_INVOKABLE void queryColors();

    bool applicationActive() const;
    void setApplicationActive(bool active);

    qreal progress() const;
    void setProgress(qreal progress);

    ProgressState progressState() const;
    void setProgressState(ProgressState state);

    QString title() const;
    void setTitle(const QString& title);

    Color color() const;
    void setColor(Color color);
    Color effectiveBackgroundColor() const;

    int activeModalCount() const;
    void registerPopup(Popup* popup);
    void unregisterPopup(Popup* popup);
    void notifyPopupModalChanged(Popup* popup);
    const QList<Popup*>& activePopups() const;
    QList<Popup*> orderedPopups() const;
    Popup* topModalPopup() const;
    QList<class InputScope*> orderedInputScopes() const;
    class InputScope* topModalScope() const;

    Mode mode() const;
    void setMode(Mode mode);
    ClipboardMode clipboardMode() const;
    void setClipboardMode(ClipboardMode mode);

    bool mouseReporting() const;
    void setMouseReporting(bool enable);

    Item* focusedItem() const;
    void setFocusedItem(Item* item);
    Item* hoveredItem() const;
    void setHoveredItem(Item* item);

    void setMouseMotionRequested(QObject* requester, bool requested);
    bool isMouseMotionRequester(const QObject* requester) const;
    bool hasMouseMotionRequests() const;

    void findFocusableItems(Item* root, QList<Item*>& list);

    int width() const override;
    void setWidth(int width) override;

    int height() const override;
    void setHeight(int height) override;

    int implicitHeight() const override;

    int terminalWidth() const;
    int terminalHeight() const;

    void paint(TextGridBuffer& buffer, int absX, int absY,
               const ClipRect& clipRect = ClipRect()) const override;

signals:
    void capabilitiesChanged();
    void framePainted();
    void titleChanged();
    void colorChanged();
    void modeChanged();
    void clipboardModeChanged();
    void mouseReportingChanged();
    void clipboardCopyRequested(const QString& text);
    void focusedItemChanged();
    void hoveredItemChanged();
    void terminalSizeChanged();
    void activeModalCountChanged();
    void mouseMotionRequestedChanged(bool requested);
    void applicationActiveChanged();
    void progressChanged();
    void progressStateChanged();

private:
    void initializeEngine();
    void updateActiveModalCount();
    void paintOverlay(TextGridBuffer& buffer, int absX, int absY,
                      const ClipRect& clipRect) const override;

    std::unique_ptr<TerminalPrivate> m_d;
};

} // namespace qmltui
