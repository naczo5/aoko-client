#include "overlay_font.h"

#include "imgui.h"
#include "mc_overlay_font.h"
#include "jni_core/text.h"

#include <fstream>
#include <vector>

namespace aoko {
namespace ui {

static bool FontFileExists(const std::string& path) {
    std::ifstream f(path.c_str(), std::ios::binary);
    return f.good();
}

void ConfigureOverlayImGuiFontAndStyle(HWND hwnd,
                                       const std::string& bridgeDir,
                                       bool logSkippedInvalidFont,
                                       bool legacyChromeMetrics,
                                       const std::function<void(const std::string&)>& log) {
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    float dpiScale = 1.0f;
    UINT dpi = 96;
    HMODULE hUser32 = GetModuleHandleA("user32.dll");
    if (hUser32) {
        typedef UINT (WINAPI* FnGetDpiForWindow)(HWND);
        FnGetDpiForWindow fn = (FnGetDpiForWindow)GetProcAddress(hUser32, "GetDpiForWindow");
        if (fn && hwnd) dpi = fn(hwnd);
    }
    dpiScale = (dpi > 0) ? ((float)dpi / 96.0f) : 1.0f;
    if (dpiScale < 0.75f) dpiScale = 0.75f;
    if (dpiScale > 2.5f) dpiScale = 2.5f;

    io.Fonts->Clear();
    ImFontConfig fontCfg;
    fontCfg.RasterizerDensity = 1.0f;
    fontCfg.SizePixels = 16.0f * dpiScale;
    fontCfg.OversampleH = 3;
    fontCfg.OversampleV = 2;
    fontCfg.PixelSnapH = true;

    ImFont* loadedFont = nullptr;
    // Prefer the Aoko overlay face (Manrope Medium, OFL); Minecraftia remains
    // the compatibility fallback for older installs that do not ship Data\.
    std::vector<std::string> fontCandidates = {
        bridgeDir + "/Manrope-Medium.ttf",
        bridgeDir + "\\manrope-medium.ttf",
        bridgeDir + "\\Data\\Manrope-Medium.ttf",
        bridgeDir + "\\Data\\manrope-medium.ttf",
        bridgeDir + "\\minecraftia.ttf",
        bridgeDir + "\\Minecraftia.ttf",
        bridgeDir + "\\Data\\minecraftia.ttf",
        bridgeDir + "\\Data\\Minecraftia.ttf",
        "C:\\Windows\\Fonts\\minecraftia.ttf",
        "C:\\Windows\\Fonts\\Minecraftia.ttf"
    };

    for (const std::string& fontPath : fontCandidates) {
        if (!FontFileExists(fontPath)) continue;
        if (!lc::IsLikelyFontBinary(fontPath)) {
            if (logSkippedInvalidFont && log) {
                log("Skipping invalid font file (not binary TTF/OTF): " + fontPath);
            }
            continue;
        }
        loadedFont = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), fontCfg.SizePixels, &fontCfg);
        if (loadedFont) {
            if (log) log("Loaded ImGui font: " + fontPath);
            break;
        }
    }
    if (!loadedFont) {
        // The packaged zip carries only aoko.exe and the two bridge DLLs, so every
        // candidate above - all relative to the bridge directory - misses and the HUD
        // falls back to the face compiled into the DLL. The file lookup stays first
        // so an install can still override it.
        ImFontConfig embeddedCfg = fontCfg;
        // Static storage in mc_overlay_font.h outlives the atlas, and ImGui 1.92
        // keeps font sources alive for the atlas' whole lifetime: never let the
        // atlas free a .rdata pointer.
        embeddedCfg.FontDataOwnedByAtlas = false;
        loadedFont = io.Fonts->AddFontFromMemoryTTF(
            const_cast<unsigned char*>(lc::kOverlayFontTtf),
            lc::kOverlayFontTtfSize,
            embeddedCfg.SizePixels,
            &embeddedCfg);
        if (loadedFont) {
            if (log) log("Loaded embedded overlay font: Manrope Medium");
        } else {
            io.Fonts->AddFontDefault(&fontCfg);
            if (log) log("No overlay font found (Manrope/Minecraftia), using default ImGui font.");
        }
    }

    io.FontGlobalScale = 1.0f;
    ImGuiStyle& st = ImGui::GetStyle();
    if (legacyChromeMetrics) {
        st.WindowRounding = 0.0f;
        st.ChildRounding = 0.0f;
        st.FrameRounding = 2.0f;
        st.GrabRounding = 2.0f;
        st.ScrollbarRounding = 0.0f;
    }
    st.ScaleAllSizes(dpiScale);
}

} // namespace ui
} // namespace aoko
