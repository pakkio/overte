Script.include(Script.resolvePath("corso.js"));

var clic = 0;
var cubo = corso.cubo(0, 0, "blu");
var scritta = corso.cartello("Cliccami!", 0, 0.6);

corso.al_clic(cubo, function () {
    clic = clic + 1;
    scritta.scrivi("Clic: " + clic);
});
