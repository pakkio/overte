local corso = require("corso")

local arcobaleno = { "rosso", "arancione", "giallo", "verde", "blu", "viola" }
for i, colore in ipairs(arcobaleno) do
    corso.cubo(-1.75 + i * 0.5, 0, colore)
end
