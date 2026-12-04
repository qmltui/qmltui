/** @param {Runner} app */
function main(app) {
    app.expectText("QmlTui StatusBadge Component Demo");
    app.expectText("SUCCESS");
    app.expectText("ONLINE");
    app.expectText("CRITICAL");
    app.expectText("SYSTEM OK");
    app.expectText("ACTIVE");
    app.expectText("BUSY");
    app.captureText("status_badge.txt");
}
