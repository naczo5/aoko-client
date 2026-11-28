// The loader view and the window/process picker.
//
// The managed app was a two-window app: a 360×310 loader that discovered a Minecraft window and
// injected, then a control panel. The Tauri window is one size, so the loader is a *view* inside
// it and the same list doubles as the picker a user opens from the title bar.
//
// `list_targets` and `inject_target` are real commands. The rows are the host's own
// `TargetDto`s: the label, the version it guessed, the confidence and the reason — no invented
// "ready to inject" state, because a row that cannot be injected says why in its own field.

import { useEffect, useState } from 'react';

import { Card, EmptyState } from '../components/Card';
import { Button, Chip } from '../components/controls';
import { useHost } from '../host/HostProvider';
import type { Target } from '../ipc/contract';

function confidenceTone(target: Target): 'ok' | 'warn' | 'neutral' {
  if (!target.likely) {
    return 'neutral';
  }
  return target.confidence >= 0.8 ? 'ok' : 'warn';
}

/** The rows, shared by the loader and the modal. */
export function TargetRows({ targets, onInjected }: { targets: Target[]; onInjected: () => void }) {
  const host = useHost();
  const [pending, setPending] = useState<number | null>(null);

  if (targets.length === 0) {
    return (
      <EmptyState
        title="No candidate windows"
        detail="The platform's window inspector found no Java process with a Minecraft title. Launch the game, then refresh."
      />
    );
  }

  return (
    <ul className="rows">
      {targets.map((target) => (
        <li key={target.pid}>
          <div className="row" data-selectable="false">
            <div className="row__main">
              <span className="row__title">{target.label}</span>
              <span className="row__sub">
                pid {target.pid} · {target.processName || 'unknown process'} · {target.reason}
              </span>
            </div>
            <div className="row__side">
              {target.version === null ? null : <Chip mono>{target.version}</Chip>}
              <Chip tone={confidenceTone(target)}>
                {target.likely ? `${Math.round(target.confidence * 100)}% match` : 'unlikely'}
              </Chip>
              <Button
                variant={target.likely ? 'primary' : 'ghost'}
                disabled={!target.likely || pending !== null}
                reason="The host does not consider this a Minecraft window, so injecting it would load a bridge into an unrelated process."
                onClick={() => {
                  setPending(target.pid);
                  void host.run(
                    () => host.api.injectTarget(target.pid, target.version),
                    () => {
                      onInjected();
                      void host.reload();
                    },
                  );
                  setPending(null);
                }}
              >
                {pending === target.pid ? 'Injecting…' : 'Inject'}
              </Button>
            </div>
          </div>
        </li>
      ))}
    </ul>
  );
}

/** Loads the list once per mount, with a Refresh that re-reads it. */
function useTargets(): { targets: Target[]; refresh: () => void; loaded: boolean } {
  const host = useHost();
  const [targets, setTargets] = useState<Target[]>([]);
  const [loaded, setLoaded] = useState(false);
  const [nonce, setNonce] = useState(0);

  useEffect(() => {
    void host.run(
      () => host.api.listTargets(),
      (rows) => {
        setTargets(rows);
        setLoaded(true);
      },
    );
  }, [host, nonce]);

  return { targets, refresh: () => setNonce((value) => value + 1), loaded };
}

/** The pre-injection view: what the app shows before a bridge is in the game. */
export function LoaderView({ onOpenPanel }: { onOpenPanel: () => void }) {
  const host = useHost();
  const { targets, refresh, loaded } = useTargets();
  const state = host.state;

  return (
    <div className="content">
      <div className="power">
        <section className="power__hero">
          <span className="eyebrow">pre-injection</span>
          <h2 className="power__title">Pick the game window</h2>
          <p className="power__line">
            Aoko attaches to a running Minecraft or Lunar instance over the bridge. Nothing is
            loaded into a process you do not choose here.
          </p>
          <div className="power__actions">
            <Button variant="primary" onClick={refresh}>
              {loaded ? 'Refresh list' : 'Find windows'}
            </Button>
            <Button variant="ghost" onClick={onOpenPanel}>
              Open the control panel
            </Button>
            <Chip tone={state?.connected === true ? 'ok' : 'warn'}>
              {state?.connected === true ? 'bridge connected' : 'no bridge yet'}
            </Chip>
          </div>
        </section>

        <Card
          title="Targets"
          subject="windows"
          actions={<Chip mono>{targets.length} found</Chip>}
          caption="A row the host calls unlikely is one whose window title does not name Minecraft; it cannot be injected from here."
        >
          <TargetRows targets={targets} onInjected={refresh} />
        </Card>
      </div>
    </div>
  );
}

/** The same list as a floating picker, opened from the title bar. */
export function TargetPickerModal({ onClose }: { onClose: () => void }) {
  const { targets, refresh } = useTargets();
  return (
    <div className="scrim" role="dialog" aria-modal="true" aria-label="Window and process picker">
      <div className="sheet">
        <header className="sheet__head">
          <span className="sheet__title">Window &amp; process picker</span>
          <Chip mono>{targets.length}</Chip>
          <Button variant="ghost" onClick={refresh}>
            Refresh
          </Button>
          <Button variant="ghost" onClick={onClose}>
            Close
          </Button>
        </header>
        <div className="sheet__results">
          <TargetRows targets={targets} onInjected={refresh} />
        </div>
        <footer className="sheet__foot">
          <span>Injection loads the bridge DLL into the chosen process.</span>
        </footer>
      </div>
    </div>
  );
}
