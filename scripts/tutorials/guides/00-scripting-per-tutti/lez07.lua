local corso = require("corso")

local function torre(x, colore)
    for piano = 0, 2 do
        corso.cubo(x, piano * 0.3, colore)
    end
end

torre(-0.8, "rosso")
torre(0, "giallo")
torre(0.8, "verde")
