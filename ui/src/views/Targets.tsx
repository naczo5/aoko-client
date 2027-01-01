// The game window picker.
//
// `list_targets` and `inject_target` are real commands. The rows are the host's own `TargetDto`s:
// the label, the version it guessed, how sure it is and whether it believes the window is
// Minecraft. A row the host does not believe in keeps its button disabled, and the reason it gave
// is the tooltip.
//
// The list is read on mount and on Refresh, nothing else. That is why the effect below depends on
// `api` and `run` — identities that never change — and not on `host`, which is replaced on every
// 50 ms state tick.

import { useEffect, useState, type CSSProperties } from 'react';

import { EmptyState } from '../components/Card';
import { Button } from '../components/controls';
import { useHost } from '../host/HostProvider';
import type { Target } from '../ipc/contract';
import { Banner } from '../shell/Chrome';

/**
 * `TargetDto.confidence` is a `u8` scored `0..100` in `aoko-platform`'s process inspector, so it
 * is already a percentage. It is clamped rather than scaled: a wire value outside the range is a
 * bug to show as what it is, never a number to multiply into "8500% match".
 */
function confidencePercent(value: number): number {
  return Math.min(100, Math.max(0, Math.round(value)));
}

/** The rows. */
function TargetRows({ targets, onInjected }: { targets: Target[]; onInjected: () => void }) {
  const { api, run, reload } = useHost();
  const [pending, setPending] = useState<number | null>(null);

  if (targets.length === 0) {
    return <EmptyState title="No Minecraft window found. Start the game, then refresh." />;
  }

  /**
   * One injection at a time. The press awaits its own answer, so the row stays disabled and reads
   * `Injecting…` until the host replies — a second press cannot start a second injection.
   */
  const inject = async (target: Target): Promise<void> => {
    if (pending !== null) {
      return;
    }
    setPending(target.pid);
    try {
      await run(
        () => api.injectTarget(target.pid, target.version),
        () => {
          onInjected();
          void reload();
        },
      );
    } finally {
      setPending(null);
    }
  };

  return (
    <ul className="targets">
      {targets.map((target, index) => (
        <li
          key={target.pid}
          className="target"
          data-likely={target.likely}
          style={{ '--stagger': index } as CSSProperties}
        >
          <span className="target__name">{target.label}</span>
          {target.version === null ? null : <span className="target__version">{target.version}</span>}
          <span className="target__confidence">{confidencePercent(target.confidence)}% match</span>
          <Button
            variant={target.likely ? 'primary' : 'ghost'}
            disabled={!target.likely || pending !== null}
            reason={target.likely ? undefined : target.reason}
            onClick={() => void inject(target)}
          >
            {pending === target.pid ? 'Injecting…' : 'Connect'}
          </Button>
        </li>
      ))}
    </ul>
  );
}

/** Loads the list once per mount, with a refresh that re-reads it. */
function useTargets(): { targets: Target[]; refresh: () => void } {
  const { api, run } = useHost();
  const [targets, setTargets] = useState<Target[]>([]);
  const [nonce, setNonce] = useState(0);

  useEffect(() => {
    // A read keeps the refusal slot: the list succeeding says nothing about the injection that
    // just failed, so it must not clear the message saying why.
    void run(
      () => api.listTargets(),
      (rows) => setTargets(rows),
      { keepsRefusal: true },
    );
  }, [api, run, nonce]);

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
          <Banner inModal />
          <TargetRows targets={targets} onInjected={onClose} />
        </div>
      </div>
    </div>
  );
}
