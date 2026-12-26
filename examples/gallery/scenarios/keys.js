/** @param {Runner} app */
function main(app) {
    app.expectText("◆");
    app.expectText("key: (press any key)");
    app.sleep(500);
    app.press("Right");
    app.expectText("Qt.Key_Right");
    app.press("Down");
    app.expectText("Qt.Key_Down");
    app.press("Q", ["Shift"]);
    app.expectText("modifiers: Shift");
    app.sleep(700);
    app.captureText("keys.txt");
}
