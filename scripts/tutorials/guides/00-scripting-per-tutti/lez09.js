Script.include(Script.resolvePath("corso.js"));

var cubo = corso.cubo(0, 0, "rosso");

corso.al_clic(cubo, function () {
    cubo.colora("verde");
});
