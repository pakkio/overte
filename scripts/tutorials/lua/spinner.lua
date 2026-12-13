-- spinner.lua: rezzes a box in front of the avatar and spins it every frame.
--
-- Bridge conventions (see tools/lua-bridge/README.md):
--   * Overte APIs are plain globals: Entities, MyAvatar, Vec3, Quat, Script, ...
--   * call their methods with a colon:      Vec3:sum(a, b)
--   * wrap Lua tables passed to Overte:     obj{ x = 0, y = 1, z = 0 }
--   * callbacks get JS `this` first:        function(_, dt) ... end

local forward = Quat:getForward(MyAvatar.orientation)
local position = Vec3:sum(MyAvatar.position, Vec3:multiply(forward, 2))

local box = Entities:addEntity(obj{
    type = "Box",
    name = "Lua spinner",
    position = position,
    dimensions = { x = 0.4, y = 0.4, z = 0.4 },
    color = { red = 255, green = 120, blue = 0 },
    lifetime = 300
})
print("Lua rezzed " .. box)

local angle = 0
Script.update:connect(function(_, dt)
    angle = (angle + 90 * dt) % 360
    Entities:editEntity(box, obj{ rotation = Quat:fromPitchYawRollDegrees(0, angle, 0) })
end)

Script.scriptEnding:connect(function()
    Entities:deleteEntity(box)
end)
