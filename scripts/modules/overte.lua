-- overte.lua: the classes that Lua entity scripts get from require("overte").
-- It is loaded by lua.js, which provides the native table "_overte".
-- Distributed under the Apache License, Version 2.0.

local native = _overte
_overte = nil

local overte = {}

---------------------------------------------------------------------------
-- class([parent]) creates a class. Calling the class creates an instance,
-- and runs its "init" method with the same arguments.
---------------------------------------------------------------------------
local metamethods = { "__add", "__sub", "__mul", "__div", "__unm", "__eq", "__lt", "__le",
                      "__len", "__concat", "__call", "__tostring" }

function overte.class(parent)
    local cls = {}
    cls.__index = cls
    cls.super = parent
    -- Lua does not look up metamethods through __index, so copy the parent's.
    if parent then
        for _, name in ipairs(metamethods) do
            cls[name] = parent[name]
        end
    end
    return setmetatable(cls, {
        __index = parent,
        __call = function(c, ...)
            local object = setmetatable({}, c)
            if object.init then
                object:init(...)
            end
            return object
        end
    })
end

function overte.isinstance(object, cls)
    local current = getmetatable(object)
    while current do
        if current == cls then
            return true
        end
        current = current.super
    end
    return false
end

---------------------------------------------------------------------------
-- Vec3
---------------------------------------------------------------------------
local Vec3 = overte.class()

function Vec3:init(x, y, z)
    self.x, self.y, self.z = x or 0, y or 0, z or 0
end

function Vec3.__add(a, b) return Vec3(a.x + b.x, a.y + b.y, a.z + b.z) end
function Vec3.__sub(a, b) return Vec3(a.x - b.x, a.y - b.y, a.z - b.z) end
function Vec3.__unm(a) return Vec3(-a.x, -a.y, -a.z) end
function Vec3.__eq(a, b) return a.x == b.x and a.y == b.y and a.z == b.z end

function Vec3.__mul(a, b)
    if type(a) == "number" then a, b = b, a end
    return Vec3(a.x * b, a.y * b, a.z * b)
end

function Vec3:__tostring()
    return string.format("Vec3(%.2f, %.2f, %.2f)", self.x, self.y, self.z)
end

function Vec3:length() return math.sqrt(self.x ^ 2 + self.y ^ 2 + self.z ^ 2) end
function Vec3:distance(other) return (self - other):length() end
function Vec3:table() return { x = self.x, y = self.y, z = self.z } end

overte.Vec3 = Vec3

local function vec(t)
    if t then
        return Vec3(t.x, t.y, t.z)
    end
end

---------------------------------------------------------------------------
-- Color
---------------------------------------------------------------------------
local Color = overte.class()

function Color:init(red, green, blue)
    self.red, self.green, self.blue = red or 255, green or 255, blue or 255
end

function Color:__tostring()
    return string.format("Color(%d, %d, %d)", math.floor(self.red), math.floor(self.green), math.floor(self.blue))
end

function Color:table() return { red = self.red, green = self.green, blue = self.blue } end

Color.RED = Color(255, 0, 0)
Color.GREEN = Color(0, 255, 0)
Color.BLUE = Color(0, 0, 255)
Color.WHITE = Color(255, 255, 255)
Color.YELLOW = Color(255, 220, 0)

overte.Color = Color

-- Turns Vec3 and Color objects, also nested ones, into plain tables.
local function plain(value)
    if type(value) ~= "table" then
        return value
    end
    local copy = {}
    for key, item in pairs(value) do
        copy[key] = plain(item)
    end
    return copy
end

---------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------
local Entity = overte.class()

function Entity:init(id)
    self.id = id
end

function Entity.__eq(a, b) return a.id == b.id end
function Entity:__tostring() return "Entity(" .. tostring(self.id) .. ")" end

function Entity.create(properties)
    return Entity(native.create(plain(properties)))
end

function Entity:get(name) return native.get(self.id, name) end
function Entity:set(properties) native.set(self.id, plain(properties)) end
function Entity:say(text) native.say(self.id, tostring(text)) end
function Entity:delete() native.remove(self.id) end

function Entity:name() return self:get("name") end
function Entity:position() return vec(self:get("position")) end
function Entity:size() return vec(self:get("dimensions")) end
function Entity:set_position(position) self:set({ position = position }) end
function Entity:set_size(size) self:set({ dimensions = size }) end
function Entity:set_color(color) self:set({ color = color }) end
function Entity:set_text(text) self:set({ text = tostring(text) }) end
function Entity:move(offset) self:set_position(self:position() + offset) end

overte.Entity = Entity

---------------------------------------------------------------------------
-- Timer
---------------------------------------------------------------------------
local Timer = overte.class()
local timers = {}
local next_timer = 0

function Timer:init(seconds, callback, repeats)
    next_timer = next_timer + 1
    self.key = "t" .. next_timer
    self.callback = callback
    self.repeats = repeats or false
    timers[self.key] = self
    native.start_timer(self.key, seconds, self.repeats)
end

function Timer:cancel()
    timers[self.key] = nil
    native.stop_timer(self.key)
end

overte.Timer = Timer

function overte.after(seconds, callback) return Timer(seconds, callback, false) end
function overte.every(seconds, callback) return Timer(seconds, callback, true) end

---------------------------------------------------------------------------
-- Events
---------------------------------------------------------------------------
local handlers = { load = {}, touch = {}, release = {}, enter = {}, leave = {}, hover = {},
                   unhover = {}, collision = {}, update = {}, unload = {} }
-- These handlers receive the entity and a second value (the avatar's name, or the other entity's id).
local with_entity = { touch = true, release = true, enter = true, leave = true, hover = true,
                      unhover = true, collision = true }
local signals = {}
local next_signal = 0
local touches = 0
local wrap

function overte.on(event, callback)
    local list = assert(handlers[event], "unknown event: " .. tostring(event))
    list[#list + 1] = callback
    if event == "update" then
        native.want_update()
    end
    return callback
end

function overte.on_touch(callback)
    return overte.on("touch", callback)
end

function overte._dispatch(event, argument, extra)
    if event == "signal" then
        local callback = signals[argument]
        if callback then
            callback(table.unpack(wrap(extra or {})))
        end
        return
    end
    if event == "timer" then
        local timer = timers[argument]
        if timer then
            if not timer.repeats then
                timers[argument] = nil
            end
            timer.callback(timer)
        end
        return
    end
    if event == "touch" then
        touches = touches + 1
    end
    for _, callback in ipairs(handlers[event]) do
        if with_entity[event] then
            callback(overte.self(), argument)
        else
            callback(argument)
        end
    end
end

---------------------------------------------------------------------------
-- Behaviour: subclass it, define the on_... methods you need, then call
-- overte.run(YourClass).
---------------------------------------------------------------------------
local Behaviour = overte.class()

function Behaviour:init(entity)
    self.entity = entity
end

overte.Behaviour = Behaviour

function overte.run(cls, ...)
    local object = cls(overte.self(), ...)
    for event in pairs(handlers) do
        local method = object["on_" .. event]
        if method then
            overte.on(event, function(first, second)
                if with_entity[event] then
                    method(object, second)
                else
                    method(object, first)
                end
            end)
        end
    end
    return object
end

---------------------------------------------------------------------------
-- Helpers
---------------------------------------------------------------------------
-- The entity running this script, or nil for a client script.
function overte.self()
    local id = native.self_id()
    if id then
        return Entity(id)
    end
end
function overte.who() return native.who() end
function overte.avatar_position() return vec(native.avatar_position()) end
function overte.count() return touches end

-- The rest of the JavaScript API, for example:
--   overte.call("Entities.findEntities", overte.avatar_position(), 5)
--   overte.get("MyAvatar.scale")
--   overte.connect("Messages.messageReceived", function(channel, message) end)
local function register_callback(callback)
    next_signal = next_signal + 1
    local key = "s" .. next_signal
    signals[key] = callback
    return key
end

-- A reference to a JavaScript object: use it like in JavaScript, with ":" for methods.
--   local socket = overte.new("WebSocket", "ws://localhost:9000")
--   socket.onmessage = function(event) print(event) end
--   socket:send("hello")
local JSObject = {}
local Signal = overte.class()

function Signal:init(object, name)
    self.object, self.name = object, name
end

-- Like plain(), but functions become markers that bridge.js turns into JavaScript callbacks.
local function argument(value)
    if type(value) == "function" then
        return { __callback__ = register_callback(value) }
    end
    if type(value) ~= "table" then
        return value
    end
    if getmetatable(value) == JSObject then
        return { __object__ = rawget(value, "_id") }
    end
    local copy = {}
    for key, item in pairs(value) do
        copy[key] = argument(item)
    end
    return copy
end

-- Turns the references in a result into JSObjects.
function wrap(value)
    if type(value) ~= "table" then
        return value
    end
    if value.__object__ then
        return setmetatable({ _id = value.__object__ }, JSObject)
    end
    local copy = {}
    for key, item in pairs(value) do
        copy[key] = wrap(item)
    end
    return copy
end

JSObject.__index = function(self, name)
    local id = rawget(self, "_id")
    local member = native.object_get(id, name)
    if type(member) == "table" and member.__method__ then
        return function(_, ...) return wrap(native.object_call(id, name, argument({ ... }))) end
    end
    if type(member) == "table" and member.__signal__ then
        return Signal(id, name)
    end
    return wrap(member)
end

JSObject.__newindex = function(self, name, value)
    native.object_set(rawget(self, "_id"), name, argument(value))
end

function Signal:connect(callback)
    native.object_connect(self.object, self.name, register_callback(callback))
end

function overte.call(path, ...) return wrap(native.api_call(path, argument({ ... }))) end
function overte.new(path, ...) return wrap(native.api_new(path, argument({ ... }))) end
function overte.object(path) return wrap(native.api_object(path)) end
function overte.get(path) return wrap(native.api_get(path)) end
function overte.set(path, value) native.api_set(path, argument(value)) end

function overte.connect(path, callback)
    native.api_connect(path, register_callback(callback))
end

---------------------------------------------------------------------------
-- Scripts written as a table of handlers, like the exhibition's quadro.lua:
--     local Quadro = {}
--     function Quadro:preload(entityID) ... end
--     function Quadro:clickDownOnEntity(entityID, mouseEvent) ... end
--     return Quadro
-- They call the Overte API through globals, with a dot: Entities.addEntity(props),
-- Script.setInterval(function() ... end, 1000), Vec3.sum(a, b), MyAvatar.position.
-- lua.js hands the returned table to overte._adopt.
---------------------------------------------------------------------------
-- A member such as Entities.addEntity: call it like a function, or, for a signal,
-- connect to it as in JavaScript: Entities.mousePressOnEntity.connect(function(id, event) ... end).
local function api_member(path)
    return setmetatable({}, {
        __call = function(_, ...) return overte.call(path, ...) end,
        __index = {
            connect = function(first, second)
                overte.connect(path, type(first) == "function" and first or second)
            end
        }
    })
end

local function namespace(name)
    return setmetatable({}, {
        __index = function(_, member) return api_member(name .. "." .. member) end
    })
end

for _, name in ipairs({ "Entities", "Script", "Audio", "SoundCache", "Vec3", "Quat", "JSON",
                        "Messages", "Camera", "Window", "Controller", "Reticle", "Overlays" }) do
    if rawget(_G, name) == nil then
        _G[name] = namespace(name)
    end
end

-- Objects whose properties are read, like MyAvatar.position.
for _, name in ipairs({ "MyAvatar" }) do
    if rawget(_G, name) == nil then
        _G[name] = setmetatable({}, {
            __index = function(_, member) return overte.get(name .. "." .. member) end,
            __newindex = function(_, member, value) overte.set(name .. "." .. member, value) end
        })
    end
end

-- Which method of the table answers which event. The three trigger kinds
-- (click, near and far trigger) arrive as one "touch": the first method found runs.
local entity_methods = {
    touch = { "clickDownOnEntity", "startNearTrigger", "startFarTrigger" },
    release = { "clickReleaseOnEntity" },
    enter = { "enterEntity" },
    leave = { "leaveEntity" },
    hover = { "hoverEnterEntity" },
    unhover = { "hoverLeaveEntity" },
    collision = { "collisionWithEntity" },
}

function overte._adopt(script)
    local id = native.self_id()
    if id == nil then
        -- Run as a client script (for example from the Script Editor): there is no entity to answer for.
        print("this script returns entity handlers: put its URL in an entity's script property")
        return
    end
    overte.on("load", function()
        if script.preload then script:preload(id) end
    end)
    overte.on("unload", function()
        if script.unload then script:unload(id) end
    end)
    for event, names in pairs(entity_methods) do
        overte.on(event, function(_, extra)
            for _, name in ipairs(names) do
                local method = script[name]
                if method then
                    if event == "collision" then
                        method(script, id, extra)
                    elseif event == "touch" or event == "release" then
                        method(script, id, {})   -- the mouse event: not available
                    else
                        method(script, id)
                    end
                    return
                end
            end
        end)
    end
end

function print(...)
    local parts = {}
    for i = 1, select("#", ...) do
        parts[i] = tostring((select(i, ...)))
    end
    native.log(table.concat(parts, " "))
end

package.loaded.overte = overte
