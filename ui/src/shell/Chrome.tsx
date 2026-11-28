// The frame: one top bar and the message strip under it.
//
// The bar carries the brand, the nine tab names, search, the connection status and the window
// buttons. The status is the only place the link to the game is shown, and it is also the way to
// pick a game window. There is no footer and no per-tab header: a tab's name is already highlighted
// in the bar above it.

import type { MouseEvent } from 'react';

import { useHost } from '../host/HostProvider';
import type { WindowAction } from '../ipc/commands';
import { TAB_TITLES, type TabId } from '../data/tabs';

/** Left group, then right group. The gap between them is the window's drag handle. */
const TAB_ORDER: ReadonlyArray<readonly TabId[]> = [
  ['combat', 'render', 'utility', 'risky', 'beta'],
  ['servers', 'stats', 'settings'],
];

/** Whether a mouse event landed on a button, which keeps its own click. */
const onButton = (event: MouseEvent<HTMLElement>): boolean =>
  (event.target as HTMLElement).closest('button') !== null;

/** Window controls, wired to `window_control`. */
function WindowButtons() {
  const host = useHost();
  const control = (action: WindowAction): void => {
    void host.run(() => host.api.windowControl(action));
  };
  return (
    <div className="winbtns">
      <button type="button" aria-label="Minimise" onClick={() => control('minimize')}>
        <svg viewBox="0 0 10 10">
          <path d="M1 5h8" />
        </svg>
      </button>
      <button type="button" aria-label="Maximise" onClick={() => control('maximize')}>
        <svg viewBox="0 0 10 10">
          <rect x="1.2" y="1.2" width="7.6" height="7.6" rx="1" />
        </svg>
      </button>
      <button type="button" aria-label="Close" data-close="true" onClick={() => control('close')}>
        <svg viewBox="0 0 10 10">
          <path d="M1.2 1.2l7.6 7.6M8.8 1.2L1.2 8.8" />
        </svg>
      </button>
    </div>
  );
}

export function TitleBar({
  tab,
  onTab,
  onSearch,
  onTargets,
}: {
  tab: TabId;
  onTab: (next: TabId) => void;
  onSearch: () => void;
  onTargets: () => void;
}) {
  const host = useHost();
  const connected = host.state?.connected === true;
  const version = host.state?.version ?? null;
  const failure = host.state?.linkFailure?.message ?? null;

  /** Dragging the empty part of the bar moves the window; a double click maximises it. */
  const drag = (event: MouseEvent<HTMLElement>): void => {
    if (event.button === 0 && !onButton(event)) {
      void host.api.windowControl('drag').catch(() => undefined);
    }
  };

  return (
    <header
      className="titlebar"
      onMouseDown={drag}
      onDoubleClick={(event) => {
        if (!onButton(event)) {
          void host.api.windowControl('maximize').catch(() => undefined);
        }
      }}
    >
      <div className="brand">
        <img className="brand__mark" src="/aoko-logo.svg" alt="" width={22} height={22} />
        aoko
      </div>

      {TAB_ORDER.map((group, index) => (
        <div key={index} className="tabs" role="tablist" style={{ marginLeft: index === 0 ? 0 : 'auto' }}>
          {group.map((id) => (
            <button
              key={id}
              type="button"
              role="tab"
              className="tab"
              aria-selected={id === tab}
              onClick={() => onTab(id)}
            >
              {TAB_TITLES[id]}
            </button>
          ))}
        </div>
      ))}

      <button type="button" className="iconbtn" aria-label="Search (Ctrl+K)" title="Search (Ctrl+K)" onClick={onSearch}>
        <svg viewBox="0 0 16 16">
          <circle cx="7" cy="7" r="4.5" />
          <path d="M10.5 10.5 14 14" />
        </svg>
      </button>

      <button
        type="button"
        className="status"
        data-connected={connected}
        data-failed={failure !== null}
        title={failure ?? undefined}
        onClick={onTargets}
      >
        <span className="status__dot" aria-hidden="true" />
        {connected ? (version === null ? 'Connected' : `Minecraft ${version}`) : 'Not connected'}
      </button>

      <WindowButtons />
    </header>
  );
}

/**
 * The newest refusal, then the live bridge failure, then any host notice.
 *
 * `state.linkFailure` is rebuilt from `Runtime::link_failure` on every tick, so the reason the
 * link is down is read from the live document: the `bridge.failure` string in the bootstrap
 * document is a snapshot of the moment the window opened and would go stale the moment it
 * mattered. A link failure clears itself when the link comes back, so it has no dismiss button;
 * only a refusal is dismissed by hand.
 */
export function Banner() {
  const host = useHost();
  const failure = host.state?.linkFailure ?? null;
  const notice = host.state?.notes[0];
  const message = host.error?.message ?? failure?.message ?? notice;
  if (message === undefined) {
    return null;
  }
  const kind = host.error !== null ? 'error' : failure !== null ? 'link' : 'notice';
  return (
    <div className="banner" role="alert" data-kind={kind}>
      <span className="banner__message">{message}</span>
      {host.error === null ? null : (
        <button type="button" className="banner__dismiss" onClick={host.dismiss}>
          Dismiss
        </button>
      )}
    </div>
  );
}
