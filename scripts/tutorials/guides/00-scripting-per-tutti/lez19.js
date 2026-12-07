Script.include(Script.resolvePath("corso.js"));

var campana = corso.cubo(0, 0, "giallo");
var colpi = 0;

corso.al_clic(campana, function () {
    colpi = colpi + 1;
    corso.di("Din don! Colpo numero " + colpi);
});
