/** @param {Runner} app */
function main(app) {
    app.expectText("Page 1 of 3");
    app.expectText("Page 1: System Overview");
    app.sleep(600);
    app.clickText("Next ▶");
    app.expectText("Page 2 of 3");
    app.expectText("Page 2: Network Configuration");
    app.expectNoText("Page 1: System Overview");
    app.sleep(600);
    app.clickText("Next ▶");
    app.expectText("Page 3 of 3");
    app.expectText("Page 3: Storage Volumes");
    app.sleep(600);
    app.clickText("◀ Prev");
    app.expectText("Page 2 of 3");
    app.expectText("Page 2: Network Configuration");
    app.sleep(700);
    app.captureText("stack_layout.txt");
}
