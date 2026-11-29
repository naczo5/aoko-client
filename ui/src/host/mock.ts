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
import { MOCK_CATALOG, MOCK_PALETTES, MOCK_PROFILE, MOCK_TARGETS } from './mock-data';

// The host publishes these two sentences verbatim (`host/snapshot.rs` `UNBACKED_STORES` and
// `host/ops.rs::custom_palette_refusal`). The mock repeats them rather than paraphrasing, so a
// mocked capture and a live capture of the same refusal cannot disagree.
const NOT_BACKED_ACCOUNTS =
  'the accounts and servers file layer was removed in the Tauri migration, and this build has ' +
  'no replacement; it reads and writes neither accounts.json nor servers.json';

const NOT_BACKED_SERVERS = NOT_BACKED_ACCOUNTS;

const NOT_BACKED_PALETTES =
  'user palettes have no store in this build: their only writer was removed in the ' +
  'Tauri migration, so this host serves the 20 built-in palettes';

// The `why` half of the two store refusals (`commands/accounts.rs::refusal`,
// `commands/servers.rs::refusal`). `bootstrap` carries the shorter `UNBACKED_STORES` sentence
// above; the commands name the file nothing writes.
const STORE_WHY_ACCOUNTS =
  'accounts.json has no store in this build: its only writer was removed in the ' +
  'Tauri migration, so nothing here writes it';

const STORE_WHY_SERVERS = STORE_WHY_ACCOUNTS.replace('accounts.json', 'servers.json');

/** The same `what is not wired to this host yet: why` wrapper the host builds. */
function notWired(what: string, why: string): CommandError {
  return refusal(`${what} is not wired to this host yet: ${why}`);
}

function refusal(message: string, code: CommandError['code'] = 'notBacked'): CommandError {
  return { code, message };
}

/** A counter shaped like `StatsDto`, so the histogram and the empty state both exist. */
function stats(total: number): Stats {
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
        : [2, 6, 11, 18, 26, 31, 24, 16, 9, 4].map((count, index) => ({
            label: `${index * 2 + 2}`,
            count: Math.round((count * total) / 165),
          })),
  };
}

let seq = 1;

export function createMockHost(paletteName = 'Frost Night'): HostApi {
  const profile: Record<string, unknown> = { ...MOCK_PROFILE, guiTheme: paletteName };
  const state: Record<string, boolean> = { aimassist: true, nametags: true, gtbhelper: true };
  const listeners = new Set<(event: StateEvent) => void>();
  // The mock has no key hook, so a capture never records a press; the button shows the armed
  // state and the gate stays on the live host.

  // The configs on the mock's imaginary disk. A list rather than three constants, because the
  // save and delete answers have to agree with it: a mocked capture that saved a config and then
  // listed the old three would be the mock lying about the host.
  const configNames = ['Daily', 'Bedwars', 'Warmup'];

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
    version: '1.21.4',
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
      version: '1.21.4',
      usable: true,
      support: 'full',
      address: '127.0.0.1:25590',
      modules: MOCK_CATALOG.filter(
        (entry) => entry.id !== 'panic' && entry.id !== 'hudeditor',
      ).map((entry) => entry.id),
      // `reloadmappingsnonce` is a setting on the modern bridge, which is why the Settings tab
      // gates the reload press on it; `reloadMappings` was never one of the session actions.
      settings: ['minCPS', 'maxCPS', 'randomizationMode', 'reloadmappingsnonce'],
      stateFields: ['health', 'inWorld'],
      actions: ['account.getSession', 'account.restoreSession', 'server.join'],
      failure: null,
    },
    palettes: MOCK_PALETTES,
    currentPalette: String(profile.guiTheme ?? 'Frost Night'),
    configs: {
      supported: true,
      names: [...configNames],
      directory: 'configs',
      error: null,
    },
    accounts: { supported: false, count: 0, reason: NOT_BACKED_ACCOUNTS },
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
      } else {
        throw refusal(`'${action}' is not an action bind; use 'autoRod' or 'throwpot'`, 'invalid');
      }

      publish();
      return keybinds();
    },
    async startKeybindCapture(target) {

      return target;
    },
    async cancelKeybindCapture() {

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
      throw notWired('listing the accounts', STORE_WHY_ACCOUNTS);
    },
    async accountSave() {
      throw notWired('saving an account', STORE_WHY_ACCOUNTS);
    },
    async accountRemove() {
      throw notWired('removing the account', STORE_WHY_ACCOUNTS);
    },
    async accountUse() {
      throw notWired('switching to the account', STORE_WHY_ACCOUNTS);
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
