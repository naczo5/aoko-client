#pragma once
// Shared ImGui font atlas + style setup for both native bridges.

#include <windows.h>

#include <functional>
#include <string>

namespace aoko {
namespace ui {

// Loads the Aoko overlay face with the same file search order and embedded
// Manrope fallback in both bridges. `logSkippedInvalidFont` keeps 26.x's
// invalid-font log line without changing 1.8.9's silent skip.
void ConfigureOverlayImGuiFontAndStyle(HWND hwnd,
                                       const std::string& bridgeDir,
                                       bool logSkippedInvalidFont,
                                       bool legacyChromeMetrics,
                                       const std::function<void(const std::string&)>& log);

} // namespace ui
} // namespace aoko
