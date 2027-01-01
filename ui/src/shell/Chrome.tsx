// The frame: the title bar, navigation and the message strip under them.
//
// The bar carries the brand, the tab names, search, the connection status and the window
// buttons. The status is the only place the link to the game is shown, and it is also the way to
// pick a game window. There is no footer and no per-tab header: a tab's name is already highlighted
// in the bar above it.

import { useEffect, useLayoutEffect, useRef, useState, type MouseEvent } from 'react';

import { useHost } from '../host/HostProvider';
import type { WindowAction } from '../ipc/commands';
import { TAB_GROUPS, TAB_TITLES, type TabId } from '../data/tabs';

/** Buttons and the overflow scrollbar keep their own mouse events. */
function onControl(event: MouseEvent<HTMLElement>): boolean {
  const target = event.target as HTMLElement;
  if (target.closest('button') !== null) {
    return true;
  }
  const strip = target.closest<HTMLElement>('.tabstrip');
  return strip !== null && strip.scrollWidth > strip.clientWidth;
}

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

/** The box of the selected tab within the scrolling row. */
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
 * effect, so no frame is painted with the pill in the wrong place. The pill
 * moves with the row when its viewport scrolls.
 */
function useActivePill(active: TabId) {
  const rail = useRef<HTMLDivElement>(null);
  const [pill, setPill] = useState<Pill | null>(null);

  useLayoutEffect(() => {
    const row = rail.current;
    if (row === null) {
      return;
    }
    const tab = row.querySelector<HTMLElement>('.tab[aria-selected="true"]');
    if (tab === null) {
      return;
    }
    const measure = (): void => {
      const next: Pill = {
        x: tab.offsetLeft,
        y: tab.offsetTop,
        width: tab.offsetWidth,
        height: tab.offsetHeight,
      };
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
    tab.scrollIntoView({ block: 'nearest', inline: 'nearest' });
    const observer = new ResizeObserver(measure);
    observer.observe(row);
    // A font change can shift a group without changing the total row width.
    row.querySelectorAll('.tab').forEach((button) => observer.observe(button));
    return () => observer.disconnect();
  }, [active]);

  return { rail, pill };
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
  const { rail, pill } = useActivePill(tab);
  const stripRef = useRef<HTMLElement>(null);

  useEffect(() => {
    const strip = stripRef.current;
    if (strip === null) {
      return;
    }
    const onWheel = (event: WheelEvent): void => {
      if (event.ctrlKey || strip.scrollWidth <= strip.clientWidth) {
        return;
      }
      if (event.deltaY === 0 || Math.abs(event.deltaX) >= Math.abs(event.deltaY)) {
        return;
      }
      const scale =
        event.deltaMode === WheelEvent.DOM_DELTA_LINE
          ? 16
          : event.deltaMode === WheelEvent.DOM_DELTA_PAGE
            ? strip.clientWidth
            : 1;
      const delta = event.deltaY * scale;
      const maxScroll = strip.scrollWidth - strip.clientWidth;
      const next = Math.max(0, Math.min(maxScroll, strip.scrollLeft + delta));
      if (next === strip.scrollLeft) {
        return;
      }
      strip.scrollLeft = next;
      event.preventDefault();
    };
    strip.addEventListener('wheel', onWheel, { passive: false });
    return () => strip.removeEventListener('wheel', onWheel);
  }, []);

  /** Dragging the empty part of the bar moves the window; a double click maximises it. */
  const drag = (event: MouseEvent<HTMLElement>): void => {
    if (event.button === 0 && !onControl(event)) {
      void host.api.windowControl('drag').catch(() => undefined);
    }
  };

  return (
    <header
      className="titlebar"
      onMouseDown={drag}
      onDoubleClick={(event) => {
        if (!onControl(event)) {
          void host.api.windowControl('maximize').catch(() => undefined);
        }
      }}
    >
      <div className="brand">
        <span className="brand__mark" aria-hidden="true" />
        aoko
      </div>

      <nav ref={stripRef} className="tabstrip" aria-label="Main navigation">
        <div ref={rail} className="tabrail" data-pill={pill !== null}>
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
          {TAB_GROUPS.map((group, index) => (
            <div key={index} className="tabs" role="tablist">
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
        </div>
      </nav>

      <div className="titlebar__actions">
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
      </div>
    </header>
  );
}

/**
 * Pulls backtick-quoted shell commands out of a host refusal/notice so the user can copy them
 * with one click instead of transcribing them by hand.
 */
function extractShellCommands(message: string): string[] {
  const found: string[] = [];
  const seen = new Set<string>();
  const prefix = /^(?:sudo|echo|setcap|usermod|chmod)\s+/;
  for (const match of message.matchAll(/`([^`\r\n]+)`/g)) {
    const command = match[1]?.trim() ?? '';
    if (command.length === 0 || !prefix.test(command) || seen.has(command)) {
      continue;
    }
    seen.add(command);
    found.push(command);
  }
  return found;
}

async function copyText(text: string): Promise<boolean> {
  if (typeof navigator !== 'undefined' && navigator.clipboard !== undefined) {
    try {
      await navigator.clipboard.writeText(text);
      return true;
    } catch {
      // Fall through to the selection copy fallback for WebKitGTK contexts without clipboard API.
    }
  }
  if (typeof document === 'undefined') {
    return false;
  }
  const textarea = document.createElement('textarea');
  textarea.value = text;
  textarea.setAttribute('readonly', '');
  textarea.style.position = 'fixed';
  textarea.style.opacity = '0';
  document.body.appendChild(textarea);
  textarea.select();
  try {
    return document.execCommand('copy');
  } catch {
    return false;
  } finally {
    document.body.removeChild(textarea);
  }
}

function CopyCommandRow({ command }: { command: string }) {
  const [status, setStatus] = useState<'idle' | 'copied' | 'failed'>('idle');
  const timer = useRef<number | null>(null);

  useEffect(() => {
    return () => {
      if (timer.current !== null) {
        window.clearTimeout(timer.current);
      }
    };
  }, []);

  const handleCopy = () => {
    void copyText(command).then((ok) => {
      setStatus(ok ? 'copied' : 'failed');
      if (timer.current !== null) {
        window.clearTimeout(timer.current);
      }
      timer.current = window.setTimeout(() => {
        setStatus('idle');
        timer.current = null;
      }, 1500);
    });
  };

  return (
    <div className="banner__cmd">
      <code className="banner__command">{command}</code>
      <button
        type="button"
        className="banner__copy"
        data-status={status}
        onClick={handleCopy}
        aria-label={`Copy command: ${command}`}
      >
        {status === 'copied' ? 'Copied' : status === 'failed' ? 'Failed' : 'Copy'}
      </button>
    </div>
  );
}

/**
 * Standing warning for an injected Minecraft 1.21.x session. It stays under the title bar for
 * the life of the connected session and disappears with the session, rather than being a
 * one-shot toast.
 */
export function UnsupportedVersionNotice() {
  const host = useHost();
  const version = host.state?.version?.trim() ?? '';
  const active = host.state?.connected === true || host.state?.injected === true;
  if (!active || !version.startsWith('1.21')) {
    return null;
  }
  return (
    <div className="banner" role="status" data-kind="version">
      <div className="banner__body">
        <span className="banner__message">
          Minecraft 1.21 is not supported. You may experience bugs.
        </span>
      </div>
    </div>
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
export function Banner({ inModal = false }: { inModal?: boolean } = {}) {
  const host = useHost();
  const failure = host.state?.linkFailure ?? null;
  const notice = host.state?.notes[0];
  const message = host.error?.message ?? (inModal ? undefined : (failure?.message ?? notice));
  if (message === undefined) {
    return null;
  }
  const kind = host.error !== null ? 'error' : failure !== null ? 'link' : 'notice';
  const commands = extractShellCommands(message);
  return (
    <div
      className={inModal ? 'banner banner--modal' : 'banner'}
      role="alert"
      data-kind={kind}
    >
      <div className="banner__body">
        <span className="banner__message">{message}</span>
        {commands.length === 0 ? null : (
          <div className="banner__commands">
            {commands.map((command) => (
              <CopyCommandRow key={command} command={command} />
            ))}
          </div>
        )}
      </div>
      {host.error === null ? null : (
        <button type="button" className="banner__dismiss" onClick={host.dismiss}>
          Dismiss
        </button>
      )}
    </div>
  );
}
