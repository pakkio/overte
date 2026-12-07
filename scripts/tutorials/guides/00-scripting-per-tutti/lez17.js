Script.include(Script.resolvePath("corso.js"));

var frutti = { rosso: "fragola", giallo: "banana", verde: "mela" };
var scritta = corso.cartello("Clicca un cubo", 0, 0.6);
var x = -0.7;

Object.keys(frutti).forEach(function (colore) {
    var cubo = corso.cubo(x, 0, colore);
    corso.al_clic(cubo, function () {
        scritta.scrivi("Questa è una " + frutti[colore]);
    });
    x = x + 0.7;
});
