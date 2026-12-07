local corso = require("corso")

local cubo = corso.cubo(0, 0, "giallo")
local acceso = true

corso.ogni(0.5, function()
    acceso = not acceso
    cubo:colora(acceso and "giallo" or "nero")
end)
