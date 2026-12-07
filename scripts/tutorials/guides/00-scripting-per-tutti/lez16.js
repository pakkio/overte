Script.include(Script.resolvePath("corso.js"));

var cubo = corso.cubo(0, 0, "rosso");
var scritta = corso.cartello("", 0, 0.6);

corso.ogni(0.3, function () {
    var metri = corso.distanza(cubo);
    scritta.scrivi("Distanza: " + metri.toFixed(1) + " m");
    cubo.colora(metri < 1.5 ? "verde" : "rosso");
});
