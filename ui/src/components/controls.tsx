// The control set, one component per widget the managed templates had.
//
// Each one has rest, hover, focus, active and disabled states in CSS, and each one is a real
// form element where the platform has one (`input`, `select`, `button`), because the WebView's
// focus ring and keyboard handling are better than a re-implementation and the playbook asks
// for visible focus, not for a bespoke popup.

import { useEffect, useRef, useState, type ReactNode } from 'react';

import { keyName } from '../data/keycodes';

/** A pill switch: 46×24 track, 18 px thumb, exactly the managed `ModuleSwitch` geometry. */
export function Switch({
  checked,
  onChange,
  disabled = false,
  label,
  reason,
}: {
  checked: boolean;
  onChange: (next: boolean) => void;
  disabled?: boolean;
  label: string;
  reason?: string;
}) {
  return (
    <button
      type="button"
      role="switch"
      aria-checked={checked}
      aria-label={label}
      title={disabled && reason !== undefined ? reason : undefined}
      className="switch"
      data-on={checked}
      disabled={disabled}
      onClick={() => onChange(!checked)}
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

/**
 * A slider that talks to the host once per gesture.
 *
 * The thumb follows the pointer locally (that is the only way a 60 Hz drag feels live), and the
 * commit happens on release, on the arrow keys, or when the field loses focus — one
 * `update_profile` per movement instead of one per pixel. The number beside it is always the
 * value the host holds, so a clamp shows up the moment it lands.
 */
export function Slider({
  value,
  min,
  max,
  step,
  onChange,
  label,
  display,
  disabled = false,
  reason,
}: {
  value: number;
  min: number;
  max: number;
  step: number;
  onChange: (next: number) => void;
  label: string;
  display: string;
  disabled?: boolean;
  reason?: string;
}) {
  const [draft, setDraft] = useState(value);
  const dragging = useRef(false);

  useEffect(() => {
    if (!dragging.current) {
      setDraft(value);
    }
  }, [value]);

  const commit = (next: number): void => {
    dragging.current = false;
    if (next !== value) {
      onChange(next);
    }
  };

  return (
    <div className="slider" data-disabled={disabled} title={disabled ? reason : undefined}>
      <div className="slider__head">
        <span className="slider__label">{label}</span>
        <span className="slider__value">{display}</span>
      </div>
      <input
        type="range"
        aria-label={label}
        min={min}
        max={max}
        step={step}
        value={draft}
        disabled={disabled}
        style={{ ['--pct' as string]: `${Math.round(((draft - min) / Math.max(1, max - min)) * 100)}%` }}
        onPointerDown={() => {
          dragging.current = true;
        }}
        onChange={(event) => {
          const next = Number(event.target.value);
          setDraft(next);
          if (!dragging.current) {
            commit(next);
          }
        }}
        onPointerUp={() => commit(draft)}
        onKeyUp={() => commit(draft)}
        onBlur={() => commit(draft)}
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
}: {
  value: string;
  onChange: (next: string) => void;
  onCommit?: (next: string) => void;
  placeholder?: string;
  label: string;
  disabled?: boolean;
  reason?: string;
  mono?: boolean;
}) {
  return (
    <input
      type="text"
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

/** The keybind button: a mono badge that reads `unbound`, `X1`, `Esc`, or the arming state. */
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
      onClick={onClick}
      disabled={disabled}
      aria-label={`${label}: ${armed ? 'press a key' : keyName(vk)}`}
      title={disabled ? reason : 'Click, then press a key or a mouse side button. Esc unbinds.'}
    >
      {armed ? (
        <span className="keybind__prompt">press a key</span>
      ) : (
        <span className="keybind__value">{keyName(vk)}</span>
      )}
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
}: {
  children: ReactNode;
  onClick?: () => void;
  variant?: 'primary' | 'ghost' | 'danger';
  disabled?: boolean;
  reason?: string;
  type?: 'button' | 'submit';
  wide?: boolean;
}) {
  return (
    <button
      type={type}
      className="button"
      data-variant={variant}
      data-wide={wide}
      disabled={disabled}
      title={disabled ? reason : undefined}
      onClick={onClick}
    >
      {children}
    </button>
  );
}

/** A status chip: bridge state, module count, refusal family, palette name. */
export function Chip({
  children,
  tone = 'neutral',
  mono = false,
}: {
  children: ReactNode;
  tone?: 'neutral' | 'ok' | 'warn' | 'danger' | 'accent';
  mono?: boolean;
}) {
  return (
    <span className="chip" data-tone={tone} data-mono={mono}>
      {children}
    </span>
  );
}

/** A colour swatch; the click target for the picker. */
export function Swatch({
  hex,
  onClick,
  label,
  size = 'small',
}: {
  hex: string;
  onClick?: () => void;
  label: string;
  size?: 'small' | 'large';
}) {
  const style = { background: hex };
  if (onClick === undefined) {
    return <span className="swatch" data-size={size} style={style} aria-label={label} />;
  }
  return (
    <button
      type="button"
      className="swatch"
      data-size={size}
      data-interactive="true"
      style={style}
      aria-label={label}
      title={`${label} ${hex}`}
      onClick={onClick}
    />
  );
}
