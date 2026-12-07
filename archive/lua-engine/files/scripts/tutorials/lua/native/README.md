# Native Lua scripts

These scripts need an Overte built with the native Lua 5.4 engine (`ScriptEngineLua`). The
scripts in the folder above use the Fengari bridge instead, which runs in stock Overte.

Overte picks the engine from the file name: a script URL ending in `.lua` (query string and
fragment ignored) runs in Lua, and anything else runs in JavaScript. This holds for client
scripts, Agent scripts, and entity scripts (`script` and `serverScripts`).

## Differences from JavaScript

- **Calls:** `Entities.addEntity(props)` and `Entities:addEntity(props)` both work.
- **Values:** `nil` is JavaScript `undefined`, and the global `null` is JavaScript `null`.
  Arrays are 1-based tables: element 0 of a JavaScript array is `t[1]`.
- **Vectors:** they are tables with `x`, `y`, `z`. `v.red` and `v[1]` also work.
- **Signals:** connect with `Script.update.connect(fn)`, or `connect(obj, method)` to receive
  `obj` as `self`. Use `disconnect` the same way.
- **Entity scripts:** the file returns a table of handlers, or a function that returns one.
  Handlers are called as methods: `function Handlers:preload(entityID)`.
- **JSON:** `JSON.stringify(value)` and `JSON.parse(text)`.
- **Sandbox:** there is no `io`, `dofile`, `loadfile`, `require` of files, `os.execute` or
  `os.remove`, and only `debug.traceback` is kept.

## Not yet supported

- `Script.include` and `Script.require` of Lua files.
- Plain C++ functions attached to an object, such as `Entities.getMultipleEntityProperties`,
  in entity scripts. Scripting objects themselves are shared.
