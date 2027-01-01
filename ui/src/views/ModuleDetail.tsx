// The detail pane for one module: its name, key and switch, then its settings.
//
// The pane never guesses: the title is the catalog's `displayName`, the switch is the module's
// live `enabled` — the one `host.modules` carries the state event's switch set in — the keybind
// is `module.key`, and every setting control reads `profile[key]`. When the attached bridge does
// not advertise a module, `module.supported` is false and the switch is disabled with the reason
// as its tooltip.

import { useState } from 'react';

import { Button, Checkbox, KeybindButton, Switch, TextInput } from '../components/controls';
import { Card, SettingRow } from '../components/Card';
import { ADAPTIVE_AIM_SETTINGS, MODULE_SETTINGS } from '../data/settings';
import type { CardSpec } from '../data/tabs';
import { useHost } from '../host/HostProvider';
import type { CatalogEntry, ModuleState, ProfileDocument } from '../ipc/contract';
import { useColorPicker } from '../overlays/ColorPicker';
import { NametagPreview } from './NametagPreview';

/** Why a switch is disabled, in the host's terms. */
function unsupportedReason(entry: CatalogEntry | undefined): string {
  const name = entry?.displayName ?? 'this module';
  return `${name} is not supported by the attached bridge. Update aoko.`;
}

export function ModuleDetail({
  spec,
  entry,
  module,
  profile,
  onPatch,
}: {
  spec: CardSpec;
  entry: CatalogEntry | undefined;
  module: ModuleState | undefined;
  profile: ProfileDocument;
  onPatch: (key: string, value: unknown) => void | Promise<void>;
}) {
  const host = useHost();
  const bridge = host.bootstrap?.bridge;
  const settings = (MODULE_SETTINGS[spec.id] ?? []).filter((item) => {
    if (spec.id !== 'autorod' && spec.id !== 'throwpot') return !ADAPTIVE_AIM_SETTINGS.includes(item);
    if (bridge?.connected && !bridge.settings.includes(item.key.toLowerCase())) return false;
    if (spec.id === 'throwpot') {
      if (item.key === 'throwpotMode' || item.key === 'throwpotRequireLookDown') return true;
      if (profile.throwpotMode === 0) return false;
      return item.key !== 'throwpotIntervalTicks' || profile.throwpotMaxThrows !== 1;
    }
    const auto = profile.autoRodSlotMode === 0;
    if (item.key === 'autoRodVerifyForcedSlot') return !auto;
    if (item.key === 'autoRodProjectileMode') return auto;
    if (item.key === 'autoRodAdaptiveExtension' || item.key === 'autoRodExtensionTicks' ||
        item.key === 'autoRodReleaseOnHitMiss') {
      return !profile.autoRodHoldToExtend;
    }
    return true;
  });
  const supported = module?.supported ?? true;
  const enabled = module?.enabled ?? false;
  const title = entry?.displayName ?? spec.id;

  const adopt = (state: ModuleState): void =>
    host.adoptModules(host.modules.map((row) => (row.id === state.id ? state : row)));

  const toggle = (id: string, next: boolean): void => {
    void host.run(() => host.api.setModuleEnabled(id, next), adopt);
  };

  const sliders = settings.filter((setting) => setting.kind === 'slider' || setting.kind === 'text');
  const picks = settings.filter((setting) => setting.kind === 'select');
  const checks = settings.filter((setting) => setting.kind === 'checkbox');

  const version = host.state?.version ?? host.bootstrap?.bridge.version;
  const row = (setting: (typeof settings)[number]) => {
    if (setting.key === 'killAuraSettings') {
      const aura = profile.killAuraSettings;
      if (profile.killAuraRotMode !== 'silent' || version?.startsWith('1.8') ||
          typeof aura !== 'object' || aura === null || !('moveFix' in aura)) return null;
      // updateProfile replaces the entire nested object. Preserve every sibling setting.
      return (
        <SettingRow
          key={setting.key}
          setting={setting}
          raw={aura.moveFix}
          disabled={!supported}
          onPatch={(key, moveFix) => onPatch(key, { ...aura, moveFix })}
        />
      );
    }
    return (
      <SettingRow
        key={setting.key}
        setting={setting}
        raw={profile[setting.key]}
        disabled={!supported}
        onPatch={onPatch}
      />
    );
  };

  return (
    <div className="detail">
      <header className="detail__head">
        <h2 className="detail__title">{title}</h2>
        {entry?.keybindable === true ? (
          <KeybindButton
            label={`${title} key`}
            vk={module?.key ?? 0}
            armed={host.capturing === spec.id}
            onClick={() => void host.capture(spec.id)}
          />
        ) : null}
        {spec.kind === 'panic' ? null : (
          <Switch
            size="lg"
            label={`${title} switch`}
            checked={enabled}
            disabled={!supported}
            reason={unsupportedReason(entry)}
            onChange={(next) => toggle(spec.id, next)}
          />
        )}
      </header>
      {spec.description === undefined ? null : <p className="detail__note">{spec.description}</p>}

      <div className="detail__body">
        {spec.id === 'nametags' && <NametagPreview enabled={enabled} profile={profile} />}
        {spec.kind === 'panic' ? <PanicAction /> : null}
        {sliders.length > 0 ? <div className="settings">{sliders.map(row)}</div> : null}
        {picks.map(row)}
        {checks.length > 0 || spec.subModules !== undefined ? (
          <div className="checks">
            {checks.map(row)}
            {(spec.subModules ?? []).map((id) => {
              const sub = host.modules.find((item) => item.id === id);
              const subEntry = host.bootstrap?.catalog.entries.find((item) => item.id === id);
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
          </div>
        ) : null}

        {spec.id === 'aimassist' && profile.aimAssistAdvanced === true && (
          <Card
            title="Adaptive aim"
            actions={
              <span className="detail__note">
                {!enabled ? 'Aim Assist off' : host.state?.aimSamples === null
                  ? 'Physical mouse input unavailable'
                  : `${profile.aimAssistLearning === true ? 'Learning' : 'Paused'} · ${host.state?.aimSamples ?? 0} samples`}
              </span>
            }
          >
            <p className="detail__note">
              Learns small corrections and wider turns separately while you aim and click.
              {' '}{profile.aimAssistRemember === true
                ? 'Only averages and counts are saved. Save a named config again to update its copy.'
                : 'Learning clears when you disable Advanced or Aim Assist, reconnect or load a profile.'}
            </p>
            <div className="settings">{ADAPTIVE_AIM_SETTINGS.map(row)}</div>
            <Button variant="ghost" onClick={() => onPatch('aimAssistReset', (Number(profile.aimAssistReset ?? 0) + 1) >>> 0)}>
              Reset learning
            </Button>
          </Card>
        )}

        {spec.kind === 'action-bind' && spec.action !== undefined ? (
          <ActionBind action={spec.action} profile={profile} />
        ) : null}
        {spec.kind === 'hud-editor' ? (
          <div>
            <Button variant="ghost" onClick={() => onPatch('hudLayout', null)}>
              Reset layout
            </Button>
          </div>
        ) : null}
        {spec.id === 'gtbhelper' ? <GtbReadout /> : null}
        {spec.id === 'blockesp' ? <BlockList profile={profile} onPatch={onPatch} /> : null}
        {spec.id === 'autototem' ? (
          <p className="warnline">
            Swaps need two idle ticks, even in Strict mode. Stop moving, jumping, sneaking,
            sprinting and using items. Keep the inventory cursor empty.
          </p>
        ) : null}
      </div>
    </div>
  );
}

/**
 * The panic card's manual trigger: the kill switch without a keybind.
 *
 * Panic is reachable from the input hook, so on a focused game the key is the fast path — but a
 * key that is unbound, taken by another module, or blocked by the game's own keyboard leaves no
 * way in at all. This press does not ask for one: it sends one `panic` command, which disables
 * every module, clears the non-module flags and closes the window after the drain, and says what it
 * is about to do before it does it.
 *
 * The press latches. The host answers as soon as the reset has landed and closes the window a
 * quarter of a second later, so without the latch a second click would land on a session that is
 * already down — and every repaint between the two would offer the button again.
 */
function PanicAction() {
  const host = useHost();
  const [pending, setPending] = useState(false);
  const on = host.modules.filter((row) => row.enabled).length;
  const trigger = (): void => {
    if (pending) {
      return;
    }
    setPending(true);
    void host.panic();
  };
  return (
    <div className="panic">
      <Button
        variant="danger"
        onClick={trigger}
        disabled={pending}
        reason="The panic is already running: every switch is off and Aoko is closing."
      >
        {pending ? 'Panicking…' : 'Trigger Panic'}
      </Button>
      <p className="panic__note">
        One press disables every module and closes Aoko. Nothing is asked first: this is the kill
        switch, not a setting, so it answers to the click and needs no bind.
      </p>
      <span className="panic__state">
        {pending
          ? 'Every module is off; closing Aoko.'
          : on === 0
            ? 'No module is on right now.'
            : `${on} ${on === 1 ? 'module is' : 'modules are'} on right now.`}
      </span>
    </div>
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
  onPatch: (key: string, value: unknown) => void | Promise<void>;
}) {
  const pick = useColorPicker();
  const [registryId, setRegistryId] = useState('');
  const [displayName, setDisplayName] = useState('');
  const [color, setColor] = useState('#8fbcbb');

  const rows = Array.isArray(profile.blockEspTargets)
    ? (profile.blockEspTargets as Array<Record<string, unknown>>)
    : [];
  const write = (next: Array<Record<string, unknown>>): void => {
    void onPatch('blockEspTargets', next);
  };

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
      <h3 className="blocks__title">Tracked blocks</h3>
      {rows.length === 0 ? (
        <p className="empty">No blocks tracked yet.</p>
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
        <Button variant="primary" onClick={add} disabled={registryId.trim() === ''} reason="Enter a block id first.">
          Add
        </Button>
      </div>
    </div>
  );
}

/** The AutoRod / Throwpot / Block In / Clutch action key. */
function ActionBind({ action, profile }: { action: string; profile: ProfileDocument }) {
  const host = useHost();
  const key =
    action === 'autoRod'
      ? 'autoRodActionKey'
      : action === 'throwpot'
        ? 'throwpotActionKey'
        : action === 'blockIn'
          ? 'blockInActionKey'
          : 'clutchActionKey';
  const stored = profile[key];
  const vk = typeof stored === 'number' ? stored : 0;
  const target = `action:${action}`;
  const label = action === 'clutch' ? 'Hold key' : 'Action key';
  return (
    <div className="setting">
      <span className="setting__label">{label}</span>
      <div>
        <KeybindButton
          label={`${action} action key`}
          vk={vk}
          armed={host.capturing === target}
          onClick={() => void host.capture(target)}
        />
      </div>
    </div>
  );
}
