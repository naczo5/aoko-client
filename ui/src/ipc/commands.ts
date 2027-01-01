// The typed wrapper over `invoke`.
//
// One function per Rust command, named the way a component wants to call it. The Rust side is
// snake_case with camelCase arguments (`#[tauri::command(rename_all = "camelCase")]`), so every
// mapping lives here and no component has to remember a wire name.
//
// A rejected promise carries a `CommandError`, so `refusal()` turns any thrown value into one:
// a component that renders `error.message` then shows the host's own sentence, never
// "undefined".

import { invoke } from '@tauri-apps/api/core';
import type {
  Bootstrap,
  Capture,
  CommandError,
  Keybinds,
  ModuleState,
  Palette,
  StateEvent,
  Stats,
  Target,
  Injection,
  ErrorCode,
} from './contract';

/** The IPC commands, by the name the host registers. */
export const COMMANDS = {
  bootstrap: 'bootstrap',
  paletteList: 'palette_list',
  paletteApply: 'palette_apply',
  paletteSave: 'palette_save',
  paletteDelete: 'palette_delete',
  setModuleEnabled: 'set_module_enabled',
  moduleList: 'module_list',
  panic: 'panic',
  updateProfile: 'update_profile',
  getProfile: 'get_profile',
  setModuleKeybind: 'set_module_keybind',
  setActionKeybind: 'set_action_keybind',
  startKeybindCapture: 'start_keybind_capture',
  windowKey: 'window_key',
  cancelKeybindCapture: 'cancel_keybind_capture',
  keybindList: 'keybind_list',
  profileList: 'profile_list',
  profileLoad: 'profile_load',
  profileSave: 'profile_save',
  profileDelete: 'profile_delete',
  openConfigsFolder: 'open_configs_folder',
  listTargets: 'list_targets',
  injectTarget: 'inject_target',
  reloadMappings: 'reload_mappings',
  accountGetSession: 'account_get_session',
  accountRestoreSession: 'account_restore_session',
  accountList: 'account_list',
  accountSave: 'account_save',
  accountRemove: 'account_remove',
  accountUse: 'account_use',
  accountAddOffline: 'account_add_offline',
  accountImportPaste: 'account_import_paste',
  accountImportPath: 'account_import_path',
  serverJoin: 'server_join',
  serverList: 'server_list',
  serverSave: 'server_save',
  serverRemove: 'server_remove',
  statsReset: 'stats_reset',
  stateSnapshot: 'state_snapshot',
  windowControl: 'window_control',
} as const;

/** Turns anything thrown by `invoke` into the host's error shape. */
export function refusal(error: unknown): CommandError {
  if (typeof error === 'object' && error !== null && 'code' in error && 'message' in error) {
    const candidate = error as { code: unknown; message: unknown };
    if (typeof candidate.code === 'string' && typeof candidate.message === 'string') {
      return { code: candidate.code as ErrorCode, message: candidate.message };
    }
  }
  return { code: 'internal', message: String(error) };
}

export const bootstrap = (): Promise<Bootstrap> => invoke(COMMANDS.bootstrap);
export const paletteList = (): Promise<Palette[]> => invoke(COMMANDS.paletteList);

export const paletteApply = (name: string): Promise<Record<string, unknown>> =>
  invoke(COMMANDS.paletteApply, { name });

export const paletteSave = (name: string): Promise<Record<string, unknown>> =>
  invoke(COMMANDS.paletteSave, { name });

export const paletteDelete = (name: string): Promise<Record<string, unknown>> =>
  invoke(COMMANDS.paletteDelete, { name });
export const moduleList = (): Promise<ModuleState[]> => invoke(COMMANDS.moduleList);
export const panic = (): Promise<void> => invoke(COMMANDS.panic);
export const getProfile = (): Promise<Record<string, unknown>> => invoke(COMMANDS.getProfile);
export const stateSnapshot = (): Promise<StateEvent> => invoke(COMMANDS.stateSnapshot);
export const keybindList = (): Promise<Keybinds> => invoke(COMMANDS.keybindList);
export const profileList = (): Promise<string[]> => invoke(COMMANDS.profileList);
export const listTargets = (): Promise<Target[]> => invoke(COMMANDS.listTargets);
export const statsReset = (): Promise<Stats> => invoke(COMMANDS.statsReset);

export const setModuleEnabled = (id: string, enabled: boolean): Promise<ModuleState> =>
  invoke(COMMANDS.setModuleEnabled, { id, enabled });

export const updateProfile = (patch: Record<string, unknown>): Promise<Record<string, unknown>> =>
  invoke(COMMANDS.updateProfile, { patch });

export const setModuleKeybind = (id: string, vk: number): Promise<ModuleState> =>
  invoke(COMMANDS.setModuleKeybind, { id, vk });

export const setActionKeybind = (action: string, vk: number): Promise<Keybinds> =>
  invoke(COMMANDS.setActionKeybind, { action, vk });

export const startKeybindCapture = (target: string): Promise<string | null> =>
  invoke(COMMANDS.startKeybindCapture, { target });

export const windowKey = (vk: number, target: string | null): Promise<void> =>
  invoke(COMMANDS.windowKey, { vk, target });

export const cancelKeybindCapture = (): Promise<void> => invoke(COMMANDS.cancelKeybindCapture);

export const profileLoad = (name: string): Promise<Record<string, unknown>> =>
  invoke(COMMANDS.profileLoad, { name });

/**
 * Saves the working profile under `name`, returning the store's sanitised name.
 *
 * `overwrite` defaults to `true`, which is what saving over the config the picker holds
 * selected means. A name typed into the name box is sent as `false`: the host then refuses a
 * name that already exists — after sanitisation, or as the same file on a case-insensitive
 * volume — with the `exists` code, and the caller asks before replacing it.
 */
export const profileSave = (name: string, overwrite = true): Promise<string> =>
  invoke(COMMANDS.profileSave, { name, overwrite });

export const profileDelete = (name: string): Promise<string[]> =>
  invoke(COMMANDS.profileDelete, { name });

export const openConfigsFolder = (): Promise<void> => invoke(COMMANDS.openConfigsFolder);

export const injectTarget = (pid: number, version: string | null): Promise<Injection> =>
  invoke(COMMANDS.injectTarget, { pid, version });

export const reloadMappings = (): Promise<number> => invoke(COMMANDS.reloadMappings);

export const accountGetSession = (): Promise<string> => invoke(COMMANDS.accountGetSession);

export const accountRestoreSession = (): Promise<string> =>
  invoke(COMMANDS.accountRestoreSession);

export const accountList = (): Promise<unknown[]> => invoke(COMMANDS.accountList);

export const serverJoin = (hostName: string, port: number): Promise<string> =>
  invoke(COMMANDS.serverJoin, { hostName, port });

export const serverList = (): Promise<unknown[]> => invoke(COMMANDS.serverList);

/** The result of a bulk account import. */
export interface ImportResult {
  /** Imported account rows (tokens stripped). */
  imported: unknown[];
  /** Records that failed, with reasons. */
  failures: Array<{ label: string; reason: string }>;
  /** Labels of records that matched an existing account. */
  duplicates: string[];
  /** One-line summary, e.g. "3 imported, 1 failed, 1 duplicate". */
  summary: string;
}

export type WindowAction = 'minimize' | 'maximize' | 'close' | 'drag';

export const windowControl = (action: WindowAction): Promise<void> =>
  invoke(COMMANDS.windowControl, { action });

/** A capture the host reported, ready to store or to clear. */
export function captureValue(capture: Capture): number {
  return capture.unbind ? 0 : capture.vk;
}

// The store commands, wrapped so the surface is complete. The live host answers `notBacked` for
// every store row while the `accounts.json` / `servers.json` file layer is absent (its only
// writer was removed in the Tauri migration); the account-switcher branch re-adds that store. The
// Accounts tab calls the account commands either way and renders a refusal inside the list card
// where the rows would be, so an unbacked store never reads as an empty list. The servers tab has
// no list yet and sends nothing.
export const accountSave = (row: Record<string, unknown>): Promise<unknown[]> =>
  invoke(COMMANDS.accountSave, { row });

export const accountRemove = (id: string): Promise<unknown[]> =>
  invoke(COMMANDS.accountRemove, { id });

export const accountUse = (id: string): Promise<string> => invoke(COMMANDS.accountUse, { id });

// The three account-switcher commands. The host registers them separately from this window; they
// are declared here with the rest of the surface so the Accounts tab calls them through `host.api`
// like any other command. Each answers with the refreshed row list, like the other store writes.
export const accountAddOffline = (name: string): Promise<unknown[]> =>
  invoke(COMMANDS.accountAddOffline, { name });

export const accountImportPaste = (text: string): Promise<ImportResult> =>
  invoke(COMMANDS.accountImportPaste, { text });

export const accountImportPath = (path: string): Promise<ImportResult> =>
  invoke(COMMANDS.accountImportPath, { path });

export const serverSave = (row: Record<string, unknown>): Promise<unknown[]> =>
  invoke(COMMANDS.serverSave, { row });

export const serverRemove = (id: string): Promise<unknown[]> =>
  invoke(COMMANDS.serverRemove, { id });
