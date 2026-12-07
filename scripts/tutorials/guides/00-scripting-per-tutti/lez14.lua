local corso = require("corso")

local cubo = corso.cubo(0, 0, "viola")
local angolo = 0

corso.ogni(0.05, function()
    angolo = (angolo + 5) % 360
    cubo:ruota(angolo)
end)
