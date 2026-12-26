/** @param {Runner} app */
function main(app) {
    app.expectText("contentY 0 of 40");
    app.expectText("line 1");
    app.sleep(700);
    app.press("PageDown");
    app.expectNoText("contentY 0 of 40");
    app.sleep(700);
    app.press("PageDown");
    app.expectText("contentY 16 of 40");
    app.expectText("line 17");
    app.expectNoText("line 1 ");
    app.sleep(800);
    app.captureText("scroll_view.txt");
}
