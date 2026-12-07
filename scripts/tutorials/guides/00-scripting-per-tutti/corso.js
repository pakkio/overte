//
//  corso.js
//
//  The beginner's library of the course "Scripting per tutti". corso.lua and corso.py offer the
//  same names. Objects are local (only you see them), appear in front of you and are removed
//  when the script stops.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

var corso = (function () {
    var COLORI = {
        rosso: { red: 230, green: 60, blue: 60 },
        verde: { red: 60, green: 190, blue: 90 },
        blu: { red: 50, green: 110, blue: 230 },
        giallo: { red: 250, green: 210, blue: 40 },
        viola: { red: 150, green: 80, blue: 200 },
        arancione: { red: 250, green: 140, blue: 30 },
        bianco: { red: 245, green: 245, blue: 245 },
        nero: { red: 20, green: 20, blue: 20 }
    };
    var direzione = MyAvatar.orientation;
    var palco = Vec3.sum(MyAvatar.position, Vec3.multiplyQbyV(direzione, { x: 0, y: 0.7, z: -2 }));
    var destra = Vec3.multiplyQbyV(direzione, { x: 1, y: 0, z: 0 });
    var oggetti = [];
    var timer = [];
    var ascolti = [];

    function posto(x, y) {
        var punto = Vec3.sum(palco, Vec3.multiply(destra, x));
        return { x: punto.x, y: punto.y + y, z: punto.z };
    }

    function nuovo(proprieta) {
        proprieta.rotation = direzione;
        proprieta.lifetime = 600;
        var id = Entities.addEntity(proprieta, "local");
        var oggetto = {
            id: id,
            colora: function (nome) { Entities.editEntity(id, { color: COLORI[nome] }); },
            sposta: function (x, y) { Entities.editEntity(id, { position: posto(x, y) }); },
            dimensione: function (m) { Entities.editEntity(id, { dimensions: { x: m, y: m, z: m } }); },
            ruota: function (gradi) {
                Entities.editEntity(id, { rotation: Quat.multiply(direzione, Quat.fromPitchYawRollDegrees(0, gradi, 0)) });
            },
            scrivi: function (testo) { Entities.editEntity(id, { text: String(testo) }); },
            cancella: function () { Entities.deleteEntity(id); }
        };
        oggetti.push(oggetto);
        return oggetto;
    }

    Script.scriptEnding.connect(function () {
        timer.forEach(function (t) { Script.clearTimeout(t); });
        ascolti.forEach(function (a) { Entities.clickDownOnEntity.disconnect(a); });
        oggetti.forEach(function (o) { o.cancella(); });
    });

    return {
        cubo: function (x, y, colore) {
            return nuovo({ type: "Box", position: posto(x, y), color: COLORI[colore],
                           dimensions: { x: 0.3, y: 0.3, z: 0.3 } });
        },
        cartello: function (testo, x, y) {
            return nuovo({ type: "Text", position: posto(x, y), text: String(testo), lineHeight: 0.11,
                           dimensions: { x: 2.2, y: 0.4, z: 0.01 }, alignment: "center" });
        },
        al_clic: function (oggetto, funzione) {
            var ascolto = function (id) {
                if (id === oggetto.id) {
                    funzione(oggetto);
                }
            };
            Entities.clickDownOnEntity.connect(ascolto);
            ascolti.push(ascolto);
        },
        dopo: function (secondi, funzione) { timer.push(Script.setTimeout(funzione, secondi * 1000)); },
        ogni: function (secondi, funzione) { timer.push(Script.setInterval(funzione, secondi * 1000)); },
        distanza: function (oggetto) {
            return Vec3.distance(MyAvatar.position, Entities.getEntityProperties(oggetto.id, ["position"]).position);
        },
        di: function (testo) {
            Messages.sendLocalMessage("chat", JSON.stringify({
                action: "send_chat_message", channel: "local", displayName: "Corso",
                message: String(testo), position: MyAvatar.position
            }));
        }
    };
})();
