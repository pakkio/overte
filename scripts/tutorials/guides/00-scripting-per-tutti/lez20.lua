local corso = require("corso")

local punti = 0
local secondi = 20
local cubo = corso.cubo(0, 0, "rosso")
local scritta = corso.cartello("Acchiappami!", 0, 1.2)

corso.al_clic(cubo, function()
    if secondi > 0 then
        punti = punti + 1
        cubo:sposta(math.random() * 2 - 1, math.random() * 0.8 - 0.2)
    end
end)

corso.ogni(1, function()
    if secondi > 0 then
        secondi = secondi - 1
        scritta:scrivi("Tempo " .. secondi .. "   Punti " .. punti)
    else
        scritta:scrivi("Fine! Punti: " .. punti)
    end
end)
