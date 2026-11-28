// One module card, built from the catalog plus the three host documents that describe it.
//
// The card never guesses: the title is the catalog's `displayName`, the switch is the module's
// `enabled`, the keybind is `module.key`, and every setting control reads `profile[key]`. When
// the attached bridge does not advertise a module, `module.supported` is false and the switch
// explains that instead of writing a bit nothing reads.

import { useState, type ReactNode } from 'react';

import { Button, Checkbox, Chip, KeybindButton, Switch, TextInput } from '../components/controls';
import { Card, SettingRow } from '../components/Card';
import { MODULE_SETTINGS } from '../data/settings';
import type { CardSpec, TabSpec } from '../data/tabs';
import { useHost } from '../host/HostProvider';
import type { CatalogEntry, Keybinds, ModuleState, ProfileDocument } from '../ipc/contract';
import { useColorPicker } from '../overlays/ColorPicker';

/** Why a switch is disabled, in the host's terms. */
function unsupportedReason(entry: CatalogEntry | undefined): string {
  const name = entry?.displayName ?? 'this module';
  return `${name} is not advertised by the attached bridge, so the switch would write a bit nothing reads. Update aoko to a build whose capability list carries it.`;
}

export function ModuleCard({
  spec,
  entry,
  module,
  profile,
  onPatch,
}: {
  spec: CardSpec;
  tab: TabSpec;
  entry: CatalogEntry | undefined;
  module: ModuleState | undefined;
  profile: ProfileDocument;
  onPatch: (key: string, value: unknown) => void;
}) {
  const host = useHost();
  const settings = MODULE_SETTINGS[spec.id] ?? [];
  const supported = module?.supported ?? true;
  const enabled = module?.enabled ?? false;
  const title = entry?.displayName ?? spec.id;

  const adopt = (state: ModuleState): void =>
    host.adoptModules(
      (host.bootstrap?.modules ?? []).map((row) => (row.id === state.id ? state : row)),
    );

  const toggle = (id: string, next: boolean): void => {
    void host.run(() => host.api.setModuleEnabled(id, next), adopt);
  };

  const keybind =
    entry?.keybindable === true ? (
      <KeybindButton
        label={`${title} keybind`}
        vk={module?.key ?? 0}
        armed={host.capturing === spec.id}
        onClick={() => void host.capture(spec.id)}
      />
    ) : null;

  const switchEl =
    spec.kind === 'panic' ? null : (
      <Switch
        label={`${title} switch`}
        checked={enabled}
        disabled={!supported}
        reason={unsupportedReason(entry)}
        onChange={(next) => toggle(spec.id, next)}
      />
    );

  return (
    <Card
      title={title}
      caption={spec.description}
      subject={spec.id}
      actions={
        <>
          {keybind}
          {switchEl}
        </>
      }
      footer={footerFor(spec, profile, onPatch)}
    >
      {settings.length > 0 ? (
        <div className="card__grid">
          {settings.map((setting) => (
            <SettingRow
              key={setting.key}
              setting={setting}
              raw={profile[setting.key]}
              disabled={!supported}
              onPatch={onPatch}
            />
          ))}
        </div>
      ) : null}

      {spec.subModules === undefined ? null : (
        <div className="card__checks">
          {spec.subModules.map((id) => {
            const sub = host.bootstrap?.modules.find((row) => row.id === id);
            const subEntry = host.bootstrap?.catalog.entries.find((row) => row.id === id);
            return (
              <Checkbox
                key={id}
                label={subEntry?.displayName ?? id}
                checked={sub?.enabled ?? false}
                disabled={!supported}
                reason={unsupportedReason(entry)}
                onChange={(next) => toggle(id, next)}
              />
            );
          })}
          <span className="card__checks-note">
            Both are read by the click loop and ship as their own config switches.
          </span>
        </div>
      )}

      {spec.id === 'gtbhelper' ? <GtbReadout /> : null}
      {spec.id === 'blockesp' ? <BlockList profile={profile} onPatch={onPatch} /> : null}
      {spec.id === 'autototem' ? <TotemWarning profile={profile} /> : null}
    </Card>
  );
}

/** The GTB helper's live answer: the masked hint, the solved count and the preview. */
function GtbReadout() {
  const host = useHost();
  const gtb = host.state?.gtb ?? { hint: '', count: 0, preview: '' };
  return (
    <div className="readout">
      <span className="readout__label">Hint</span>
      <code className="readout__mono">{gtb.hint.trim() === '' ? '—' : gtb.hint}</code>
      <span className="readout__label">Solved</span>
      <code className="readout__mono">{gtb.count}</code>
      <span className="readout__label">Preview</span>
      <code className="readout__mono">{gtb.preview.trim() === '' ? '—' : gtb.preview}</code>
    </div>
  );
}

/** AutoTotem's anarchy warning: the managed `DataTrigger` on `AutoTotemBehaviorMode == 1`. */
function TotemWarning({ profile }: { profile: ProfileDocument }) {
  if (profile.autoTotemBehaviorMode !== 1) {
    return null;
  }
  return (
    <p className="warnline">
      Anarchy works without opening the inventory but may trigger anticheat flags on servers with
      GrimAC or Matrix.
    </p>
  );
}

/**
 * The tracked-blocks list.
 *
 * `blockEspTargets` is one patch key holding an array, so every row action rewrites the array
 * through `updateProfile`. The colour swatch is the managed 22×14 cell: it opens the picker,
 * and the row keeps the hex the picker returns.
 */
function BlockList({
  profile,
  onPatch,
}: {
  profile: ProfileDocument;
  onPatch: (key: string, value: unknown) => void;
}) {
  const pick = useColorPicker();
  const [registryId, setRegistryId] = useState('');
  const [displayName, setDisplayName] = useState('');
  const [color, setColor] = useState('#8fbcbb');

  const rows = Array.isArray(profile.blockEspTargets)
    ? (profile.blockEspTargets as Array<Record<string, unknown>>)
    : [];
  const write = (next: Array<Record<string, unknown>>): void => onPatch('blockEspTargets', next);

  const add = (): void => {
    const id = registryId.trim();
    if (id === '') {
      return;
    }
    write([
      ...rows,
      {
        registryId: id,
        displayName: displayName.trim() === '' ? id : displayName.trim(),
        colorHex: color,
        enabled: true,
      },
    ]);
    setRegistryId('');
    setDisplayName('');
  };

  return (
    <div className="blocks">
      <div className="blocks__head">
        <span className="blocks__title">Tracked Blocks</span>
        <Chip tone="neutral" mono>
          {rows.length} rows
        </Chip>
      </div>
      {rows.length === 0 ? (
        <p className="blocks__empty">
          No tracked blocks in this profile: the protocol's default list is empty, so the overlay
          draws nothing until a row is added.
        </p>
      ) : (
        <ul className="blocks__list">
          {rows.map((row, index) => (
            <li key={`${String(row.registryId)}-${index}`} className="blocks__row">
              <button
                type="button"
                className="blocks__swatch"
                style={{ background: String(row.colorHex ?? '#ffffff') }}
                aria-label={`${String(row.displayName ?? row.registryId)} colour`}
                onClick={() =>
                  pick(String(row.colorHex ?? '#ffffff'), (hex) =>
                    write(
                      rows.map((entry, at) =>
                        at === index ? { ...entry, colorHex: hex } : entry,
                      ),
                    ),
                  )
                }
              />
              <span className="blocks__name">{String(row.displayName ?? row.registryId)}</span>
              <code className="blocks__id">{String(row.registryId ?? '')}</code>
              <Button variant="ghost" onClick={() => write(rows.filter((_, at) => at !== index))}>
                Remove
              </Button>
            </li>
          ))}
        </ul>
      )}
      <div className="blocks__add">
        <TextInput
          label="Block registry id"
          value={registryId}
          onChange={setRegistryId}
          placeholder="minecraft:diamond_ore"
          mono
        />
        <TextInput
          label="Block display name"
          value={displayName}
          onChange={setDisplayName}
          placeholder="Diamond Ore"
        />
        <button
          type="button"
          className="blocks__swatch"
          style={{ background: color }}
          aria-label="New block colour"
          onClick={() => pick(color, setColor)}
        />
        <Button variant="primary" onClick={add} disabled={registryId.trim() === ''} reason="A block needs a registry id.">
          Add
        </Button>
      </div>
    </div>
  );
}

/** The footer a card gains when its kind needs one: action binds, HUD reset, panic. */
function footerFor(
  spec: CardSpec,
  profile: ProfileDocument,
  onPatch: (key: string, value: unknown) => void,
): ReactNode {
  if (spec.kind === 'action-bind' && spec.action !== undefined) {
    return <ActionBind action={spec.action} profile={profile} />;
  }
  if (spec.kind === 'hud-editor') {
    return (
      <div className="card__row">
        <Button
          variant="ghost"
          onClick={() => onPatch('hudLayout', null)}
          reason="The profile stores the HUD layout as one document; clearing it restores the built-in positions."
        >
          Reset layout
        </Button>
        <span className="card__row-note">
          Clears the stored layout, so the next frame draws the positions this build ships.
        </span>
      </div>
    );
  }
  if (spec.kind === 'panic') {
    return <PanicFooter />;
  }
  return undefined;
}

/** The AutoRod / Throwpot action bind: one button, its key, and what a press does. */
function ActionBind({ action, profile }: { action: string; profile: ProfileDocument }) {
  const host = useHost();
  const key = action === 'autoRod' ? 'autoRodActionKey' : 'throwpotActionKey';
  const vk = typeof profile[key] === 'number' ? (profile[key] as number) : 0;
  const target = `action:${action}`;
  const save = (next: number): void => {
    void host.run(
      () => host.api.setActionKeybind(action, next),
      (keys: Keybinds) =>
        host.adoptProfile({
          ...(host.bootstrap?.profile ?? {}),
          [key]: key === 'autoRodActionKey' ? keys.autoRodActionKey : keys.throwpotActionKey,
        }),
    );
  };
  return (
    <div className="card__row">
      <KeybindButton
        label={`${action} action bind`}
        vk={vk}
        armed={host.capturing === target}
        onClick={() => void host.capture(target)}
      />
      <span className="card__row-note">
        Fires once per press while enabled, connected, in-game, and no GUI is open.
      </span>
      <Button variant="ghost" onClick={() => save(0)} disabled={vk === 0} reason="Already unbound.">
        Unbind
      </Button>
    </div>
  );
}

/** The panic card's action row: the keybind works, the button cannot, and says so. */
function PanicFooter() {
  const host = useHost();
  return (
    <div className="card__row">
      <Button
        variant="danger"
        disabled
        reason="The host exposes no panic command: disarm reaches the hook through the panic keybind, and through nothing else in this build."
      >
        Trigger Panic Now
      </Button>
      <span className="card__row-note">
        Bind a key above and it disarms every module from the input hook, even while the game is
        focused.{' '}
        <span className="card__row-dim">
          {host.state?.armed === true ? 'A click stream is armed right now.' : 'No stream armed.'}
        </span>
      </span>
    </div>
  );
}
