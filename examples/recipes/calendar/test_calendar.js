/** @param {Runner} app */
function main(app) {
    const year = new Date().getFullYear();

    app.waitForText("CALENDAR & DAY PLANNER", 2000);
    app.expectText("Jump & Navigate");
    app.expectText("Selected Date");
    app.expectText("Day Notes & Reminders");
    app.expectText("TODAY");
    app.expectText(String(year));

    app.captureText("initial_frame.txt");
    app.sleep(700);

    app.press("Right");
    app.waitForText("+1 DAY", 2000);
    app.sleep(600);

    app.press("Down");
    app.waitForText("+8 DAYS", 2000);
    app.sleep(600);

    app.press("t");
    app.waitForText("TODAY", 2000);
    app.sleep(700);

    app.press("]");
    app.waitForText(String(year + 1), 2000);
    app.sleep(600);

    app.press("[");
    app.waitForText(String(year), 2000);
    app.sleep(600);

    const holiday = "25/12/" + year;
    app.clickText("DD/MM/YYYY");
    app.typeText(holiday);
    app.press("Return");
    app.waitForText(holiday, 2000);
    app.expectText("Holiday release freeze");
    app.sleep(800);

    app.clickText("Add note...");
    app.typeText("Publish changelog");
    app.press("Return");
    app.waitForText("Publish changelog", 2000);
    app.sleep(900);

    app.captureText("after_note.txt");
}
