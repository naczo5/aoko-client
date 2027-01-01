// Settings: configs, the general switches, the palette board and the version.
//
// The config row is one row: the name field, Load, Save, Delete and "open folder". Every control
// is gated on the fact that backs it: no directory, no save; no advertised `reloadmappingsnonce`
// setting, no button.
//
// Two saves, told apart by the name box. Empty, the save replaces the config the picker holds —
// the user picked it, so replacing it is the whole point. Named, the save is create-only: the
// host refuses a name that already exists (after sanitisation, and as the same file on a
// case-insensitive volume) with the `exists` code, and the row asks before replacing anything.
// The save used to write over whatever name was typed, so a typo replaced a saved config.
//
// Delete asks the same way, for the same reason: it used to call `profileDelete` on the press,
// and the file it removed was the only copy of every setting the user had. `Delete '<name>'?` sits
// under the row with Confirm Delete / Cancel, and it is withdrawn when the picker moves to another
// config — the confirmation names one config, and a selection change makes it about a different one.

import { useEffect, useState } from 'react';

import { Card, SettingRow } from '../components/Card';
import { Button, Select, TextInput } from '../components/controls';
import { PANEL_SETTINGS, panelSettingAvailable } from '../data/settings';
import { useHost } from '../host/HostProvider';
import { PaletteBoard } from './PaletteBoard';
import { usePatch } from './ModuleTab';

/** The names a window with no bootstrap yet reads; one shared array, so its identity never moves. */
const NO_NAMES: string[] = [];

export function SettingsTab() {
  const host = useHost();
  const patch = usePatch();
  const configs = host.bootstrap?.configs;
  const bridge = host.bootstrap?.bridge;
  // The list is the document's, not a copy: a save and a delete write it back through
  // `adoptConfigs`, so the tab that a tab switch remounts shows the configs that exist now
  // instead of the ones the window started with.
  const names = configs?.names ?? NO_NAMES;
  const [selected, setSelected] = useState<string>(names[0] ?? '');
  const [saveName, setSaveName] = useState('');
  const [status, setStatus] = useState<string | null>(null);
  /** The typed name the host refused because a config already owns it, awaiting the answer. */
  const [taken, setTaken] = useState<string | null>(null);
  /** The selected config a Delete click asked about, awaiting the answer. */
  const [deleting, setDeleting] = useState<string | null>(null);

  useEffect(() => {
    // The selection follows the list: it keeps a name the list still has and falls back to the
    // first one otherwise. The case this closes is the first save — the row refreshed its options
    // and left `selected` empty, so the native `<select>` displayed its only option without ever
    // firing `onChange`, and Load and Delete stayed disabled until Settings was left and reopened.
    setSelected((current) => keepListed(names, current));
  }, [names]);

  useEffect(() => {
    // A delete confirmation answers a question about one config, and a different selection is a
    // different question: the answer is withdrawn rather than carried onto the new name. This is
    // the picker's own `onChange` and the selection a save and a delete hand back, so no path can
    // move the picker out from under an open confirmation.
    setDeleting(null);
  }, [selected]);

  // Discord's switch lives on the Utility tab, next to the other modules; showing it twice would
  // give one setting two homes.
  const general = (PANEL_SETTINGS.general ?? []).filter(
    (setting) => setting.key !== 'discordRpcEnabled' && panelSettingAvailable(setting, bridge),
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

  /** Writes the working profile under `name`, replacing it only when `overwrite` says so. */
  const save = (name: string, overwrite: boolean): void => {
    // The prompt is the answer to the last refusal, not a standing question: a new save asks
    // again, and a successful one has nothing left to ask.
    setTaken(null);
    // A save is an answer about the config row, so a delete confirmation it was covering goes
    // too: the user moved on, and two open questions about one row is a screen nobody can read.
    setDeleting(null);
    void host.run(
      () => host.api.profileSave(name, overwrite),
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
            host.adoptConfigs(listed);
            setSelected((current) => keepListed(listed, current));
          },
        );
      },
      {
        onRefusal: (refusal) => {
          if (refusal.code !== 'exists') {
            return false;
          }
          // The name is taken. The host said so rather than replacing the file, so the row asks
          // — and the answer it holds is the name that was typed, which is what the confirmed
          // save then writes over.
          setTaken(name.trim());
          return true;
        },
      },
    );
  };

  const submit = (): void => {
    const typed = saveName.trim();
    if (typed === '') {
      // No name typed: this is a save over the config the picker holds, so it replaces it.
      save(selected, true);
      return;
    }
    save(typed, false);
  };

  /** Removes `name`, which only the confirmation row above can ask for. */
  const remove = (name: string): void => {
    setDeleting(null);
    void host.run(
      () => host.api.profileDelete(name),
      (remaining) => {
        setStatus(`Deleted ${name}.`);
        host.adoptConfigs(remaining);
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
            <Button
              variant="primary"
              onClick={submit}
              disabled={names.length === 0 && saveName.trim() === ''}
              reason="Name the config first."
            >
              Save
            </Button>
            <Button
              variant="danger"
              onClick={() => {
                // One question at a time about this row: the overwrite prompt names a save the
                // user moved on from, and two open rows would both carry a `Cancel`.
                setTaken(null);
                setDeleting(selected);
              }}
              disabled={selected === ''}
              reason="Pick a config first."
            >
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
          {taken === null ? null : (
            <div className="configrow">
              <span className="status-line">{`Overwrite '${taken}'?`}</span>
              <Button variant="danger" onClick={() => save(taken, true)}>
                Overwrite
              </Button>
              <Button variant="ghost" onClick={() => setTaken(null)}>
                Cancel
              </Button>
            </div>
          )}
          {deleting === null ? null : (
            <div className="configrow">
              <span className="status-line">{`Delete '${deleting}'?`}</span>
              <Button variant="danger" onClick={() => remove(deleting)}>
                Confirm Delete
              </Button>
              <Button variant="ghost" onClick={() => setDeleting(null)}>
                Cancel
              </Button>
            </div>
          )}
          {status === null ? null : <p className="status-line">{status}</p>}
        </Card>
      )}

      <Friends />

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

function Friends() {
  const raw = useHost().bootstrap?.profile.friends;
  const friends = Array.isArray(raw) ? raw.filter((v): v is string => typeof v === 'string') : [];
  const patch = usePatch();
  const [draft, setDraft] = useState('');
  const name = draft.trim();
  const valid = /^[a-zA-Z0-9_]{1,16}$/.test(name);
  const duplicate = friends.some((entry) => entry.toLowerCase() === name.toLowerCase());
  return (
    <Card title="Friends" actions={<span className="detail__note">{friends.length}</span>}>
      <p className="detail__note">Shared by modules in this profile. Enable Ignore friends in Aim Assist to skip these players.</p>
      <form className="configrow" onSubmit={(event) => {
        event.preventDefault();
        if (!valid || duplicate) return;
        void patch('friends', [...friends, name]);
        setDraft('');
      }}>
        <TextInput label="Friend username" placeholder="Minecraft username" value={draft} onChange={setDraft} />
        <Button type="submit" variant="primary" disabled={!valid || duplicate}>Add friend</Button>
      </form>
      {name && (!valid || duplicate) && (
        <p className="status-line">{duplicate ? 'Already on your list.' : 'Use up to 16 letters, numbers or underscores.'}</p>
      )}
      {friends.map((entry) => (
        <div className="configrow" key={entry}>
          <span>{entry}</span>
          <Button variant="ghost" ariaLabel={`Remove ${entry}`} onClick={() => void patch('friends', friends.filter((v) => v !== entry))}>
            Remove
          </Button>
        </div>
      ))}
    </Card>
  );
}
