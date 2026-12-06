local overte = require("overte")

local Toucher = overte.class(overte.Behaviour)

function Toucher:on_touch(who)
    self.entity:say(who .. " touched me! (touch #" .. overte.count() .. ")")
end

overte.run(Toucher)
