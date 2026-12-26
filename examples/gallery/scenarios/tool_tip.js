/** @param {Runner} app */
function main(app) {
    app.expectText("This tip is pinned with ToolTip.visible");
    app.sleep(600);
    app.expectText("Compile the current project");
    app.sleep(600);
    app.press("Tab");
    app.sleep(600);
    app.expectText("Push the build to staging");
    app.sleep(700);
    app.captureText("tool_tip.txt");
}
