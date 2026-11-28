// The game window picker.
//
// `list_targets` and `inject_target` are real commands. The rows are the host's own `TargetDto`s:
// the label, the version it guessed and whether it believes the window is Minecraft. A row the
// host does not believe in keeps its button disabled, and the reason it gave is the tooltip.

import { useEffect, useState } from 'react';

import { EmptyState } from '../components/Card';
import { Button } from '../components/controls';
import { useHost } from '../host/HostProvider';
import type { Target } from '../ipc/contract';

/** The rows. */
function TargetRows({ targets, onInjected }: { targets: Target[]; onInjected: () => void }) {
  const host = useHost();
  const [pending, setPending] = useState<number | null>(null);

  if (targets.length === 0) {
    return <EmptyState title="No Minecraft window found. Start the game, then refresh." />;
  }

  return (
    <ul className="targets">
      {targets.map((target) => (
        <li key={target.pid} className="target" data-likely={target.likely}>
          <span className="target__name">{target.label}</span>
          {target.version === null ? null : <span className="target__version">{target.version}</span>}
          <Button
            variant={target.likely ? 'primary' : 'ghost'}
            disabled={!target.likely || pending !== null}
            reason={target.reason}
            onClick={() => {
              setPending(target.pid);
              void host
                .run(
                  () => host.api.injectTarget(target.pid, target.version),
                  () => {
                    onInjected();
                    void host.reload();
                  },
                )
                .finally(() => setPending(null));
            }}
          >
            {pending === target.pid ? 'Connecting' : 'Connect'}
          </Button>
        </li>
      ))}
    </ul>
  );
}

/** Loads the list once per mount, with a refresh that re-reads it. */
function useTargets(): { targets: Target[]; refresh: () => void } {
  const host = useHost();
  const [targets, setTargets] = useState<Target[]>([]);
  const [nonce, setNonce] = useState(0);

  useEffect(() => {
    void host.run(
      () => host.api.listTargets(),
      (rows) => setTargets(rows),
    );
  }, [host, nonce]);

  return { targets, refresh: () => setNonce((value) => value + 1) };
}

/** The picker, opened from the status in the title bar. */
export function TargetPickerModal({ onClose }: { onClose: () => void }) {
  const { targets, refresh } = useTargets();
  return (
    <div
      className="scrim"
      role="dialog"
      aria-modal="true"
      aria-label="Choose a game window"
      onPointerDown={(event) => {
        if (event.target === event.currentTarget) {
          onClose();
        }
      }}
    >
      <div className="sheet">
        <header className="sheet__head">
          <span className="sheet__title">Choose a game window</span>
          <Button variant="ghost" onClick={refresh}>
            Refresh
          </Button>
          <Button variant="ghost" onClick={onClose}>
            Close
          </Button>
        </header>
        <div className="sheet__results">
          <TargetRows targets={targets} onInjected={onClose} />
        </div>
      </div>
    </div>
  );
}
