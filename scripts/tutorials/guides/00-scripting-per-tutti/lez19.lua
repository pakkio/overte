local corso = require("corso")

local campana = corso.cubo(0, 0, "giallo")
local colpi = 0

corso.al_clic(campana, function()
    colpi = colpi + 1
    corso.di("Din don! Colpo numero " .. colpi)
end)
