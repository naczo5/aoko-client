// Every setting a card renders, with the wording and bounds the managed tab used.
//
// The keys are `updateProfile` patch keys (`ProfileDocument`), so a control's value comes from
// `bootstrap().profile` and a change is one `{ key: value }` patch that Rust clamps. The labels,
// units, bounds and hints are the ones in `dev:Aoko/MainWindow.xaml` — the slider `Minimum` /
// `Maximum` / `TickFrequency` triples and the `TextBlock` captions beside them — because those
// bounds were the only place they existed and a card without them is a card with invented limits.
//
// `enum` options are the managed `ComboBoxItem` contents in order, which is why
// `randomizationMode` reads Basic / Medium / Advanced instead of 0 / 1 / 2.

import type { BridgeStatus } from '../ipc/contract';

export interface SettingOption {
  readonly value: number | string;
  readonly label: string;
}

export interface Setting {
  /** `updateProfile` patch key. */
  readonly key: string;
  readonly label: string;
  readonly kind: 'slider' | 'select' | 'checkbox' | 'text';
  readonly min?: number;
  readonly max?: number;
  readonly step?: number;
  readonly options?: readonly SettingOption[];
  /** Suffix on the displayed value, e.g. `%`, `ms`, `chunks`. */
  readonly unit?: string;
  /** The line under the control: what it does, in the managed wording. */
  readonly hint?: string;
  /** Why this control cannot be used in this build. Rendered as a tooltip and a chip. */
  readonly disabledReason?: string;
}

const label = (value: string | number, unit?: string): string =>
  unit === undefined ? String(value) : `${value} ${unit}`;

/** A slider with the managed bounds and the unit rendered beside the number. */
function slider(
  key: string,
  text: string,
  min: number,
  max: number,
  step: number,
  unit?: string,
  hint?: string,
): Setting {
  return { key, label: text, kind: 'slider', min, max, step, unit, hint };
}

function select(
  key: string,
  text: string,
  options: readonly SettingOption[],
  hint?: string,
): Setting {
  return { key, label: text, kind: 'select', options, hint };
}

function toggle(key: string, text: string, hint?: string): Setting {
  return { key, label: text, kind: 'checkbox', hint };
}

function text(key: string, caption: string, hint?: string): Setting {
  return { key, label: caption, kind: 'text', hint };
}

const RANDOMIZATION: readonly SettingOption[] = [
  { value: 0, label: 'Basic' },
  { value: 1, label: 'Medium' },
  { value: 2, label: 'Advanced' },
];

const SLOT_MODES: readonly SettingOption[] = [
  { value: 0, label: 'Auto' },
  ...Array.from({ length: 9 }, (_, index) => ({ value: index + 1, label: `Slot ${index + 1}` })),
];

export const ADAPTIVE_AIM_SETTINGS: readonly Setting[] = [
  toggle('aimAssistRemember', 'Save learning with profile', 'Keep correction speeds and sample counts on normal saves and exit. Turning this off clears them from the working profile.'),
  toggle('aimAssistLearning', 'Learn from my mouse', 'Pause to keep the current response without updating it.'),
  slider('aimAssistInfluence', 'Learned influence', 0, 100, 5, '%', 'How closely assistance follows your usual correction speed.'),
  slider('aimAssistVertical', 'Vertical assist', 0, 100, 5, '%', 'Set to zero to control pitch yourself.'),
];

/** Settings for one module card, keyed by catalog id. */
export const MODULE_SETTINGS: Record<string, readonly Setting[]> = {
  autoclicker: [
    slider('minCPS', 'Min CPS', 1, 25, 1, undefined, 'Slowest click in the randomised window.'),
    slider('maxCPS', 'Max CPS', 1, 25, 1, undefined, 'Fastest click in the randomised window.'),
    select(
      'randomizationMode',
      'Randomization',
      RANDOMIZATION,
      'Basic is uniform inside the CPS window, Medium clusters around the middle, Advanced adds humanized bursts, drift and fatigue.',
    ),
  ],
  rightclick: [
    slider('rightMinCPS', 'Right Min CPS', 1, 25, 1),
    slider('rightMaxCPS', 'Right Max CPS', 1, 25, 1),
    toggle('rightClickOnlyBlock', 'Only when holding block'),
  ],
  aimassist: [
    slider('aimAssistFov', 'FOV', 1, 180, 1, '°', 'Total cone width around the crosshair. Only players inside are considered.'),
    slider('aimAssistRange', 'Range', 1, 12, 0.5, 'blocks'),
    slider('aimAssistStrength', 'Strength', 1, 100, 1, '%'),
    select('aimAssistPriority', 'Target priority', [
      { value: 0, label: 'Crosshair' },
      { value: 1, label: 'Distance' },
      { value: 2, label: 'Lowest health' },
      { value: 3, label: 'Lowest armor' },
    ], 'Choose among players within your range and FOV. Crosshair breaks ties.'),
    select('aimAssistArea', 'Aim area', [
      { value: 0, label: 'Closest' },
      { value: 1, label: 'Center' },
      { value: 2, label: 'Head' },
      { value: 3, label: 'Chest' },
      { value: 4, label: 'Pelvis' },
      { value: 5, label: 'Optimal' },
    ], 'Closest follows the nearest body point. Optimal stays inside the hitbox edges.'),
    slider('aimAssistSwitchDelayMs', 'Switch delay', 0, 1000, 10, 'ms', 'How long a new player must stay preferred before aim switches.'),
    toggle('aimAssistIgnoreTeams', 'Ignore teammates', 'Uses the game’s team assignments.'),
    toggle('aimAssistIgnoreInvisible', 'Ignore invisible players'),
    toggle('aimAssistVisibleOnly', 'Require line of sight', 'Skip players behind walls.'),
    toggle('aimAssistIgnoreFriends', 'Ignore friends', 'Manage the shared friends list in Settings.'),
    toggle('aimAssistAdvanced', 'Advanced aim assist'),
    ...ADAPTIVE_AIM_SETTINGS,
  ],
  triggerbot: [
    slider('triggerbotCooldownThreshold', 'Cooldown Threshold', 1, 100, 1, '%'),
    slider('triggerbotHitChance', 'Hit Chance', 1, 100, 1, '%'),
    toggle('triggerbotOnlyCrosshair', 'Only attack when crosshair is on entity'),
    toggle('triggerbotOnlyIfCanAttack', 'Only attack if target is in real hit range'),
    toggle('triggerbotRequireClick', 'Only while holding left click'),
    toggle(
      'triggerbotCooldownAware',
      'Wait for full attack strength',
      'Adds a fifth gate on the attack-strength scale the bridge reports. Off by default.',
    ),
    slider(
      'triggerbotMinCooldownScale',
      'Minimum attack strength',
      10,
      100,
      1,
      '%',
      'Used only by Wait for full attack strength. 100 % fires at the vanilla cooldown.',
    ),
    toggle(
      'triggerbotOnlyCrit',
      'Only attack while falling',
      'Fires only while falling, off the ground and at least 91 % attack strength - the three vanilla crit conditions the bridge publishes. Water, climbables, blindness and vehicles are not checked. Needs a 1.21+ bridge.',
    ),
    slider(
      'triggerbotReactionJitterMs',
      'Reaction jitter',
      0,
      250,
      5,
      'ms',
      'Extra reaction time drawn once per target, from the loop RNG.',
    ),
  ],
  autorod: [
    select('autoRodSlotMode', 'Slot mode', SLOT_MODES),
    select('autoRodProjectileMode', 'Auto slot priority', [
      { value: 0, label: 'Rod only' },
      { value: 1, label: 'Rod first' },
      { value: 2, label: 'Throwables first' },
    ], 'Throwables are snowballs and eggs. One press throws one and returns after a tick.'),
    slider('autoRodCastDelayTicks', 'Cast delay', 2, 10, 1, 'ticks', 'Wait after selecting the slot. One tick is about 50 ms.'),
    slider('autoRodDelayVariation', 'Extra random delay', 0, 3, 1, 'ticks', 'Adds up to this many ticks to the cast delay and timed rod extension.'),
    toggle('autoRodSkipOnEntity', 'Skip when aiming at an entity', 'Checks before switching and again before casting.'),
    toggle('autoRodSwitchToWeapon', 'Return to best weapon', 'Uses your previous slot if no weapon is available.'),
    toggle('autoRodAdaptiveExtension', 'Estimate rod travel time', 'Uses the player nearest your aim. Extension delay applies when there is no target.'),
    toggle('autoRodReleaseOnHitMiss', 'Release on hit or miss', 'Waits for the bobber to hook an entity, land, or disappear after spawning. Falls back to the timed delay if unavailable.'),
    toggle(
      'autoRodVerifyForcedSlot',
      'Verify forced slot contains a fishing rod',
      'Disable verification to use the selected slot with another item.',
    ),
    toggle('autoRodHoldToExtend', 'Hold action bind to extend cast'),
    slider('autoRodExtensionTicks', 'Extension delay', 1, 40, 1, 'ticks', 'About 50 ms per tick.'),
  ],
  throwpot: [
    select('throwpotMode', 'Healing mode', [
      { value: 1, label: 'Efficient' },
      { value: 2, label: 'Top off' },
      { value: 0, label: 'Single' },
    ], 'Efficient avoids overhealing. Top off allows a partial last heal. Single throws one healing or regeneration splash.'),
    slider('throwpotMaxThrows', 'Maximum potions per press', 1, 9, 1, undefined, 'Stops early when another potion would be wasted or the last throw is unconfirmed.'),
    slider('throwpotIntervalTicks', 'Minimum throw interval', 4, 10, 1, 'ticks', 'One tick is about 50 ms. Each follow-up waits for the last potion to heal you.'),
    toggle(
      'throwpotRequireLookDown',
      'Require looking down',
      'Only throw while looking down 75–90° so splashes break at your feet for full healing.',
    ),
  ],
  autoheal: [
    slider('autoHealHealth', 'Health threshold', 1, 20, 1, 'HP'),
    slider('autoHealDelayMs', 'Re-throw cooldown', 50, 2000, 10, 'ms'),
  ],
  clutch: [
    slider('clutchMinDrop', 'Minimum drop', 2, 8, 1, 'blocks', 'Skips the catch if a nearer landing is predicted.'),
    slider('clutchAimSpeed', 'Aim speed', 5, 180, 5, '°/tick', 'Maximum yaw and pitch turn per tick. 180 snaps in one tick.'),
    slider('clutchSnapbackDelayTicks', 'Snap-back delay', 0, 10, 1, 'ticks', 'Ticks to wait after placing before returning the camera.'),
    slider('clutchSnapbackSpeed', 'Snap-back speed', 5, 180, 5, '°/tick', 'Maximum camera turn per tick while restoring. 180 restores immediately.'),
    slider('clutchMaxBlocks', 'Max blocks', 1, 5, 1, 'blocks', 'Maximum blocks to place during one fall sequence.'),
    slider('clutchSlotReturnDelayTicks', 'Slot return delay', 0, 10, 1, 'ticks', 'Ticks to wait after placing before restoring the previous slot.'),
    select('clutchBlockSelect', 'Block selection', [
      { value: 0, label: 'Largest stack' },
      { value: 1, label: 'First slot' },
      { value: 2, label: 'Prefer common' },
    ], 'Prefers wool, planks, terracotta and stone over obsidian when set to Prefer common.'),
    text('clutchBlockBlacklist', 'Block blacklist', 'Comma-separated block ids or names to skip (for example obsidian, end_stone).'),
    toggle('clutchAutoSelect', 'Select blocks from hotbar'),
    toggle('clutchRestoreSlot', 'Restore slot'),
    toggle('clutchRestoreLook', 'Restore camera'),
    toggle('clutchSidewaysOnly', 'Sideways only', 'Skip placing on top faces and only catch against side faces.'),
    toggle('clutchDamageOnly', 'Only after damage'),
    toggle('clutchVoidOnly', 'Only over void', 'Skip catches when solid ground exists below the predicted fall column.'),
    toggle('clutchLethalFall', 'Only on lethal fall', 'Skip non-void drops whose estimated fall damage is below your current health.'),
    toggle('clutchRequireBackwards', 'Require walking backwards', 'Only start auto catches while holding your back key.'),
  ],
  blockin: [
    slider(
      'blockInDelayMs',
      'Place delay',
      0,
      1000,
      10,
      'ms',
      'Time between placements. Minimum 0 ms; the vanilla use cooldown is four ticks (200 ms).',
    ),
  ],
  nametags: [
    toggle('nametagShowHealth', 'Show Health'),
    toggle('nametagShowArmor', 'Show Armor'),
    toggle('nametagHideVanilla', 'Hide vanilla tags'),
    toggle('nametagShowHeldItem', 'Show Item'),
    slider('nametagOpacity', 'Background Opacity', 0, 100, 1, '%', 'Background opacity only: 0% leaves the text and icons fully visible; 100% is the solid backdrop.'),
    slider('nametagRange', 'Scan Range', 1, 8, 1, 'chunks'),
  ],
  nickhider: [text('nickHiderAlias', 'Shown as')],
  chestesp: [
    toggle('chestEsp3d', '3D boxes'),
    slider('chestEspRange', 'Scan Range', 1, 8, 1, 'chunks'),
  ],
  blockesp: [
    toggle('blockEspBoxes', 'Boxes'),
    toggle('blockEsp3d', '3D boxes'),
    toggle('blockEspTracers', 'Tracers'),
    toggle('blockEspHud', 'HUD list'),
    slider('blockEspMaxCount', 'Max blocks', 1, 512, 1),
    slider('blockEspRange', 'Scan Range', 1, 8, 1, 'chunks'),
  ],
  playeresp: [toggle('playerEsp3d', '3D boxes')],
  closestplayer: [
    select('closestPlayerMode', 'Target mode', [
      { value: 0, label: 'Nearest' },
      { value: 1, label: 'Last attacked' },
      { value: 2, label: 'Crosshair' },
    ]),
    toggle('closestPlayerPortrait', 'Show portrait'),
  ],
  hitparticles: [
    select('hitParticleShape', 'Shape', [
      { value: 0, label: 'Stars' },
      { value: 1, label: 'Sparks' },
      { value: 2, label: 'Rings' },
    ]),
    slider('hitParticleCount', 'Particles per hit', 4, 32, 1),
  ],
  jumpcircles: [slider('jumpCircleRadius', 'Radius', 1, 4, 1, 'blocks')],
  trajectories: [slider('trajectoryGlow', 'Glow', 0, 100, 5, '%')],
  tnttimer: [toggle('tntTimerPulse', 'Pulse in the last second')],
  bedplates: [
    toggle('bedPlatesShowDistance', 'Show distance'),
    slider('bedPlatesRange', 'Scan Range', 1, 8, 1, 'chunks'),
  ],
  fireballwarning: [
    toggle('fireballWarningBox', 'Box warning'),
    toggle('fireballWarning3d', '3D box'),
    toggle('fireballWarningArrow', 'Arrow warning'),
    toggle('fireballWarningSound', 'Sound warning'),
  ],
  speedbridge: [
    slider('speedBridgeDelayMs', 'Delay', 20, 250, 1, '', 'Edge look-ahead: lower sneaks later, higher earlier.'),
    toggle('speedBridgeBlockOnly', 'Block only'),
    toggle('speedBridgeHoldingShiftOnly', 'Holding sneak only'),
    toggle('speedBridgeLookingDownOnly', 'Looking down only'),
  ],
  pixelpartyassist: [
    slider('pixelPartyScanRadius', 'Scan radius', 8, 48, 1, 'blocks'),
    toggle('pixelPartyAutoLookEnabled', 'Auto-look toward target'),
    toggle('pixelPartyAutoWalkEnabled', 'Auto-walk toward target'),
  ],
  cheststealer: [
    slider('chestStealerDelayMs', 'Delay', 50, 500, 10, 'ms'),
    toggle(
      'chestStealerTitleCheck',
      'Title check',
      'Skips containers whose title matches known menu words (shop, selector, lobby).',
    ),
    toggle(
      'chestStealerCustomItemsCheck',
      'Custom item check',
      'Skips containers where more than half the items have custom names.',
    ),
    toggle(
      'chestStealerPhysicalCheck',
      'Physical chest check',
      'Requires an actual chest block within 6.5 blocks of the player.',
    ),
  ],
  refill: [slider('refillDelayMs', 'Delay', 50, 500, 10, 'ms')],
  autocrystal: [
    slider('autoCrystalMinDamage', 'Minimum damage', 0, 36, 0.5, 'HP'),
    slider('autoCrystalMaxSelfDamage', 'Maximum self damage', 0, 36, 0.5, 'HP'),
    slider('autoCrystalPlaceRange', 'Place range', 0, 6, 0.1, 'blocks'),
    slider('autoCrystalBreakRange', 'Break range', 0, 6, 0.1, 'blocks'),
    slider('autoCrystalDelayTicks', 'Delay', 0, 20, 1, 'ticks'),
    toggle('autoCrystalSequential', 'Require replacement before breaking'),
    toggle('autoCrystalFacePlace', 'Face place'),
    toggle('autoCrystalAntiSuicide', 'Anti-suicide'),
    toggle('autoCrystalPlayersOnly', 'Players only'),
    toggle(
      'autoCrystalRotate',
      'Rotate',
      'Aim at the crystal or placement point before acting.',
    ),
    select('autoCrystalRotationMode', 'Rotation mode', [
      { value: 'silent', label: 'Silent' },
      { value: 'visible', label: 'Visible' },
    ]),
    slider(
      'autoCrystalMaxRotationDegrees',
      'Max rotation',
      1,
      180,
      1,
      '°/tick',
    ),
    toggle(
      'autoCrystalObsidianBase',
      'Obsidian base',
      'Places an obsidian support block first when the chosen cell has none.',
    ),
  ],
  anchoraura: [
    slider('anchorAuraTargetRange', 'Target range', 1, 16, 0.5, 'blocks'),
    slider('anchorAuraMinDamage', 'Minimum damage', 0, 36, 0.5, 'HP'),
    slider('anchorAuraMaxSelfDamage', 'Maximum self damage', 0, 36, 0.5, 'HP'),
    slider('anchorAuraPlaceRange', 'Place range', 0, 6, 0.1, 'blocks'),
    slider('anchorAuraBreakRange', 'Break range', 0, 6, 0.1, 'blocks'),
    slider('anchorAuraDelayTicks', 'Delay', 0, 20, 1, 'ticks'),
    toggle('anchorAuraRotate', 'Rotate'),
    select('anchorAuraRotationMode', 'Rotation mode', [
      { value: 'silent', label: 'Silent' },
      { value: 'visible', label: 'Visible' },
    ]),
    slider('anchorAuraMaxRotationDegrees', 'Max rotation', 1, 180, 1, '°/tick'),
    toggle('anchorAuraAntiSuicide', 'Anti-suicide'),
  ],
  autotool: [
    slider('autoToolSwapToDelay', 'Swap delay', 0, 500, 10, 'ms'),
    toggle('autoToolSwapBack', 'Swap back to original item'),
    slider('autoToolSwapBackDelay', 'Swap back delay', 0, 1000, 25, 'ms'),
    toggle('autoToolSwapWeapon', 'Swap weapon'),
    toggle('autoToolInstantSwap', 'Instant weapon swap'),
    toggle('autoToolRequireMouseDown', 'Require mouse down'),
    toggle('autoToolOnlySneaking', 'Only while sneaking'),
    toggle('autoToolBedwarsMode', 'Bedwars mode', 'Never swaps while punching a chest.'),
  ],
  backtrack: [
    slider('backtrackDelayMs', 'Delay', 10, 500, 10, 'ms'),
    slider('backtrackMinRange', 'Min Range', 0, 6, 0.1, 'blocks'),
    slider('backtrackMaxRange', 'Max Range', 1, 6, 0.1, 'blocks'),
    slider('backtrackCooldownMs', 'Cooldown', 0, 2000, 10, 'ms'),
    toggle('backtrackRetreatOnly', 'Only when moving away'),
    toggle('backtrackReleaseOnHit', 'Release on damage'),
    toggle('backtrackWeaponOnly', 'Weapons only'),
    toggle('backtrackShowPosition', 'Show undelayed position'),
  ],
  reach: [
    slider('reachMin', 'Min Range', 3, 6, 0.1, 'blocks'),
    slider('reachMax', 'Max Range', 3, 6, 0.1, 'blocks'),
    slider('reachChance', 'Chance', 0, 100, 1, '%'),
    select('reachChanceMode', 'Chance Mode', [
      { value: 0, label: 'Normal' },
      { value: 1, label: 'Advanced' },
    ]),
    toggle('reachOnlyWhileSprinting', 'Only while sprinting'),
    toggle('reachDisableInWater', 'Disable in water'),
    toggle('reachVerticalCheck', 'Vertical check'),
  ],
  velocity: [
    slider('velocityHorizontal', 'Horizontal', 1, 100, 1, '%'),
    slider('velocityVertical', 'Vertical', 1, 100, 1, '%'),
    slider('velocityChance', 'Chance', 1, 100, 1, '%'),
  ],
  autototem: [
    select('autoTotemMode', 'Mode', [
      { value: 0, label: 'Smart (health, falls, elytra)' },
      { value: 1, label: 'Strict (any health)' },
    ]),
    slider('autoTotemHealth', 'Health threshold', 0, 36, 1, 'HP'),
    slider('autoTotemDelay', 'Delay', 0, 20, 1, 'ticks'),
    toggle('autoTotemElytra', 'Elytra'),
    select(
      'autoTotemBehaviorMode',
      'Swap method',
      [
        { value: 0, label: 'Legit (opens the inventory)' },
        { value: 1, label: 'Packet (no inventory screen)' },
      ],
    ),
    toggle(
      'autoTotemPrediction',
      'Predict damage spikes',
      'Pops the totem one hit early, from the worst drop seen in the last 500 ms.',
    ),
    slider(
      'autoTotemPredictionMargin',
      'Prediction margin',
      0,
      20,
      1,
      'HP',
      'Safety band added to the predicted spike. Used only by Predict damage spikes.',
    ),
    select(
      'autoTotemOffhandMode',
      'Offhand mode',
      [
        { value: 0, label: 'Totem only' },
        { value: 1, label: 'Smart (gapple or shield at full health)' },
      ],
      'Smart only fills an EMPTY offhand, and only at full raw health.',
    ),
    toggle(
      'autoTotemRefill',
      'Refill after a pop',
      'Re-places a totem after one is consumed, even once health has recovered.',
    ),
  ],
  automace: [
    slider('autoMaceMinFallDistance', 'Minimum fall distance', 0, 500, 1, 'tenths of a block'),
    toggle('autoMaceOnlyWithMace', 'Only with mace'),
    toggle('autoMaceCooldownAware', 'Cooldown aware'),
    slider('autoMaceMinCooldownScale', 'Minimum cooldown', 0, 100, 1, '%'),
    toggle('autoMaceOncePerFall', 'Once per fall'),
  ],
  killaura: [
    slider('killAuraFov', 'Target FOV', 30, 360, 10, '°'),
    slider('killAuraRange', 'Range', 3, 6, 0.1, 'blocks'),
    slider('killAuraMinCps', 'Min CPS', 1, 20, 1),
    slider('killAuraMaxCps', 'Max CPS', 1, 20, 1),
    select('killAuraClickMode', 'Click mode', [
      { value: 'cooldown', label: 'Cooldown' },
      { value: 'normal', label: 'Normal' },
    ]),
    select('killAuraTargetMode', 'Target mode', [
      { value: 'single', label: 'Single' },
      { value: 'switch', label: 'Switch' },
    ]),
    select('killAuraRotMode', 'Rotation', [
      { value: 'silent', label: 'Silent' },
      { value: 'client', label: 'Client' },
    ]),
    select('killAuraSettings', 'MoveFix', [
      { value: 'none', label: 'Off' },
      { value: 'silent', label: 'Silent' },
      { value: 'strict', label: 'Strict' },
    ], 'Silent keeps the nearest camera-relative direction. Strict follows combat yaw.'),
    toggle('killAuraRequirePress', 'Require attack held'),
    toggle('killAuraWeaponsOnly', 'Weapons only'),
  ],
  wtap: [
    select(
      'wTapMode',
      'Mode',
      [
        { value: 0, label: 'W-Tap' },
        { value: 1, label: 'S-Tap' },
        { value: 2, label: 'Sneak Tap' },
      ],
      'W-Tap releases forward, S-Tap also taps back, and Sneak Tap taps sneak. All modes use the game key bindings and let vanilla stop sprint.',
    ),
    slider('wTapChance', 'Chance', 0, 100, 1, '%', 'Chance of tapping after a confirmed hit.'),
    slider(
      'wTapDelayTicks',
      'Reaction delay',
      0,
      10,
      1,
      'ticks',
      'Extra client ticks after the hit before the tap starts.',
    ),
    slider(
      'wTapHoldTicks',
      'Hold length',
      1,
      10,
      1,
      'ticks',
      'Minimum time the tapped key stays held before restoring it.',
    ),
    slider(
      'wTapCooldownTicks',
      'Cooldown',
      0,
      40,
      1,
      'ticks',
      'Minimum time between completed sprint resets.',
    ),
    toggle('wTapOnlyOnGround', 'Only on ground', 'Do not start a tap while airborne.'),
    toggle(
      'wTapPlayersOnly',
      'Players only',
      'Only reset when the crosshair target is a player.',
    ),
    toggle(
      'wTapRequireWeapon',
      'Require weapon',
      'Only reset while holding a sword, axe, or mace.',
    ),
  ],
  jumpreset: [
    slider('jumpResetChance', 'Chance', 0, 100, 1, '%', 'Chance a new hit triggers the jump.'),
    toggle(
      'jumpResetRandomize',
      'Randomize',
      'Vary reaction delay by 0-2 ticks when set above zero and jitter hold length by up to 20 ms, with occasional longer holds.',
    ),
    slider(
      'jumpResetDelayTicks',
      'Reaction delay',
      0,
      10,
      1,
      'ticks',
      'Client ticks after the hit edge before pressing jump.',
    ),
    slider(
      'jumpResetHoldMs',
      'Hold length',
      20,
      500,
      10,
      'ms',
      'How long the synthetic jump key stays pressed; at least one client tick must observe it.',
    ),
    slider(
      'jumpResetCooldownTicks',
      'Cooldown',
      0,
      40,
      1,
      'ticks',
      'Minimum time between completed jump resets.',
    ),
    toggle(
      'jumpResetRequireForward',
      'Require forward',
      'Only jump when the bound forward key is physically held.',
    ),
    toggle('jumpResetRequireSprinting', 'Require sprinting', 'Only jump while sprinting.'),
    toggle(
      'jumpResetRequireTarget',
      'Players only',
      'Only jump when the crosshair target is a player.',
    ),
    toggle(
      'jumpResetRequireWeapon',
      'Require weapon',
      'Only jump while holding a sword, axe, or mace.',
    ),
    toggle('jumpResetRequireMouse', 'Require mouse down', 'Only jump while holding left mouse.'),
    toggle(
      'jumpResetRequireKnockback',
      'Only on upward knockback',
      'Ignore damage that does not give upward knockback, such as fall, fire, or poison.',
    ),
  ],
  freecam: [
    slider(
      'freecamSpeed',
      'Speed',
      0.2,
      5,
      0.1,
      'x',
      'Flight speed multiplier (1.0x = 10 blocks/s). Hold sprint for 2x.',
    ),
    toggle(
      'freecamStaySneaking',
      'Stay sneaking',
      'Keeps your player crouched if you enter freecam while sneaking.',
    ),
    toggle(
      'freecamDisableOnDamage',
      'Disable on damage',
      'Snaps back to your body when you take damage.',
    ),
    toggle(
      'freecamAllowInteract',
      'Allow interacting',
      'Allows game clicks and native combat/tool modules while in freecam. Does not pause external autoclicker, AimAssist, or Triggerbot.',
    ),
    toggle(
      'freecamShowBody',
      'Show body marker',
      'Draws a box and distance label at your real player position.',
    ),
  ],
  mascots: [
    toggle('mascotAoko', 'Aoko Aozaki'),
    toggle('mascotAlice', 'Alice Kuonji'),
    slider('mascotSize', 'Pixel size', 1, 5, 1, 'px'),
  ],
  basefinder: [
    slider(
      'baseFinderRange',
      'Scan range',
      2,
      16,
      1,
      'chunks',
      'Radius around the player scanned for storage and workstation blocks. Found sites persist per world when Remember across sessions is on.',
    ),
    slider(
      'baseFinderMinScore',
      'Min score',
      2,
      100,
      1,
      undefined,
      'Weighted threshold to report a cluster (beacons 8, shulkers 6, enchanting/minecart chests 3, chests/barrels/furnaces/item frames/ender chests 1; standalone ender-chest-only clusters capped at 3).',
    ),
    slider(
      'baseFinderMinSpawnDist',
      'Min spawn distance',
      0,
      20000,
      100,
      'blocks',
      'Ignore chunks closer than this horizontal distance from world origin (0, 0).',
    ),
    toggle(
      'baseFinderIgnoreNatural',
      'Filter natural structures',
      'Suppresses dungeons, trial chambers, and small copper/tuff rooms unless player clues (shulker, beacon, minecart, workstations, or tunnels) are present.',
    ),
    toggle(
      'baseFinderColumns',
      'Beacon pillars & block highlights',
      'Draws a 1x1 vertical beacon pillar at each site center, a summary pill, and close-range 3D highlights on detected containers and workstations.',
    ),
    toggle(
      'baseFinderTracers',
      'Tracers',
      'Draws directional tracer lines to discovered sites until you arrive.',
    ),
    toggle(
      'baseFinderHud',
      'HUD list',
      'Shows the draggable Base Finder panel with coordinates, scores, and distances.',
    ),
    toggle(
      'baseFinderNotify',
      'Toast alerts',
      'Shows an in-game notification when a new base is found or upgrades to a higher tier.',
    ),
    toggle(
      'baseFinderSaveLog',
      'Save finds to CSV',
      'Appends newly discovered base coordinates and block counts to basefinder_finds.csv beside the bridge log.',
    ),
    toggle(
      'baseFinderEntities',
      'Entity clues',
      'Scans loaded chest/hopper minecarts, item frames, armor stands, and villagers (adds a trading-hall bonus when paired with storage).',
    ),
    toggle(
      'baseFinderTunnels',
      'Underground tunnel scan',
      'Experimental 1-chunk/tick scan for underground 1x2 corridors (range capped at 6 chunks). Higher JNI cost.',
    ),
    toggle(
      'baseFinderPersist',
      'Remember across sessions',
      'Saves and reloads discovered chunks per server and dimension in basefinder_cache.json beside the bridge log.',
    ),
    toggle(
      'baseFinderSectionClues',
      'Redstone & amethyst clues',
      'Palette-gated scan (1.21+/26.x) for pistons, observers, redstone, beehives/honey nests, and mature amethyst heat peaks with bud veto and DonutFolia fast-path.',
    ),
    toggle(
      'baseFinderLightScan',
      'Light anomaly scan',
      'Checks underground block-light layers (1.21+/26.x, Y=-58..30) for dark air/cluster cells beside open light-4 edges (anti-xray signature).',
    ),
    toggle(
      'baseFinderGrowthClues',
      'Growth-length clues',
      'Tracks long kelp, vines, cave vines, bamboo, cocoa, and immature amethyst formations (1.21+/26.x; off by default to reduce natural noise).',
    ),
    toggle(
      'baseFinderInspectCard',
      'Live highlights & inspect card',
      'Renders up to 2,048 category-colored outlines within 128 blocks and shows a grouped crosshair inspect card for nearby objects (1.21+/26.x).',
    ),
    toggle(
      'baseFinderAutoRtp',
      'Auto-RTP cycle',
      'Opt-in: sends /rtp on the game thread on a timer. Pauses while a screen is open and stops on damage or any new base found.',
    ),
    slider(
      'baseFinderRtpDelaySec',
      'Auto-RTP delay',
      10,
      120,
      5,
      's',
      'Minimum seconds between /rtp commands after chunks settle.',
    ),
  ],
};

/** Settings that belong to a tab rather than a module card, in card order. */
export const PANEL_SETTINGS: Record<string, readonly Setting[]> = {
  general: [
    toggle('notificationsEnabled', 'In-game notifications', 'Shows module errors, trigger conflicts, and client events on screen.'),
    select(
      'notificationsLevel',
      'Notification level',
      [
        { value: 'critical', label: 'Critical only' },
        { value: 'important', label: 'Important (warnings + critical)' },
        { value: 'info', label: 'Info' },
        { value: 'debug', label: 'Debug (verbose)' },
      ],
      'Higher verbosity includes more diagnostic detail for debugging.',
    ),
    toggle('discordRpcEnabled', 'Discord Rich Presence', 'Shows the client version and armed state on Discord.'),
    toggle('showModuleList', 'Show module list'),
    toggle('showLogo', 'Show logo, ping and FPS'),
    select(
      'moduleListStyle',
      'Module list style',
      ['Default', 'Minimal', 'Outlined', 'Glass', 'Bold', 'Classic', 'Modern', 'Eclipse'].map((name) => ({
        value: name,
        label: name,
      })),
    ),
    toggle('moduleListEffects', 'Animate module list and logo'),
    toggle('devMode', 'Developer mode', 'Shows the Beta-tab modules that are hidden in a shipped build.'),
  ],
};

/** Allow offline configuration, but hide effects on bridges predating the toggle. */
export function panelSettingAvailable(setting: Setting, bridge?: BridgeStatus): boolean {
  return setting.key !== 'moduleListEffects' || !bridge?.connected ||
    bridge.settings.includes('modulelisteffects');
}

/** The human form of a setting's current value. */
export function displayValue(setting: Setting, raw: unknown): string {
  if (setting.kind === 'checkbox') {
    return raw === true ? 'On' : 'Off';
  }
  if (setting.kind === 'text') {
    const value = typeof raw === 'string' ? raw : '';
    return value.trim() === '' ? 'Not set' : value;
  }
  if (setting.kind === 'select') {
    const option = setting.options?.find((entry) => entry.value === raw);
    return option?.label ?? String(raw ?? '—');
  }
  const numeric = typeof raw === 'number' ? raw : Number(raw ?? 0);
  const step = setting.step ?? 1;
  const decimals = step < 0.1 ? 2 : step < 1 ? 1 : 0;
  return label(numeric.toFixed(decimals), setting.unit);
}
