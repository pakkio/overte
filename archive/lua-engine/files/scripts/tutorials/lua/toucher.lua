-- toucher.lua: when someone touches the entity, it says so in chat.
-- Mouse click (desktop) or hand trigger near/far (VR) both count as a touch.
-- Like LSL's llSay: it posts on the "local" chat channel, which only people
-- nearby see.

local CHAT_CHANNEL = "local"   -- "local" (nearby) or "domain" (everyone)
local COOLDOWN = 1.0           -- seconds; stops one touch from posting several times

local Toucher = {}

local function say(entityID, text)
    local props = Entities:getEntityProperties(entityID, obj{ "name", "position" })
    local speaker = props.name ~= "" and props.name or "Toucher"
    -- Same message format as the Chat app (scripts/communityScripts/armored-chat).
    Messages:sendMessage("chat", JSON:stringify(obj{
        action = "send_chat_message",
        channel = CHAT_CHANNEL,
        displayName = speaker,
        message = text,
        position = props.position
    }))
end

local function touched(self, entityID)
    local now = Date:now() / 1000   -- os.clock needs `performance`, which Overte lacks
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
