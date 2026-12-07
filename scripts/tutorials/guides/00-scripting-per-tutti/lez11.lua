local corso = require("corso")

local scritta = corso.cartello("Tre...", 0, 0)
corso.dopo(1, function() scritta:scrivi("Due...") end)
corso.dopo(2, function() scritta:scrivi("Uno...") end)
corso.dopo(3, function()
    scritta:scrivi("Via!")
    corso.cubo(0, 0.6, "verde")
end)
