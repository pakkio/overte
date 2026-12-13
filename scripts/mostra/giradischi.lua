-- GIRADISCHI: porta in Overte il giradischi della mostra. Si mette nella proprietà
-- "script" del pulsante rosso. Un clic accende o spegne il disco per tutti.
--
-- Dove sta lo stato condiviso? Nel piatto: se ruota (angularVelocity.y > 0) il disco
-- gira, altrimenti è fermo. Overte sincronizza da solo le entità con tutti i visitatori,
-- quindi non serve altro. La musica invece non viaggia in rete: ogni computer la suona
-- per conto suo, guardando ogni mezzo secondo se il piatto gira.
--
-- Dati nel campo "userData" del pulsante (testo JSON, scritto da overte-mostra.py):
--   piatto, perno, scritta = gli identificatori delle altre entità del giradischi
--   musica                 = indirizzo del file mp3

local GIRI_AL_SECONDO = 3.5   -- radianti al secondo, circa 33 giri al minuto
local BRACCIO_A_RIPOSO = 0.15 -- angoli del braccio in radianti (come in Hyperfy)
local BRACCIO_SUL_DISCO = -0.2
local VOLUME = 0.9
local ATTESA = 500            -- ogni quanti millisecondi controlliamo il piatto

local Giradischi = {}

-- Vero se il piatto sta girando.
local function gira(self)
    local piatto = Entities.getEntityProperties(self.dati.piatto, { "angularVelocity" })
    return piatto.angularVelocity ~= nil and piatto.angularVelocity.y > 0.1
end

-- Fa partire o ferma la musica su questo computer, in base al piatto.
local function aggiorna_musica(self)
    local acceso = gira(self)
    if acceso == self.acceso then return end
    self.acceso = acceso

    if acceso then
        if self.suono.downloaded then
            -- localOnly: la sentiamo solo noi, perché ogni computer la suona da sé.
            self.iniettore = Audio.playSound(self.suono, {
                position = self.posizione, volume = VOLUME, loop = true, localOnly = true,
            })
        else
            -- Il file (4 MB) non è ancora scaricato: riproveremo al prossimo controllo.
            self.acceso = nil
        end
    elseif self.iniettore then
        self.iniettore:stop()
        self.iniettore = nil
    end
end

function Giradischi:preload(entityID)
    self.id = entityID
    local proprieta = Entities.getEntityProperties(entityID, { "userData", "position" })
    self.dati = JSON.parse(proprieta.userData)
    self.posizione = proprieta.position
    self.suono = SoundCache.getSound(self.dati.musica)
    self.controllo = Script.setInterval(function() aggiorna_musica(self) end, ATTESA)
end

-- Inverte lo stato: ferma il piatto o lo fa partire, e sposta il braccio.
local function alterna(self)
    local acceso = not gira(self)

    local velocita = { x = 0, y = 0, z = 0 }
    local angolo = BRACCIO_A_RIPOSO
    local testo = "Metti il disco"
    if acceso then
        velocita.y = GIRI_AL_SECONDO
        angolo = BRACCIO_SUL_DISCO
        testo = "Ferma il disco"
    end

    Entities.editEntity(self.dati.piatto, { angularVelocity = velocita })
    Entities.editEntity(self.dati.perno, { localRotation = Quat.fromPitchYawRollRadians(0, angolo, 0) })
    Entities.editEntity(self.dati.scritta, { text = testo })
end

function Giradischi:clickDownOnEntity(entityID, mouseEvent)
    alterna(self)
end

function Giradischi:startNearTrigger(entityID)
    alterna(self)
end

function Giradischi:startFarTrigger(entityID)
    alterna(self)
end

function Giradischi:unload(entityID)
    Script.clearInterval(self.controllo)
    if self.iniettore then self.iniettore:stop() end
end

return Giradischi
