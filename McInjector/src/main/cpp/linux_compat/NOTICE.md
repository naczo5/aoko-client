# Linux bridge sources

The compatibility headers, parts of the POSIX adapters in platform.cpp and
the ImGui input adapter derive from [xm999n's Linux port](https://github.com/xm999n/aoko-client/tree/87b422b9a637bd3cbb83cc83d5337bf59b87dbd5/McInjector/src/main/cpp/linux_compat),
under the GNU GPL v3. See LICENSE. Aoko uses runtime native injection,
native OpenGL/Vulkan hooks and in-process window observation; the fork's
X11 global input, external window tracking and Avalonia UI are excluded.

## HDE64 (via vendored MinHook)

Linux inline hooking reuses the vendored `hde64` x86_64 length disassembler
from `McInjector/src/main/cpp/imgui/minhook_src/hde/` (BSD-2-Clause / MinHook).
