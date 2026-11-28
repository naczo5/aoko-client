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

/** Settings for one module card, keyed by catalog id. */
export const MODULE_SETTINGS: Record<string, readonly Setting[]> = {
  autoclicker: [
    slider('minCPS', 'Min CPS', 1, 25, 1, undefined, 'Slowest click in the randomised window.'),
    slider('maxCPS', 'Max CPS', 1, 25, 1, undefined, 'Fastest click in the randomised window.'),
    select(
      'randomizationMode',
      'Randomization',
      RANDOMIZATION,
      'Basic clicks on a fixed beat, Medium jitters around it, Advanced also varies the hold time.',
    ),
  ],
  rightclick: [
    slider('rightMinCPS', 'Right Min CPS', 1, 25, 1),
    slider('rightMaxCPS', 'Right Max CPS', 1, 25, 1),
    toggle('rightClickOnlyBlock', 'Only when holding block'),
  ],
  aimassist: [
    slider('aimAssistFov', 'FOV', 1, 180, 1, '°', 'Only players inside this cone are considered.'),
    slider('aimAssistRange', 'Range', 1, 12, 0.5, 'blocks'),
    slider('aimAssistStrength', 'Strength', 1, 100, 1, '%'),
  ],
  triggerbot: [
    slider('triggerbotCooldownThreshold', 'Cooldown Threshold', 1, 100, 1, '%'),
    slider('triggerbotHitChance', 'Hit Chance', 1, 100, 1, '%'),
    toggle('triggerbotOnlyCrosshair', 'Only attack when crosshair is on entity'),
    toggle('triggerbotOnlyIfCanAttack', 'Only attack if target is in real hit range'),
    toggle('triggerbotRequireClick', 'Only while holding left click'),
  ],
  autorod: [
    select('autoRodSlotMode', 'Slot mode', SLOT_MODES),
    toggle(
      'autoRodVerifyForcedSlot',
      'Verify forced slot contains a fishing rod',
      'Disable verification to use the selected slot with another item.',
    ),
    toggle('autoRodHoldToExtend', 'Hold action bind to extend cast'),
    slider('autoRodExtensionTicks', 'Extension delay', 1, 40, 1, 'ticks', 'About 50 ms per tick.'),
  ],
  autoheal: [
    slider('autoHealHealth', 'Health threshold', 1, 20, 1, 'HP'),
    slider('autoHealDelayMs', 'Re-throw cooldown', 50, 2000, 10, 'ms'),
  ],
  nametags: [
    toggle('nametagShowHealth', 'Show Health'),
    toggle('nametagShowArmor', 'Show Armor'),
    toggle('nametagHideVanilla', 'Hide vanilla tags'),
    toggle('nametagShowHeldItem', 'Show Item'),
    slider('nametagRange', 'Scan Range', 1, 8, 1, 'chunks'),
  ],
  nickhider: [text('nickHiderAlias', 'Shown as')],
  chestesp: [slider('chestEspRange', 'Scan Range', 1, 8, 1, 'chunks')],
  blockesp: [
    toggle('blockEspBoxes', 'Boxes'),
    toggle('blockEspTracers', 'Tracers'),
    toggle('blockEspHud', 'HUD list'),
    slider('blockEspMaxCount', 'Max blocks', 1, 512, 1),
    slider('blockEspRange', 'Scan Range', 1, 8, 1, 'chunks'),
  ],
  bedplates: [
    toggle('bedPlatesShowDistance', 'Show distance'),
    slider('bedPlatesRange', 'Scan Range', 1, 8, 1, 'chunks'),
  ],
  fireballwarning: [
    toggle('fireballWarningBox', 'Box warning'),
    toggle('fireballWarningArrow', 'Arrow warning'),
    toggle('fireballWarningSound', 'Sound warning'),
  ],
  speedbridge: [
    slider('speedBridgeDelayMs', 'Delay', 20, 250, 1, 'ms'),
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
      { value: 0, label: 'Smart (health + elytra)' },
      { value: 1, label: 'Strict (always hold)' },
    ]),
    slider('autoTotemHealth', 'Health threshold', 0, 36, 1, 'HP'),
    slider('autoTotemDelay', 'Delay', 0, 20, 1, 'ticks'),
    toggle('autoTotemElytra', 'Elytra'),
    select(
      'autoTotemBehaviorMode',
      'Behavior',
      [
        { value: 0, label: 'Ghost (inventory only)' },
        { value: 1, label: 'Anarchy (may flag on servers)' },
      ],
    ),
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
    toggle('killAuraRequirePress', 'Require attack held'),
    toggle('killAuraWeaponsOnly', 'Weapons only'),
  ],
  jumpreset: [slider('jumpResetChance', 'Chance', 0, 100, 1, '%')],
};

/** Settings that belong to a tab rather than a module card, in card order. */
export const PANEL_SETTINGS: Record<string, readonly Setting[]> = {
  general: [
    toggle('showLogo', 'Show the Aoko mark in-game'),
    toggle('discordRpcEnabled', 'Discord Rich Presence', 'Shows the client version and armed state on Discord.'),
    toggle('showModuleList', 'Show module list (top-right)'),
    select(
      'moduleListStyle',
      'Module list style',
      ['Default', 'Minimal', 'Outlined', 'Glass', 'Bold', 'Classic', 'Modern'].map((name) => ({
        value: name,
        label: name,
      })),
    ),
    toggle('devMode', 'Developer mode', 'Shows the Beta-tab modules that are hidden in a shipped build.'),
  ],
};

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
  const decimals = (setting.step ?? 1) < 1 ? 1 : 0;
  return label(numeric.toFixed(decimals), setting.unit);
}
