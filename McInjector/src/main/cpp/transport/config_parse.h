#pragma once
// transport/config_parse.h
// Shared config-parser blocks proven identical between bridge.cpp and
// bridge_261.cpp. Per-bridge spellings, defaults and clamps stay in the bridges.

#include "bridge_config.h"
#include "hud_layout.h"
#include "json_config_reader.h"

#include <string>

namespace lc {
namespace transport {

// Shared module toggles, settings and keybinds with identical semantics on both
// bridges. Per-bridge spellings, defaults and cancel side effects stay local.
void ApplySharedConfig(lc::SharedConfig& config,
                       const lc::SimpleJsonConfigReader& reader);

// KillAura settings shared verbatim by both bridges (SharedConfig fields).
void ApplyKillAuraConfig(lc::SharedConfig& config,
                         const lc::SimpleJsonConfigReader& reader);

// perfDiagnostics boolean is accepted by both bridges with the same semantics.
void ApplyPerfDiagnosticsConfig(const lc::SimpleJsonConfigReader& reader);

// Reconciles HUD editor active/grabbed state and layout snapshot from a config
// line. Caller holds hudEditorMutex then configMutex (HUD -> config order).
void ReconcileHudLayoutConfig(const std::string& line, bool hudEditorEnabled,
                              lc::HudEditorState& editor, lc::HudLayout& layout);

} // namespace transport
} // namespace lc
