# Lua scripting for Overte (Fengari bridge)

`scripts/modules/lua.js` runs **Lua 5.3** inside Overte's JavaScript engine using
[Fengari](https://fengari.io), a Lua VM written in JavaScript. No C++ changes:
it is an ordinary module loaded with `Script.require`.

## Use it

```js
var Lua = Script.require("../../modules/lua.js");   // path relative to your script
Lua.run('print("hi from " .. _VERSION)');
Lua.runUrl(Script.resolvePath("myScript.lua"));      // http(s):// or file:// URL
```

Entity script (the entity's `script` property points at this .js file):

```js
(function () {
    var Lua = Script.require("../../modules/lua.js");
    return Lua.newState().entityUrl(Script.resolvePath("myEntity.lua"));
});
```

The Lua file returns a table of handlers (`preload`, `unload`, `clickDownOnEntity`, ...)
written as methods, so `self` is the script instance. Examples: `scripts/tutorials/lua/`.

## API

| Call | Does |
|---|---|
| `Lua.run(src [, name])` | Runs Lua source in the shared state, returns the first result |
| `Lua.runUrl(url)` | Fetches (synchronous XMLHttpRequest) and runs a `.lua` file |
| `Lua.get(name)` / `Lua.set(name, value)` | Reads/writes Lua globals from JS |
| `Lua.newState()` | Isolated state with the same methods plus `runAll`, `entity(src)`, `entityUrl(url)`, `close()` |
| `Lua.VERSION` | e.g. `Fengari 0.1.5 (Lua 5.3.4)` |

Lua errors become JS exceptions carrying the Lua message and stack traceback.

## Writing Lua against Overte

| Rule | Example |
|---|---|
| Overte APIs are globals | `Entities`, `MyAvatar`, `Vec3`, `Quat`, `Script`, `Messages`, ... |
| Call methods with `:` (the receiver becomes JS `this`) | `Vec3:sum(a, b)`, `Entities:addEntity(props)` |
| Wrap Lua tables passed to Overte in `obj{}` (deep-converts to JS objects/arrays) | `Entities:editEntity(id, obj{ color = { red = 255, green = 0, blue = 0 } })` |
| Callbacks receive JS `this` first | `Script.update:connect(function(_, dt) ... end)` |
| Reading JS values needs no conversion | `MyAvatar.position.x` |

Gotchas:

- **JS arrays stay 0-based** when read from Lua: `list[0]` is the first element.
- **Numbers from JS are floats**: `1` comes back as `1.0` when concatenated. Use
  `string.format("%d", n)` or `math.tointeger(n)`.
- **JS `null`** arrives as `js.null` (also exposed as `jsnull`), which is truthy in Lua;
  `undefined` arrives as `nil`.
- **`os.clock()` fails** (Fengari needs the browser's `performance`); use `Date:now() / 1000`
  for timing. `os.time()` and `os.date()` work.
- `io`, `os.execute`, `os.remove`, and loading Lua modules from disk with `require`
  are not available (there is no file system in Overte's script engine). Load extra
  Lua files with `Lua.runUrl`.
- Fengari is an interpreter on top of V8: expect it to be several times slower than
  plain JS. Fine for behaviour and glue code, not for heavy per-frame math.

## Build and test

```sh
cd tools/lua-bridge
npm install
npm run build   # writes scripts/modules/lua.js
npm test        # runs the module in a bare V8 context with mocked Overte APIs
```

The test loads `lua.js` the way `ScriptManager::instantiateModule` does (CommonJS closure,
no `process`, no Node `require`, no `TextDecoder`) and runs both examples. It does not
replace a check inside a real Overte build.
