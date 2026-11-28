// The section shell and the one place a setting becomes a control.
//
// A page is a list of sections: a heading, the controls, nothing else. There is no caption slot
// and no eyebrow slot, on purpose. A control whose name does not say what it does gets a better
// name, not a line of prose under it.

import { useEffect, useState, type ReactNode } from 'react';

import { displayValue, type Setting } from '../data/settings';
import { Checkbox, Segmented, Select, Slider, TextInput } from './controls';

/** One section: a heading row (with optional actions on the right) and a body. */
export function Card({
  title,
  actions,
  children,
}: {
  title: string;
  actions?: ReactNode;
  children?: ReactNode;
}) {
  return (
    <section className="section">
      <header className="section__head">
        <h3 className="section__title">{title}</h3>
        {actions === undefined ? null : <div className="section__actions">{actions}</div>}
      </header>
      {children === undefined ? null : <div className="section__body">{children}</div>}
    </section>
  );
}

/** One quiet line for "nothing here yet". */
export function EmptyState({ title }: { title: string }) {
  return <p className="empty">{title}</p>;
}

/**
 * One setting row.
 *
 * Sliders get a label and a large value, selects with three options or fewer become a segmented
 * control, longer lists stay a dropdown, and checkboxes stay inline. `raw` is the value the host
 * holds, never local state, and `onPatch` sends the whole change as one key; a slider streams
 * its patches live, and a promise returned by `onPatch` serialises the next send behind the
 * last one. The managed hint line is a tooltip here: it is there when asked for and absent
 * when not.
 */
export function SettingRow({
  setting,
  raw,
  onPatch,
  disabled = false,
}: {
  setting: Setting;
  raw: unknown;
  onPatch: (key: string, value: unknown) => void | Promise<void>;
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
      <div className="setting" title={setting.hint}>
        <span className="setting__label">{setting.label}</span>
        <CommittedText
          setting={setting}
          value={typeof raw === 'string' ? raw : ''}
          disabled={disabled}
          reason={reason}
          onPatch={onPatch}
        />
      </div>
    );
  }

  if (setting.kind === 'select') {
    const options = setting.options ?? [];
    const change = (next: string): void => {
      const option = options.find((entry) => String(entry.value) === next);
      onPatch(setting.key, option?.value ?? next);
    };
    return (
      <div className="setting" title={setting.hint}>
        <span className="setting__label">{setting.label}</span>
        {options.length <= 3 ? (
          <Segmented
            label={setting.label}
            value={String(raw ?? '')}
            options={options}
            disabled={disabled}
            reason={reason}
            onChange={change}
          />
        ) : (
          <Select
            label={setting.label}
            value={String(raw ?? '')}
            options={options}
            disabled={disabled}
            reason={reason}
            onChange={change}
          />
        )}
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
      format={(next) => displayValue(setting, next)}
      hint={setting.hint}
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
      placeholder="Not set"
      onChange={setDraft}
      onCommit={(next) => onPatch(setting.key, next.trim())}
    />
  );
}
