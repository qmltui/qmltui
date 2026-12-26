/** @param {Runner} app */
function main(app) {
    app.expectText("Hello, stranger!");
    app.sleep(600);
    app.typeText("Ada");
    app.expectText("Hello, Ada!");
    app.press("Enter");
    app.expectText("Submitted name: Ada");
    app.sleep(600);
    app.press("Tab");
    app.typeText("s3cr3t");
    app.expectText("Password has 6 characters.");
    app.press("Tab");
    app.typeText("2026");
    app.press("Enter");
    app.expectText("Digits: 2026");
    app.expectText("Submitted digits: 2026");
    app.sleep(800);
    app.captureText("text_input.txt");
}
