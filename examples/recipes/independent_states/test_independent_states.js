/** @param {Runner} app */
function main(app) {
    // 1. Entry: offline status bar, Card 1 focused (let initial 100ms focus transition settle), Card 2 standby
    app.advanceTime(150);
    app.expectText("STATUS: Offline (Disconnected)");
    const card1 = app.item("card1");
    const card2 = app.item("card2");
    const statusBar = app.item("statusBar");
    card1.expectText("Mode: Active (Focused)");
    card2.expectText("Mode: Standby");
    app.expectStyle(statusBar.x, statusBar.y, { foreground: "#e06c75" });
    app.expectStyle(card1.x, card1.y, { foreground: "#61afef" });
    app.expectStyle(card2.x, card2.y, { foreground: "#555555" });

    // 2. Focus switching via Tab / Shift+Tab works independently of connection state
    app.press("Tab");
    app.advanceTime(150);
    card1.expectText("Mode: Standby");
    card2.expectText("Mode: Active (Focused)");
    app.expectStyle(card1.x, card1.y, { foreground: "#555555" });
    app.expectStyle(card2.x, card2.y, { foreground: "#61afef" });
    app.expectText("STATUS: Offline (Disconnected)");

    app.press("Tab", ["Shift"]);
    app.advanceTime(150);
    card1.expectText("Mode: Active (Focused)");
    card2.expectText("Mode: Standby");

    // 3. Connect trigger, animated midpoint, and completion
    app.press("c");
    app.advanceTime(100);
    app.expectText("STATUS: Connecting...");
    const midpointFg = String(app.cell(statusBar.x, statusBar.y).foreground).toLowerCase();
    if (midpointFg.startsWith("#e06c75") || midpointFg.startsWith("#e5c07b")) {
        app.fail("Expected interpolated border color at 100ms midpoint, got " + midpointFg);
    }

    app.advanceTime(350);
    app.expectText("STATUS: Connected (Cluster Healthy)");
    app.expectStyle(statusBar.x, statusBar.y, { foreground: "#98c379" });

    // 4. Mid-flight interruption: start disconnect, reconnect after 50ms, settle
    app.press("c");
    app.advanceTime(50);
    app.press("c");
    app.expectText("STATUS: Connecting...");
    app.advanceTime(450);
    app.expectText("STATUS: Connected (Cluster Healthy)");
    app.expectStyle(statusBar.x, statusBar.y, { foreground: "#98c379" });

    // 5. Resize preserves layout and state
    app.resize(100, 26);
    app.expectText("INDEPENDENT STATES & TRANSITIONS DEMO");
    app.expectText("STATUS: Connected (Cluster Healthy)");
    app.resize(80, 24);

    // 6. Reset restores base state and colors
    app.press("r");
    app.advanceTime(250);
    app.expectText("STATUS: Offline (Disconnected)");
    app.expectStyle(statusBar.x, statusBar.y, { foreground: "#e06c75" });

    // 7. Escape cancels an active connection before quitting when idle
    app.press("c");
    app.expectText("STATUS: Connecting...");
    app.press("Escape");
    app.expectText("STATUS: Offline (Disconnected)");
    app.press("Escape");
}
