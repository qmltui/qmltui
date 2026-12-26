/** @param {Runner} app */
function main(app) {
    app.expectText("apple");
    app.expectText("mango");
    app.expectText("Selected: 🍎 apple (1/12)");
    app.sleep(600);
    app.press("Down");
    app.expectText("Selected: 🍓 berry (4/12)");
    app.sleep(500);
    app.press("Right");
    app.expectText("Selected: 🥝 kiwi (5/12)");
    app.sleep(500);
    app.press("Down");
    app.expectText("Selected: 🥭 mango (8/12)");
    app.press("Down");
    app.expectText("Selected: 🍈 melon (11/12)");
    app.sleep(700);
    app.captureText("grid_view.txt");
}
