// One module card: the switch, the keybind, and the settings the catalog declares.
//
// The card owns no state. Its switch comes from `ModuleState`, its settings from `SettingSpec`,
// and every press goes back through the host: a module that is on is a switch the controller
// wrote, never a bit the UI kept.

import type { CatalogEntry, ModuleState } from '../ipc/contract';

interface Props {
  readonly entry: CatalogEntry;
  readonly state: ModuleState | undefined;
  readonly capturing: boolean;
  readonly keyLabel: string;
  readonly values: Record<string, number>;
  readonly onToggle: (id: string, enabled: boolean) => void;
  readonly onCapture: (id: string) => void;
  readonly onSetting: (wireKey: string, value: number) => void;
}

export function ModuleCard({
  entry,
  state,
  capturing,
  keyLabel,
  values,
  onToggle,
  onCapture,
  onSetting,
}: Props) {
  const enabled = state?.enabled ?? false;
  const supported = state?.supported ?? false;
  const disabled = !supported;

  return (
    <article className={enabled ? 'card card--on' : 'card'} data-module={entry.id}>
      <div className="card__head">
        <h3 className="card__title">{entry.displayName}</h3>
        <button
          type="button"
          role="switch"
          aria-checked={enabled}
          aria-label={`${entry.displayName} enabled`}
          className="switch"
          disabled={disabled}
          title={supported ? undefined : 'The attached bridge does not advertise this module'}
          onClick={() => onToggle(entry.id, !enabled)}
        />
      </div>

      {entry.keybindable ? (
        <button
          type="button"
          className={capturing ? 'keybind keybind--capturing' : 'keybind'}
          onClick={() => onCapture(entry.id)}
          disabled={disabled}
        >
          {capturing ? 'Press a key…' : keyLabel}
        </button>
      ) : null}

      {entry.settings.map((setting) => (
        <label className="setting" key={setting.wireKey}>
          <span className="setting__label">{setting.property}</span>
          <input
            type="number"
            className="setting__value"
            min={setting.min}
            max={setting.max}
            step={1}
            value={values[setting.wireKey] ?? setting.default}
            disabled={disabled}
            onChange={(event) => onSetting(setting.wireKey, Number(event.target.value))}
          />
        </label>
      ))}
    </article>
  );
}
