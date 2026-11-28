// Settings: configs, the mapping reload, the general switches, the palette board and the host's
// own account of itself.
//
// The config row is the playbook's compact action row: one row holding the name field, Load,
// Save, Delete and "open folder", because three full-width bars for three small verbs is the
// defect the managed tab had. Every control is gated on the fact that backs it — no directory,
// no save; no advertised `reloadMappings`, no button.

import { useEffect, useState } from 'react';

import { Card, RefusalNote, SettingRow } from '../components/Card';
import { Button, Chip, Select, TextInput } from '../components/controls';
import { PANEL_SETTINGS } from '../data/settings';
import { useHost } from '../host/HostProvider';
import { PaletteBoard } from './PaletteBoard';
import { usePatch } from './ModuleTab';

export function SettingsTab() {
  const host = useHost();
  const patch = usePatch();
  const configs = host.bootstrap?.configs;
  const bridge = host.bootstrap?.bridge;
  const [names, setNames] = useState<string[]>(configs?.names ?? []);
  const [selected, setSelected] = useState<string>(configs?.names[0] ?? '');
  const [saveName, setSaveName] = useState('');
  const [status, setStatus] = useState<string | null>(null);

  useEffect(() => {
    setNames(configs?.names ?? []);
  }, [configs?.names]);

  const reloadMappings =
    bridge?.actions.some((action) => action.toLowerCase() === 'reloadmappings') === true;

  const load = (): void => {
    void host.run(
      () => host.api.profileLoad(selected),
      (document) => {
        host.adoptProfile(document);
        setStatus(`loaded ${selected}`);
        void host.reload();
      },
    );
  };

  const save = (): void => {
    const name = saveName.trim() === '' ? selected : saveName.trim();
    void host.run(
      () => host.api.profileSave(name),
      (sanitised) => {
        setStatus(`saved ${sanitised}`);
        setSaveName('');
        void host.run(() => host.api.profileList(), setNames);
      },
    );
  };

  const remove = (): void => {
    void host.run(
      () => host.api.profileDelete(selected),
      (remaining) => {
        setStatus(`deleted ${selected}`);
        setNames(remaining);
        setSelected(remaining[0] ?? '');
      },
    );
  };

  return (
    <div className="cards" data-wide="true">
      <Card
        title="Configs"
        subject="configs"
        actions={
          <Chip mono>{configs?.directory ?? 'no directory'}</Chip>
        }
        caption="A config is the whole profile document, written into the same directory the loader reads."
      >
        {configs?.supported === false ? (
          <RefusalNote title="No config directory" reason={configs.error ?? null} />
        ) : (
          <div className="configrow">
            <Select
              label="Config"
              value={selected}
              options={
                names.length === 0
                  ? [{ value: '', label: 'no configs yet' }]
                  : names.map((name) => ({ value: name, label: name }))
              }
              disabled={names.length === 0}
              reason="No config has been saved yet: save one first."
              onChange={setSelected}
            />
            <Button variant="ghost" onClick={load} disabled={selected === ''} reason="Pick a config first.">
              Load
            </Button>
            <TextInput
              label="Config name"
              value={saveName}
              onChange={setSaveName}
              placeholder={selected === '' ? 'new config' : selected}
            />
            <Button variant="primary" onClick={save} disabled={names.length === 0 && saveName.trim() === ''} reason="A config needs a name.">
              Save
            </Button>
            <Button variant="danger" onClick={remove} disabled={selected === ''} reason="Pick a config first.">
              Delete
            </Button>
            <Button
              variant="ghost"
              onClick={() => void host.run(() => host.api.openConfigsFolder())}
              disabled={host.bootstrap?.host.openPath !== true}
              reason="This platform cannot open a path from the host."
            >
              Open folder
            </Button>
          </div>
        )}
        {status === null ? null : <p className="inline-note">{status}</p>}
      </Card>

      <Card
        title="Reload mappings"
        subject="bridge"
        caption="Bumps the nonce in the config frame; the bridge re-reads its mappings when it changes."
        actions={
          <Chip tone={reloadMappings ? 'ok' : 'warn'}>
            {reloadMappings ? 'advertised' : 'not advertised'}
          </Chip>
        }
      >
        <div className="card__row">
          <Button
            variant="ghost"
            disabled={!reloadMappings}
            reason="The attached bridge does not offer the mappings reload, so a nonce would change nothing. Update aoko."
            onClick={() =>
              void host.run(
                () => host.api.reloadMappings(),
                (nonce) => setStatus(`mapping reload queued, nonce ${nonce}`),
              )
            }
          >
            Reload mappings
          </Button>
          <span className="card__row-note">
            The legacy bridge never advertises this; the modern one does.
          </span>
        </div>
      </Card>

      <Card title="General" subject="profile" caption="Switches that change how the client presents itself.">
        <div className="card__grid">
          {PANEL_SETTINGS.general.map((setting) => (
            <SettingRow
              key={setting.key}
              setting={setting}
              raw={host.bootstrap?.profile[setting.key]}
              onPatch={patch}
            />
          ))}
        </div>
      </Card>

      <PaletteBoard />

      <Card title="This host" subject={host.api.mode === 'mock' ? 'mocked' : 'live'} actions={<Chip mono>{host.bootstrap?.host.version ?? '—'}</Chip>}>
        <div className="about">
          <AboutRow label="Platform" value={host.bootstrap?.host.platform ?? '—'} />
          <AboutRow label="Bridge" value={bridge?.address ?? '—'} />
          <AboutRow label="Support" value={bridge?.support ?? '—'} />
          <AboutRow label="Modules advertised" value={String(bridge?.modules.length ?? 0)} />
          <AboutRow label="Settings advertised" value={String(bridge?.settings.length ?? 0)} />
          <AboutRow label="Actions advertised" value={String(bridge?.actions.length ?? 0)} />
        </div>
        <div className="about__caps">
          <Capability label="open path" on={host.bootstrap?.host.openPath === true} />
          <Capability label="input observation" on={host.bootstrap?.host.inputObservation === true} />
          <Capability label="input synthesis" on={host.bootstrap?.host.inputSynthesis === true} />
          <Capability label="discord rpc" on={host.bootstrap?.host.discordRpc === true} />
          <Capability label="srv resolution" on={host.bootstrap?.host.srvResolution === true} />
        </div>
      </Card>
    </div>
  );
}

function AboutRow({ label, value }: { label: string; value: string }) {
  return (
    <div className="about__row">
      <span className="about__label">{label}</span>
      <code className="about__value">{value}</code>
    </div>
  );
}

function Capability({ label, on }: { label: string; on: boolean }) {
  return <Chip tone={on ? 'ok' : 'neutral'}>{`${label}: ${on ? 'yes' : 'no'}`}</Chip>;
}
