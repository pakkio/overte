local corso = require("corso")

local cubo = corso.cubo(0, 0, "arancione")
local x = 0
local direzione = 1

corso.ogni(0.05, function()
    x = x + 0.03 * direzione
    if x > 1 or x < -1 then
        direzione = -direzione
    end
    cubo:sposta(x, 0)
end)
