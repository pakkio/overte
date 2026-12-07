-- corso.lua: the beginner's library of the course "Scripting per tutti" (same names as corso.js).
-- Distributed under the Apache License, Version 2.0.

local overte = require("overte")

local COLORI = {
    rosso = { red = 230, green = 60, blue = 60 },
    verde = { red = 60, green = 190, blue = 90 },
    blu = { red = 50, green = 110, blue = 230 },
    giallo = { red = 250, green = 210, blue = 40 },
    viola = { red = 150, green = 80, blue = 200 },
    arancione = { red = 250, green = 140, blue = 30 },
    bianco = { red = 245, green = 245, blue = 245 },
    nero = { red = 20, green = 20, blue = 20 },
}

local direzione = overte.get("MyAvatar.orientation")
local avanti = overte.call("Vec3.multiplyQbyV", direzione, { x = 0, y = 0.7, z = -2 })
local destra = overte.call("Vec3.multiplyQbyV", direzione, { x = 1, y = 0, z = 0 })
local palco = overte.avatar_position() + overte.Vec3(avanti.x, avanti.y, avanti.z)
local oggetti = {}

local function posto(x, y)
    return { x = palco.x + destra.x * x, y = palco.y + y, z = palco.z + destra.z * x }
end

local Oggetto = overte.class()

function Oggetto:init(proprieta)
    proprieta.rotation = direzione
    proprieta.lifetime = 600
    self.id = overte.call("Entities.addEntity", proprieta, "local")
    oggetti[#oggetti + 1] = self
end

function Oggetto:modifica(proprieta) overte.call("Entities.editEntity", self.id, proprieta) end
function Oggetto:colora(nome) self:modifica({ color = COLORI[nome] }) end
function Oggetto:sposta(x, y) self:modifica({ position = posto(x, y) }) end
function Oggetto:dimensione(m) self:modifica({ dimensions = { x = m, y = m, z = m } }) end
function Oggetto:ruota(gradi)
    local giro = overte.call("Quat.fromPitchYawRollDegrees", 0, gradi, 0)
    self:modifica({ rotation = overte.call("Quat.multiply", direzione, giro) })
end
function Oggetto:scrivi(testo) self:modifica({ text = tostring(testo) }) end
function Oggetto:cancella() overte.call("Entities.deleteEntity", self.id) end

local corso = {}

function corso.cubo(x, y, colore)
    return Oggetto({ type = "Box", position = posto(x, y), color = COLORI[colore],
                     dimensions = { x = 0.3, y = 0.3, z = 0.3 } })
end

function corso.cartello(testo, x, y)
    return Oggetto({ type = "Text", position = posto(x, y), text = tostring(testo), lineHeight = 0.11,
                     dimensions = { x = 2.2, y = 0.4, z = 0.01 }, alignment = "center" })
end

function corso.al_clic(oggetto, funzione)
    overte.connect("Entities.clickDownOnEntity", function(id)
        if id == oggetto.id then
            funzione(oggetto)
        end
    end)
end

function corso.dopo(secondi, funzione) overte.after(secondi, function() funzione() end) end
function corso.ogni(secondi, funzione) overte.every(secondi, function() funzione() end) end

function corso.distanza(oggetto)
    local p = overte.call("Entities.getEntityProperties", oggetto.id, { "position" }).position
    return overte.avatar_position():distance(overte.Vec3(p.x, p.y, p.z))
end

function corso.di(testo)
    local messaggio = overte.call("JSON.stringify", {
        action = "send_chat_message", channel = "local", displayName = "Corso",
        message = tostring(testo), position = overte.get("MyAvatar.position"),
    })
    overte.call("Messages.sendLocalMessage", "chat", messaggio)
end

overte.on("unload", function()
    for _, oggetto in ipairs(oggetti) do
        oggetto:cancella()
    end
end)

return corso
