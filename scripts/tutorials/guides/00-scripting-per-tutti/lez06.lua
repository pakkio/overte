local corso = require("corso")

for i = 0, 5 do
    local colore = "bianco"
    if i % 2 == 0 then
        colore = "nero"
    end
    corso.cubo(-1.25 + i * 0.5, 0, colore)
end
