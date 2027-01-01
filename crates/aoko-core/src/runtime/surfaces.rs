use crate::runtime::foreground::ForegroundGated;
use crate::runtime::sense::NoInjection;
use aoko_platform::CapabilityReport;
use aoko_platform::InputBackend;
use aoko_platform::WindowInspector;
use std::sync::Arc;

/// Why a synthetic action is refused when this session has no platform input backend.
///
/// The classification, not the reason: `aoko_platform::PlatformError::unsupported` is what the
/// loop bodies treat as "this action cannot happen here", and
/// [`crate::runtime::select_loop_surfaces`] logs the capability that caused it.
pub(crate) const NO_INJECTION: &str = "this session has no platform injection backend";

/// Injection refused: the session cannot synthesise clicks, keys or movement.
const REFUSED_SYNTHESIS: &str = "automation loops run without platform injection: \
     CapabilityReport::input_synthesis is false, so this session cannot synthesise a click, \
     a key press or relative movement";

/// Injection refused: the session cannot sample the current pointer and key state.
///
/// Separate from [`REFUSED_SYNTHESIS`] on purpose: a session can move the pointer and not see
/// whether a button is down (`input_observation` without `pointer_state_sampling` on Wayland),
/// and a hold guard reading "not held" from a backend that cannot see the button would fire
/// clicks nobody asked for.
const REFUSED_SAMPLING: &str = "automation loops run without platform injection: \
     CapabilityReport::pointer_state_sampling is false, so a hold guard cannot tell whether \
     a trigger is down";

/// Window sense refused: the session cannot see windows at all.
const REFUSED_WINDOWS: &str = "automation loops read no window state: \
     CapabilityReport::window_inspection is false, so no foreground window can be asked \
     which process is focused";

/// Injection refused because the guard that makes it safe has nothing to read.
///
/// The gate is [`game_is_foreground`], and it reads the foreground window. Without that
/// surface a synthetic click could land in whatever window happens to be in front, so the
/// session keeps the refusing backend rather than injecting blind.
const REFUSED_INJECTION_WITHOUT_WINDOWS: &str = "automation loops run without platform \
     injection: CapabilityReport::window_inspection is false, so the game cannot be confirmed \
     foreground before a synthetic action";

/// One platform surface, either reachable or refused with the reasons.
///
/// The variant is the choice: `Platform` means the loops may reach the platform service, and
/// `Refused` carries one line per missing capability rather than a bare `false`, because the
/// reason is what the log, the user-facing report and the tests all need.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Surface {
    /// The session supports this surface; the service is built when the loops start.
    Platform,
    /// The session does not support it, for these capabilities.
    Refused(Vec<&'static str>),
}

/// What the platform allows the automation loops to touch.
///
/// Two surfaces, decided separately: injection is synthetic input, window sense is reading focus
/// and the cursor. Window sense stands alone — a session can inspect windows and inject nothing
/// (X11 without `uinput`) — but injection does not: it is gated on the game being confirmed
/// foreground, so a session without window inspection keeps the refusing backend.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LoopSurfaces {
    /// Whether synthetic input may go through the platform's `InputBackend`.
    pub injection: Surface,
    /// Whether focus and cursor visibility may come from the platform's `WindowInspector`.
    pub windows: Surface,
}

/// Chooses the platform surfaces the automation loops get, from one capability report.
///
/// This is the whole decision, over nothing but a [`CapabilityReport`]: no machine is read, no
/// service is built and no clock or window is touched, so a test answers it directly and
/// [`crate::runtime::Runtime`] has nothing left to choose. `start_loops` is the only caller,
/// through `platform_surfaces`; no caller anywhere picks a backend by hand.
///
/// Injection needs three capabilities. `input_synthesis` is what moves and clicks,
/// `pointer_state_sampling` is what a hold guard reads before it treats a trigger as down, and
/// `window_inspection` is what `game_is_foreground` reads before every acting call. A backend
/// that can click and cannot see the button is worse than one that refuses, because the loop
/// cannot tell "held" from "not held"; and a backend that can click without confirming the
/// foreground is worse than both, because the click can land in an editor.
#[must_use]
pub fn select_loop_surfaces(capabilities: &CapabilityReport) -> LoopSurfaces {
    let injection_refusals: Vec<&'static str> = [
        (!capabilities.input_synthesis).then_some(REFUSED_SYNTHESIS),
        (!capabilities.pointer_state_sampling).then_some(REFUSED_SAMPLING),
        (!capabilities.window_inspection).then_some(REFUSED_INJECTION_WITHOUT_WINDOWS),
    ]
    .into_iter()
    .flatten()
    .collect();

    let injection = if injection_refusals.is_empty() {
        Surface::Platform
    } else {
        Surface::Refused(injection_refusals)
    };

    let windows = if capabilities.window_inspection {
        Surface::Platform
    } else {
        Surface::Refused(vec![REFUSED_WINDOWS])
    };

    LoopSurfaces { injection, windows }
}

/// Builds the two platform surfaces that [`select_loop_surfaces`] allows.
///
/// `aoko_platform::default_services` is called only when at least one surface is reachable, so
/// a headless runtime and every test reach no platform service at all: the controller's default
/// report refuses both. Each refusal is logged once — no injection at `warn`, because the loops
/// run and cannot act, and no window sense at `info`, because the loops still act on the
/// conservative sense.
///
/// The reachable surfaces are the platform's own implementations, not wrappers: nothing in this
/// crate re-implements an input call or a window query. The one addition is the gate —
/// `ForegroundGated` refuses an acting call the platform backend would have performed, which is
/// a safety condition rather than a second implementation of the call.
///
/// Building a reachable surface is also where the process-wide input hook is installed on
/// Windows, for the reason spelled out at the call: the backend observes nothing until someone
/// installs it, and this is the one place a session decides it can reach the platform.
///
/// `store` is the session's state store, and it goes into [`ForegroundGated`] so the gate reads
/// the injected target pid per acting call — the one fact that tells two Minecraft windows apart
/// ([`crate::runtime::foreground::game_is_foreground`]).
pub(crate) fn platform_surfaces(
    surfaces: &LoopSurfaces,
    store: Arc<crate::app::StateStore>,
) -> (Arc<dyn InputBackend>, Option<Arc<dyn WindowInspector>>) {
    let mut input: Arc<dyn InputBackend> = Arc::new(NoInjection(None));
    let mut windows: Option<Arc<dyn WindowInspector>> = None;

    for reason in surfaces.injection.refusals() {
        tracing::warn!("{reason}");
    }
    for reason in surfaces.windows.refusals() {
        tracing::info!("{reason}");
    }

    if !surfaces.injection.is_platform() && !surfaces.windows.is_platform() {
        return (input, windows);
    }

    let services = aoko_platform::default_services();
    // The observation hook has no other installer: `WindowsInputBackend::new` only reads a
    // queue, so a session that never installs the hook is a session whose queue stays empty and
    // whose module keybinds are all dead. The hooks live on their own dedicated
    // `aoko-input-hooks` thread, which `install_hooks` spawns and pumps; this thread only
    // asks for the install.
    #[cfg(windows)]
    {
        if let Err(error) = aoko_platform::install_hooks() {
            tracing::warn!(
                %error,
                "the global input hook could not be installed: module keybinds will not fire"
            );
        }
    }
    if surfaces.windows.is_platform() {
        windows = Some(Arc::from(services.windows));
        #[cfg(target_os = "linux")]
        if services.capabilities.session == aoko_platform::SessionKind::Wayland {
            windows = Some(Arc::new(super::wayland::GameWindow(Arc::clone(&store))));
        }
    }
    if surfaces.injection.is_platform() {
        match windows.as_ref() {
            // The decision refuses injection without window inspection, so a reachable
            // injection surface always has the guard it needs.
            Some(window_surface) => {
                input = Arc::new(ForegroundGated {
                    platform: Arc::from(services.input),
                    windows: Arc::clone(window_surface),
                    store,
                });
            }
            None => tracing::warn!(
                "platform injection selected without a window surface; keeping the refusing backend"
            ),
        }
    } else if services.capabilities.session == aoko_platform::SessionKind::Wayland
        && services.capabilities.input_observation
    {
        input = Arc::new(NoInjection(Some(services.input)));
    }
    (input, windows)
}

impl Surface {
    /// Whether the loops may reach the platform for this surface.
    #[must_use]
    pub fn is_platform(&self) -> bool {
        matches!(self, Self::Platform)
    }

    /// The refusals, empty when the surface is reachable.
    #[must_use]
    pub fn refusals(&self) -> &[&'static str] {
        match self {
            Self::Platform => &[],
            Self::Refused(reasons) => reasons,
        }
    }
}
