//  SCHEDA-CHIUDI: script della X rossa sopra la scheda di un quadro (la crea quadro.lua).
//  Un clic chiude la scheda: cancella la pagina, la barra e la X stessa.

(function () {
    function chiudi(entityID) {
        var scheda = Entities.getEntityProperties(entityID, ["parentID"]).parentID;
        Entities.getChildrenIDs(scheda).forEach(function (figlio) {
            if (figlio !== entityID) {
                Entities.deleteEntity(figlio);
            }
        });
        Entities.deleteEntity(scheda);
        Entities.deleteEntity(entityID);   // per ultima: questo script si ferma qui
    }

    this.clickDownOnEntity = function (entityID) { chiudi(entityID); };
    // In realtà virtuale il grilletto, vicino o lontano, fa la stessa cosa del clic.
    this.startNearTrigger = function (entityID) { chiudi(entityID); };
    this.startFarTrigger = function (entityID) { chiudi(entityID); };
});
