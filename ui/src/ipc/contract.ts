// The IPC contract, mirrored from Rust.
//
// Every interface below is a hand-written mirror of a `#[derive(Serialize)]` struct in
// `crates/aoko-tauri/src/ipc/`, and `cargo test -p aoko-tauri --test ipc_contract` parses THIS
// FILE and fails when a field exists on one side and not the other. The parser is deliberately
// simple, so the declarations keep to a shape it can read:
//
//   * one interface per payload, named exactly as the Rust type;
//   * one field per line, `name: type;`, no inline object literals (use a named interface);
//   * no comments inside an interface body.
//
// The identifier unions are not hand-kept: they come from `contract.snapshot.json`, which the
// Rust binary `ipc_snapshot` generates and the drift test pins. A new catalog module therefore
// reaches TypeScript without an edit here.

import snapshot from './contract.snapshot.json';

/** Every catalog module id, generated from `aoko_protocol::module_catalog::ALL`. */
export const MODULE_IDS: readonly string[] = snapshot.modules;
/** Every built-in palette name, generated from the protocol's palette table. */
export const PALETTE_NAMES: readonly string[] = snapshot.palettes;
/** Every `updateProfile` patch key, generated from the profile schema. */
export const PATCH_KEYS: readonly string[] = snapshot.patchKeys;
/** The one event the host emits. */
export const STATE_EVENT: string = snapshot.stateEvent;
/** How many colour roles a palette carries. */
export const PALETTE_ROLE_COUNT: number = snapshot.paletteRoleCount;

/** The virtual-key code the host stores for "clear this bind". */
export const UNBIND_VK = 0;

/** `CommandError::code` values. */
export type ErrorCode = 'invalid' | 'exists' | 'notBacked' | 'unavailable' | 'internal';

/** A refused command, as the rejected promise's value. */
export interface CommandError {
  code: ErrorCode;
  message: string;
}

/** `BootstrapDto`: everything the first paint needs. */
export interface Bootstrap {
  catalog: Catalog;
  profile: ProfileDocument;
  modules: ModuleState[];
  keybinds: Keybinds;
  bridge: BridgeStatus;
  palettes: Palette[];
  currentPalette: string;
  configs: Configs;
  accounts: CollectionStatus;
  servers: CollectionStatus;
  stats: Stats;
  gtb: Gtb;
  state: StateEvent;
  host: HostInfo;
}

/** `CatalogDto`. */
export interface Catalog {
  entries: CatalogEntry[];
  moduleCount: number;
}

/** `CatalogEntryDto`. */
export interface CatalogEntry {
  id: string;
  displayName: string;
  devOnly: boolean;
  beta: boolean;
  keybindable: boolean;
  discord: boolean;
  overlay: boolean;
  capability: boolean;
  enabledFlag: string;
  settings: SettingSpec[];
}

/** `SettingSpecDto`: the bounds a settings control must honour. */
export interface SettingSpec {
  wireKey: string;
  property: string;
  min: number;
  max: number;
  default: number;
}

/** `ModuleStateDto`. */
export interface ModuleState {
  id: string;
  enabled: boolean;
  supported: boolean;
  key: number;
  enabledFlag: string;
}

/** `KeybindsDto`. */
export interface Keybinds {
  moduleKeys: Record<string, number>;
  autoRodActionKey: number;
  throwpotActionKey: number;
  blockInActionKey: number;
  clutchActionKey: number;
}

/** `BridgeStatusDto`. */
export interface BridgeStatus {
  connected: boolean;
  injected: boolean;
  version: string | null;
  usable: boolean;
  support: string;
  address: string;
  modules: string[];
  settings: string[];
  stateFields: string[];
  actions: string[];
  failure: string | null;
}

/** `PaletteDto`. */
export interface Palette {
  name: string;
  builtin: boolean;
  roles: PaletteRoles;
}

/** `PaletteRolesDto`: the ten `MainWindow.GuiPalettes` roles as `#RRGGBB`. */
export interface PaletteRoles {
  background: string;
  panel: string;
  sliderBackground: string;
  sliderForeground: string;
  accent: string;
  accentSecondary: string;
  text: string;
  dimText: string;
  tabSelected: string;
  tabHover: string;
}

/** `ConfigsDto`. */
export interface Configs {
  supported: boolean;
  names: string[];
  directory: string | null;
  error: string | null;
}

/** `CollectionStatusDto`: a family of rows this build refuses, with the reason. */
export interface CollectionStatus {
  supported: boolean;
  count: number;
  reason: string | null;
}

/** `HostInfoDto`. */
export interface HostInfo {
  version: string;
  platform: string;
  openPath: boolean;
  inputObservation: boolean;
  inputSynthesis: boolean;
  discordRpc: boolean;
  srvResolution: boolean;
}

/** `StatsDto`. */
export interface Stats {
  totalClicks: number;
  leftClicks: number;
  rightClicks: number;
  averageCps: string;
  peakCps: string;
  playtime: string;
  buckets: StatsBucket[];
}

/** `StatsBucketDto`. */
export interface StatsBucket {
  label: string;
  count: number;
}

/** `GtbDto`. */
export interface Gtb {
  hint: string;
  count: number;
  preview: string;
}

/** `StateEventDto`: the payload of `aoko://state`. */
export interface StateEvent {
  seq: number;
  atMs: number;
  connected: boolean;
  injected: boolean;
  version: string | null;
  capabilitiesRevision: number;
  stateAgeMs: number | null;
  guiOpen: boolean;
  screenName: string | null;
  modulesOn: number;
  canClick: boolean;
  pointerStateSampling: boolean;
  bridgeUsable: boolean;
  notes: string[];
  armed: boolean;
  clicking: boolean;
  aimSamples: number | null;
  enabled: string[];
  gtb: Gtb;
  stats: Stats;
  linkFailure: LinkFailure | null;
  capture: Capture | null;
  captureTarget: string | null;
}

/** `CaptureDto`: the key recorded for a pending capture. */
export interface Capture {
  target: string;
  vk: number;
  unbind: boolean;
}

/** `LinkFailureDto`: why the bridge link is down. */
export interface LinkFailure {
  kind: string;
  port: number | null;
  message: string;
}

/** `TargetDto`: one row of the window/process picker. */
export interface Target {
  pid: number;
  title: string;
  processName: string;
  client: string;
  version: string | null;
  confidence: number;
  reason: string;
  label: string;
  likely: boolean;
}

/** `InjectionDto`: what an injection did. */
export interface Injection {
  pid: number;
  library: string;
  remoteBase: number | null;
  report: string;
}

/**
 * The working profile, keyed exactly as the profile document on disk.
 *
 * `updateProfile` takes a partial version of this, so the keys are `PATCH_KEYS`; typed as an
 * index signature because the schema has 182 keys and duplicating them here would be a second
 * source of truth. A settings control sends `wireKey`, which is a patch key.
 */
export type ProfileDocument = Record<string, unknown>;
