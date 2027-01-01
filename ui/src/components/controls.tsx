// The control set, one component per widget the managed templates had.
//
// Each one has rest, hover, focus, active and disabled states in CSS, and each one is a real
// form element where the platform has one (`input`, `select`, `button`), because the WebView's
// focus ring and keyboard handling are better than a re-implementation and the playbook asks
// for visible focus, not for a bespoke popup.

import { useEffect, useRef, useState, type ReactNode } from 'react';

import { keyName } from '../data/keycodes';

/** A switch. `sm` sits in a list row, `lg` is the module's own switch in the detail pane. */
export function Switch({
  checked,
  onChange,
  disabled = false,
  label,
  reason,
  size = 'sm',
}: {
  checked: boolean;
  onChange: (next: boolean) => void;
  disabled?: boolean;
  label: string;
  reason?: string;
  size?: 'sm' | 'lg';
}) {
  return (
    <button
      type="button"
      role="switch"
      aria-checked={checked}
      aria-label={label}
      title={disabled && reason !== undefined ? reason : undefined}
      className="switch"
      data-size={size}
      data-on={checked}
      disabled={disabled}
      onClick={(event) => {
        event.stopPropagation();
        onChange(!checked);
      }}
    >
      <span className="switch__thumb" />
    </button>
  );
}

/** The 14 px checkbox the AutoClicker card used for its sub-settings. */
export function Checkbox({
  checked,
  onChange,
  label,
  disabled = false,
  reason,
}: {
  checked: boolean;
  onChange: (next: boolean) => void;
  label: string;
  disabled?: boolean;
  reason?: string;
}) {
  return (
    <label className="check" data-disabled={disabled} title={disabled ? reason : undefined}>
      <input
        type="checkbox"
        checked={checked}
        disabled={disabled}
        onChange={(event) => onChange(event.target.checked)}
      />
      <span className="check__box" aria-hidden="true">
        <svg viewBox="0 0 12 12" className="check__tick">
          <path d="M2 6.4 4.7 9 10 3.4" />
        </svg>
      </span>
      <span className="check__label">{label}</span>
    </label>
  );
}

export interface Option {
  readonly value: number | string;
  readonly label: string;
}

/** A styled native select: the platform's keyboard handling, the palette's colours. */
export function Select({
  value,
  options,
  onChange,
  disabled = false,
  label,
  reason,
}: {
  value: number | string;
  options: readonly Option[];
  onChange: (next: string) => void;
  disabled?: boolean;
  label: string;
  reason?: string;
}) {
  return (
    <span className="select" data-disabled={disabled} title={disabled ? reason : undefined}>
      <select
        aria-label={label}
        value={String(value)}
        disabled={disabled}
        onChange={(event) => onChange(event.target.value)}
      >
        {options.map((option) => (
          <option key={String(option.value)} value={String(option.value)}>
            {option.label}
          </option>
        ))}
      </select>
      <svg viewBox="0 0 12 8" className="select__chevron" aria-hidden="true">
        <path d="M1.5 2 6 6.2 10.5 2" />
      </svg>
    </span>
  );
}

/** A segmented control: the way to pick one of a few options (three or fewer). */
export function Segmented({
  value,
  options,
  onChange,
  disabled = false,
  label,
  reason,
}: {
  value: number | string;
  options: readonly Option[];
  onChange: (next: string) => void;
  disabled?: boolean;
  label: string;
  reason?: string;
}) {
  return (
    <div
      className="segmented"
      role="radiogroup"
      aria-label={label}
      data-disabled={disabled}
      title={disabled ? reason : undefined}
    >
      {options.map((option) => (
        <button
          key={String(option.value)}
          type="button"
          role="radio"
          aria-checked={String(option.value) === String(value)}
          disabled={disabled}
          onClick={() => onChange(String(option.value))}
        >
          {option.label}
        </button>
      ))}
    </div>
  );
}

/** How often a dragging slider may wake the host: one send per window, the newest value only. */
const LIVE_UPDATE_MS = 60;

/**
 * A slider that talks to the host live, one coalesced patch at a time.
 *
 * The thumb and the number follow the pointer locally — that is the only way a 60 Hz drag feels
 * live — and every movement queues one `update_profile`: at most a single send in flight, the
 * newest value replacing whatever was queued, no more than one send per `LIVE_UPDATE_MS`, and a
 * guaranteed flush the moment the pointer is released, the focus leaves, or the control
 * unmounts. The arrow keys, Home and End go through the same queue, so held keys stream at the
 * same gentle rate and a single step lands at once.
 *
 * The clamped document the host returns never snaps the thumb back: while the gesture or its
 * queue is alive, the draft is the truth, and only a settled pipe adopts the host's value again.
 */
export function Slider({
  value,
  min,
  max,
  step,
  onChange,
  format,
  label,
  hint,
  disabled = false,
  reason,
}: {
  value: number;
  min: number;
  max: number;
  step: number;
  /** One coalesced send; a returned promise serialises the next send behind it. */
  onChange: (next: number) => void | Promise<void>;
  /** The number beside the label, rendered from the live value while a gesture moves. */
  format: (value: number) => string;
  label: string;
  /** Shown as the tooltip, never as a line under the control. */
  hint?: string;
  disabled?: boolean;
  reason?: string;
}) {
  const [draft, setDraft] = useState(value);
  const draftRef = useRef(value);
  const onChangeRef = useRef(onChange);
  onChangeRef.current = onChange;

  // The gesture's pipe: what is queued, what is in flight, what the host was last asked for.
  const pending = useRef<number | null>(null);
  const sent = useRef<number | null>(null);
  const lastSent = useRef(value);
  const lastSend = useRef(0);
  const force = useRef(false);
  const timer = useRef<number | null>(null);
  const dragging = useRef(false);

  /** Sends the queued value — unless the pipe is busy, or the window has not elapsed. */
  const flush = (): void => {
    if (timer.current !== null) {
      window.clearTimeout(timer.current);
      timer.current = null;
    }
    const next = pending.current;
    if (next === null || sent.current !== null) {
      return;
    }
    // `force` buys exactly one send. It is spent here — before the dedup and the throttle below
    // can return without sending — so it can never stick `true` and silence the window for good.
    force.current = false;
    if (next === lastSent.current) {
      pending.current = null;
      return;
    }
    const elapsed = performance.now() - lastSend.current;
    if (elapsed < LIVE_UPDATE_MS) {
      timer.current = window.setTimeout(flush, LIVE_UPDATE_MS - elapsed);
      return;
    }
    pending.current = null;
    sent.current = next;
    lastSent.current = next;
    lastSend.current = performance.now();
    const settle = (): void => {
      if (sent.current === next) {
        sent.current = null;
        flush();
      }
    };
    // Deferred a microtask, so a synchronous throw from `onChange` turns into the rejection that
    // `settle` handles, reopening the pipe instead of leaving `sent` wedged shut forever.
    void Promise.resolve()
      .then(() => onChangeRef.current(next))
      .then(settle, settle);
  };

  /** One movement: the thumb moves now, the host hears about it on the queue's turn. */
  const push = (next: number): void => {
    pending.current = next;
    flush();
  };

  /** The gesture is over: the newest value goes out now, window or not. */
  const release = (): void => {
    dragging.current = false;
    pending.current = draftRef.current;
    force.current = true;
    flush();
  };

  // The host's value is adopted only when the pipe is idle: mid-gesture it is a snapshot of what
  // this slider itself asked for, and adopting it would drag the thumb backwards.
  useEffect(() => {
    if (dragging.current || sent.current !== null || pending.current !== null) {
      return;
    }
    lastSent.current = value;
    // The ref follows the adopted value too, or a later `release()` would re-send a stale one.
    draftRef.current = value;
    setDraft(value);
  }, [value]);

  // A gesture interrupted by unmounting (a tab switch mid-drag) still owes the host its value.
  useEffect(
    () => () => {
      force.current = true;
      flush();
    },
    [],
  );

  return (
    <div className="slider" data-disabled={disabled} title={disabled ? reason : hint}>
      <div className="slider__head">
        <span className="slider__label">{label}</span>
        <span className="slider__value">{format(draft)}</span>
      </div>
      <input
        type="range"
        aria-label={label}
        min={min}
        max={max}
        step={step}
        value={draft}
        disabled={disabled}
        style={{
          ['--pct' as string]: `${Math.max(0, Math.min(100, Math.round(((draft - min) / (max > min ? max - min : 1)) * 100)))}%`,
        }}
        onPointerDown={() => {
          dragging.current = true;
        }}
        onChange={(event) => {
          const next = Number(event.target.value);
          draftRef.current = next;
          setDraft(next);
          push(next);
        }}
        onPointerUp={release}
        onPointerCancel={release}
        onLostPointerCapture={release}
        onKeyUp={release}
        onBlur={release}
      />
    </div>
  );
}

/** A single-line text field: the nick-hider alias, a config name, a hex colour. */
export function TextInput({
  value,
  onChange,
  onCommit,
  placeholder,
  label,
  disabled = false,
  reason,
  mono = false,
  secret = false,
}: {
  value: string;
  onChange: (next: string) => void;
  onCommit?: (next: string) => void;
  placeholder?: string;
  label: string;
  disabled?: boolean;
  reason?: string;
  mono?: boolean;
  /** Render as a password field, for credentials that must not show. */
  secret?: boolean;
}) {
  return (
    <input
      type={secret ? 'password' : 'text'}
      className="field"
      data-mono={mono}
      aria-label={label}
      placeholder={placeholder}
      value={value}
      disabled={disabled}
      title={disabled ? reason : undefined}
      onChange={(event) => onChange(event.target.value)}
      onBlur={(event) => onCommit?.(event.target.value)}
      onKeyDown={(event) => {
        if (event.key === 'Enter') {
          onCommit?.(event.currentTarget.value);
          event.currentTarget.blur();
        }
      }}
    />
  );
}

/** A multi-line text field: pasted cookie exports, token lists, bulk import text. */
export function TextArea({
  value,
  onChange,
  placeholder,
  label,
  disabled = false,
  reason,
  mono = false,
  rows = 4,
}: {
  value: string;
  onChange: (next: string) => void;
  placeholder?: string;
  label: string;
  disabled?: boolean;
  reason?: string;
  mono?: boolean;
  rows?: number;
}) {
  return (
    <textarea
      className="field"
      data-mono={mono}
      aria-label={label}
      placeholder={placeholder}
      value={value}
      disabled={disabled}
      title={disabled ? reason : undefined}
      rows={rows}
      onChange={(event) => onChange(event.target.value)}
    />
  );
}

/** The keybind button: the key's name, `Bind key` while unset, or the arming prompt. */
export function KeybindButton({
  vk,
  armed,
  onClick,
  disabled = false,
  reason,
  label,
}: {
  vk: number;
  armed: boolean;
  onClick: () => void;
  disabled?: boolean;
  reason?: string;
  label: string;
}) {
  return (
    <button
      type="button"
      className="keybind"
      data-armed={armed}
      data-bound={vk > 0}
      onClick={(event) => {
        event.stopPropagation();
        onClick();
      }}
      disabled={disabled}
      aria-label={`${label}: ${armed ? 'press a key' : keyName(vk)}`}
      title={disabled ? reason : 'Click, then press a key or a mouse side button. Esc unbinds.'}
    >
      {armed ? 'Press a key' : vk > 0 ? keyName(vk) : 'Bind key'}
    </button>
  );
}

/** A button in one of the three weights the shell uses. */
export function Button({
  children,
  onClick,
  variant = 'ghost',
  disabled = false,
  reason,
  type = 'button',
  wide = false,
  ariaLabel,
}: {
  children: ReactNode;
  onClick?: () => void;
  variant?: 'primary' | 'ghost' | 'danger';
  disabled?: boolean;
  reason?: string;
  type?: 'button' | 'submit';
  wide?: boolean;
  /** Accessible name when the visible text alone is ambiguous (e.g. per-row actions). */
  ariaLabel?: string;
}) {
  return (
    <button
      type={type}
      className="button"
      data-variant={variant}
      data-wide={wide}
      disabled={disabled}
      title={disabled ? reason : undefined}
      aria-label={ariaLabel}
      onClick={onClick}
    >
      {children}
    </button>
  );
}
