/** @param {Runner} app */
function main(app) {
    app.expectText("Opened 0 times");
    app.expectText("No export yet");
    app.sleep(600);
    app.press("Enter");
    app.expectText("Export options");
    app.expectText("Opened 1 time");
    app.sleep(700);
    app.clickText("Compress output");
    app.sleep(500);
    app.captureText("popup_open.txt");
    app.clickText("│ Export │");
    app.expectNoText("Export options");
    app.expectText("Exported (images, compressed)");
    app.sleep(600);
    app.press("Enter");
    app.expectText("Export options");
    app.clickText("Cancel");
    app.expectNoText("Export options");
    app.expectText("Opened 2 times");
    app.expectText("Export cancelled");
    app.sleep(700);
    app.captureText("popup.txt");
}
