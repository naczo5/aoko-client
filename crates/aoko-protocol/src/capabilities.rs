//! Capability negotiation, ported from `Aoko/Core/BridgeCapabilities.cs`.
//!
//! The payload is four **string lists** of lowercase identifiers, never bitflags.
//! Both shipped bridges publish them as compile-time literals in
//! `bridge_capabilities.h`; the host normalises with `Trim().ToLowerInvariant()`
//! and compares case-insensitively.
//!
//! Two rules are load-bearing and come from the arbitration record:
//!
//! 1. `for_version_fallback` starts with the managed module and setting tables,
//!    including their historical quirks. The modern table also names AutoCrystal,
//!    Anchor Aura, AutoMace and Block In (195 modern / 147 legacy settings); Block In
//!    is also wired into the 1.8.9 bridge. A non-empty
//!    capabilities array replaces the fallback, so an older bridge that does not
//!    advertise a module will still disable its controls.
//!
//!    `state` is the one array kept in step with the bridges: `LEGACY_STATE_FIELDS`
//!    carries the managed list **plus** the three fields the 1.8.9 bridge started
//!    publishing (`fov`, `viewportwidth`, `viewportheight`), and
//!    `MODERN_STATE_FIELDS` carries the five position fields, the AutoCrystal
//!    fall/ground pair, and the AutoMace pulse the 26.x bridge writes on every
//!    full frame (`pitch`, `health`, `posX`, `posY`, `posZ`, `fallDistance`,
//!    `onGround`, `autoMaceSmashActive`). A field the bridge actually puts on the
//!    wire must not answer "unknown" before its handshake frame arrives
//!    (35 modern / 32 legacy state fields).
//! 2. Decoding is never gated on the `state` list (architecture decision 2).
//!    Capabilities gate writes and UI affordances, not deserialization.

use std::collections::HashSet;

use serde_json::Value;

/// Session/server command names as advertised in the `actions` array.
pub mod actions {
    /// Advertised action identifiers (`BridgeCapabilities.SupportsAction`).
    pub const ACCOUNT_GET_SESSION: &str = "account.getSession";
    pub const ACCOUNT_SET_SESSION: &str = "account.setSession";
    pub const ACCOUNT_RESTORE_SESSION: &str = "account.restoreSession";
    pub const SERVER_JOIN: &str = "server.join";

    /// Wire action names carried inside `accountCommand` / `serverCommand`.
    pub const GET_SESSION: &str = "getSession";
    pub const SET_SESSION: &str = "setSession";
    pub const RESTORE_SESSION: &str = "restoreSession";
    pub const JOIN: &str = "join";

    /// Every action both shipped bridges advertise, in emission order.
    pub const ALL: [&str; 4] = [
        ACCOUNT_GET_SESSION,
        ACCOUNT_SET_SESSION,
        ACCOUNT_RESTORE_SESSION,
        SERVER_JOIN,
    ];
}

pub const MODERN_MODULES: &[&str] = &[
    "autoclicker",
    "rightclick",
    "jitter",
    "clickinchests",
    "breakblocks",
    "aimassist",
    "triggerbot",
    "killaura",
    "speedbridge",
    "gtbhelper",
    "nametags",
    "nickhider",
    "closestplayer",
    "fightstatus",
    "chestesp",
    "cheststealer",
    "refill",
    "throwpot",
    "autoheal",
    "blockesp",
    "bedplates",
    "backtrack",
    "reach",
    "velocity",
    "autototem",
    "autorod",
    "automace",
    "autotool",
    "autocrystal",
    "anchoraura",
    "blockin",
    "clutch",
    "antidebuff",
    "hitdelayfix",
    "fireballwarning",
    "fastplace",
    "nohurtcam",
    "sprint",
    "tnttimer",
    "hitparticles",
    "jumpcircles",
    "wtap",
    "jumpreset",
    "hitselect",
    "trajectories",
    "murdermystery",
    "breakprogress",
    "radar",
    "playeresp",
    "pointers",
    "fullbright",
    "nojumpdelay",
    "freecam",
    "basefinder",
    "mascots",
    "pixelpartyassist",
    "hudeditor",
];

pub const MODERN_SETTINGS: &[&str] = &[
    "mincps",
    "maxcps",
    "left",
    "right",
    "rightmincps",
    "rightmaxcps",
    "rightblock",
    "breakblocks",
    "jitter",
    "clickinchests",
    "aimassistfov",
    "aimassistrange",
    "aimassiststrength",
    "aimassistpriority",
    "aimassistarea",
    "aimassistignoreteams",
    "aimassistignoreinvisible",
    "aimassistvisibleonly",
    "aimassistignorefriends",
    "aimassistfriends",
    "triggerbot",
    "triggerbotcooldownaware",
    "triggerbotmincooldownscale",
    "triggerbotonlycrit",
    "triggerbotreactionjitterms",
    "killaura",
    "killaurarange",
    "killauraaimrange",
    "killauraminturnspeed",
    "killauramaxturnspeed",
    "killauratargetmode",
    "killauraswitchdelayms",
    "killaurarandomization",
    "killauraclickmode",
    "killauramincps",
    "killauramaxcps",
    "killaurafov",
    "killaurarotmode",
    "killaurarequirepress",
    "killauraweaponsonly",
    "speedbridge",
    "speedbridgeblockonly",
    "speedbridgedelayms",
    "speedbridgeholdingshiftonly",
    "speedbridgelookingdownonly",
    "gtbhint",
    "gtbcount",
    "gtbpreview",
    "nametags",
    "nickhiderenabled",
    "nickhideralias",
    "closestplayerinfo",
    "fightstatus",
    "keybindfightstatus",
    "nametagshowhealth",
    "nametagshowarmor",
    "nametagshowhelditem",
    "nametaghidevanilla",
    "nametagopacity",
    "nametagsrange",
    "chestesp",
    "chesteprange",
    "cheststealerenabled",
    "cheststealerdelayms",
    "cheststealermenucheck",
    "cheststealertitlecheck",
    "cheststealercustomitemscheck",
    "cheststealerphysicalcheck",
    "refillenabled",
    "refilldelayms",
    "throwpotenabled",
    "throwpotmode",
    "throwpotmaxthrows",
    "throwpotintervalticks",
    "throwpotrequirelookdown",
    "keybindthrowpot",
    "autohealenabled",
    "autohealhealth",
    "autohealdelayms",
    "blockespenabled",
    "blockespboxes",
    "blockesp3d",
    "chestesp3d",
    "playeresp3d",
    "blockesptracers",
    "blockesphud",
    "blockespmaxcount",
    "blockesprange",
    "blockespblocks",
    "keybindblockesp",
    "bedplatesenabled",
    "bedplatesshowdistance",
    "bedplatesrange",
    "keybindbedplates",
    "backtrackenabled",
    "backtrackdelayms",
    "backtrackminrange",
    "backtrackmaxrange",
    "backtrackcooldownms",
    "backtrackretreatonly",
    "backtrackreleaseonhit",
    "backtrackweapononly",
    "backtrackshowposition",
    "reachenabled",
    "reachmin",
    "reachmax",
    "reachchance",
    "reachchancemode",
    "reachonlywhilesprinting",
    "reachdisableinwater",
    "reachverticalcheck",
    "velocityenabled",
    "velocityhorizontal",
    "velocityvertical",
    "velocitychance",
    "reloadmappingsnonce",
    "showmodulelist",
    "moduleliststyle",
    "modulelisteffects",
    "showlogo",
    "notificationsenabled",
    "notificationslevel",
    "guitheme",
    "keybindautoclicker",
    "keybindtriggerbot",
    "keybindspeedbridge",
    "keybindnametags",
    "keybindclosestplayer",
    "keybindchestesp",
    "keybindcheststealer",
    "keybindrefill",
    "autototemenabled",
    "autototemmode",
    "autototemhealth",
    "autototemelytra",
    "autototemdelay",
    "autototembehaviormode",
    "automaceenabled",
    "automaceminfalldistance",
    "automaceonlywithmace",
    "automacecooldownaware",
    "automacemincooldownscale",
    "automaceonceperfall",
    "keybindautomace",
    "blockinenabled",
    "blockindelayms",
    "keybindblockin",
    "clutchenabled",
    "clutchmindrop",
    "clutchautoselect",
    "clutchrestorelook",
    "clutchdamageonly",
    "clutchvoidonly",
    "clutchlethalfall",
    "clutchrequirebackwards",
    "clutchaimspeed",
    "clutchsnapbackdelayticks",
    "clutchsnapbackspeed",
    "clutchsidewaysonly",
    "clutchmaxblocks",
    "clutchblockselect",
    "clutchblockblacklist",
    "clutchrestoreslot",
    "clutchslotreturndelayticks",
    "keybindclutch",
    "autototemprediction",
    "autototempredictionmargin",
    "autototemoffhandmode",
    "autototemrefill",
    "autorodenabled",
    "autorodslotmode",
    "autorodverifyforcedslot",
    "autorodextensionticks",
    "autorodholdtoextend",
    "autorodskiponentity",
    "autorodswitchtoweapon",
    "autorodadaptiveextension",
    "autorodreleaseonhitmiss",
    "autorodprojectilemode",
    "autoroddelayvariation",
    "autorodcastdelayticks",
    "keybindautorod",
    "autocrystalenabled",
    "autocrystalmindamage",
    "autocrystalmaxselfdamage",
    "autocrystalplacerange",
    "autocrystalbreakrange",
    "autocrystaldelayticks",
    "autocrystalsequential",
    "autocrystalfaceplace",
    "autocrystalantisuicide",
    "autocrystalplayersonly",
    "autocrystalrotate",
    "autocrystalrotationmode",
    "autocrystalmaxrotationdegrees",
    "autocrystalobsidianbase",
    "anchorauraenabled",
    "anchorauratargetrange",
    "anchorauramindamage",
    "anchorauramaxselfdamage",
    "anchorauraplacerange",
    "anchoraurabreakrange",
    "anchorauradelayticks",
    "anchoraurarotate",
    "anchoraurarotationmode",
    "anchorauramaxrotationdegrees",
    "anchorauraantisuicide",
    "autotoolenabled",
    "autotoolswapweapon",
    "autotoolinstantswap",
    "autotoolswaptodelay",
    "autotoolswapback",
    "autotoolswapbackdelay",
    "autotoolrequiremousedown",
    "autotoolonlysneaking",
    "autotoolbedwarsmode",
    "keybindautotool",
    "antidebuffenabled",
    "hitdelayfixenabled",
    "fireballwarning",
    "fireballwarningbox",
    "fireballwarning3d",
    "fireballwarningarrow",
    "fireballwarningsound",
    "keybindfireballwarning",
    "fastplace",
    "keybindfastplace",
    "nohurtcam",
    "keybindnohurtcam",
    "sprint",
    "keybindsprint",
    "tnttimer",
    "hitparticles",
    "jumpcircles",
    "keybindtnttimer",
    "closestplayermode",
    "hitparticleshape",
    "hitparticlecount",
    "jumpcircleradius",
    "trajectoryglow",
    "closestplayerportrait",
    "tnttimerpulse",
    "keybindhitparticles",
    "keybindjumpcircles",
    "wtap",
    "wtapmode",
    "wtapchance",
    "wtapdelayticks",
    "wtapholdticks",
    "wtapcooldownticks",
    "wtaponlyonground",
    "wtapplayersonly",
    "wtaprequireweapon",
    "keybindwtap",
    "jumpreset",
    "keybindjumpreset",
    "hitselect",
    "keybindhitselect",
    "trajectories",
    "keybindtrajectories",
    "murdermystery",
    "keybindmurdermystery",
    "breakprogress",
    "keybindbreakprogress",
    "radar",
    "keybindradar",
    "playeresp",
    "keybindplayeresp",
    "pointers",
    "keybindpointers",
    "fullbright",
    "keybindfullbright",
    "nojumpdelay",
    "keybindnojumpdelay",
    "freecam",
    "freecamspeed",
    "freecamstaysneaking",
    "freecamdisableondamage",
    "freecamallowinteract",
    "freecamshowbody",
    "keybindfreecam",
    "basefinder",
    "basefinderrange",
    "basefinderminscore",
    "basefinderminspawndist",
    "basefinderignorenatural",
    "basefindercolumns",
    "basefindertracers",
    "basefinderhud",
    "basefindernotify",
    "basefindersavelog",
    "basefinderentities",
    "basefindertunnels",
    "basefinderpersist",
    "basefinderautortp",
    "basefinderrtpdelaysec",
    "keybindbasefinder",
    "mascots",
    "mascotaoko",
    "mascotalice",
    "mascotsize",
    "keybindmascots",
    "jumpresetchance",
    "jumpresetrandomize",
    "jumpresetdelayticks",
    "jumpresetholdms",
    "jumpresetcooldownticks",
    "jumpresetrequireforward",
    "jumpresetrequiresprinting",
    "jumpresetrequiretarget",
    "jumpresetrequireweapon",
    "jumpresetrequiremouse",
    "jumpresetrequireknockback",
    "pixelpartyassist",
    "pixelpartyscanradius",
    "pixelpartyautolook",
    "pixelpartyautowalk",
    "hudeditor",
];

pub const MODERN_STATE_FIELDS: &[&str] = &[
    "inworld",
    "actionbar",
    "holdingblock",
    "lookingatblock",
    "fov",
    "viewportwidth",
    "viewportheight",
    #[cfg(target_os = "linux")]
    "windowpid",
    #[cfg(target_os = "linux")]
    "windowfocused",
    #[cfg(target_os = "linux")]
    "cursorcaptured",
    "lookingatentity",
    "lookingatentitylatched",
    "breakingblock",
    "lookingatentityhurttime",
    "modulestatus",
    "automacesmashactive",
    "attackcooldown",
    "attackcooldownpertick",
    "falldistance",
    "onground",
    "killauraunavailablereason",
    "killaurahastarget",
    "killaurablocking",
    "clutchactive",
    "lastactionid",
    "lastactionresult",
    "statems",
    "cheststealerstate",
    "refillstate",
    // The five the 26.x bridge emits that the managed modern table omitted:
    // `{\"pitch\":…}`, `{\"health\":…}` and `{\"posX\":…,\"posY\":…,\"posZ\":…}` are written on
    // every full state frame (`bridge_261.cpp:19603-19617`, and `health`/`pos` beside them),
    // while `ModernCapabilitiesJson` advertises all five. A field the bridge actually puts on
    // the wire must not answer "unknown" before its handshake frame arrives — the same rule
    // `LEGACY_STATE_FIELDS` already follows for the 1.8.9 bridge, and the one
    // `pitch`-gated consumers (Pixel Party assist, SpeedBridge's look-down check) read.
    "pitch",
    "health",
    "posx",
    "posy",
    "posz",
    "pixelpartytargetfound",
    "pixelpartytargetyaw",
    "pixelpartytargetdist",
    "pixelpartyyawdelta",
    "hudlayout",
];

pub const LEGACY_MODULES: &[&str] = &[
    "autoclicker",
    "rightclick",
    "jitter",
    "clickinchests",
    "breakblocks",
    "aimassist",
    "killaura",
    "speedbridge",
    "gtbhelper",
    "nametags",
    "nickhider",
    "closestplayer",
    "fightstatus",
    "chestesp",
    "cheststealer",
    "refill",
    "throwpot",
    "autoheal",
    "blockesp",
    "bedplates",
    "backtrack",
    "reach",
    "velocity",
    "autorod",
    "autotool",
    "blockin",
    "clutch",
    "antidebuff",
    "hitdelayfix",
    "fireballwarning",
    "fastplace",
    "nohurtcam",
    "sprint",
    "tnttimer",
    "hitparticles",
    "jumpcircles",
    "wtap",
    "jumpreset",
    "hitselect",
    "trajectories",
    "murdermystery",
    "breakprogress",
    "radar",
    "playeresp",
    "pointers",
    "fullbright",
    "nojumpdelay",
    "freecam",
    "basefinder",
    "mascots",
    "pixelpartyassist",
    "hudeditor",
];

pub const LEGACY_SETTINGS: &[&str] = &[
    "mincps",
    "maxcps",
    "left",
    "right",
    "rightmincps",
    "rightmaxcps",
    "rightblock",
    "breakblocks",
    "jitter",
    "clickinchests",
    "aimassistfov",
    "aimassistrange",
    "aimassiststrength",
    "aimassistpriority",
    "aimassistarea",
    "aimassistignoreteams",
    "aimassistignoreinvisible",
    "aimassistvisibleonly",
    "aimassistignorefriends",
    "aimassistfriends",
    "killaura",
    "killaurarange",
    "killauraaimrange",
    "killauraminturnspeed",
    "killauramaxturnspeed",
    "killauratargetmode",
    "killauraswitchdelayms",
    "killaurarandomization",
    "killauraclickmode",
    "killauramincps",
    "killauramaxcps",
    "killaurafov",
    "killaurarotmode",
    "killaurarequirepress",
    "killauraweaponsonly",
    "speedbridge",
    "speedbridgeblockonly",
    "speedbridgedelayms",
    "speedbridgeholdingshiftonly",
    "speedbridgelookingdownonly",
    "nametags",
    "nickhiderenabled",
    "nickhideralias",
    "closestplayerinfo",
    "fightstatus",
    "keybindfightstatus",
    "nametagshowhealth",
    "nametagshowarmor",
    "nametagshowhelditem",
    "nametaghidevanilla",
    "nametagopacity",
    "nametagsrange",
    "chestesp",
    "chesteprange",
    "cheststealerenabled",
    "cheststealerdelayms",
    "cheststealermenucheck",
    "cheststealertitlecheck",
    "cheststealercustomitemscheck",
    "cheststealerphysicalcheck",
    "refillenabled",
    "refilldelayms",
    "throwpotenabled",
    "throwpotmode",
    "throwpotmaxthrows",
    "throwpotintervalticks",
    "throwpotrequirelookdown",
    "keybindthrowpot",
    "autohealenabled",
    "autohealhealth",
    "autohealdelayms",
    "blockespenabled",
    "blockespboxes",
    "blockesp3d",
    "chestesp3d",
    "playeresp3d",
    "blockesptracers",
    "blockesphud",
    "blockespmaxcount",
    "blockesprange",
    "blockespblocks",
    "bedplatesenabled",
    "bedplatesshowdistance",
    "bedplatesrange",
    "keybindbedplates",
    "backtrackenabled",
    "backtrackdelayms",
    "backtrackminrange",
    "backtrackmaxrange",
    "backtrackcooldownms",
    "backtrackretreatonly",
    "backtrackreleaseonhit",
    "backtrackweapononly",
    "backtrackshowposition",
    "reachenabled",
    "reachmin",
    "reachmax",
    "reachchance",
    "reachchancemode",
    "reachonlywhilesprinting",
    "reachdisableinwater",
    "reachverticalcheck",
    "velocityenabled",
    "velocityhorizontal",
    "velocityvertical",
    "velocitychance",
    "autorodenabled",
    "autorodslotmode",
    "autorodverifyforcedslot",
    "autorodextensionticks",
    "autorodholdtoextend",
    "autorodskiponentity",
    "autorodswitchtoweapon",
    "autorodadaptiveextension",
    "autorodreleaseonhitmiss",
    "autorodprojectilemode",
    "autoroddelayvariation",
    "autorodcastdelayticks",
    "keybindautorod",
    "autotoolenabled",
    "autotoolswapweapon",
    "autotoolinstantswap",
    "autotoolswaptodelay",
    "autotoolswapback",
    "autotoolswapbackdelay",
    "autotoolrequiremousedown",
    "autotoolonlysneaking",
    "autotoolbedwarsmode",
    "keybindautotool",
    "blockinenabled",
    "blockindelayms",
    "keybindblockin",
    "clutchenabled",
    "clutchmindrop",
    "clutchautoselect",
    "clutchrestorelook",
    "clutchdamageonly",
    "clutchvoidonly",
    "clutchlethalfall",
    "clutchrequirebackwards",
    "clutchaimspeed",
    "clutchsnapbackdelayticks",
    "clutchsnapbackspeed",
    "clutchsidewaysonly",
    "clutchmaxblocks",
    "clutchblockselect",
    "clutchblockblacklist",
    "clutchrestoreslot",
    "clutchslotreturndelayticks",
    "keybindclutch",
    "antidebuffenabled",
    "hitdelayfixenabled",
    "fireballwarning",
    "fireballwarningbox",
    "fireballwarning3d",
    "fireballwarningarrow",
    "fireballwarningsound",
    "keybindfireballwarning",
    "fastplace",
    "keybindfastplace",
    "nohurtcam",
    "keybindnohurtcam",
    "sprint",
    "keybindsprint",
    "tnttimer",
    "hitparticles",
    "jumpcircles",
    "keybindtnttimer",
    "closestplayermode",
    "hitparticleshape",
    "hitparticlecount",
    "jumpcircleradius",
    "trajectoryglow",
    "closestplayerportrait",
    "tnttimerpulse",
    "keybindhitparticles",
    "keybindjumpcircles",
    "wtap",
    "wtapmode",
    "wtapchance",
    "wtapdelayticks",
    "wtapholdticks",
    "wtapcooldownticks",
    "wtaponlyonground",
    "wtapplayersonly",
    "wtaprequireweapon",
    "keybindwtap",
    "jumpreset",
    "keybindjumpreset",
    "hitselect",
    "keybindhitselect",
    "trajectories",
    "keybindtrajectories",
    "murdermystery",
    "keybindmurdermystery",
    "breakprogress",
    "keybindbreakprogress",
    "radar",
    "keybindradar",
    "playeresp",
    "keybindplayeresp",
    "pointers",
    "keybindpointers",
    "fullbright",
    "keybindfullbright",
    "nojumpdelay",
    "keybindnojumpdelay",
    "freecam",
    "freecamspeed",
    "freecamstaysneaking",
    "freecamdisableondamage",
    "freecamallowinteract",
    "freecamshowbody",
    "keybindfreecam",
    "basefinder",
    "basefinderrange",
    "basefinderminscore",
    "basefinderminspawndist",
    "basefinderignorenatural",
    "basefindercolumns",
    "basefindertracers",
    "basefinderhud",
    "basefindernotify",
    "basefindersavelog",
    "basefinderentities",
    "basefindertunnels",
    "basefinderpersist",
    "basefinderautortp",
    "basefinderrtpdelaysec",
    "keybindbasefinder",
    "mascots",
    "mascotaoko",
    "mascotalice",
    "mascotsize",
    "keybindmascots",
    "jumpresetchance",
    "jumpresetrandomize",
    "jumpresetdelayticks",
    "jumpresetholdms",
    "jumpresetcooldownticks",
    "jumpresetrequireforward",
    "jumpresetrequiresprinting",
    "jumpresetrequiretarget",
    "jumpresetrequireweapon",
    "jumpresetrequiremouse",
    "jumpresetrequireknockback",
    "showmodulelist",
    "moduleliststyle",
    "modulelisteffects",
    "showlogo",
    "notificationsenabled",
    "notificationslevel",
    "guitheme",
    "keybindautoclicker",
    "keybindspeedbridge",
    "keybindnametags",
    "keybindclosestplayer",
    "keybindchestesp",
    "keybindcheststealer",
    "keybindrefill",
    "keybindblockesp",
    "pixelpartyassist",
    "pixelpartyscanradius",
    "pixelpartyautolook",
    "pixelpartyautowalk",
    "hudeditor",
];

/// State fields the 1.8.9 bridge publishes.
///
/// The managed list plus `fov`, `viewportwidth` and `viewportheight`: the legacy
/// bridge emits the camera FOV and the client-rect viewport it projects entities in
/// (`ReadCameraState18` and `GetClientRect` in `bridge.cpp`) on every state line, and
/// its own `capabilities` frame advertises all three, so the answer before that
/// frame arrives must not be "unknown" for a field that is already on the wire.
pub const LEGACY_STATE_FIELDS: &[&str] = &[
    "inworld",
    "actionbar",
    "holdingblock",
    "lookingatblock",
    "fov",
    "viewportwidth",
    "viewportheight",
    #[cfg(target_os = "linux")]
    "windowpid",
    #[cfg(target_os = "linux")]
    "windowfocused",
    #[cfg(target_os = "linux")]
    "cursorcaptured",
    "lookingatentity",
    "lookingatentitylatched",
    "breakingblock",
    "lookingatentityhurttime",
    "modulestatus",
    "attackcooldown",
    "attackcooldownpertick",
    "killauraunavailablereason",
    "killaurahastarget",
    "killaurablocking",
    "clutchactive",
    "lastactionid",
    "lastactionresult",
    "statems",
    "cheststealerstate",
    "refillstate",
    "pitch",
    "health",
    "posx",
    "posy",
    "posz",
    "pixelpartytargetfound",
    "pixelpartytargetyaw",
    "pixelpartytargetdist",
    "pixelpartyyawdelta",
    "hudlayout",
];

/// Capability set advertised by the connected bridge.
///
/// Every stored identifier is already trimmed and lowercased, so lookups are a
/// single hash probe for the common (already-lowercase) call site.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct BridgeCapabilities {
    modules: HashSet<Box<str>>,
    settings: HashSet<Box<str>>,
    state_fields: HashSet<Box<str>>,
    actions: HashSet<Box<str>>,
}

impl BridgeCapabilities {
    /// Empty set. Present so a caller can build up a payload for tests.
    #[must_use]
    pub fn empty() -> Self {
        Self::default()
    }

    /// Synthesises the capability set the host publishes before a
    /// `capabilities` frame arrives (and again after every disconnect).
    ///
    /// `1.21*` and `26.*` select the modern table; everything else, including an
    /// absent version, selects legacy. This mirrors `GameStateClient`, which
    /// starts with `ForVersionFallback("1.8.9")`. Module and setting ids follow the
    /// managed tables with modern additions; the legacy `state` list is the managed list plus the
    /// three fields its bridge publishes, as the module note records.
    #[must_use]
    pub fn for_version_fallback(injected_version: Option<&str>) -> Self {
        let version = injected_version.unwrap_or("").trim();
        let is_121 = !version.is_empty() && version.to_lowercase().starts_with("1.21");
        let is_261 = !version.is_empty() && version.to_lowercase().starts_with("26.");

        if is_121 || is_261 {
            Self {
                modules: build_set(MODERN_MODULES),
                settings: build_set(MODERN_SETTINGS),
                state_fields: build_set(MODERN_STATE_FIELDS),
                actions: build_action_set(),
            }
        } else {
            Self {
                modules: build_set(LEGACY_MODULES),
                settings: build_set(LEGACY_SETTINGS),
                state_fields: build_set(LEGACY_STATE_FIELDS),
                actions: build_action_set(),
            }
        }
    }

    #[must_use]
    pub fn module_count(&self) -> usize {
        self.modules.len()
    }

    #[must_use]
    pub fn setting_count(&self) -> usize {
        self.settings.len()
    }

    #[must_use]
    pub fn state_field_count(&self) -> usize {
        self.state_fields.len()
    }

    #[must_use]
    pub fn action_count(&self) -> usize {
        self.actions.len()
    }

    /// Module ids the bridge can drive.
    pub fn modules(&self) -> impl Iterator<Item = &str> {
        self.modules.iter().map(Box::as_ref)
    }

    /// Config key names the bridge advertises. Not identical to the keys it
    /// actually parses; see `WIRE_CONTRACT.md`.
    pub fn settings(&self) -> impl Iterator<Item = &str> {
        self.settings.iter().map(Box::as_ref)
    }

    /// State field names the bridge advertises.
    pub fn state_fields(&self) -> impl Iterator<Item = &str> {
        self.state_fields.iter().map(Box::as_ref)
    }

    /// Session/server command names the bridge advertises.
    pub fn actions(&self) -> impl Iterator<Item = &str> {
        self.actions.iter().map(Box::as_ref)
    }

    #[must_use]
    pub fn supports_module(&self, module_id: &str) -> bool {
        contains_normalized(&self.modules, module_id)
    }

    #[must_use]
    pub fn supports_setting(&self, setting_name: &str) -> bool {
        contains_normalized(&self.settings, setting_name)
    }

    #[must_use]
    pub fn supports_state_field(&self, field_name: &str) -> bool {
        contains_normalized(&self.state_fields, field_name)
    }

    /// Whether the bridge advertises a command such as `account.setSession`.
    /// Actions are not modules, settings, or state fields.
    #[must_use]
    pub fn supports_action(&self, action_name: &str) -> bool {
        contains_normalized(&self.actions, action_name)
    }

    /// Decodes a `capabilities` payload over `fallback`.
    ///
    /// Per-array rules: a missing or empty array inherits that array from the
    /// fallback. If all four are empty the whole payload is rejected and the
    /// fallback is kept. Non-string array elements are skipped rather than
    /// aborting the parse.
    #[must_use]
    pub fn from_payload(payload: &Value, fallback: &Self) -> Self {
        let modules = parse_string_array(payload.get("modules"));
        let settings = parse_string_array(payload.get("settings"));
        let state_fields = parse_string_array(payload.get("state"));
        let actions = parse_string_array(payload.get("actions"));

        if modules.is_empty()
            && settings.is_empty()
            && state_fields.is_empty()
            && actions.is_empty()
        {
            return fallback.clone();
        }

        Self {
            modules: inherit_if_empty(modules, &fallback.modules),
            settings: inherit_if_empty(settings, &fallback.settings),
            state_fields: inherit_if_empty(state_fields, &fallback.state_fields),
            actions: inherit_if_empty(actions, &fallback.actions),
        }
    }
}

fn inherit_if_empty(parsed: HashSet<Box<str>>, fallback: &HashSet<Box<str>>) -> HashSet<Box<str>> {
    if parsed.is_empty() {
        fallback.clone()
    } else {
        parsed
    }
}

/// Allocation-free membership test: the inverted string is only built when the
/// query is not already in canonical form.
fn contains_normalized(set: &HashSet<Box<str>>, query: &str) -> bool {
    let needs_normalizing = query
        .bytes()
        .any(|byte| byte.is_ascii_uppercase() || byte == b' ' || byte == b'\t');
    if !needs_normalizing {
        return set.contains(query);
    }

    let normalized = query.trim().to_lowercase();
    !normalized.is_empty() && set.contains(normalized.as_str())
}

fn build_set(values: &[&str]) -> HashSet<Box<str>> {
    let mut set = HashSet::with_capacity(values.len());
    for value in values {
        let normalized = value.trim().to_lowercase();
        if !normalized.is_empty() {
            set.insert(normalized.into_boxed_str());
        }
    }
    set
}

fn build_action_set() -> HashSet<Box<str>> {
    build_set(&actions::ALL)
}

/// A non-array node parses as empty, matching `ParseStringArray` in the host.
fn parse_string_array(node: Option<&Value>) -> HashSet<Box<str>> {
    let Some(Value::Array(items)) = node else {
        return HashSet::new();
    };

    let mut set = HashSet::with_capacity(items.len());
    for item in items {
        let Value::String(raw) = item else {
            continue;
        };
        let normalized = raw.trim().to_lowercase();
        if !normalized.is_empty() {
            set.insert(normalized.into_boxed_str());
        }
    }
    set
}
