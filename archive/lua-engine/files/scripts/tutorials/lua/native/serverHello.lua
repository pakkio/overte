-- serverHello.lua: native Lua server entity script, for testing on a headless domain.
-- Set it as an entity's "serverScripts". The entity script server loads it and posts to
-- chat; every 5 seconds it also turns the entity a little.

local Hello = {}

function Hello:preload(entityID)
    self.id = entityID
    local props = Entities.getEntityProperties(entityID, { "name", "position" })
    print("serverHello.lua preloaded on", props.name, _VERSION)
    Messages.sendMessage("chat", JSON.stringify({
        action = "send_chat_message",
        channel = "domain",
        displayName = props.name ~= "" and props.name or "Lua",
        message = "Hello from native " .. _VERSION .. " on the entity server!",
        position = props.position,
    }))
    self.timer = Script.setInterval(function()
        local rotation = Entities.getEntityProperties(self.id, { "rotation" }).rotation
        local step = Quat.fromPitchYawRollDegrees(0, 15, 0)
        Entities.editEntity(self.id, { rotation = Quat.multiply(rotation, step) })
    end, 5000)
end

function Hello:unload(entityID)
    Script.clearInterval(self.timer)
    print("serverHello.lua unloaded")
end

return Hello
