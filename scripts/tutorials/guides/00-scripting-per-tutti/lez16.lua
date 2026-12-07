local corso = require("corso")

local cubo = corso.cubo(0, 0, "rosso")
local scritta = corso.cartello("", 0, 0.6)

corso.ogni(0.3, function()
    local metri = corso.distanza(cubo)
    scritta:scrivi(string.format("Distanza: %.1f m", metri))
    cubo:colora(metri < 1.5 and "verde" or "rosso")
end)
