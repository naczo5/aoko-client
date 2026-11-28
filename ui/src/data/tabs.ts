// The nine tabs, and which cards each one holds.
//
// The grouping is the managed tab order (`MainWindow.xaml` 353-2104, inventoried in
// `docs/rust/UI_INVENTORY.md` section 2), and the descriptions are the managed captions where
// one existed. A card with no description had none in the managed tree either; inventing a
// sentence for it would be copy the product never had.
//
// Card ids are catalog ids, so a card's switch, keybind and settings all resolve through the
// same name the host uses.

export type TabId =
  | 'combat'
  | 'render'
  | 'utility'
  | 'risky'
  | 'beta'
  | 'accounts'
  | 'servers'
  | 'stats'
  | 'settings';

/** What a card needs beyond a switch and its settings. */
export type CardKind = 'module' | 'action-bind' | 'panic' | 'hud-editor' | 'sub-switches';

export interface CardSpec {
  /** Catalog id. */
  readonly id: string;
  /** One-line description, the managed caption where it had one. */
  readonly description?: string;
  readonly kind?: CardKind;
  /** `action:autoRod` / `action:throwpot` for an action bind card. */
  readonly action?: string;
  /** Module ids rendered as checkboxes inside the card's body. */
  readonly subModules?: readonly string[];
  /** Starts collapsed when the card carries more than a screenful of controls. */
  readonly collapsed?: boolean;
}

export interface TabSpec {
  readonly id: TabId;
  readonly title: string;
  /** The eyebrow over the tab title. */
  readonly kicker: string;
  readonly cards: readonly CardSpec[];
}

export const TABS: readonly TabSpec[] = [
  {
    id: 'combat',
    title: 'Combat',
    kicker: 'clicking',
    cards: [
      {
        id: 'autoclicker',
        kind: 'sub-switches',
        subModules: ['clickinchests', 'breakblocks'],
      },
      { id: 'rightclick' },
      {
        id: 'aimassist',
        description: 'Pulls the crosshair toward the nearest player in the cone while you click.',
      },
      { id: 'triggerbot' },
      {
        id: 'autorod',
        kind: 'action-bind',
        action: 'autoRod',
        description:
          'Casts and reels the fishing rod from the hotbar slot you choose, then restores the slot you were holding.',
      },
      {
        id: 'throwpot',
        kind: 'action-bind',
        action: 'throwpot',
        description:
          'Press the action bind to instantly throw the first healing splash potion (Instant Health / Regeneration) in your hotbar, then restore your original slot.',
      },
      {
        id: 'autoheal',
        description:
          'Automatically throws the first healing splash potion in your hotbar when your health drops to or below the threshold. Only heals while you are looking steeply down, so the splash lands at your feet and not on an opponent.',
      },
      {
        id: 'hitdelayfix',
        description:
          'Resets the client-side delay after a miss. It does not change weapon attack strength or send packets.',
      },
    ],
  },
  {
    id: 'render',
    title: 'Render',
    kicker: 'what you see',
    cards: [
      { id: 'nametags' },
      {
        id: 'nickhider',
        description: 'Replaces your local account name in supported client HUD text only.',
      },
      { id: 'fightstatus', description: 'Shows recent fight health and damage status in-game.' },
      { id: 'chestesp' },
      {
        id: 'blockesp',
        description: 'Outlines ore and storage blocks through walls, with a HUD list of the nearest.',
        collapsed: true,
      },
      { id: 'bedplates', description: 'Shows block types around beds.' },
      { id: 'fireballwarning', description: 'Warns when a nearby player holds a fireball.' },
      { id: 'closestplayer', description: 'Includes 4-way direction arrow (^, v, <, >).' },
      {
        id: 'hudeditor',
        kind: 'hud-editor',
        description:
          'Drag HUD elements in-game to reposition them. Open chat to move things around.',
      },
      {
        id: 'antidebuff',
        description:
          'Suppresses Blindness only in the renderer while preserving its sprint/critical restrictions. Nausea and modern Darkness visuals are removed locally; the server still considers you affected.',
      },
    ],
  },
  {
    id: 'utility',
    title: 'Utility',
    kicker: 'the rest of it',
    cards: [
      { id: 'speedbridge' },
      {
        id: 'discord',
        description:
          'Shows your current client version, armed/clicking state, and in-game status on Discord. The activity carries a Repository button.',
      },
      {
        id: 'gtbhelper',
        description: 'Hypixel Guess The Build helper using action-bar hints.',
      },
      {
        id: 'pixelpartyassist',
        description: 'Hypixel Pixel Party: finds the closest matching terracotta on the floor.',
      },
      { id: 'cheststealer', collapsed: true },
      {
        id: 'refill',
        description:
          'Moves potions and golden apples from your backpack into empty hotbar slots while your inventory is open.',
      },
      {
        id: 'autotool',
        description: 'Automatically swaps to the best tool in your hotbar when breaking blocks.',
        collapsed: true,
      },
      {
        id: 'panic',
        kind: 'panic',
        description:
          'Immediately disables modules, hides UI/overlay settings, disconnects, and closes the loader. Best-effort only: this does not truly deinject while the game stays open.',
      },
    ],
  },
  {
    id: 'risky',
    title: 'Risky',
    kicker: 'buyer beware',
    cards: [
      { id: 'reach' },
      { id: 'velocity' },
      { id: 'autototem', description: 'Holds a totem in your offhand.' },
    ],
  },
  {
    id: 'beta',
    title: 'Beta',
    kicker: 'use at your own risk',
    cards: [
      { id: 'killaura', collapsed: true },
      { id: 'jumpreset' },
      { id: 'hitselect' },
      { id: 'wtap' },
      { id: 'trajectories' },
      { id: 'murdermystery' },
      { id: 'breakprogress' },
      { id: 'nohurtcam' },
      { id: 'tnttimer' },
      { id: 'fastplace' },
      { id: 'sprint' },
    ],
  },
] as const;

/** `discord` is a setting card, not a catalog module: it has a switch and no keybind. */
export const NON_MODULE_CARDS: readonly string[] = ['discord'];

/** Where a settings-like key lives, for the command search overlay's "jumps to" line. */
export function cardTab(id: string): TabId | null {
  for (const tab of TABS) {
    for (const card of tab.cards) {
      if (card.id === id) {
        return tab.id;
      }
    }
  }
  return NON_MODULE_CARDS.includes(id) ? 'utility' : null;
}

/** Every tab's heading, including the four that are not module tabs. */
export const TAB_TITLES: Record<TabId, string> = {
  combat: 'Combat',
  render: 'Render',
  utility: 'Utility',
  risky: 'Risky',
  beta: 'Beta',
  accounts: 'Accounts',
  servers: 'Servers',
  stats: 'Stats',
  settings: 'Settings',
};
