/** @param {Runner} app */
function main(app) {
    app.expectText("Default caption");
    app.expectText("Centered caption");
    app.expectText("Right caption");
    app.expectText("live");
    app.expectText("v1.0");
    app.expectText("UTF-8");
    app.sleep(1000);
    app.captureText("panel.txt");
}
