-- QUADRO: script di un quadro della mostra in Overte (porta di galleria.lua).
-- Si mette nella proprietà "script" dell'immagine. Un clic sul quadro apre la scheda
-- di lettura davanti a lui; un secondo clic, la X rossa o allontanarsi la chiudono.
-- La barra dorata sopra la scheda serve a spostarla: tieni premuto e trascina.
--
-- La scheda è una pagina web (una entità "Web") creata solo sul computer di chi ha
-- cliccato: gli altri visitatori non la vedono, come la finestra di lettura di Hyperfy.
--
-- Dati nel campo "userData" del quadro (testo JSON, scritto da overte-mostra.py):
--   { "scheda": "https://.../scheda1.html" }
--
-- Overte chiama i metodi di questa tabella al momento giusto: preload quando
-- l'entità compare, clickDownOnEntity quando la si clicca, unload quando sparisce.

local SPESSORE = 0.01         -- metri
local LARGHEZZA = 1.9         -- misure della scheda, in metri
local ALTEZZA = 1.3
local DISTANZA_DAL_QUADRO = 1.2
local DISTANZA_MASSIMA = 5    -- oltre questa distanza dalla scheda, si chiude da sola
local PIXEL_PER_POLLICE = 15  -- risoluzione della pagina: più alto = più nitido e più pesante
local BARRA = 0.1             -- altezza della barra per spostare e lato della X, in metri
local ORO = { red = 212, green = 175, blue = 55 }
local ROSSO = { red = 180, green = 40, blue = 40 }

local Quadro = {}

-- Chiude la scheda, se c'è, con la sua barra e la sua X.
local function chiudi(self)
    for _, nome in ipairs({ "chiudi_x", "barra", "scheda" }) do
        if self[nome] then
            Entities.deleteEntity(self[nome])
            self[nome] = nil
        end
    end
    if self.controllo then
        Script.clearInterval(self.controllo)
        self.controllo = nil
    end
end

-- Vero se la scheda è aperta: la X la cancella senza passare da questo script.
local function aperta(self)
    return self.scheda ~= nil and Entities.getEntityProperties(self.scheda, { "type" }).type ~= nil
end

-- Un pulsante di testo attaccato alla scheda (anche lui solo su questo computer).
local function pulsante(self, nome, testo, larghezza, x, sfondo, script)
    return Entities.addEntity({
        type = "Text",
        name = nome,
        script = self.cartella .. script,
        parentID = self.scheda,
        localPosition = { x = x, y = ALTEZZA / 2 + BARRA / 2 + 0.01, z = 0 },
        dimensions = { x = larghezza, y = BARRA, z = 0.01 },
        text = testo,
        lineHeight = BARRA * 0.6,
        textColor = { red = 255, green = 255, blue = 255 },
        backgroundColor = sfondo,
        alignment = "center",
        verticalAlignment = "center",
        unlit = true,
    }, "local")
end

-- Apre la scheda davanti al quadro, girata verso la stanza.
local function apri(self, entityID)
    local quadro = Entities.getEntityProperties(entityID, { "position", "rotation" })

    -- "avanti" del quadro: l'immagine guarda lungo il suo asse z.
    local avanti = Vec3.multiplyQbyV(quadro.rotation, { x = 0, y = 0, z = 1 })
    local posizione = Vec3.sum(quadro.position, Vec3.multiply(avanti, DISTANZA_DAL_QUADRO))

    -- Il secondo argomento "local" crea l'entità solo su questo computer.
    self.scheda = Entities.addEntity({
        type = "Web",
        name = "Scheda del quadro",
        sourceUrl = self.url,
        position = posizione,
        rotation = quadro.rotation,
        dimensions = { x = LARGHEZZA, y = ALTEZZA, z = SPESSORE },
        dpi = PIXEL_PER_POLLICE,
        maxFPS = 10,
    }, "local")

    -- Sopra la scheda: la barra per spostarla e, a destra, la X per chiuderla.
    local larghezza_barra = LARGHEZZA - BARRA - 0.02
    self.barra = pulsante(self, "Sposta la scheda", "trascina per spostare", larghezza_barra,
        -LARGHEZZA / 2 + larghezza_barra / 2, ORO, "scheda-sposta.js")
    self.chiudi_x = pulsante(self, "Chiudi la scheda", "X", BARRA, LARGHEZZA / 2 - BARRA / 2, ROSSO,
        "scheda-chiudi.js")

    -- Ogni secondo controlliamo se il visitatore si è allontanato dalla scheda.
    self.controllo = Script.setInterval(function()
        if not aperta(self) then chiudi(self) return end
        local dove = Entities.getEntityProperties(self.scheda, { "position" }).position
        if Vec3.distance(MyAvatar.position, dove) > DISTANZA_MASSIMA then
            chiudi(self)
        end
    end, 1000)
end

function Quadro:preload(entityID)
    local dati = Entities.getEntityProperties(entityID, { "userData" }).userData
    self.url = JSON.parse(dati).scheda
    -- Gli script della barra e della X stanno nella stessa cartella delle schede.
    self.cartella = self.url:match("^(.*/)") or ""
end

-- Apre la scheda se è chiusa, la chiude se è aperta.
local function alterna(self, entityID)
    if aperta(self) then
        chiudi(self)
    else
        apri(self, entityID)
    end
end

function Quadro:clickDownOnEntity(entityID, mouseEvent)
    alterna(self, entityID)
end

-- In realtà virtuale il grilletto, vicino o lontano, fa la stessa cosa del clic.
function Quadro:startNearTrigger(entityID)
    alterna(self, entityID)
end

function Quadro:startFarTrigger(entityID)
    alterna(self, entityID)
end

function Quadro:unload(entityID)
    chiudi(self)
end

return Quadro
