/** @param {Runner} app */
function main(app) {
    app.expectText("READY");
    app.expectText("gradient text flows");
    app.expectText("WordWrap breaks long terminal lines");
    app.sleep(1000);
    app.captureText("text.txt");
}
