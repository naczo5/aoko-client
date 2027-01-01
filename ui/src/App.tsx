// The window: one top bar, the current tab, and three overlays.
//
// There is no gameplay logic here, no timer, no click loop and no keybind dispatch. The shell
// reads the host's documents, renders them, and forwards a press as one command. Everything that
// *decides* anything (the clamp on a slider, the capture of a mouse side button, the panic reset)
// happens in Rust.
//
// The palette is applied as custom properties on `document.documentElement`, from the roles the
// host sent. The first palette in the table is the fallback because the protocol puts it there.

import { useCallback, useEffect, useMemo, useRef, useState } from 'react';

import { TAB_ORDER, type TabId } from './data/tabs';
import { HostProvider, useHost } from './host/HostProvider';
import { CommandSearch } from './overlays/CommandSearch';
import { ColorPickerProvider } from './overlays/ColorPicker';
import { Banner, TitleBar, UnsupportedVersionNotice } from './shell/Chrome';
import { cssVars } from './theme/palette';
import { AccountsTab } from './views/AccountsTab';
import { ModuleTab, tabSpec } from './views/ModuleTab';
import { ServersTab } from './views/ServersTab';
import { SettingsTab } from './views/SettingsTab';
import { StatsTab } from './views/StatsTab';
import { TargetPickerModal } from './views/Targets';

const MODULE_TABS: readonly TabId[] = ['combat', 'render', 'utility', 'risky', 'beta'];

/** Which way the content of a tab should move in, from where the tab sits in the bar. */
type Direction = 'forward' | 'back';

export function App() {
  return (
    <HostProvider>
      <ColorPickerProvider>
        <Shell />
      </ColorPickerProvider>
    </HostProvider>
  );
}

function modifierVk(code: string): number | undefined {
  switch (code) {
    case 'ShiftLeft': return 0xa0;
    case 'ShiftRight': return 0xa1;
    case 'ControlLeft': return 0xa2;
    case 'ControlRight': return 0xa3;
    case 'AltLeft': return 0xa4;
    case 'AltRight': return 0xa5;
    default: return undefined;
  }
}

function Shell() {
  const host = useHost();
  const [tab, setTab] = useState<TabId>('combat');
  const [direction, setDirection] = useState<Direction>('forward');
  const [searching, setSearching] = useState(false);
  const [picking, setPicking] = useState(false);
  /** The first character type-to-search opened with, seeded into the search query. */
  const [seed, setSeed] = useState('');

  // Read through a ref, so the keyboard listeners below subscribe once and never per tick.
  const capturingRef = useRef(host.capturing);
  capturingRef.current = host.capturing;

  const openSearch = useCallback((seededWith = ''): void => {
    setSeed(seededWith);
    setSearching(true);
  }, []);

  /**
   * Every tab change goes through here, because the stage needs to know which side the new tab
   * came from before it renders it. Pressing the tab that is already open is not a change: it
   * must not replay the entrance.
   */
  const go = (next: TabId): void => {
    if (next === tab) {
      return;
    }
    setDirection(TAB_ORDER.indexOf(next) >= TAB_ORDER.indexOf(tab) ? 'forward' : 'back');
    setTab(next);
  };

  const isPage = tab === 'accounts' || tab === 'servers' || tab === 'stats' || tab === 'settings';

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

  // The focused WebView can capture keyboard keys even without a global hook.
  // Forward only bound shortcuts outside text fields, overlays and browser chords.
  useEffect(() => {
    const onKey = (event: KeyboardEvent): void => {
      if (event.isComposing || event.keyCode === 229) return;
      // WebView2 reports Windows VKs except for left/right modifiers.
      const vk = modifierVk(event.code) ?? event.keyCode;
      if (vk < 8 || vk > 255) return;
      const capture = capturingRef.current;
      if (capture === null) {
        const target = event.target;
        if (
          searching || picking || document.querySelector('.scrim') !== null ||
          !(target instanceof HTMLElement) || target.isContentEditable ||
          target.closest('input, textarea, select, [contenteditable], [role="textbox"]') !== null ||
          event.ctrlKey || event.metaKey || event.altKey ||
          ((event.key === ' ' || event.key === 'Enter') &&
            target.closest('button, a, [role="button"], [role="switch"], [role="tab"]') !== null) ||
          !host.modules.some((row) => row.key === vk)
        ) return;
      }
      event.preventDefault();
      event.stopImmediatePropagation();
      if (!event.repeat) void host.run(() => host.api.windowKey(vk, capture));
    };
    window.addEventListener('keydown', onKey, true);
    return () => window.removeEventListener('keydown', onKey, true);
  }, [host.api, host.modules, host.run, searching, picking]);

  // Ctrl+K opens the search; Escape closes whichever overlay is open.
  useEffect(() => {
    const onKey = (event: KeyboardEvent): void => {
      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 'k') {
        event.preventDefault();
        openSearch();
      } else if (event.key === 'Escape') {
        setSearching(false);
        setPicking(false);
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [openSearch]);

  // Type-to-search: printable typing anywhere the keyboard is free opens the search seeded with
  // the first character. The guards hand the keyboard to whoever owns it: a field, an armed
  // keybind capture, an open overlay, a button waiting on Space, or an IME composition. While
  // the overlay is open it retargets typing itself, so this listener stands down.
  useEffect(() => {
    if (searching || picking) {
      return;
    }
    const onKey = (event: KeyboardEvent): void => {
      if (
        event.ctrlKey ||
        event.metaKey ||
        event.altKey ||
        event.isComposing ||
        event.repeat ||
        event.key.length !== 1
      ) {
        return;
      }
      const target = event.target as HTMLElement | null;
      if (
        target === null ||
        target.closest('input, textarea, select, [contenteditable="true"]') !== null ||
        target.isContentEditable
      ) {
        return;
      }
      if (capturingRef.current !== null) {
        return;
      }
      if (document.querySelector('.scrim') !== null) {
        return; // an overlay (the picker, the window chooser) owns the window
      }
      if (
        event.key === ' ' &&
        target.closest('button, a, [role="button"], [role="switch"], [role="radio"], [role="tab"], [role="option"]') !== null
      ) {
        return;
      }
      event.preventDefault();
      openSearch(event.key);
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [openSearch, searching, picking]);

  return (
    <div className="app">
      <TitleBar
        tab={tab}
        onTab={go}
        onSearch={() => openSearch()}
        onTargets={() => setPicking(true)}
      />
      <UnsupportedVersionNotice />
      {picking ? null : <Banner />}

      <main className="stage" data-dir={direction}>
        {MODULE_TABS.includes(tab) ? <ModuleTab key={tab} spec={tabSpec(tab)} /> : null}
        {isPage ? (
          <div className="page">
            {/* Keyed by tab: the entrance is the mount, and the page's own scroll container
                above it is left alone, so a tab's scroll position survives a re-render. */}
            <div className="page__view" key={tab}>
              {tab === 'accounts' ? <AccountsTab /> : null}
              {tab === 'servers' ? <ServersTab /> : null}
              {tab === 'stats' ? <StatsTab /> : null}
              {tab === 'settings' ? <SettingsTab /> : null}
            </div>
          </div>
        ) : null}
      </main>

      {searching ? (
        <CommandSearch
          initialQuery={seed}
          onClose={() => {
            setSearching(false);
            setSeed('');
          }}
          onJump={(next) => {
            go(next);
            setSearching(false);
            setSeed('');
          }}
        />
      ) : null}
      {picking ? <TargetPickerModal onClose={() => setPicking(false)} /> : null}
    </div>
  );
}
