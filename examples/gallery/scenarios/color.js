/** @param {Runner} app */
function main(app) {
    app.expectText("default");
    app.expectText("cyan");
    app.expectText("green");
    app.expectText("yellow");
    app.expectText("c0");
    app.expectText("c7");
    app.expectText("#ef4444");
    app.expectText("#3b82f6");
    const red = app.findText("#ef4444")[0];
    app.expectStyle(red.x, red.y, { background: "#ef4444" });
    const blue = app.findText("#3b82f6")[0];
    app.expectStyle(blue.x, blue.y, { background: "#3b82f6" });
    app.sleep(800);
    app.captureText("color.txt");
}
