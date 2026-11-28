// The card shell and the one place a setting becomes a control.
//
// Every tab renders the same card: a heading with the module's managed display name, an optional
// caption, the switch on the heading row, then the body. One heading class, one padding, one
// border — the playbook's "consistent heading scale and card padding across every tab" is this
// file being the only source of either.

import { useEffect, useState, type ReactNode } from 'react';

import { displayValue, type Setting } from '../data/settings';
import type { CommandError } from '../ipc/contract';
import { Checkbox, Select, Slider, TextInput } from './controls';

/** One card: heading row, optional caption, body. */
export function Card({
  title,
  caption,
  subject,
  actions,
  children,
  footer,
  tone = 'plain',
}: {
  title: string;
  /** The managed description under the heading. */
  caption?: string;
  /** Small mono label above the title, e.g. the catalog id. */
  subject?: ReactNode;
  /** The heading row's right side: a switch, a chip, a keybind badge. */
  actions?: ReactNode;
  children?: ReactNode;
  footer?: ReactNode;
  tone?: 'plain' | 'accent' | 'danger';
}) {
  return (
    <section className="card" data-tone={tone}>
      <header className="card__head">
        <div className="card__titles">
          {subject === undefined ? null : <div className="card__subject">{subject}</div>}
          <h3 className="card__title">{title}</h3>
        </div>
        {actions === undefined ? null : <div className="card__actions">{actions}</div>}
      </header>
      {caption === undefined ? null : <p className="card__caption">{caption}</p>}
      {children === undefined ? null : <div className="card__body">{children}</div>}
      {footer === undefined ? null : <footer className="card__footer">{footer}</footer>}
    </section>
  );
}

export const REFUSAL_LABELS: Record<CommandError['code'], string> = {
  notBacked: 'not backed',
  invalid: 'invalid request',
  unavailable: 'unavailable',
  internal: 'host error',
};

/** The host's own sentence about a refused family, with the code that came with it. */
export function RefusalNote({
  title,
  reason,
  code = 'notBacked',
  children,
}: {
  title: string;
  reason: string | null;
  code?: CommandError['code'];
  children?: ReactNode;
}) {
  return (
    <div className="refusal" role="status">
      <div className="refusal__head">
        <span className="refusal__dot" aria-hidden="true" />
        <span className="refusal__title">{title}</span>
        <code className="refusal__code" title={code}>
          {REFUSAL_LABELS[code]}
        </code>
      </div>
      {reason === null ? null : <p className="refusal__reason">{reason}</p>}
      {children}
    </div>
  );
}

/** A quiet line for "nothing here yet" and for a capability this build lacks. */
export function EmptyState({ title, detail }: { title: string; detail?: string }) {
  return (
    <div className="empty">
      <span className="empty__title">{title}</span>
      {detail === undefined ? null : <span className="empty__detail">{detail}</span>}
    </div>
  );
}

/**
 * One setting row.
 *
 * Sliders and selects get the full row and a label/value header; checkboxes stay inline so a
 * card with five of them reads as a group rather than five stack levels. `raw` is the value the
 * host holds — never local state — and `onPatch` sends the whole change as one key.
 */
export function SettingRow({
  setting,
  raw,
  onPatch,
  disabled = false,
}: {
  setting: Setting;
  raw: unknown;
  onPatch: (key: string, value: unknown) => void;
  disabled?: boolean;
}) {
  const reason = setting.disabledReason;

  if (setting.kind === 'checkbox') {
    return (
      <Checkbox
        checked={raw === true}
        label={setting.label}
        disabled={disabled}
        reason={reason}
        onChange={(next) => onPatch(setting.key, next)}
      />
    );
  }

  if (setting.kind === 'text') {
    return (
      <div className="setting setting--text">
        <span className="setting__label">{setting.label}</span>
        <CommittedText
          setting={setting}
          value={typeof raw === 'string' ? raw : ''}
          disabled={disabled}
          reason={reason}
          onPatch={onPatch}
        />
        {setting.hint === undefined ? null : <p className="setting__hint">{setting.hint}</p>}
      </div>
    );
  }

  if (setting.kind === 'select') {
    return (
      <div className="setting">
        <div className="setting__head">
          <span className="setting__label">{setting.label}</span>
        </div>
        <Select
          label={setting.label}
          value={String(raw ?? '')}
          options={setting.options ?? []}
          disabled={disabled}
          reason={reason}
          onChange={(next) => {
            const option = setting.options?.find((entry) => String(entry.value) === next);
            onPatch(setting.key, option?.value ?? next);
          }}
        />
        {setting.hint === undefined ? null : <p className="setting__hint">{setting.hint}</p>}
      </div>
    );
  }

  const numeric = typeof raw === 'number' ? raw : Number(raw ?? setting.min ?? 0);
  return (
    <Slider
      label={setting.label}
      min={setting.min ?? 0}
      max={setting.max ?? 100}
      step={setting.step ?? 1}
      value={Number.isFinite(numeric) ? numeric : (setting.min ?? 0)}
      display={displayValue(setting, raw)}
      disabled={disabled}
      reason={reason}
      onChange={(next) => onPatch(setting.key, next)}
    />
  );
}

/**
 * A text field that keeps its own draft while the user types.
 *
 * The host is asked on blur or Enter, not per keystroke: an alias is a name, not a slider, and
 * one patch per character would write the profile eleven times for "AokoAozaki".
 */
function CommittedText({
  setting,
  value,
  onPatch,
  disabled,
  reason,
}: {
  setting: Setting;
  value: string;
  onPatch: (key: string, value: unknown) => void;
  disabled: boolean;
  reason: string | undefined;
}) {
  const [draft, setDraft] = useState(value);
  useEffect(() => {
    setDraft(value);
  }, [value]);
  return (
    <TextInput
      label={setting.label}
      value={draft}
      disabled={disabled}
      reason={reason}
      placeholder="not set"
      onChange={setDraft}
      onCommit={(next) => onPatch(setting.key, next.trim())}
    />
  );
}
