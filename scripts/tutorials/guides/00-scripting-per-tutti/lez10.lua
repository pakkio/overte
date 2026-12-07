local corso = require("corso")

local clic = 0
local cubo = corso.cubo(0, 0, "blu")
local scritta = corso.cartello("Cliccami!", 0, 0.6)

corso.al_clic(cubo, function()
    clic = clic + 1
    scritta:scrivi("Clic: " .. clic)
end)
