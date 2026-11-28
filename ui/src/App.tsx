// The window: one shell, nine tabs, three overlays, one palette.
//
// The rule from the playbook's section 1 is the shape of this file: there is no gameplay logic
// here, no timer, no click loop and no keybind dispatch. The shell reads the host's documents,
// renders them, and forwards a press as one command. Everything that *decides* anything — the
// clamp on a slider, the capture of a mouse side button, the panic reset — happens in Rust.
//
// The palette is applied as custom properties on `document.documentElement`, from the roles the
// host sent. `Slate` is the fallback because the protocol makes it the fallback.

import { useEffect, useMemo, useState } from 'react';

import { Chip } from './components/controls';
import { TAB_TITLES, type TabId } from './data/tabs';
import { HostProvider, useHost } from './host/HostProvider';
import { CommandSearch } from './overlays/CommandSearch';
import { ColorPickerProvider } from './overlays/ColorPicker';
import { Banner, Dock, TabHead, TitleBar } from './shell/Chrome';
import { Rail } from './shell/Rail';
import { cssVars } from './theme/palette';
import { AccountsTab } from './views/AccountsTab';
import { BetaTab, CombatTab, RenderTab, RiskyTab, UtilityTab } from './views/ModuleTabs';
import { SettingsTab } from './views/SettingsTab';
import { ServersTab } from './views/ServersTab';
import { StatsTab } from './views/StatsTab';
import { LoaderView, TargetPickerModal } from './views/Targets';

/** The one-line description under each tab's title. */
const NOTES: Record<TabId, string> = {
  combat: 'Clicking, aiming, rods and potions. Every switch here writes one bit of the config frame.',
  render: 'Overlay and HUD. Nothing here changes movement, reach or combat.',
  utility: 'The rest of the bridge, the GTB answer, and the panic key.',
  risky: 'Reach, velocity and totems: the three a server is most likely to notice.',
  beta: 'Untested modules. Shipped behind a warning, not behind a promise.',
  accounts: 'Session commands work; the row store does not exist in this build.',
  servers: 'Direct join works; the saved list does not exist in this build.',
  stats: 'Counters the runtime accumulates while the link is up, and their histogram.',
  settings: 'Configs, appearance and this host’s own capability report.',
};

const KICKERS: Record<TabId, string> = {
  combat: 'clicking',
  render: 'what you see',
  utility: 'the rest of it',
  risky: 'buyer beware',
  beta: 'use at your own risk',
  accounts: 'session',
  servers: 'addresses',
  stats: 'counters',
  settings: 'the client',
};

export function App() {
  return (
    <HostProvider>
      <ColorPickerProvider>
        <Shell />
      </ColorPickerProvider>
    </HostProvider>
  );
}

function Shell() {
  const host = useHost();
  const [tab, setTab] = useState<TabId>('combat');
  const [searching, setSearching] = useState(false);
  const [picking, setPicking] = useState(false);
  const [view, setView] = useState<'loader' | 'panel'>('panel');

  const palette = useMemo(() => {
    const name = host.bootstrap?.currentPalette ?? 'Slate';
    const found = host.bootstrap?.palettes.find((entry) => entry.name === name);
    return found ?? host.bootstrap?.palettes[0] ?? null;
  }, [host.bootstrap]);

  // The theme: ten roles in, the derived tokens out, one write per palette change.
  useEffect(() => {
    if (palette === null) {
      return;
    }
    const root = document.documentElement;
    for (const [property, value] of Object.entries(cssVars(palette.roles))) {
      root.style.setProperty(property, value);
    }
  }, [palette]);

  useEffect(() => {
    const onKey = (event: KeyboardEvent): void => {
      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 'k') {
        event.preventDefault();
        setSearching(true);
      } else if (event.key === 'Escape') {
        setSearching(false);
        setPicking(false);
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);

  const chips = host.bootstrap?.catalog.moduleCount ?? 0;
  const on = host.state?.modulesOn ?? 0;

  return (
    <div className="app" data-view={view}>
      <div className="app__atmos" aria-hidden="true" />
      <TitleBar
        view={view}
        onView={setView}
        onTargets={() => setPicking(true)}
      />
      <Banner />

      {view === 'loader' ? (
        <LoaderView onOpenPanel={() => setView('panel')} />
      ) : (
        <div className="shell">
          <Rail tab={tab} onTab={setTab} onSearch={() => setSearching(true)} />
          <main className="main">
            <TabHead
              kicker={KICKERS[tab]}
              title={TAB_TITLES[tab]}
              note={NOTES[tab]}
              side={
                <>
                  <Chip mono>{chips} modules</Chip>
                  <Chip tone={on > 0 ? 'accent' : 'neutral'}>{on} on</Chip>
                  <Chip tone={host.state?.connected === true ? 'ok' : 'warn'}>
                    {host.state?.connected === true ? 'linked' : 'offline'}
                  </Chip>
                </>
              }
            />
            <div className="content">
              {tab === 'combat' ? <CombatTab /> : null}
              {tab === 'render' ? <RenderTab /> : null}
              {tab === 'utility' ? <UtilityTab /> : null}
              {tab === 'risky' ? <RiskyTab /> : null}
              {tab === 'beta' ? <BetaTab /> : null}
              {tab === 'accounts' ? <AccountsTab /> : null}
              {tab === 'servers' ? <ServersTab /> : null}
              {tab === 'stats' ? <StatsTab /> : null}
              {tab === 'settings' ? <SettingsTab /> : null}
            </div>
          </main>
        </div>
      )}

      <Dock />

      {searching ? (
        <CommandSearch
          onClose={() => setSearching(false)}
          onJump={(next) => {
            setTab(next);
            setSearching(false);
          }}
        />
      ) : null}
      {picking ? <TargetPickerModal onClose={() => setPicking(false)} /> : null}
    </div>
  );
}
