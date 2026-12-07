local corso = require("corso")

local cubo = corso.cubo(0, 0, "rosso")

corso.al_clic(cubo, function()
    cubo:colora("verde")
end)
