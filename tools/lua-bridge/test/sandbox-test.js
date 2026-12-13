// Loads scripts/modules/lua.js the way Overte's Script.require does (a CommonJS
// closure with module/exports/require) inside a bare V8 context: no `process`,
// no Node `require`, no TextDecoder. Overte APIs are mocked just enough to check
// that values cross the bridge in the shape Overte expects.
"use strict";
const vm = require("node:vm");
const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const bundlePath = path.join(__dirname, "../../../scripts/modules/lua.js");
const luaFile = path.join(__dirname, "hello.lua");
const printed = [];
const entities = {};
const updateHandlers = [];
const endingHandlers = [];
const sent = [];
const examples = path.join(__dirname, "../../../scripts/tutorials/lua");

const sandbox = vm.createContext({});
// Mocks are created inside the context so their objects share its built-ins.
vm.runInContext(`
    var print = function (s) { __printed.push(String(s)); };
    var console = { log: print };
    var MyAvatar = { position: { x: 1, y: 2, z: 3 }, orientation: { x: 0, y: 0, z: 0, w: 1 },
                     sessionDisplayName: "Salahzar" };
    var Messages = {
        sendMessage: function (channel, message) {
            if (typeof message !== "string") { throw new TypeError("message must be a string"); }
            __sent.push({ channel: channel, message: message });
        }
    };
    var Vec3 = {
        sum: function (a, b) { return { x: a.x + b.x, y: a.y + b.y, z: a.z + b.z }; },
        multiply: function (v, s) { return { x: v.x * s, y: v.y * s, z: v.z * s }; }
    };
    var Quat = {
        getForward: function () { return { x: 0, y: 0, z: -1 }; },
        fromPitchYawRollDegrees: function (p, y, r) { return { pitch: p, yaw: y, roll: r }; }
    };
    var Entities = {
        addEntity: function (props) {
            // Overte converts the argument to a QVariantMap; a function would arrive empty.
            if (typeof props !== "object" || props === null) { throw new TypeError("properties must be an object"); }
            var id = "{" + Object.keys(__entities).length + "}";
            __entities[id] = JSON.parse(JSON.stringify(props));
            return id;
        },
        getEntityProperties: function (id, names) {
            if (names !== undefined && !Array.isArray(names)) { throw new TypeError("names must be an array"); }
            return __entities[id];
        },
        editEntity: function (id, props) {
            if (typeof props !== "object" || props === null) { throw new TypeError("properties must be an object"); }
            Object.assign(__entities[id], JSON.parse(JSON.stringify(props)));
            return id;
        },
        deleteEntity: function (id) { delete __entities[id]; }
    };
    function signal(list) {
        return {
            connect: function (f) {
                if (typeof f !== "function") { throw new TypeError("connect expects a function"); }
                list.push(f);
            }
        };
    }
    var Script = { update: signal(__update), scriptEnding: signal(__ending) };
    var XMLHttpRequest = function () {};
    XMLHttpRequest.prototype.open = function (m, url, async) { this.url = url; this.async = async; };
    XMLHttpRequest.prototype.send = function () {
        if (this.async !== false) { throw new Error("expected a synchronous request"); }
        this.status = 200;
        this.responseText = __readFile(this.url.replace(/^file:\\/\\//, ""));
    };
`, Object.assign(sandbox, {
    __printed: printed, __sent: sent, __entities: entities, __update: updateHandlers, __ending: endingHandlers,
    __readFile: p => fs.readFileSync(p, "utf8")
}));

assert.equal(vm.runInContext("typeof process + typeof require + typeof TextDecoder", sandbox),
             "undefinedundefinedundefined", "sandbox must look like Overte, not Node");

// Same shape as ScriptManager::instantiateModule.
const moduleObj = vm.runInContext("({ exports: {} })", sandbox);
const wrapper = vm.runInContext(
    "(function (module, exports, require) {\n" + fs.readFileSync(bundlePath, "utf8") + "\n})", sandbox,
    { filename: "lua.js" });
wrapper(moduleObj, moduleObj.exports, function () { throw new Error("unexpected require"); });
const Lua = moduleObj.exports;
sandbox.Lua = Lua;

let passed = 0;
function test(name, fn) {
    fn();
    passed++;
    console.log("ok - " + name);
}

test("version and return values", () => {
    assert.match(Lua.VERSION, /Lua 5\.3/);
    assert.equal(Lua.run("return 6 * 7"), 42);
    assert.equal(Lua.run("return ('overte'):upper()"), "OVERTE");
});

test("print goes to Overte's print", () => {
    Lua.run('print("hello", 1, true, nil)');
    assert.equal(printed.pop(), "hello\t1\ttrue\tnil");
});

test("standard library: string.format, math, os, coroutines", () => {
    assert.equal(Lua.run('return string.format("%05.1f|%x|%s", 3.14159, 255, "ok")'), "003.1|ff|ok");
    assert.equal(Lua.run("return math.floor(7.9) + math.max(1, 5)"), 12);
    assert.equal(typeof Lua.run("return os.time()"), "number");
    assert.equal(Lua.run(`
        local co = coroutine.wrap(function() for i = 1, 3 do coroutine.yield(i) end end)
        return co() + co() + co()`), 6);
});

test("Overte globals, colon calls and obj{} create a real entity", () => {
    const id = Lua.run(`
        local pos = Vec3:sum(MyAvatar.position, obj{ x = 0, y = 1, z = 0 })
        return Entities:addEntity(obj{
            type = "Box",
            name = "lua box",
            position = pos,
            dimensions = { x = 0.5, y = 0.5, z = 0.5 },
            tags = { "lua", "test" },
            dynamic = false
        })`);
    // Compare as JSON: the objects belong to the sandbox realm, so prototypes differ.
    assert.deepEqual(JSON.parse(JSON.stringify(entities[id])), {
        type: "Box", name: "lua box", position: { x: 1, y: 3, z: 3 },
        dimensions: { x: 0.5, y: 0.5, z: 0.5 }, tags: ["lua", "test"], dynamic: false
    });
    assert.equal(Lua.run(`return Entities:getEntityProperties("${id}").position.y`), 3);
});

test("Lua functions connect to signals", () => {
    Lua.run(`
        total = 0
        Script.update:connect(function(_, dt) total = total + dt end)`);
    updateHandlers.forEach(f => f(0.25));
    updateHandlers.forEach(f => f(0.5));
    assert.equal(Lua.get("total"), 0.75);
});

test("get/set move values both ways", () => {
    Lua.set("fromJs", vm.runInContext("({ a: 2, list: [10, 20] })", sandbox));
    assert.equal(Lua.run("return fromJs.a + fromJs.list[1]"), 22);  // JS arrays keep 0-based indices
    Lua.run("function double(_, n) return n * 2 end");
    assert.equal(Lua.get("double")(21), 42);
});

test("errors become JS exceptions with a Lua traceback", () => {
    assert.throws(() => Lua.run("local x = = 1", "bad.lua"), /syntax error in bad\.lua/);
    assert.throws(() => Lua.run("local t = nil\nreturn t.field", "crash.lua"),
                  e => /runtime error in crash\.lua/.test(e.message) && /crash\.lua:2/.test(e.message) &&
                       /stack traceback/.test(e.message));
    assert.equal(Lua.run("return 1"), 1, "state still usable after an error");
});

test("runUrl loads a .lua file", () => {
    assert.equal(Lua.runUrl("file://" + luaFile), "hello.lua done");
    assert.equal(printed.pop(), "Hello from hello.lua, running " + "Lua 5.3");
});

test("entity scripts: handlers get the instance as self", () => {
    const instance = Lua.newState().entity(`
        local E = {}
        function E:preload(entityID) self.id = entityID; self.clicks = 0 end
        function E:clickDownOnEntity(entityID, event) self.clicks = self.clicks + 1 end
        return E`, "clicker.lua");
    assert.equal(typeof instance.preload, "function");
    instance.preload("{abc}");
    instance.clickDownOnEntity("{abc}", {});
    instance.clickDownOnEntity("{abc}", {});
    assert.equal(instance.id, "{abc}");
    assert.equal(instance.clicks, 2);
});

test("separate states are isolated", () => {
    const a = Lua.newState(), b = Lua.newState();
    a.run("x = 1");
    assert.equal(b.run("return x"), undefined);
    a.close(); b.close();
});

test("example: spinner.lua rezzes, spins and cleans up", () => {
    updateHandlers.length = 0;
    Lua.newState().runUrl("file://" + path.join(examples, "spinner.lua"));
    const id = printed.pop().replace("Lua rezzed ", "");
    assert.equal(entities[id].name, "Lua spinner");
    assert.deepEqual(JSON.parse(JSON.stringify(entities[id].position)), { x: 1, y: 2, z: 1 });
    updateHandlers.forEach(f => f(0.5));
    assert.equal(entities[id].rotation.yaw, 45);
    endingHandlers.forEach(f => f());
    assert.equal(entities[id], undefined);
});

test("example: clicker.lua as an entity script", () => {
    const id = Lua.run('return Entities:addEntity(obj{ type = "Box" })');
    const instance = Lua.newState().entityUrl("file://" + path.join(examples, "clicker.lua"));
    instance.preload(id);
    instance.clickDownOnEntity(id, {});
    assert.equal(typeof entities[id].color.red, "number");
    assert.equal(printed.pop(), `Lua clicker ${id}: 1 clicks`);
    instance.unload(id);
    assert.equal(printed.pop(), "Lua clicker unloaded after 1 clicks");
});

test("example: toucher.lua posts in local chat, once per touch", () => {
    const id = Lua.run('return Entities:addEntity(obj{ type = "Box", name = "Bell", position = { x = 5, y = 0, z = 5 } })');
    const instance = Lua.newState().entityUrl("file://" + path.join(examples, "toucher.lua"));
    instance.preload(id);
    instance.clickDownOnEntity(id, {});
    instance.startNearTrigger(id);       // same moment: inside the cooldown, ignored
    assert.equal(sent.length, 1);
    assert.equal(sent[0].channel, "chat");
    assert.deepEqual(JSON.parse(sent[0].message), {
        action: "send_chat_message", channel: "local", displayName: "Bell",
        message: "Salahzar touched me! (touch #1)", position: { x: 5, y: 0, z: 5 }
    });
});

test("example: luaToucherAllInOne.js evaluated like an Overte entity script", () => {
    sent.length = 0;
    sandbox.Script.require = () => Lua;
    const ctor = vm.runInContext(fs.readFileSync(path.join(examples, "luaToucherAllInOne.js"), "utf8"), sandbox);
    const instance = new ctor();   // Overte constructs the returned function
    const id = Lua.run('return Entities:addEntity(obj{ type = "Box", name = "Gong", position = { x = 0, y = 0, z = 0 } })');
    instance.preload(id);
    instance.startFarTrigger(id);
    assert.equal(sent.length, 1);
    assert.equal(JSON.parse(sent[0].message).message, "Salahzar touched me! (touch #1)");
    assert.equal(JSON.parse(sent[0].message).displayName, "Gong");
});

console.log(`\n${passed} tests passed`);
