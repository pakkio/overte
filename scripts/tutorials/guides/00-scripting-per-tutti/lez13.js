Script.include(Script.resolvePath("corso.js"));

var cubo = corso.cubo(0, 0, "arancione");
var x = 0;
var direzione = 1;

corso.ogni(0.05, function () {
    x = x + 0.03 * direzione;
    if (x > 1 || x < -1) {
        direzione = -direzione;
    }
    cubo.sposta(x, 0);
});
