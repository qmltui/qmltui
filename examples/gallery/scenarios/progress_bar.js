/** @param {Runner} app */
function main(app) {
    app.expectText("segmented");
    app.expectText("thresholds");
    app.expectText("custom");
    const before = app.frameText();
    app.sleep(1200);
    if (app.frameText() === before)
        app.fail("expected animated ProgressBar value to advance");
    app.sleep(1200);
    app.captureText("progress_bar.txt");
}
