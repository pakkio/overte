# Archived: alternative Lua engine (4 December 2026)

Saved for reference. **Nothing here is built, installed or run.**

- `files/`: new files, at the paths they had in the source tree. It holds two things:
  a native Lua 5.4 engine (`ScriptEngineLua`) and a Fengari bridge that runs Lua inside JavaScript.
- `existing-files.patch`: the changes to existing files. It applies to commit
  `3b8f0feff1`, not to the current master.

Master has its own Lua support in `libraries/script-engine/src/native/`, with a different API.

## Before reusing the native engine

It must not run scripts from the network as it is:

- `load` and `luaL_loadbuffer` accept bytecode, which can be used to escape the sandbox.
- There is no time limit: `abortEvaluation()` sets a flag that nothing reads.
- There is no memory limit.
