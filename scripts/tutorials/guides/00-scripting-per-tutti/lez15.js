Script.include(Script.resolvePath("corso.js"));

var colori = ["rosso", "verde", "blu", "giallo", "viola"];
var cubo = corso.cubo(0, 0, "bianco");

corso.al_clic(cubo, function () {
    var quale = Math.floor(Math.random() * colori.length);
    cubo.colora(colori[quale]);
});
