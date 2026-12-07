local corso = require("corso")

local frutti = { rosso = "fragola", giallo = "banana", verde = "mela" }
local scritta = corso.cartello("Clicca un cubo", 0, 0.6)
local x = -0.7

for colore, frutto in pairs(frutti) do
    local cubo = corso.cubo(x, 0, colore)
    corso.al_clic(cubo, function()
        scritta:scrivi("Questa è una " .. frutto)
    end)
    x = x + 0.7
end
