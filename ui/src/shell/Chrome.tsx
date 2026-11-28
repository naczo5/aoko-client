// The frame's furniture: the title bar, the tab heading, the error banner and the status dock.
//
// Kept together because they are one layout: the title bar and the dock are the two edges of the
// window, and the tab heading is the seam between the rail and the scrolling body. Splitting them
// would put the same padding constants in three files.

import type { ReactNode } from 'react';

import { REFUSAL_LABELS } from '../components/Card';
import { Button, Chip } from '../components/controls';
import { useHost } from '../host/HostProvider';
import type { WindowAction } from '../ipc/commands';

/** Window controls, wired to `window_control`. */
function WindowButtons() {
  const host = useHost();
  const control = (action: WindowAction): void => {
    void host.run(() => host.api.windowControl(action));
  };
  return (
    <div className="titlebar__controls">
      <button type="button" className="winbtn" aria-label="Minimise" onClick={() => control('minimize')}>
        <svg viewBox="0 0 10 10">
          <path d="M2 5h6" />
        </svg>
      </button>
      <button type="button" className="winbtn" aria-label="Maximise" onClick={() => control('maximize')}>
        <svg viewBox="0 0 10 10">
          <rect x="2.2" y="2.2" width="5.6" height="5.6" rx="1" />
        </svg>
      </button>
      <button
        type="button"
        className="winbtn"
        data-close="true"
        aria-label="Close"
        onClick={() => control('close')}
      >
        <svg viewBox="0 0 10 10">
          <path d="M2.4 2.4l5.2 5.2M7.6 2.4L2.4 7.6" />
        </svg>
      </button>
    </div>
  );
}

export function TitleBar({
  view,
  onView,
  onTargets,
}: {
  view: 'loader' | 'panel';
  onView: (next: 'loader' | 'panel') => void;
  onTargets: () => void;
}) {
  const host = useHost();
  const state = host.state;
  const bridge = host.bootstrap?.bridge;

  return (
    <header className="titlebar">
      <div className="titlebar__brand">
        <span className="titlebar__word">aoko</span>
        <span className="titlebar__edition">client</span>
      </div>

      <div className="titlebar__status">
        <Chip tone={state?.connected === true ? 'ok' : 'warn'}>
          {state?.connected === true ? 'bridge connected' : 'no bridge'}
        </Chip>
        <Chip mono>{state?.version ?? bridge?.version ?? 'no version'}</Chip>
        <Chip tone={state?.injected === true ? 'ok' : 'neutral'}>
          {state?.injected === true ? 'injected' : 'not injected'}
        </Chip>
        <Chip mono>{bridge?.address ?? 'no address'}</Chip>
        <span style={{ flex: 1 }} />
        <Button variant="ghost" onClick={onTargets}>
          Windows
        </Button>
        <Button
          variant={view === 'panel' ? 'ghost' : 'primary'}
          onClick={() => onView(view === 'panel' ? 'loader' : 'panel')}
        >
          {view === 'panel' ? 'Loader view' : 'Control panel'}
        </Button>
      </div>

      <WindowButtons />
    </header>
  );
}

export function TabHead({
  kicker,
  title,
  note,
  side,
}: {
  kicker: string;
  title: string;
  note: string;
  side?: ReactNode;
}) {
  return (
    <div className="tabhead">
      <div className="tabhead__text">
        <div className="eyebrow">{kicker}</div>
        <h2 className="tabhead__title">{title}</h2>
        <p className="tabhead__note">{note}</p>
      </div>
      {side === undefined ? null : <div className="tabhead__side">{side}</div>}
    </div>
  );
}

/** The refusal banner. One slot: the newest refusal, dismissed by the next success. */
export function Banner() {
  const host = useHost();
  if (host.error === null) {
    return null;
  }
  return (
    <div className="banner" role="alert">
      <span className="banner__code" title={host.error.code}>
        {REFUSAL_LABELS[host.error.code]}
      </span>
      <span className="banner__message">{host.error.message}</span>
      <Button variant="ghost" onClick={host.dismiss}>
        Dismiss
      </Button>
    </div>
  );
}

/** The bottom edge: link state, state age, modules on, and the host's own event counter. */
export function Dock() {
  const host = useHost();
  const state = host.state;
  const notes = (state?.notes ?? []).join(' · ');
  return (
    <footer className="dock">
      <span className="dock__item">
        <span className={state?.connected === true ? 'dot dot--ok' : 'dot'} aria-hidden="true" />
        {state?.connected === true ? 'link up' : 'link down'}
      </span>
      <span className="dock__item">
        state age <span className="dock__value">{state?.stateAgeMs ?? 0} ms</span>
      </span>
      <span className="dock__item">
        modules <span className="dock__value">{state?.modulesOn ?? 0}</span>
      </span>
      <span className="dock__item">
        can click <span className="dock__value">{state?.canClick === true ? 'yes' : 'no'}</span>
      </span>
      {/* The host's own notes are one flexible cell: they ellipsise instead of painting over the
          counters beside them, which is what a stack of shrinkable items did. */}
      <span className="dock__notes" title={notes}>
        {notes}
      </span>
      <span className="dock__item">
        seq <span className="dock__value">{state?.seq ?? 0}</span>
      </span>
      <span className="dock__item">
        {host.api.mode === 'mock' ? 'mocked host' : 'live host'}
      </span>
    </footer>
  );
}
