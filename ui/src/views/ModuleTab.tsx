// The shared body of the five module tabs.
//
// A tab is a list of cards, and a card is a catalog entry plus the settings table. Keeping that
// in one component is what makes the tabs consistent: the heading, the padding, the switch
// placement and the keybind badge are decided once, so `Combat` cannot drift from `Render`.
//
// The one card here that is not a catalog module is Discord Rich Presence, which the managed tree
// also treated as a setting on the Utility tab rather than a module.

import { Card } from '../components/Card';
import { Switch } from '../components/controls';
import { TABS, type TabSpec } from '../data/tabs';
import { useHost } from '../host/HostProvider';
import { ModuleCard } from './ModuleCard';

/** Applies one patch key and adopts the clamped document the host returns. */
export function usePatch(): (key: string, value: unknown) => void {
  const host = useHost();
  return (key, value) => {
    void host.run(
      () => host.api.updateProfile({ [key]: value }),
      (document) => host.adoptProfile(document),
    );
  };
}

export function ModuleTab({ spec }: { spec: TabSpec }) {
  const host = useHost();
  const patch = usePatch();
  const profile = host.bootstrap?.profile ?? {};
  const devMode = profile.devMode === true;

  // A dev-only card is hidden unless Developer Mode is on, which is the managed
  // `KillAuraCard`'s `Visibility` binding. Hidden, not disabled: the module does not exist for a
  // shipped build, and a greyed card would imply it does.
  const cards = spec.cards.filter((card) => {
    const entry = host.bootstrap?.catalog.entries.find((row) => row.id === card.id);
    return entry?.devOnly !== true || devMode;
  });

  return (
    <div className="cards">
      {cards.map((card) =>
        card.id === 'discord' ? (
          <DiscordCard key={card.id} caption={card.description} />
        ) : (
          <ModuleCard
            key={card.id}
            spec={card}
            tab={spec}
            entry={host.bootstrap?.catalog.entries.find((row) => row.id === card.id)}
            module={host.bootstrap?.modules.find((row) => row.id === card.id)}
            profile={profile}
            onPatch={patch}
          />
        ),
      )}
    </div>
  );
}

/** Discord Rich Presence: a profile switch, no module, no keybind. */
function DiscordCard({ caption }: { caption: string | undefined }) {
  const host = useHost();
  const patch = usePatch();
  const enabled = host.bootstrap?.profile.discordRpcEnabled === true;
  const caps = host.bootstrap?.host.discordRpc ?? false;

  return (
    <Card
      title="Discord Rich Presence"
      subject="setting"
      caption={caption}
      actions={
        <Switch
          label="Discord Rich Presence"
          checked={enabled}
          disabled={!caps}
          reason="This build was compiled without the Discord IPC client, so the switch would write a setting nothing reads."
          onChange={(next) => patch('discordRpcEnabled', next)}
        />
      }
    >
      <p className="inline-note">
        {caps
          ? 'The presence is published by the runtime, not by this window: enabling it here changes the profile the runtime reads.'
          : 'This build has no Discord IPC client, so the presence cannot be published from it. The switch stays off rather than pretending.'}
      </p>
    </Card>
  );
}

/** Finds a tab by id; the shell renders one of these per rail entry. */
export function tabSpec(id: string): TabSpec {
  const found = TABS.find((tab) => tab.id === id);
  if (found === undefined) {
    throw new Error(`no tab named ${id}`);
  }
  return found;
}
