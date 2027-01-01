// The shipped implementation: one wrapper per registered command, plus the event stream.
//
// Nothing is cached or re-derived here. `bootstrap()` and `aoko://state` are the host's own
// documents, and every mutation is one command whose result is the host's answer — a clamped
// value, a rewritten profile, a refusal. The window repaints from that answer rather than from
// what it asked for, which is why a slider can never show a value Rust rejected.

import { listen } from '@tauri-apps/api/event';
import { open } from '@tauri-apps/plugin-dialog';

import * as ipc from '../ipc/commands';
import { STATE_EVENT, type StateEvent } from '../ipc/contract';
import type { HostApi } from './types';

export const liveHost: HostApi = {
  mode: 'live',
  bootstrap: ipc.bootstrap,
  stateSnapshot: ipc.stateSnapshot,
  async subscribe(onState) {
    return listen<StateEvent>(STATE_EVENT, (event) => {
      onState(event.payload);
    });
  },
  setModuleEnabled: ipc.setModuleEnabled,
  panic: ipc.panic,
  updateProfile: ipc.updateProfile,
  setModuleKeybind: ipc.setModuleKeybind,
  setActionKeybind: ipc.setActionKeybind,
  startKeybindCapture: ipc.startKeybindCapture,
  windowKey: ipc.windowKey,
  cancelKeybindCapture: ipc.cancelKeybindCapture,
  profileList: ipc.profileList,
  profileLoad: ipc.profileLoad,
  profileSave: ipc.profileSave,
  profileDelete: ipc.profileDelete,
  openConfigsFolder: ipc.openConfigsFolder,
  paletteApply: ipc.paletteApply,
  paletteSave: ipc.paletteSave,
  paletteDelete: ipc.paletteDelete,
  listTargets: ipc.listTargets,
  injectTarget: ipc.injectTarget,
  reloadMappings: ipc.reloadMappings,
  accountGetSession: ipc.accountGetSession,
  accountRestoreSession: ipc.accountRestoreSession,
  accountList: ipc.accountList,
  accountSave: ipc.accountSave,
  accountRemove: ipc.accountRemove,
  accountUse: ipc.accountUse,
  accountAddOffline: ipc.accountAddOffline,
  accountImportPaste: ipc.accountImportPaste,
  accountImportPath: ipc.accountImportPath,
  async pickImportFile() {
    // One file, not a folder: the host also accepts a folder path typed by hand, so the
    // picker stays the narrow control and the text field carries the wider claim.
    const selected = await open({
      multiple: false,
      directory: false,
      filters: [
        {
          name: 'Import files',
          extensions: ['txt', 'json', 'cookies', 'cookie'],
        },
      ],
    });
    return typeof selected === 'string' ? selected : null;
  },
  serverJoin: ipc.serverJoin,
  serverList: ipc.serverList,
  serverSave: ipc.serverSave,
  serverRemove: ipc.serverRemove,
  statsReset: ipc.statsReset,
  windowControl: ipc.windowControl,
};
