# AGENTS.md — Libtool 1.0-dev

Project instructions for any AI coding agent working in this folder.
opencode loads this file automatically from the working directory
(plus the global `~/.config/opencode/AGENTS.md`); keep it current.

## Project
- Libtool 1.0-dev: ImGui + IL2CPP modding tool for Android (Unity games).
  Clean-copy rebuild of Libtool 0.9.8, C++20 native lib (`libTool.so`)
  + a thin Java UI layer (`imgui.il2cpp.tool`).
- Build: Gradle + CMake (NDK 25, `app/src/main/jni/CMakeLists.txt`).
  Do NOT add Gradle dependencies without asking.
  Do NOT bundle large binaries into the APK (opencode is downloaded
  on-demand by `OpencodeInstaller.java`, never bundled).

## Rules (standing)
- NEVER break a hook that already works. If a hook is fragile, say so
  instead of "fixing" it silently.
- Patches ONLY through the `Patcher` class (`movBool` / `movInt32` /
  `movFloat` / `ret` + `patch()`). Never hand-write raw bytes into
  game memory, and never patch a method that is currently hooked.
- UI text in English. Keep changes minimal and focused on the task.
- User-visible UI: prefer real assets / generated images over stacked
  code-drawn shapes; every element class (buttons, dialogs, typography)
  must rise together — never polish only the hero panel.
- After editing, verify with a real build/run when possible and state
  plainly what you could NOT verify. Never claim a build passed
  without running it.

## Layout
- `app/src/main/jni/Main.cpp` — menu + tabs (Tools/Tracer/Dumper/Settings/Lua/AI Agent).
- `app/src/main/jni/Tool/` — Tool/ClassesTab (class browser, call, patch),
  Patcher, LuaRunner, AiAgent, Util (FileWriter/FileReader -> persistentDataPath).
- `app/src/main/jni/Tool/ModMenu/` (Agent A) — generated `main.cpp` from the
  Mod Menu Generator; generated code is an output, not hand-edited source.
- `app/src/main/jni/Il2cpp/` — IL2CPP runtime wrappers: `FindClass`,
  `FindMethod`, `RuntimeInvokeConvertArgs`, `GC::FindObjects`, `NewString`.
- `app/src/main/jni/lua/` — vendored Lua 5.4.7 (library only; `lua.c` /
  `luac.c` deliberately excluded — see `lua/README-LUA.txt`).
- `app/src/main/java/imgui/il2cpp/tool/` — MainActivity, OpencodeInstaller
  (on-demand opencode download), AiAgentConfig (API key storage).

## Lua (in-app scripting)
- Global table `tool`: `log` / `findClass` / `getMethods` / `call` /
  `patchReturnTrue` / `restorePatch` (see `Tool/LuaRunner.h`).
- Instance methods run against the first live object from
  `GC::FindObjects`; if none exists, `tool.call` returns nil and logs
  "no live instance" — never invent an instance.
- Scripts persist at `<persistentDataPath>/lua_script.lua`.

## AI agent (this file's consumer)
- Default agent: opencode 2.4.2 (arm64 CLI, installed on-demand).
  Headless: `opencode run --model <provider/model> "<prompt>"` from the
  working directory, so this file + `opencode.json` are picked up.
- Custom provider: declare it in `opencode.json` (`providers.<name>`,
  `package: "@opencode/ai/providers/openai-compatible"`,
  `options.baseURL`, models listed under `models`). API key is NEVER
  written into `opencode.json` — use `{env:LIBTOOL_AI_API_KEY}`.
- Local AI: Ollama / llama.cpp server at `http://127.0.0.1:11434/v1`,
  or a binary picked from storage (copied to app-private `local-ai/`).
- API key storage: app-private SharedPreferences only
  (`AiAgentConfig`, key `libtool_ai_api_key`). Never log it, never put
  it in a file, never paste it into a prompt.

## Verification checklist (before reporting done)
- [ ] Code compiles conceptually against the headers it includes
      (no NDK on this dev VM — state that the build is unverified if so).
- [ ] No new Gradle / CMake dependency was added silently.
- [ ] No hook or patch path was changed unless the task asked for it.
- [ ] Anything unverified is listed as unverified, with the exact
      command that would verify it on-device.
