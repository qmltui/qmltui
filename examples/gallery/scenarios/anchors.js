/** @param {Runner} app */
function main(app) {
    app.expectText("Header (top, left, right → parent)");
    app.expectText("Sidebar (16)");
    app.expectText("Width auto-resizes to 39 cols");
    app.sleep(600);
    app.press("Enter");
    app.expectText("Sidebar (24)");
    app.expectText("Width auto-resizes to 31 cols");
    app.sleep(700);
    app.press("Space");
    app.expectText("Sidebar (16)");
    app.expectText("Width auto-resizes to 39 cols");
    app.sleep(600);
    app.captureText("anchors.txt");
}
