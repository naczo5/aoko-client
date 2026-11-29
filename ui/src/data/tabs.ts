// The nine tabs, and which cards each one holds.
//
// The tab order is the managed one (`MainWindow.xaml` 353-2104, inventoried in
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

/** The bar's two tab groups, left then right: the gap between them is the window's drag handle. */
export const TAB_GROUPS: ReadonlyArray<readonly TabId[]> = [
  ['combat', 'render', 'utility', 'risky', 'beta'],
  ['servers', 'stats', 'settings'],
];

/** The bar's reading order, which is the order a tab change moves in. */
export const TAB_ORDER: readonly TabId[] = TAB_GROUPS.flat();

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
  /** The heading this module sits under in the tab's list, when the tab has groups. */
  readonly group?: string;
}

export interface TabSpec {
  readonly id: TabId;
  readonly title: string;
  readonly cards: readonly CardSpec[];
}

export const TABS: readonly TabSpec[] = [
  {
    id: 'combat',
    title: 'Combat',
    cards: [
      {
        id: 'autoclicker',
        group: 'Clicking',
        kind: 'sub-switches',
        subModules: ['clickinchests', 'breakblocks'],
      },
      { id: 'rightclick', group: 'Clicking' },
      {
        id: 'aimassist',
        group: 'Aim',
        description: 'Pulls the crosshair toward the nearest player in the cone while you click.',
      },
      { id: 'triggerbot', group: 'Aim' },
      {
        id: 'autorod',
        group: 'Items',
        kind: 'action-bind',
        action: 'autoRod',
        description:
          'Casts and reels the rod from the hotbar slot you choose, then restores your slot.',
      },
      {
        id: 'throwpot',
        group: 'Items',
        kind: 'action-bind',
        action: 'throwpot',
        description:
          'Throws the first healing splash potion in your hotbar, then restores your slot.',
      },
      {
        id: 'autoheal',
        group: 'Items',
        description:
          'Throws a healing splash potion at or below your health threshold. Only works while you look steeply down.',
      },
      {
        id: 'hitdelayfix',
        group: 'Items',
        description:
          'Resets the client-side delay after a miss. Sends no packets.',
      },
    ],
  },
  {
    id: 'render',
    title: 'Render',
    cards: [
      { id: 'nametags' },
      {
        id: 'nickhider',
        description: 'Replaces your account name in HUD text.',
      },
      { id: 'fightstatus', description: 'Shows recent fight health and damage status in-game.' },
      { id: 'chestesp' },
      {
        id: 'blockesp',
        description: 'Outlines ore and storage blocks through walls.',
      },
      { id: 'bedplates', description: 'Shows block types around beds.' },
      { id: 'fireballwarning', description: 'Warns when a nearby player holds a fireball.' },
      { id: 'closestplayer', description: 'Includes 4-way direction arrow (^, v, <, >).' },
      {
        id: 'hudeditor',
        kind: 'hud-editor',
        description:
          'Drag HUD elements in-game. Open chat to move them.',
      },
      {
        id: 'antidebuff',
        description:
          'Removes Blindness, Nausea and Darkness visuals locally. The server still counts them.',
      },
    ],
  },
  {
    id: 'utility',
    title: 'Utility',
    cards: [
      { id: 'speedbridge' },
      {
        id: 'discord',
        description:
          'Shows your status on Discord.',
      },
      {
        id: 'gtbhelper',
        description: 'Hypixel Guess The Build helper using action-bar hints.',
      },
      {
        id: 'pixelpartyassist',
        description: 'Hypixel Pixel Party: finds the closest matching terracotta on the floor.',
      },
      { id: 'cheststealer' },
      {
        id: 'refill',
        description:
          'Moves potions and golden apples into empty hotbar slots while your inventory is open.',
      },
      {
        id: 'autotool',
        description: 'Automatically swaps to the best tool in your hotbar when breaking blocks.',
      },
      {
        id: 'panic',
        kind: 'panic',
        description:
          'Disables every module and closes the loader. Best effort: the bridge stays in the game.',
      },
    ],
  },
  {
    id: 'risky',
    title: 'Risky',
    cards: [
      { id: 'reach' },
      { id: 'velocity' },
      { id: 'autototem', description: 'Holds a totem in your offhand.' },
    ],
  },
  {
    id: 'beta',
    title: 'Beta',
    cards: [
      { id: 'killaura' },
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
