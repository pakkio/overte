Script.include(Script.resolvePath("corso.js"));

var colore = "viola";
var piccolo = corso.cubo(-0.5, 0, colore);
var grande = corso.cubo(0.5, 0, colore);
grande.dimensione(0.6);
