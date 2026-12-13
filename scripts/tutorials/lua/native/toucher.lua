-- toucher.lua: native Lua entity script (needs an Overte built with the Lua engine).
-- Set it as the entity's script URL. When someone touches the entity, it says so in chat:
-- a mouse click on desktop, or a near or far hand trigger in VR.
--
-- An entity script returns a table of handlers (or a function that builds one).
-- Overte calls each handler as a method, so they take `self` first.

local CHAT_CHANNEL = "local"   -- "local" (nearby) or "domain" (everyone)
local COOLDOWN = 1             -- seconds; stops one touch from posting several times

local Toucher = {}

local function say(entityID, text)
    local props = Entities.getEntityProperties(entityID, { "name", "position" })
    local speaker = (props.name ~= nil and props.name ~= "") and props.name or "Toucher"
    -- Same message format as the Chat app (scripts/communityScripts/armored-chat).
    Messages.sendMessage("chat", JSON.stringify({
        action = "send_chat_message",
        channel = CHAT_CHANNEL,
        displayName = speaker,
        message = text,
        position = props.position,
    }))
end

local function touched(self, entityID)
    local now = os.time()
    if self.lastTouch and now - self.lastTouch < COOLDOWN then return end
    self.lastTouch = now
    self.touches = self.touches + 1
    say(entityID, string.format("%s touched me! (touch #%d)", MyAvatar.sessionDisplayName, self.touches))
end

function Toucher:preload(entityID)
    self.touches = 0
end

function Toucher:clickDownOnEntity(entityID, mouseEvent)
    touched(self, entityID)
end

function Toucher:startNearTrigger(entityID)
    touched(self, entityID)
end

function Toucher:startFarTrigger(entityID)
    touched(self, entityID)
end

return Toucher
