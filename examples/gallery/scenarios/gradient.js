/** @param {Runner} app */
function main(app) {
    app.expectText("Gradient.Horizontal");
    app.expectText("Gradient.Vertical");
    app.expectText("Four-Stop Spectrum");
    const spec = app.findText("Four-Stop Spectrum")[0];
    const leftCell = app.cell(spec.x, spec.y);
    const rightCell = app.cell(spec.x + 17, spec.y);
    if (leftCell.background === rightCell.background)
        app.fail("expected horizontal gradient to vary background color across spectrum");
    app.sleep(800);
    app.captureText("gradient.txt");
}
