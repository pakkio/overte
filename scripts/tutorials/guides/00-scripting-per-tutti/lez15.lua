local corso = require("corso")

local colori = { "rosso", "verde", "blu", "giallo", "viola" }
local cubo = corso.cubo(0, 0, "bianco")

corso.al_clic(cubo, function()
    local quale = math.random(#colori)
    cubo:colora(colori[quale])
end)
