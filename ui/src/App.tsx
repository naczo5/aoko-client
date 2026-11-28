// The control panel: a dumb, typed view over the Rust host.
//
// It renders what `bootstrap()` and `aoko://state` say, and every press is one IPC command.
// There is no click loop, no aim assist, no bridge logic and no keybind dispatch here — those
// are Rust, and a rule in the playbook (section 1, rule 1) forbids moving them into JavaScript.
//
// This is Phase 2's proving surface, not the nine tabs: Phase 3 owns the layout, the palette
// picker's visual grid and the dialogs. What it must prove is that the contract works — that
// every catalog module arrives, that a switch round-trips, that a keybind capture reports the
// code the hook recorded, and that a refusal is shown in the host's own words.

import { useEffect, useMemo, useState } from 'react';

import { ConfigPanel } from './components/ConfigPanel';
import { ModuleCard } from './components/ModuleCard';
import { StatusBar } from './components/StatusBar';
import { useHost } from './hooks/useHost';
import * as ipc from './ipc/commands';
import { UNBIND_VK, type ModuleState } from './ipc/contract';

/** The grid, filtered to what the host says is present. */
export function App() {
  const host = useHost();
  const [capturingFor, setCapturingFor] = useState<string | null>(null);

  const modules = host.bootstrap?.modules ?? [];
  const catalog = host.bootstrap?.catalog.entries ?? [];
  const profile = host.bootstrap?.profile ?? {};

  const byId = useMemo(() => {
    const table = new Map<string, ModuleState>();
    for (const module of modules) {
      table.set(module.id, module);
    }
    return table;
  }, [modules]);

  const settings = useMemo(() => numbersFrom(profile), [profile]);

  const capture = host.state?.capture ?? null;
  const captureTarget = host.state?.captureTarget ?? null;

  // The capture result arrives on the state event, so it is applied from an effect rather than
  // from the call that asked for it: the press comes from the Rust hook, not from this window.
  useEffect(() => {
    if (capture === null || capturingFor === null || capture.target !== capturingFor) {
      return;
    }
    void host.run(
      () => ipc.setModuleKeybind(capture.target, ipc.captureValue(capture)),
      () => {
        setCapturingFor(null);
        void host.reload();
      },
    );
  }, [capture, capturingFor, host]);

  return (
    <div className="app" data-palette={host.bootstrap?.currentPalette ?? 'Slate'}>
      <div className="drag-strip" onDoubleClick={() => void host.run(() => ipc.windowControl('maximize'))} />
      <StatusBar state={host.state} host={host.bootstrap?.host ?? null} eventCount={host.eventCount} />

      {host.error !== null ? (
        <div className="banner" role="alert">
          <span className="banner__code">{host.error.code}</span>
          <span className="banner__message">{host.error.message}</span>
          <button type="button" className="button button--small" onClick={host.dismiss}>
            Dismiss
          </button>
        </div>
      ) : null}

      <main className="body">
        <section className="panel panel--wide">
          <h2 className="panel__title">
            Modules <span className="panel__count">{catalog.length}</span>
          </h2>
          {host.bootstrap === null ? (
            <p className="panel__note">Waiting for the host…</p>
          ) : (
            <div className="grid">
              {catalog.map((entry) => (
                <ModuleCard
                  key={entry.id}
                  entry={entry}
                  state={byId.get(entry.id)}
                  capturing={capturingFor === entry.id || captureTarget === entry.id}
                  keyLabel={keyLabel(byId.get(entry.id)?.key ?? 0)}
                  values={settings}
                  onToggle={(id, enabled) => {
                    void host.run(
                      () => ipc.setModuleEnabled(id, enabled),
                      () => void host.reload(),
                    );
                  }}
                  onCapture={(id) => {
                    setCapturingFor(id);
                    void host.run(() => ipc.startKeybindCapture(id));
                  }}
                  onSetting={(wireKey, value) => {
                    void host.run(
                      () => ipc.updateProfile({ [wireKey]: value }),
                      () => void host.reload(),
                    );
                  }}
                />
              ))}
            </div>
          )}
        </section>

        <aside className="side">
          <section className="panel">
            <h2 className="panel__title">Palette</h2>
            <select
              className="text"
              value={host.bootstrap?.currentPalette ?? 'Slate'}
              onChange={(event) => {
                void host.run(
                  () => ipc.paletteApply(event.target.value),
                  () => void host.reload(),
                );
              }}
            >
              {(host.bootstrap?.palettes ?? []).map((palette) => (
                <option key={palette.name} value={palette.name}>
                  {palette.name}
                </option>
              ))}
            </select>
            <p className="panel__note">
              Roles: {Object.keys(host.bootstrap?.palettes[0]?.roles ?? {}).length} ({UNBIND_VK} clears a
              bind)
            </p>
          </section>

          <section className="panel">
            <h2 className="panel__title">Stats</h2>
            <dl className="facts">
              <div>
                <dt>Total</dt>
                <dd>{host.state?.stats.totalClicks ?? 0}</dd>
              </div>
              <div>
                <dt>Left / right</dt>
                <dd>
                  {host.state?.stats.leftClicks ?? 0} / {host.state?.stats.rightClicks ?? 0}
                </dd>
              </div>
              <div>
                <dt>Average CPS</dt>
                <dd>{host.state?.stats.averageCps ?? '0.0'}</dd>
              </div>
              <div>
                <dt>Peak CPS</dt>
                <dd>{host.state?.stats.peakCps ?? '0.0'}</dd>
              </div>
              <div>
                <dt>Playtime</dt>
                <dd>{host.state?.stats.playtime ?? '00:00:00'}</dd>
              </div>
              <div>
                <dt>GTB</dt>
                <dd className="dim">{host.state?.gtb.preview ?? '-'}</dd>
              </div>
            </dl>
            <button type="button" className="button" onClick={() => void host.run(ipc.statsReset)}>
              Reset stats
            </button>
          </section>

          {host.bootstrap !== null ? (
            <ConfigPanel
              configs={host.bootstrap.configs}
              bridge={host.bootstrap.bridge}
              accounts={host.bootstrap.accounts}
              servers={host.bootstrap.servers}
              onLoad={(name) => void host.run(() => ipc.profileLoad(name), () => void host.reload())}
              onSave={(name) => void host.run(() => ipc.profileSave(name), () => void host.reload())}
              onDelete={(name) => void host.run(() => ipc.profileDelete(name), () => void host.reload())}
              onOpenFolder={() => void host.run(ipc.openConfigsFolder)}
              onGetSession={() => void host.run(ipc.accountGetSession)}
              onRestoreSession={() => void host.run(ipc.accountRestoreSession)}
              onReloadMappings={() => void host.run(ipc.reloadMappings)}
              onJoin={(serverHost, port) => void host.run(() => ipc.serverJoin(serverHost, port))}
            />
          ) : null}
        </aside>
      </main>
    </div>
  );
}

/** Every number in the profile, keyed by its document name. */
function numbersFrom(profile: Record<string, unknown>): Record<string, number> {
  const numbers: Record<string, number> = {};
  for (const [key, value] of Object.entries(profile)) {
    if (typeof value === 'number') {
      numbers[key] = value;
    }
  }
  return numbers;
}

/** A virtual-key code as the keycap the managed UI showed. */
export function keyLabel(vk: number): string {
  switch (vk) {
    case 0:
      return 'Unbound';
    case 0x01:
      return 'Mouse 1';
    case 0x02:
      return 'Mouse 2';
    case 0x04:
      return 'Mouse 3';
    case 0x05:
      return 'Mouse 4';
    case 0x06:
      return 'Mouse 5';
    default:
      break;
  }
  if ((vk >= 0x30 && vk <= 0x39) || (vk >= 0x41 && vk <= 0x5a)) {
    return String.fromCharCode(vk);
  }
  return `VK 0x${vk.toString(16).toUpperCase()}`;
}
