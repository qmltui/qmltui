/** @param {Runner} app */
function main(app) {
    app.expectText("BigText — 3x3 Block Glyph Item");
    app.expectText("Banner");
    app.expectText("Clock");
    app.expectRegex("[█▀▄▌▐▛▜▙▟]+");
    app.advanceTime(1100);
    app.captureText("big_text.txt");
}
