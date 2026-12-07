Script.include(Script.resolvePath("corso.js"));

var cubo = corso.cubo(0, 0, "giallo");
var acceso = true;

corso.ogni(0.5, function () {
    acceso = !acceso;
    cubo.colora(acceso ? "giallo" : "nero");
});
