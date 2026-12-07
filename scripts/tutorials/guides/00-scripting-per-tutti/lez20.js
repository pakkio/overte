Script.include(Script.resolvePath("corso.js"));

var punti = 0;
var secondi = 20;
var cubo = corso.cubo(0, 0, "rosso");
var scritta = corso.cartello("Acchiappami!", 0, 1.2);

corso.al_clic(cubo, function () {
    if (secondi > 0) {
        punti = punti + 1;
        cubo.sposta(Math.random() * 2 - 1, Math.random() * 0.8 - 0.2);
    }
});

corso.ogni(1, function () {
    if (secondi > 0) {
        secondi = secondi - 1;
        scritta.scrivi("Tempo " + secondi + "   Punti " + punti);
    } else {
        scritta.scrivi("Fine! Punti: " + punti);
    }
});
