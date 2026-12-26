/** @param {Runner} app */
function main(app) {
    app.expectText("BigText — 3x3 Block Glyph Item");
    app.expectText("Banner");
    app.expectText("Clock");
    app.expectNoText("QMLTUI 2026");
    app.expectRegex("[█▀▄▌▐▛▜▙▟]{3,}");
    const bannerRect = app.region(1, 5, 54, 7);
    const clockRect = app.region(1, 13, 54, 7);
    if (!/[█▀▄▌▐▛▜▙▟]/.test(bannerRect.text()))
        app.fail("Banner panel did not render block glyphs");
    if (!/[█▀▄▌▐▛▜▙▟]/.test(clockRect.text()))
        app.fail("Clock panel did not render block glyphs");
    app.advanceTime(1100);
    if (!/[█▀▄▌▐▛▜▙▟]/.test(clockRect.text()))
        app.fail("Clock panel lost block glyphs after timer tick");
    app.captureText("big_text.txt");
}
