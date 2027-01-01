// The body of the five module tabs: a list on the left, the selected module on the right.
//
// The list is one row per module, a name and a switch, so a whole tab can be scanned and toggled
// without opening anything. The pane on the right holds the module's key, its own switch and its
// settings. Which module is selected is local to the tab; nothing else needs to know.
//
// Discord Rich Presence is the one row that is not a catalog module: the managed tree also treated
// it as a setting on the Utility tab rather than a module.

import { useState, type CSSProperties } from 'react';

import { Switch } from '../components/controls';
import { keyName } from '../data/keycodes';
import { TABS, type CardSpec, type TabSpec } from '../data/tabs';
import { useHost } from '../host/HostProvider';
import { ModuleDetail } from './ModuleDetail';

/**
 * Applies one patch key and adopts the clamped document the host returns. The promise
 * resolves when the host has answered, so a live slider can serialise its next send behind it.
 */
export function usePatch(): (key: string, value: unknown) => Promise<void> {
  const host = useHost();
  return (key, value) =>
    host.run(
      () => host.api.updateProfile({ [key]: value }),
      (document) => host.adoptProfile(document),
    );
}

/** What a tab says about itself, when it has to: the two tabs whose modules carry a risk. */
const WARNINGS: Record<string, string> = {
  risky: 'Servers can detect these.',
  beta: 'Untested. Use at your own risk.',
};

export function ModuleTab({ spec }: { spec: TabSpec }) {
  const host = useHost();
  const patch = usePatch();
  const profile = host.bootstrap?.profile ?? {};
  const devMode = profile.devMode === true;
  const discordAvailable = host.bootstrap?.host.discordRpc === true;

  // A dev-only card is hidden unless Developer Mode is on, which is the managed
  // `KillAuraCard`'s `Visibility` binding. Hidden, not disabled: the module does not exist for a
  // shipped build, and a greyed row would imply it does. Discord is hidden when the host was
  // built without the IPC client, for the same reason.
  const cards = spec.cards.filter((card) => {
    if (card.id === 'discord') {
      return discordAvailable;
    }
    const entry = host.bootstrap?.catalog.entries.find((row) => row.id === card.id);
    return entry?.devOnly !== true || devMode;
  });

  const [picked, setPicked] = useState<string | null>(null);
  const selected = cards.find((card) => card.id === picked) ?? cards[0];

  const toggle = (card: CardSpec, next: boolean): void => {
    if (card.id === 'discord') {
      void patch('discordRpcEnabled', next);
      return;
    }
    void host.run(
      () => host.api.setModuleEnabled(card.id, next),
      (state) => host.adoptModules(host.modules.map((row) => (row.id === state.id ? state : row))),
    );
  };

  const nameOf = (card: CardSpec): string =>
    card.id === 'discord'
      ? 'Discord Rich Presence'
      : (host.bootstrap?.catalog.entries.find((row) => row.id === card.id)?.displayName ?? card.id);

  let lastGroup: string | undefined;
  const rows = cards.map((card, index) => {
    const heading = card.group !== undefined && card.group !== lastGroup ? card.group : null;
    lastGroup = card.group;
    const module = host.modules.find((item) => item.id === card.id);
    const supported = module?.supported ?? true;
    const on = card.id === 'discord' ? profile.discordRpcEnabled === true : module?.enabled === true;
    // `--stagger` is the row's place in the list: the stylesheet turns it into the few
    // milliseconds that make the list arrive as a stack.
    return (
      <div key={card.id} className="list__entry" style={{ '--stagger': index } as CSSProperties}>
        {heading === null ? null : <div className="list__group">{heading}</div>}
        <div
          className="list__row"
          role="button"
          tabIndex={0}
          aria-pressed={card.id === selected?.id}
          data-on={on}
          data-supported={supported}
          onClick={() => setPicked(card.id)}
          onKeyDown={(event) => {
            // The row is a `role="button"` wrapping a switch, and a key press on the switch
            // bubbles here: cancelling Enter/Space on the way up would stop the focused switch
            // from activating, so the row only handles keys it was itself focused for.
            if (event.target !== event.currentTarget) return;
            if (event.key === 'Enter' || event.key === ' ') {
              event.preventDefault();
              setPicked(card.id);
            }
          }}
        >
          <span className="list__name">{nameOf(card)}</span>
          {module && module.key > 0 && <kbd className="list__key">{keyName(module.key)}</kbd>}
          {card.kind === 'panic' ? null : (
            <Switch
              label={`${nameOf(card)} switch`}
              checked={on}
              disabled={!supported}
              reason="Not supported by the attached bridge. Update aoko."
              onChange={(next) => toggle(card, next)}
            />
          )}
        </div>
      </div>
    );
  });

  return (
    <div className="split">
      <nav className="list" aria-label={`${spec.title} modules`}>
        {WARNINGS[spec.id] === undefined ? null : (
          <p className="list__warning">{WARNINGS[spec.id]}</p>
        )}
        {rows}
      </nav>
      <div className="pane">
        {selected === undefined ? null : selected.id === 'discord' ? (
          <DiscordDetail enabled={profile.discordRpcEnabled === true} onToggle={(next) => toggle(selected, next)} />
        ) : (
          <ModuleDetail
            key={selected.id}
            spec={selected}
            entry={host.bootstrap?.catalog.entries.find((row) => row.id === selected.id)}
            module={host.modules.find((row) => row.id === selected.id)}
            profile={profile}
            onPatch={patch}
          />
        )}
      </div>
    </div>
  );
}

function DiscordDetail({
  enabled,
  onToggle,
}: {
  enabled: boolean;
  onToggle: (next: boolean) => void;
}) {
  return (
    <div className="detail">
      <header className="detail__head">
        <h2 className="detail__title">Discord Rich Presence</h2>
        <Switch size="lg" label="Discord Rich Presence" checked={enabled} onChange={onToggle} />
      </header>
    </div>
  );
}

/** Finds a tab by id; the shell renders one of these per module tab. */
export function tabSpec(id: string): TabSpec {
  const found = TABS.find((tab) => tab.id === id);
  if (found === undefined) {
    throw new Error(`no tab named ${id}`);
  }
  return found;
}
