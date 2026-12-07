local corso = require("corso")

local colore = "viola"
local piccolo = corso.cubo(-0.5, 0, colore)
local grande = corso.cubo(0.5, 0, colore)
grande:dimensione(0.6)
