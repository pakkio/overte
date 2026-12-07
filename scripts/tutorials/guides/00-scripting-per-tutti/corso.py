# corso.py: the beginner's library of the course "Scripting per tutti" (same names as corso.js).
# Distributed under the Apache License, Version 2.0.

import overte

COLORI = {
    "rosso": {"red": 230, "green": 60, "blue": 60},
    "verde": {"red": 60, "green": 190, "blue": 90},
    "blu": {"red": 50, "green": 110, "blue": 230},
    "giallo": {"red": 250, "green": 210, "blue": 40},
    "viola": {"red": 150, "green": 80, "blue": 200},
    "arancione": {"red": 250, "green": 140, "blue": 30},
    "bianco": {"red": 245, "green": 245, "blue": 245},
    "nero": {"red": 20, "green": 20, "blue": 20},
}

_direzione = overte.get("MyAvatar.orientation")
_avanti = overte.call("Vec3.multiplyQbyV", _direzione, {"x": 0, "y": 0.7, "z": -2})
_destra = overte.call("Vec3.multiplyQbyV", _direzione, {"x": 1, "y": 0, "z": 0})
_qui = overte.avatar_position()
_palco = (_qui.x + _avanti["x"], _qui.y + _avanti["y"], _qui.z + _avanti["z"])
_oggetti = []


def _posto(x, y):
    return {"x": _palco[0] + _destra["x"] * x, "y": _palco[1] + y, "z": _palco[2] + _destra["z"] * x}


class Oggetto(object):
    def __init__(self, proprieta):
        proprieta["rotation"] = _direzione
        proprieta["lifetime"] = 600
        self.id = overte.call("Entities.addEntity", proprieta, "local")
        _oggetti.append(self)

    def modifica(self, proprieta):
        overte.call("Entities.editEntity", self.id, proprieta)

    def colora(self, nome):
        self.modifica({"color": COLORI[nome]})

    def sposta(self, x, y):
        self.modifica({"position": _posto(x, y)})

    def dimensione(self, m):
        self.modifica({"dimensions": {"x": m, "y": m, "z": m}})

    def ruota(self, gradi):
        giro = overte.call("Quat.fromPitchYawRollDegrees", 0, gradi, 0)
        self.modifica({"rotation": overte.call("Quat.multiply", _direzione, giro)})

    def scrivi(self, testo):
        self.modifica({"text": str(testo)})

    def cancella(self):
        overte.call("Entities.deleteEntity", self.id)


def cubo(x, y, colore):
    return Oggetto({"type": "Box", "position": _posto(x, y), "color": COLORI[colore],
                    "dimensions": {"x": 0.3, "y": 0.3, "z": 0.3}})


def cartello(testo, x, y):
    return Oggetto({"type": "Text", "position": _posto(x, y), "text": str(testo), "lineHeight": 0.11,
                    "dimensions": {"x": 2.2, "y": 0.4, "z": 0.01}, "alignment": "center"})


def al_clic(oggetto, funzione):
    def ascolto(identificatore, evento):
        if identificatore == oggetto.id:
            funzione(oggetto)
    overte.connect("Entities.clickDownOnEntity", ascolto)


def dopo(secondi, funzione):
    overte.after(secondi, lambda timer: funzione())


def ogni(secondi, funzione):
    overte.every(secondi, lambda timer: funzione())


def distanza(oggetto):
    p = overte.call("Entities.getEntityProperties", oggetto.id, ["position"])["position"]
    return overte.avatar_position().distance(overte.Vec3(p["x"], p["y"], p["z"]))


def di(testo):
    # Skulpt has no json module, so JavaScript does the conversion.
    messaggio = overte.call("JSON.stringify", {"action": "send_chat_message", "channel": "local", "displayName": "Corso",
                            "message": str(testo), "position": overte.get("MyAvatar.position")})
    overte.call("Messages.sendLocalMessage", "chat", messaggio)


def _pulisci():
    for oggetto in _oggetti:
        oggetto.cancella()


overte.on("unload", _pulisci)
