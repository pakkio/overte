//  SCHEDA-SPOSTA: script della barra dorata sopra la scheda di un quadro (la crea quadro.lua).
//  Tieni premuto il tasto sinistro sulla barra e trascina: la scheda segue il mouse alla stessa
//  distanza e si gira verso di te. Funziona solo sul tuo computer, come la scheda.

(function () {
    var barra = null;
    var trascina = null;   // { scheda, distanza, scarto } mentre si trascina

    // Il punto dello spazio sotto le coordinate (x, y) dello schermo, alla distanza data.
    function sottoIlMouse(x, y, distanza) {
        var raggio = Camera.computePickRay(x, y);
        return Vec3.sum(raggio.origin, Vec3.multiply(raggio.direction, distanza));
    }

    function mosso(evento) {
        if (!trascina) {
            return;
        }
        var dove = Vec3.sum(sottoIlMouse(evento.x, evento.y, trascina.distanza), trascina.scarto);
        // La scheda mostra il davanti lungo il suo asse z: lo giriamo verso la telecamera.
        var verso = Quat.cancelOutRollAndPitch(Quat.lookAtSimple(Camera.position, dove));
        Entities.editEntity(trascina.scheda, { position: dove, rotation: verso });
    }

    function rilasciato() {
        trascina = null;
    }

    this.preload = function (entityID) {
        barra = entityID;
        Controller.mouseMoveEvent.connect(mosso);
        Controller.mouseReleaseEvent.connect(rilasciato);
    };

    this.clickDownOnEntity = function (entityID, evento) {
        if (!evento.isLeftButton) {
            return;
        }
        var scheda = Entities.getEntityProperties(barra, ["parentID"]).parentID;
        var posizione = Entities.getEntityProperties(scheda, ["position"]).position;
        if (!posizione) {
            return;
        }
        var distanza = Vec3.distance(Camera.position, posizione);
        // Ricordiamo dove si è afferrata la scheda, così non salta sotto il mouse.
        var puntatore = Reticle.position;
        trascina = {
            scheda: scheda,
            distanza: distanza,
            scarto: Vec3.subtract(posizione, sottoIlMouse(puntatore.x, puntatore.y, distanza))
        };
    };

    this.unload = function () {
        Controller.mouseMoveEvent.disconnect(mosso);
        Controller.mouseReleaseEvent.disconnect(rilasciato);
    };
});
