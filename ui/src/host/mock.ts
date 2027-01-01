// The mocked host: the same interface, answered from memory.
//
// It is not a simulation of the runtime — it has no loops, no clock and no bridge. It answers
// the commands the window calls, applies the patch shapes `apply_patch` would apply, and
// refuses the six families the shipped host refuses, with the same codes and reasons. The
// screenshot gate runs on it so a capture shows the real components with plausible data; the
// ledger records that these images are the mocked half of the visual gate.

import type {
  Bootstrap,
  CommandError,
  Keybinds,
  ModuleState,
  StateEvent,
  Stats,
} from '../ipc/contract';
import type { WindowAction } from '../ipc/commands';
import type { HostApi } from './types';
import { MOCK_CATALOG, MOCK_MODERN_VERSION, MOCK_PALETTES, MOCK_PROFILE, MOCK_TARGETS } from './mock-data';

// The host publishes these sentences verbatim (`host/snapshot.rs` `UNBACKED_SERVERS` and
// `host/ops.rs::custom_palette_refusal`). The mock repeats them rather than paraphrasing, so a
// mocked capture and a live capture of the same refusal cannot disagree.
const NOT_BACKED_SERVERS =
  'the servers file layer was removed in the Tauri migration, and this build has ' +
  'no replacement; it reads and writes no servers.json';

const NOT_BACKED_PALETTES =
  'user palettes have no store in this build: their only writer was removed in the ' +
  'Tauri migration, so this host serves the built-in palettes';

// The `why` half of the servers store refusal (`commands/servers.rs::refusal`).
const STORE_WHY_SERVERS =
  'servers.json has no store in this build: its only writer was removed in the ' +
  'Tauri migration, so nothing here writes it';

/** The same `what is not wired to this host yet: why` wrapper the host builds. */
function notWired(what: string, why: string): CommandError {
  return refusal(`${what} is not wired to this host yet: ${why}`);
}

/** The mock has no clock; every timestamp it writes is this fixed instant. */
const MOCK_NOW = '2025-05-30T18:24:00Z';

function refusal(message: string, code: CommandError['code'] = 'notBacked'): CommandError {
  return { code, message };
}

/** A counter shaped like `StatsDto`, so the histogram and the empty state both exist. */
function stats(total: number): Stats {
  const sampleCounts = [2, 6, 11, 18, 26, 31, 24, 16, 9, 4];
  return {
    totalClicks: total,
    leftClicks: Math.round(total * 0.78),
    rightClicks: Math.round(total * 0.22),
    averageCps: '14.2',
    peakCps: '19.0',
    playtime: '01:42:18',
    buckets:
      total === 0
        ? []
        : Array.from({ length: 49 }, (_, index) => ({
            label: (1 + index / 2).toFixed(1),
            count: Math.round(((sampleCounts[index - 21] ?? 0) * total) / 147),
          })),
  };
}

let seq = 1;

export function createMockHost(paletteName = 'Sundown'): HostApi {
  const profile: Record<string, unknown> = { ...MOCK_PROFILE, guiTheme: paletteName };
  const state: Record<string, boolean> = { aimassist: true, nametags: true, gtbhelper: true };
  const listeners = new Set<(event: StateEvent) => void>();
  let captureTarget: string | null = null;

  // The configs on the mock's imaginary disk. A list rather than three constants, because the
  // save and delete answers have to agree with it: a mocked capture that saved a config and then
  // listed the old three would be the mock lying about the host.
  const configNames = ['Daily', 'Bedwars', 'Warmup'];

  // The accounts on the mock's imaginary disk. The account-switcher branch re-adds the row store
  // the Tauri migration removed, so the mock serves plausible rows from memory rather than the
  // refusal the not-yet-wired live host answers with; the shapes are the ones the wired host
  // serves. Rows stay plain records — the mock never reads a field but `id` — and the no-clock
  // rule holds: every timestamp is the fixed MOCK_NOW.
  let importSeq = 0;
  const accounts: Record<string, unknown>[] = [
    {
      id: 'microsoft-notch',
      name: 'Notch',
      uuid: '069a79f4-44e9-4726-a5be-fca90e38aaf5',
      source: 'microsoft',
      addedAt: '2025-05-28T09:12:00Z',
      lastUsedAt: MOCK_NOW,
      hasRefresh: true,
      // The protocol's display_label(): a refresh-backed row reads "(Localts)".
      displayLabel: 'Notch  (Localts)',
    },
    {
      id: 'offline-steve',
      name: 'Steve',
      uuid: 'b50ad385829d3141a2167e7d7539ba7f',
      source: 'offline',
      addedAt: '2025-05-29T14:03:00Z',
      hasRefresh: false,
      displayLabel: 'Steve  (cracked)',
    },
    {
      id: 'cookie-alex',
      name: 'Alex',
      uuid: '7c8f2a1b9d4e4f6a8b0c1d2e3f4a5b6c',
      source: 'cookie',
      addedAt: '2025-05-30T08:41:00Z',
      lastUsedAt: '2025-05-30T17:02:00Z',
      hasRefresh: false,
      displayLabel: 'Alex  (cookie)',
    },
  ];

  /** The store's answer shape: the rows, copied so a caller cannot write the mock's disk. */
  const rows = (): Record<string, unknown>[] => accounts.map((entry) => ({ ...entry }));

  // Every catalog id has a row, like the live host: the rail footer and the header chip have to
  // count the same set, and a capture that showed 39 rows under a 42-module header would be the
  // mock lying about the host rather than about the UI.
  const modules = (): ModuleState[] =>
    MOCK_CATALOG.map(
      (entry) => ({
        id: entry.id,
        enabled: state[entry.id] ?? false,
        supported: entry.id !== 'killaura' || profile.devMode === true,
        key: (profile.moduleKeys as Record<string, number>)?.[entry.id] ?? 0,
        enabledFlag: entry.enabledFlag,
      }),
    );

  const event = (): StateEvent => ({
    seq: seq++,
    atMs: seq * 50,
    connected: true,
    injected: true,
    version: MOCK_MODERN_VERSION,
    capabilitiesRevision: 1,
    stateAgeMs: 18,
    guiOpen: false,
    screenName: 'Hypixel — Bedwars',
    modulesOn: Object.values(state).filter(Boolean).length,
    canClick: true,
    pointerStateSampling: true,
    bridgeUsable: true,
    notes: [],
    armed: state.autoclicker ?? false,
    clicking: false,
    aimSamples: 0,
    enabled: Object.entries(state)
      .filter(([, on]) => on)
      .map(([id]) => id),
    gtb: { hint: 'D_ _ _ _', count: 7, preview: 'd _ _ _ _' },
    stats: stats(18420),
    linkFailure: null,
    capture: null,
    captureTarget: null,
  });

  const document = (): Bootstrap => ({
    catalog: { entries: MOCK_CATALOG, moduleCount: MOCK_CATALOG.length },
    profile: { ...profile },
    modules: modules(),
    keybinds: keybinds(),
    bridge: {
      connected: true,
      injected: true,
      version: MOCK_MODERN_VERSION,
      usable: true,
      support: 'full',
      address: '127.0.0.1:25590',
      modules: MOCK_CATALOG.filter(
        (entry) => entry.id !== 'panic' && entry.id !== 'hudeditor',
      ).map((entry) => entry.id),
      // `reloadmappingsnonce` is a setting on the modern bridge, which is why the Settings tab
      // gates the reload press on it; `reloadMappings` was never one of the session actions.
      settings: [
        'minCPS', 'maxCPS', 'randomizationMode', 'reloadmappingsnonce', 'modulelisteffects',
        ...Object.keys(profile).filter((key) => key.startsWith('autoRod') || key.startsWith('throwpot')).map((key) => key.toLowerCase()),
      ],
      stateFields: ['health', 'inWorld'],
      actions: ['account.getSession', 'account.restoreSession', 'server.join'],
      failure: null,
    },
    palettes: MOCK_PALETTES,
    currentPalette: String(profile.guiTheme ?? 'Sundown'),
    configs: {
      supported: true,
      names: [...configNames],
      directory: 'configs',
      error: null,
    },
    accounts: { supported: true, count: accounts.length, reason: null },
    servers: { supported: false, count: 0, reason: NOT_BACKED_SERVERS },
    stats: stats(18420),
    gtb: { hint: 'D_ _ _ _', count: 7, preview: 'd _ _ _ _' },
    state: event(),
    host: {
      version: '13.0.0',
      platform: 'linux',
      openPath: true,
      inputObservation: true,
      inputSynthesis: true,
      discordRpc: false,
      srvResolution: true,
    },
  });

  function keybinds(): Keybinds {
    const keys = profile.moduleKeys as Record<string, number>;
    return {
      moduleKeys: { ...keys },
      autoRodActionKey: Number(profile.autoRodActionKey ?? 0),
      throwpotActionKey: Number(profile.throwpotActionKey ?? 0),
      blockInActionKey: Number(profile.blockInActionKey ?? 0),
      clutchActionKey: Number(profile.clutchActionKey ?? 0),
    };
  }

  const publish = (): void => {
    const next = event();
    for (const listener of listeners) {
      listener(next);
    }
  };

  return {
    mode: 'mock',
    async bootstrap() {
      return document();
    },
    async stateSnapshot() {
      return event();
    },
    async subscribe(onState) {
      listeners.add(onState);
      onState(event());
      return () => listeners.delete(onState);
    },
    async setModuleEnabled(id, enabled) {
      if (!MOCK_CATALOG.some((entry) => entry.id === id)) {
        throw refusal(`'${id}' is not a catalog module`, 'invalid');
      }
      if (id === 'panic') {
        throw refusal(
          "'panic' has no stored switch: the keybind is the only path in this build",
          'invalid',
        );
      }
      state[id] = enabled;
      publish();
      return modules().find((module) => module.id === id)!;
    },
    async panic() {
      // The host's own reset, minus the close: it disables every module, clears the non-module
      // flags `panic_profile_reset` owns, and drops the randomization mode `JitterEnabled` derives
      // from. The mock has no window to close, so a mocked capture shows the aftermath rather than
      // a blank page.
      for (const id of Object.keys(state)) {
        state[id] = false;
      }
      profile.showModuleList = false;
      profile.showLogo = false;
      profile.discordRpcEnabled = false;
      profile.fightStatusEnabled = false;
      profile.randomizationMode = 0;
      publish();
    },
    async updateProfile(patch) {
      for (const [key, value] of Object.entries(patch)) {
        if (!(key in profile)) {
          throw refusal(`these keys are not profile fields: ${key}`, 'invalid');
        }
        profile[key] = value;
      }
      publish();
      return { ...profile };
    },
    async setModuleKeybind(id, vk) {
      const keys = { ...(profile.moduleKeys as Record<string, number>) };
      if (vk === 0) {
        delete keys[id];
      } else {
        keys[id] = vk;
      }
      profile.moduleKeys = keys;

      publish();
      return modules().find((module) => module.id === id)!;
    },
    async setActionKeybind(action, vk) {
      if (action === 'autoRod') {
        profile.autoRodActionKey = vk;
      } else if (action === 'throwpot') {
        profile.throwpotActionKey = vk;
      } else if (action === 'blockIn') {
        profile.blockInActionKey = vk;
      } else if (action === 'clutch') {
        profile.clutchActionKey = vk;
      } else {
        throw refusal(
          `'${action}' is not an action bind; use 'autoRod', 'throwpot', 'blockIn' or 'clutch'`,
          'invalid',
        );
      }

      publish();
      return keybinds();
    },
    async startKeybindCapture(target) {
      captureTarget = target;
      return target;
    },
    async windowKey(vk, target) {
      if (target !== null) {
        if (target !== captureTarget) return;
        captureTarget = null;
        const next = { ...event(), capture: { target, vk, unbind: vk === 27 } };
        for (const listener of listeners) listener(next);
        return;
      }
      const row = modules().find((module) => module.key === vk);
      if (row && captureTarget === null) {
        state[row.id] = !row.enabled;
        publish();
      }
    },
    async cancelKeybindCapture() {
      captureTarget = null;
    },
    async profileList() {
      return [...configNames];
    },
    async profileLoad(name) {
      profile.name = name;
      publish();
      return { ...profile };
    },
    async profileSave(name, overwrite = true) {
      // The host's save is create-only unless the caller confirms the overwrite, and a collision
      // is the `exists` refusal the card turns into its inline prompt.
      const typed = name.trim();
      if (typed === '') {
        throw refusal('a config needs a name', 'invalid');
      }
      const needle = typed.toLowerCase();
      const existing = configNames.find((entry) => entry.toLowerCase() === needle);
      if (existing !== undefined && !overwrite) {
        throw refusal(
          `a config named '${existing}' already exists; confirm the overwrite to replace it`,
          'exists',
        );
      }
      if (existing === undefined) {
        configNames.push(typed);
      }
      return existing ?? typed;
    },
    async profileDelete(name) {
      const needle = name.toLowerCase();
      const index = configNames.findIndex((entry) => entry.toLowerCase() === needle);
      if (index < 0) {
        throw refusal(`there is no config named '${name}'`, 'invalid');
      }
      configNames.splice(index, 1);
      return [...configNames];
    },
    async openConfigsFolder() {
      throw refusal('this session has no file manager to open the folder with', 'unavailable');
    },
    async paletteApply(name) {
      const palette = MOCK_PALETTES.find((entry) => entry.name === name);
      if (palette === undefined) {
        throw refusal(`'${name}' is not a built-in palette`, 'invalid');
      }
      profile.guiTheme = palette.name;
      publish();
      return { ...profile };
    },
    async paletteSave() {
      throw notWired('saving the palette', NOT_BACKED_PALETTES);
    },
    async paletteDelete() {
      throw notWired('deleting the palette', NOT_BACKED_PALETTES);
    },
    async listTargets() {
      return MOCK_TARGETS;
    },
    async injectTarget(pid) {
      const target = MOCK_TARGETS.find((entry) => entry.pid === pid);
      if (target === undefined) {
        throw refusal(`no process with pid ${pid}`, 'invalid');
      }
      if (!target.likely) {
        throw refusal(`${target.label} is not a Minecraft process`, 'invalid');
      }
      publish();
      return {
        pid,
        library: 'bridge_261.dll',
        remoteBase: 140737488355328,
        report: `injected ${target.label} with the 26.1 bridge`,
      };
    },
    async reloadMappings() {
      return 1;
    },
    async accountGetSession() {
      return 'Signed in as Notch.';
    },
    async accountRestoreSession() {
      return 'Restored Notch.';
    },
    async accountList() {
      return rows();
    },
    async accountSave(row) {
      // The host fills a blank id with a fresh local key instead of refusing the row, so
      // the mock generates one from the same sequence its imports use.
      let id = row.id;
      if (typeof id !== 'string' || id.trim() === '') {
        importSeq += 1;
        id = `saved-${importSeq}`;
        row = { ...row, id };
      }
      const index = accounts.findIndex((entry) => entry.id === id);
      if (index < 0) {
        accounts.push({ ...row });
      } else {
        accounts[index] = { ...row };
      }
      return rows();
    },
    async accountRemove(id) {
      const index = accounts.findIndex((entry) => entry.id === id);
      if (index < 0) {
        throw refusal(`there is no account with id '${id}'`, 'invalid');
      }
      accounts.splice(index, 1);
      return rows();
    },
    async accountUse(id) {
      const account = accounts.find((entry) => entry.id === id);
      if (account === undefined) {
        throw refusal(`there is no account with id '${id}'`, 'invalid');
      }
      account.lastUsedAt = MOCK_NOW;
      return `Switched to ${account.name}.`;
    },
    async accountAddOffline(name) {
      const typed = name.trim();
      // Mirror aoko_protocol::accounts::offline::is_valid_name: 3-16 chars of [A-Za-z0-9_].
      if (!/^[A-Za-z0-9_]{3,16}$/.test(typed)) {
        throw refusal(
          'Usernames must be 3-16 characters using only letters, numbers, and underscores.',
          'invalid',
        );
      }
      // The real store's upsert matches by derived UUID and updates in place, keeping the
      // existing row's id and stamps. The offline UUID is derived from the name, so a
      // case-insensitive name match is the same row.
      const existing = accounts.find(
        (entry) =>
          entry.source === 'offline' &&
          typeof entry.name === 'string' &&
          entry.name.toLowerCase() === typed.toLowerCase(),
      );
      if (existing !== undefined) {
        existing.name = typed;
        existing.displayLabel = `${typed}  (cracked)`;
        return rows();
      }
      importSeq += 1;
      accounts.push({
        id: `offline-${importSeq}`,
        name: typed,
        uuid: '',
        source: 'offline',
        addedAt: MOCK_NOW,
        hasRefresh: false,
        displayLabel: `${typed}  (cracked)`,
      });
      return rows();
    },
    async accountImportPaste(text) {
      const trimmed = text.trim();
      if (trimmed === '') {
        throw refusal('paste some cookie or token text first', 'invalid');
      }
      // Mock: each non-blank line is one imported account.
      const lines = trimmed.split('\n').map((l) => l.trim()).filter((l) => l !== '');
      const imported: unknown[] = [];
      for (const line of lines) {
        importSeq += 1;
        const name = line.length > 20 ? `Imported ${importSeq}` : line;
        const row = {
          id: `import-${importSeq}`,
          name,
          uuid: '',
          source: line.startsWith('eyJ') ? 'token' : 'cookie',
          addedAt: MOCK_NOW,
          hasRefresh: false,
          displayLabel: `${name}  (${line.startsWith('eyJ') ? 'token' : 'cookie'})`,
        };
        accounts.push(row);
        imported.push(row);
      }
      return {
        imported,
        failures: [],
        duplicates: [],
        summary: `${imported.length} imported, 0 failed, 0 duplicates`,
      };
    },
    async accountImportPath(path) {
      const trimmed = path.trim();
      if (trimmed === '') {
        throw refusal('a file or folder path is required', 'invalid');
      }
      // Mock: simulate importing 2 accounts from the path.
      const name = trimmed.split(/[\\/]/).pop() ?? trimmed;
      const imported: unknown[] = [];
      for (let i = 0; i < 2; i++) {
        importSeq += 1;
        const row = {
          id: `import-${importSeq}`,
          name: `${name} #${i + 1}`,
          uuid: '',
          source: 'cookie',
          addedAt: MOCK_NOW,
          hasRefresh: false,
          displayLabel: `${name} #${i + 1}  (cookie)`,
        };
        accounts.push(row);
        imported.push(row);
      }
      return {
        imported,
        failures: [],
        duplicates: [],
        summary: `${imported.length} imported, 0 failed, 0 duplicates`,
      };
    },
    async pickImportFile() {
      // Mock: return a fake path so the screenshot gate shows a filled input.
      return '/mock/import/cookies.txt';
    },
    async serverJoin() {
      return 'Join started. The client is connecting to the server.';
    },
    async serverList() {
      throw notWired('listing the servers', STORE_WHY_SERVERS);
    },
    async serverSave() {
      throw notWired('saving a server', STORE_WHY_SERVERS);
    },
    async serverRemove() {
      throw notWired('removing the server', STORE_WHY_SERVERS);
    },
    async statsReset() {
      return stats(0);
    },
    async windowControl(_action: WindowAction) {
      return;
    },
  };
}
