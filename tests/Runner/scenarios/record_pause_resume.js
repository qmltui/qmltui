// pauseRecording() freezes cast timestamps and drops background timer output;
// resumeRecording() syncs any viewport resize and repaints at the paused seam.
/** @param {Runner} app */
function main(app) {
    app.expectText("TESTRUNNER FIXTURE");
    app.press("t"); // arm the fixture's 100 ms repeating timer
    app.advanceTime(250);
    app.marker("before-pause");
    app.pauseRecording();
    app.advanceTime(2000);
    app.resize(96, 26);
    app.press("k");
    app.marker("at-seam");
    app.resumeRecording();
    app.advanceTime(150);
    app.marker("after-resume");
    app.stopRecording();

    // Stop the repeating timer so the next advanceTime() is a true idle gap,
    // then verify startRecording() options object with maxIdleMs.
    app.press("t");
    app.startRecording("capped.cast", { maxIdleMs: 200 });
    app.marker("cap-start");
    app.advanceTime(1500);
    app.marker("cap-end");
}
