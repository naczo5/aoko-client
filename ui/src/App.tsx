// The window: one top bar, the current tab, and three overlays.
//
// There is no gameplay logic here, no timer, no click loop and no keybind dispatch. The shell
// reads the host's documents, renders them, and forwards a press as one command. Everything that
// *decides* anything (the clamp on a slider, the capture of a mouse side button, the panic reset)
// happens in Rust.
//
// The palette is applied as custom properties on `document.documentElement`, from the roles the
// host sent. The first palette in the table is the fallback because the protocol puts it there.

import { useEffect, useMemo, useState } from 'react';

import type { TabId } from './data/tabs';
import { HostProvider, useHost } from './host/HostProvider';
import { CommandSearch } from './overlays/CommandSearch';
import { ColorPickerProvider } from './overlays/ColorPicker';
import { Banner, TitleBar } from './shell/Chrome';
import { cssVars } from './theme/palette';
import { ModuleTab, tabSpec } from './views/ModuleTab';
import { ServersTab } from './views/ServersTab';
import { SettingsTab } from './views/SettingsTab';
import { StatsTab } from './views/StatsTab';
import { TargetPickerModal } from './views/Targets';

const MODULE_TABS: readonly TabId[] = ['combat', 'render', 'utility', 'risky', 'beta'];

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

  const palette = useMemo(() => {
    const name = host.bootstrap?.currentPalette ?? '';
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

  return (
    <div className="app">
      <TitleBar
        tab={tab}
        onTab={setTab}
        onSearch={() => setSearching(true)}
        onTargets={() => setPicking(true)}
      />
      <Banner />

      <main className="stage">
        {MODULE_TABS.includes(tab) ? <ModuleTab key={tab} spec={tabSpec(tab)} /> : null}
        {tab === 'servers' || tab === 'stats' || tab === 'settings' ? (
          <div className="page">
            {tab === 'servers' ? <ServersTab /> : null}
            {tab === 'stats' ? <StatsTab /> : null}
            {tab === 'settings' ? <SettingsTab /> : null}
          </div>
        ) : null}
      </main>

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
