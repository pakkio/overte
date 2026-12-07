Script.include(Script.resolvePath("corso.js"));

function torre(x, colore) {
    for (var piano = 0; piano < 3; piano++) {
        corso.cubo(x, piano * 0.3, colore);
    }
}

torre(-0.8, "rosso");
torre(0, "giallo");
torre(0.8, "verde");
