/** @param {Runner} app */
function main(app) {
    app.expectText("Dots");
    app.expectText("Bounce");
    const before = app.frameText();
    app.sleep(400);
    if (app.frameText() === before)
        app.fail("expected BusyIndicator spinner frames to advance");
    app.sleep(1000);
    app.captureText("busy_indicator.txt");
}
