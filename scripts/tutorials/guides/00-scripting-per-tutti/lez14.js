Script.include(Script.resolvePath("corso.js"));

var cubo = corso.cubo(0, 0, "viola");
var angolo = 0;

corso.ogni(0.05, function () {
    angolo = (angolo + 5) % 360;
    cubo.ruota(angolo);
});
