Script.include(Script.resolvePath("corso.js"));

var arcobaleno = ["rosso", "arancione", "giallo", "verde", "blu", "viola"];
for (var i = 0; i < arcobaleno.length; i++) {
    corso.cubo(-1.25 + i * 0.5, 0, arcobaleno[i]);
}
