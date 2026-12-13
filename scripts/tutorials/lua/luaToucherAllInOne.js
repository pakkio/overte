//
//  luaToucherAllInOne.js
//
//  Single-file entity script with the behaviour written in Lua.
//  Put this file's URL in the entity's "script" property. Touch the entity
//  (mouse click, or VR hand trigger) and it says who touched it in local chat.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

(function () {
    // Absolute URL also works, e.g. "https://example.org/overte/modules/lua.js"
    var Lua = Script.require("../../modules/lua.js");

    var LUA_SOURCE = `
        ------------------------------------------------------------------
        -- Lua starts here
        ------------------------------------------------------------------
        local CHAT_CHANNEL = "local"   -- "local" (nearby, like llSay) or "domain" (everyone)
        local COOLDOWN = 1.0           -- seconds between two touches

        local Toucher = {}

        local function say(entityID, text)
            local props = Entities:getEntityProperties(entityID, obj{ "name", "position" })
            local speaker = props.name ~= "" and props.name or "Toucher"
            Messages:sendMessage("chat", JSON:stringify(obj{
                action = "send_chat_message",
                channel = CHAT_CHANNEL,
                displayName = speaker,
                message = text,
                position = props.position
            }))
        end

        local function touched(self, entityID)
            local now = Date:now() / 1000
            if self.lastTouch and now - self.lastTouch < COOLDOWN then return end
            self.lastTouch = now
            self.touches = self.touches + 1
            say(entityID, string.format("%s touched me! (touch #%d)",
                MyAvatar.sessionDisplayName, self.touches))
        end

        -- touch_start equivalents
        function Toucher:preload(entityID)                 self.touches = 0 end
        function Toucher:clickDownOnEntity(entityID, ev)   touched(self, entityID) end  -- mouse
        function Toucher:startNearTrigger(entityID)        touched(self, entityID) end  -- VR hand
        function Toucher:startFarTrigger(entityID)         touched(self, entityID) end  -- VR laser

        return Toucher
        ------------------------------------------------------------------
    `;

    return Lua.newState().entity(LUA_SOURCE, "toucher.lua");
});
