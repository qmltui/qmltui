/** @param {Runner} app */
function main(app) {
    app.expectText("Easing.OutBounce");
    app.expectText("Easing.InOutQuad");
    app.expectText("Stop Animations");
    app.sleep(800);
    app.press("Space");
    app.expectText("Start Animations");
    app.sleep(500);
    app.press("Space");
    app.expectText("Stop Animations");
    app.sleep(700);
    app.captureText("animation.txt");
}
