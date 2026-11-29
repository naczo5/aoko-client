// The frame: one top bar and the message strip under it.
//
// The bar carries the brand, the nine tab names, search, the connection status and the window
// buttons. The status is the only place the link to the game is shown, and it is also the way to
// pick a game window. There is no footer and no per-tab header: a tab's name is already highlighted
// in the bar above it.

import { useLayoutEffect, useRef, useState, type MouseEvent } from 'react';

import { useHost } from '../host/HostProvider';
import type { WindowAction } from '../ipc/commands';
import { TAB_GROUPS, TAB_TITLES, type TabId } from '../data/tabs';

/** Whether a mouse event landed on a button, which keeps its own click. */
const onButton = (event: MouseEvent<HTMLElement>): boolean =>
  (event.target as HTMLElement).closest('button') !== null;

/**
 * The word on the status: what the link is, or what the press is doing.
 *
 * A disconnected window reads `Connect` rather than `Not connected`, because the press no longer
 * only opens a picker: with one game process found, it is the whole connect action.
 */
function statusLabel(connected: boolean, version: string | null, connecting: boolean): string {
  if (connecting) {
    return 'Connecting…';
  }
  if (!connected) {
    return 'Connect';
  }
  return version === null ? 'Connected' : `Minecraft ${version}`;
}

/** The box of the selected tab, in the bar's own coordinates. */
interface Pill {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/**
 * The active tab's highlight, measured from the button that is actually selected.
 *
 * A bar the browser has not laid out yet has nothing to measure, which is why the pill starts
 * transparent and is only shown once a box exists; the first measurement happens in a layout
 * effect, so no frame is ever painted with the pill in the wrong place. A resize, a font swap, a
 * palette change and a status width change all re-measure. Nothing here assumes where the two tab
 * groups sit, so the one that is pushed right by `margin-left: auto` needs no special case.
 */
function useActivePill(active: TabId, status: string) {
  const bar = useRef<HTMLElement>(null);
  const [pill, setPill] = useState<Pill | null>(null);

  useLayoutEffect(() => {
    const header = bar.current;
    if (header === null) {
      return;
    }
    let live = true;
    const measure = (): void => {
      const tab = header.querySelector<HTMLElement>('.tab[aria-selected="true"]');
      if (tab === null) {
        return;
      }
      const outer = header.getBoundingClientRect();
      const inner = tab.getBoundingClientRect();
      const next: Pill = {
        x: inner.left - outer.left,
        y: inner.top - outer.top,
        width: inner.width,
        height: inner.height,
      };
      // Same box, same object: `getBoundingClientRect` returns whole pixels, so an unchanged tab
      // must not cost a render.
      setPill((current) =>
        current !== null &&
        current.x === next.x &&
        current.y === next.y &&
        current.width === next.width &&
        current.height === next.height
          ? current
          : next,
      );
    };
    measure();
    const observer = new ResizeObserver(measure);
    observer.observe(header);
    // The status button's width moves the right-hand tab group (`margin-left: auto`) without
    // touching the bar's own size, so the bar's observer would never hear about it.
    const statusButton = header.querySelector<HTMLElement>('.status');
    if (statusButton !== null) {
      observer.observe(statusButton);
    }
    // The bundled sans is swapped in after the first paint; tab widths change with it.
    void document.fonts.ready.then(() => {
      if (live) {
        measure();
      }
    });
    return () => {
      live = false;
      observer.disconnect();
    };
  }, [active, status]);

  return { bar, pill };
}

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

  const [connecting, setConnecting] = useState(false);

  /**
   * The status press.
   *
   * Connected, it opens the picker to change target. Disconnected, it is `Connect`: the host
   * scans once and injects the single process it is sure of, and only a scan that found none or
   * several comes back `ambiguous` — that is the one case that still needs the picker. The press
   * stays disabled until its own answer arrives, so a second scan cannot start behind the first.
   */
  const pressStatus = async (): Promise<void> => {
    if (connecting) {
      return;
    }
    if (connected) {
      onTargets();
      return;
    }
    setConnecting(true);
    try {
      if ((await host.connect()) === 'ambiguous') {
        onTargets();
      }
    } finally {
      setConnecting(false);
    }
  };
  const status = statusLabel(connected, version, connecting);
  const { bar, pill } = useActivePill(tab, status);

  /** Dragging the empty part of the bar moves the window; a double click maximises it. */
  const drag = (event: MouseEvent<HTMLElement>): void => {
    if (event.button === 0 && !onButton(event)) {
      void host.api.windowControl('drag').catch(() => undefined);
    }
  };

  return (
    <header
      ref={bar}
      className="titlebar"
      data-pill={pill !== null}
      onMouseDown={drag}
      onDoubleClick={(event) => {
        if (!onButton(event)) {
          void host.api.windowControl('maximize').catch(() => undefined);
        }
      }}
    >
      <span
        className="tabpill"
        aria-hidden="true"
        data-ready={pill !== null}
        style={
          pill === null
            ? undefined
            : {
                transform: `translate3d(${pill.x}px, ${pill.y}px, 0)`,
                width: `${pill.width}px`,
                height: `${pill.height}px`,
              }
        }
      />
      <div className="brand">
        <img className="brand__mark" src="/aoko-logo.svg" alt="" width={22} height={22} />
        aoko
      </div>

      {TAB_GROUPS.map((group, index) => (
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
        data-busy={connecting}
        aria-busy={connecting}
        title={failure ?? undefined}
        disabled={connecting}
        onClick={() => void pressStatus()}
      >
        <span className="status__dot" aria-hidden="true" />
        {status}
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
