-- clicker.lua: entity behaviour in Lua. Each click picks a new random color.
-- Handlers are methods: Overte passes the script instance as `self`.

local Clicker = {}

function Clicker:preload(entityID)
    self.entityID = entityID
    self.clicks = 0
end

function Clicker:clickDownOnEntity(entityID, mouseEvent)
    self.clicks = self.clicks + 1
    Entities:editEntity(entityID, obj{
        color = { red = math.random(0, 255), green = math.random(0, 255), blue = math.random(0, 255) }
    })
    print(string.format("Lua clicker %s: %d clicks", entityID, self.clicks))
end

function Clicker:unload(entityID)
    -- self lives on the JS side, so self.clicks comes back as a float (1.0): format with %d.
    print(string.format("Lua clicker unloaded after %d clicks", self.clicks))
end

return Clicker
