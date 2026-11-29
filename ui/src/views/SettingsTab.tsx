// Settings: configs, the general switches, the palette board and the version.
//
// The config row is one row: the name field, Load, Save, Delete and "open folder". Every control
// is gated on the fact that backs it: no directory, no save; no advertised `reloadmappingsnonce`
// setting, no button.

import { useEffect, useState } from 'react';

import { Card, SettingRow } from '../components/Card';
import { Button, Select, TextInput } from '../components/controls';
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
    // The selection follows the list: it keeps a name the list still has and falls back to the
    // first one otherwise. The case this closes is the first save — the row refreshed its options
    // and left `selected` empty, so the native `<select>` displayed its only option without ever
    // firing `onChange`, and Load and Delete stayed disabled until Settings was left and reopened.
    setSelected((current) => keepListed(configs?.names ?? [], current));
  }, [configs?.names]);

  // Discord's switch lives on the Utility tab, next to the other modules; showing it twice would
  // give one setting two homes.
  const general = (PANEL_SETTINGS.general ?? []).filter(
    (setting) => setting.key !== 'discordRpcEnabled',
  );
  // `reloadmappingsnonce` is a *setting* on the modern bridge (`bridge_capabilities.h:21`), the
  // one `reload_mappings` itself gates on — not one of the session `actions`, which carry the
  // account and server commands. Reading the settings the bridge advertises is what makes the
  // button appear whenever that bridge is attached; comparing the actions meant it never did.
  const reloadMappings =
    bridge?.settings.some((setting) => setting.toLowerCase() === 'reloadmappingsnonce') === true;

  const load = (): void => {
    void host.run(
      () => host.api.profileLoad(selected),
      (document) => {
        host.adoptProfile(document);
        setStatus(`Loaded ${selected}.`);
        void host.reload();
      },
    );
  };

  const save = (): void => {
    const name = saveName.trim() === '' ? selected : saveName.trim();
    void host.run(
      () => host.api.profileSave(name),
      (sanitised) => {
        setStatus(`Saved ${sanitised}.`);
        setSaveName('');
        // The store's own name, not the one that was typed: `profileSave` sanitises it, and the
        // row has to select the entry the refreshed list will carry. Load and Delete are then
        // usable on the config that was just written, without leaving the tab.
        setSelected(sanitised);
        void host.run(
          () => host.api.profileList(),
          (listed) => {
            setNames(listed);
            setSelected((current) => keepListed(listed, current));
          },
        );
      },
    );
  };

  const remove = (): void => {
    void host.run(
      () => host.api.profileDelete(selected),
      (remaining) => {
        setStatus(`Deleted ${selected}.`);
        setNames(remaining);
        setSelected((current) => keepListed(remaining, current));
      },
    );
  };

  return (
    <>
      {configs?.supported === false ? null : (
        <Card title="Configs">
          <div className="configrow">
            <Select
              label="Config"
              value={selected}
              options={
                names.length === 0
                  ? [{ value: '', label: 'No configs yet' }]
                  : names.map((name) => ({ value: name, label: name }))
              }
              disabled={names.length === 0}
              reason="Save a config first."
              onChange={setSelected}
            />
            <Button variant="ghost" onClick={load} disabled={selected === ''} reason="Pick a config first.">
              Load
            </Button>
            <TextInput
              label="Config name"
              value={saveName}
              onChange={setSaveName}
              placeholder={selected === '' ? 'New config' : selected}
            />
            <Button variant="primary" onClick={save} disabled={names.length === 0 && saveName.trim() === ''} reason="Name the config first.">
              Save
            </Button>
            <Button variant="danger" onClick={remove} disabled={selected === ''} reason="Pick a config first.">
              Delete
            </Button>
            <Button
              variant="ghost"
              onClick={() => void host.run(() => host.api.openConfigsFolder())}
              disabled={host.bootstrap?.host.openPath !== true}
              reason="This platform cannot open folders from here."
            >
              Open folder
            </Button>
          </div>
          {status === null ? null : <p className="status-line">{status}</p>}
        </Card>
      )}

      <Card title="General">
        <div className="checks">
          {general
            .filter((setting) => setting.kind === 'checkbox')
            .map((setting) => (
              <SettingRow
                key={setting.key}
                setting={setting}
                raw={host.bootstrap?.profile[setting.key]}
                onPatch={patch}
              />
            ))}
        </div>
        {general
          .filter((setting) => setting.kind !== 'checkbox')
          .map((setting) => (
            <SettingRow
              key={setting.key}
              setting={setting}
              raw={host.bootstrap?.profile[setting.key]}
              onPatch={patch}
            />
          ))}
        {reloadMappings ? (
          <div>
            <Button
              variant="ghost"
              onClick={() =>
                void host.run(
                  () => host.api.reloadMappings(),
                  () => setStatus('Mappings reloading.'),
                )
              }
            >
              Reload mappings
            </Button>
          </div>
        ) : null}
      </Card>

      <PaletteBoard />

      <p className="version">aoko {host.bootstrap?.host.version ?? ''}</p>
    </>
  );
}

/**
 * The selection to hold, given the names the store lists.
 *
 * A name the list no longer carries cannot stay selected: a native `<select>` whose `value` has no
 * matching option renders as if nothing were chosen, while the state still holds the stale string,
 * so Load and Delete would act on a config that is gone. The first entry is what the row shows, so
 * it is what the state has to hold — and `''` is the only answer for an empty list.
 */
function keepListed(listed: string[], selected: string): string {
  return listed.includes(selected) ? selected : (listed[0] ?? '');
}
