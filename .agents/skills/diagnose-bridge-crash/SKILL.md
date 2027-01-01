---
name: diagnose-bridge-crash
description: >-
  Troubleshooting and root-cause analysis runbook for JVM crashes, JNI faults,
  hook failures, and rendering segmentation faults in McInjector bridges (1.8.9 and 26.1/1.21).
  Use when the game crashes upon injection, during gameplay, or when bridge logs report failures.
---

# Diagnosing Native Bridge & JVM Crashes

Locate logs first, then match the `hs_err` frame to a known JNI or renderer
signature. Mapping misses must fail open; they are not crashes.

---

## 1. Crash log discovery order

### Step 1: Bridge debug logs

Look beside the loaded DLL for `bridge_debug.log` (1.8.9) or
`bridge_261_debug.log` (1.21.x and 26.x). On Windows, the host writes
`logs\aoko.log` beside the executable (`%AppData%\Aoko\logs\aoko.log` only when
that directory is not writable). Use `RUST_LOG=debug` for more host detail.

Note two log pitfalls before trusting timestamps or timings:

- `bridge.cpp`'s `MainThread started | built <date> <time>` banner uses `__DATE__`/`__TIME__`, so it reflects when `bridge.cpp` was last compiled (incremental builds may skip it when only other TUs change).
- In `aoko.log`, `parse≈969ms/s` includes blocking wait time in `crates/aoko-core/src/runtime/ingest/pump.rs` (`client.pump()`), so high `parse` ms/s reflects idle socket waiting rather than CPU saturation.

Correlate the loaded DLL, game version and last observed action with the fault.
Use action history only if the tested build actually provides it. Keep raw dumps,
tokens and session data out of [known bugs](../../../docs/known-bugs.md).
Record a sanitized frame, reproducer and confidence level there for new findings.

### Step 2: JVM crash dumps (`hs_err_pid*.log`)

Search Lunar’s working directory, `%USERPROFILE%\.lunarclient\`, `%TEMP%`, and
the user profile. Newest file wins.

```powershell
Get-ChildItem "$env:USERPROFILE\.lunarclient", "$env:TEMP", "$env:USERPROFILE" -Filter "hs_err_pid*.log" -Recurse -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending | Select-Object -First 5 FullName, LastWriteTime
```

Also look beside the Lunar/Minecraft process cwd (often under
`%USERPROFILE%\.lunarclient\offline\` or the instance folder).

### Step 3: Read the dump

In `hs_err_pid*.log` note:

* `EXCEPTION_ACCESS_VIOLATION` / `0xC0000005` vs Java `EXCEPTION_ACCESS_VIOLATION` in a JNI stub
* **Problematic frame** — `bridge.dll` / `bridge_261.dll` vs `jvm.dll` vs `lwjgl` / `vulkan-1`
* Current thread name (Client thread vs named worker vs render)
* `JNI local refs table full` in the event or nearby log line

A crash in `jni_CallObjectMethod` / `jni_GetObjectField` almost always means a
pending Java exception or a stale local/global ref, not a “bad mapping string.”

---

## 2. Common signatures

### A. Access violation in `bridge*.dll` / JNI stubs

* **Unhandled Java exception:** `ExceptionCheck` + `ExceptionClear` before the next JNI call.
* **Stale local ref:** re-fetch each tick, or `NewGlobalRef` if it must survive frames.
* **Cross-thread `JNIEnv*`:** attach the worker; never cache the env pointer.

### B. Local reference table overflow

Loops over entities, chunks, or packets without `DeleteLocalRef` /
`PushLocalFrame` / `PopLocalFrame`.

### C. Thread not attached

```cpp
JNIEnv* env = nullptr;
jint res = g_jvm->GetEnv((void**)&env, JNI_VERSION_1_8);
if (res == JNI_EDETACHED) {
    g_jvm->AttachCurrentThread((void**)&env, nullptr);
}
```

Do not run packet dispatch or gameplay mutation on `wglSwapBuffers` /
`vkQueuePresentKHR`. Cache IDs there; mutate on tick / attached workers.
See packet-and-call-hygiene.

### D. Vulkan vs OpenGL (Lunar 26.2+)

Both present paths must not initialize ImGui. `RenderBackend_GetActiveKind()`
in `render_backend.cpp`; first present wins. Kill-switch:
`AOKO_BRIDGE261_VULKAN=0`.

Minecraft 26.3 replaced GLFW with SDL3 (window class `SDL_app`, not `GLFW30`). The
overlay locates the game window via `RenderBackend_FindGameWindow()`; a log line
`Game window located: class=...` confirms it. If it never appears, the overlay
has no window and nothing renders.

On 1.8.9 Polydium Vulkan, never call `GetWindowTextA` (or other synchronous
`WM_*` queries) inside `PresentThread` / `RenderBackend_FindGameWindow()`: it
AB-BA deadlocks against Minecraft's `Client thread` waiting inside
`PresentThread.await()` (5 s timeout).

If `node scripts/build-release.mjs` fails to rename `dist\Aoko` with `EBUSY`,
close `Aoko.exe` and Minecraft first so running binaries and injected DLLs
release their locks.

### E. Mapping / Yarn-Mojmap miss (not a crash)

Unresolved class/method/field → skip the feature and log. Returning a null
`jclass` into `GetMethodID` without a check **is** a crash. Yarn names first,
then Mojmap, in `bridge_261.cpp`.

---

## 3. Diagnostics checklist

- [ ] Latest `hs_err` problematic frame and module identified
- [ ] Bridge log tail around the crash timestamp
- [ ] JNI calls guarded; locals released in loops
- [ ] `JNIEnv*` only on the attached thread that created it
- [ ] Missing maps fail open instead of calling JNI on null IDs
- [ ] Renderer arbitration / Vulkan kill-switch checked if the frame is in present
