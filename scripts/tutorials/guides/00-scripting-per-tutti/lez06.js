Script.include(Script.resolvePath("corso.js"));

for (var i = 0; i < 6; i++) {
    var colore = "bianco";
    if (i % 2 === 0) {
        colore = "nero";
    }
    corso.cubo(-1.25 + i * 0.5, 0, colore);
}
