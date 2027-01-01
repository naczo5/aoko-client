// The window's whole view of the host.
//
// One interface, two implementations: `live.ts` calls the Tauri commands, `mock.ts` answers the
// same calls from memory for the screenshot gate (`?mock=slate`). Components never import
// `@tauri-apps/api` and never branch on the mode, so a mocked surface and the shipped one are
// the same code path — the only thing that differs is who answers.

import type {
  Bootstrap,
  CommandError,
  Injection,
  Keybinds,
  ModuleState,
  StateEvent,
  Stats,
  Target,
} from '../ipc/contract';
import type { WindowAction, ImportResult } from '../ipc/commands';

/** Which implementation is answering. Shown in the footer so a capture cannot lie. */
export type HostMode = 'live' | 'mock';

export interface HostApi {
  readonly mode: HostMode;
  bootstrap(): Promise<Bootstrap>;
  stateSnapshot(): Promise<StateEvent>;
  /** Subscribes to `aoko://state`; the returned function unsubscribes. */
  subscribe(onState: (event: StateEvent) => void): Promise<() => void>;
  setModuleEnabled(id: string, enabled: boolean): Promise<ModuleState>;
  /**
   * The kill switch: every switch off, the non-module flags cleared, then the window closed.
   *
   * Answers as soon as the reset has landed; the host closes the window itself once the final
   * config frame has had time to reach the bridge.
   */
  panic(): Promise<void>;
  updateProfile(patch: Record<string, unknown>): Promise<Record<string, unknown>>;
  setModuleKeybind(id: string, vk: number): Promise<ModuleState>;
  setActionKeybind(action: string, vk: number): Promise<Keybinds>;
  startKeybindCapture(target: string): Promise<string | null>;
  windowKey(vk: number, target: string | null): Promise<void>;
  cancelKeybindCapture(): Promise<void>;
  profileList(): Promise<string[]>;
  profileLoad(name: string): Promise<Record<string, unknown>>;
  /**
   * Saves the working profile under `name`, returning the store's sanitised name.
   *
   * `overwrite: false` makes the save create-only: the host answers with the `exists` code
   * when the name is already taken, which is the question the card asks before replacing it.
   * Omitted means `true`.
   */
  profileSave(name: string, overwrite?: boolean): Promise<string>;
  profileDelete(name: string): Promise<string[]>;
  openConfigsFolder(): Promise<void>;
  paletteApply(name: string): Promise<Record<string, unknown>>;
  paletteSave(name: string): Promise<Record<string, unknown>>;
  paletteDelete(name: string): Promise<Record<string, unknown>>;
  listTargets(): Promise<Target[]>;
  injectTarget(pid: number, version: string | null): Promise<Injection>;
  reloadMappings(): Promise<number>;
  accountGetSession(): Promise<string>;
  accountRestoreSession(): Promise<string>;
  accountList(): Promise<unknown[]>;
  accountSave(row: Record<string, unknown>): Promise<unknown[]>;
  accountRemove(id: string): Promise<unknown[]>;
  accountUse(id: string): Promise<string>;
  accountAddOffline(name: string): Promise<unknown[]>;
  accountImportPaste(text: string): Promise<ImportResult>;
  accountImportPath(path: string): Promise<ImportResult>;
  /** Opens a native file picker for import files. Returns the selected path, or null if cancelled. */
  pickImportFile(): Promise<string | null>;
  serverJoin(hostName: string, port: number): Promise<string>;
  serverList(): Promise<unknown[]>;
  serverSave(row: Record<string, unknown>): Promise<unknown[]>;
  serverRemove(id: string): Promise<unknown[]>;
  statsReset(): Promise<Stats>;
  windowControl(action: WindowAction): Promise<void>;
}

/** The refusal shape, for the two places the mock needs to reproduce one. */
export type Refusal = CommandError;
