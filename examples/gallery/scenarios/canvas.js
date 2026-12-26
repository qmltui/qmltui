/** @param {Runner} app */
function main(app) {
    app.expectText("Braille dot matrix");
    app.expectRegex("[\u2800-\u28ff]+");
    const before = app.frameText();
    app.sleep(400);
    if (app.frameText() === before)
        app.fail("expected Canvas Braille wave to animate");
    app.sleep(1000);
    app.captureText("canvas.txt");
}
