/** @param {Runner} app */
function main(app) {
    app.expectText("Custom C++ Item");
    app.expectText("0%");
    app.expectRegex("┌─+┐");
    app.expectRegex("└─+┘");
    app.advanceTime(2100);
    app.expectText("100%");
    app.advanceTime(2100);
    app.expectText("0%");
    app.captureText("custom-item.txt");
}
