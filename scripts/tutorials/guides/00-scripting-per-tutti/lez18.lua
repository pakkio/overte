local corso = require("corso")

local overte = require("overte")

local Contatore = overte.class()

function Contatore:init(x, colore)
    self.clic = 0
    self.scritta = corso.cartello("0", x, 0.5)
    corso.al_clic(corso.cubo(x, 0, colore), function() self:conta() end)
end

function Contatore:conta()
    self.clic = self.clic + 1
    self.scritta:scrivi(self.clic)
end

Contatore(-1.2, "blu")
Contatore(1.2, "rosso")
