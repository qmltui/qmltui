/** @param {Runner} app */
function main(app) {
    app.expectText("cpu %");
    app.expectText("net MB/s");
    app.expectRegex("[▁▂▃▄▅▆▇█]+");
    const before = app.frameText();
    app.sleep(600);
    if (app.frameText() === before)
        app.fail("expected Sparkline to update with new samples");
    app.sleep(800);
    app.captureText("sparkline.txt");
}
