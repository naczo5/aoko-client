// Ctrl+K, or any printable character typed with the keyboard free: the command search overlay.
//
// The managed overlay was a floating card over a blurred control panel with a 340-620 px clamp,
// 48 px rows and a footer legend; this is that card in the WebView, where the blur is one
// `backdrop-filter` instead of a cached `BlurEffect`.
//
// It searches three things, and says which one each row is: module cards (with their tab), the
// nine tabs themselves, and the patch keys behind every setting. Enter jumps to the tab; F2 (or
// the row's switch) flips a module without leaving the overlay, which is the managed gesture —
// and only for a row the surface offers: a module the bridge does not advertise, or one hidden
// behind Developer Mode, reads its switch disabled and answers neither gesture with a toggle.

import { useEffect, useMemo, useRef, useState } from 'react';

import { Switch } from '../components/controls';
import { ADAPTIVE_AIM_SETTINGS, MODULE_SETTINGS, PANEL_SETTINGS, panelSettingAvailable } from '../data/settings';
import { TABS, cardTab, type TabId } from '../data/tabs';
import { useHost } from '../host/HostProvider';

interface Hit {
  readonly id: string;
  readonly name: string;
  readonly where: string;
  readonly tab: TabId | null;
  readonly moduleId?: string;
  readonly enabled?: boolean;
  readonly unavailable?: string;
}

const TAB_TITLES = new Map(TABS.map((tab) => [tab.id, tab.title]));

/** Matching highlight: the first range of `query` inside `name`, or none. */
function matchRange(name: string, query: string): [number, number] | null {
  if (query === '') {
    return null;
  }
  const at = name.toLowerCase().indexOf(query.toLowerCase());
  return at < 0 ? null : [at, at + query.length];
}

export function CommandSearch({
  onClose,
  onJump,
  initialQuery = '',
}: {
  onClose: () => void;
  onJump: (tab: TabId) => void;
  /** The first character type-to-search opened with, already in the query. */
  initialQuery?: string;
}) {
  const host = useHost();
  const [query, setQuery] = useState(initialQuery);
  const [active, setActive] = useState(0);
  const input = useRef<HTMLInputElement>(null);

  // Read through a ref, so the listener below subscribes once and never per state tick.
  const capturingRef = useRef(host.capturing);
  capturingRef.current = host.capturing;

  useEffect(() => {
    input.current?.focus();
  }, []);

  // Typing while the overlay is open but the focus has drifted (a hit's switch, the scrim)
  // feeds the query instead of dying on a button. The shell's guards, once over: a field keeps
  // its keys, an armed keybind capture keeps them, an IME composition keeps them, Space keeps
  // its button activation.
  useEffect(() => {
    const onKey = (event: KeyboardEvent): void => {
      if (
        event.ctrlKey ||
        event.metaKey ||
        event.altKey ||
        event.isComposing ||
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
      if (event.key === ' ' && target.closest('button, [role="switch"]') !== null) {
        return;
      }
      event.preventDefault();
      input.current?.focus();
      setQuery((current) => current + event.key);
      setActive(0);
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);

  const hits = useMemo<Hit[]>(() => {
    const catalog = host.bootstrap?.catalog.entries ?? [];
    const modules = host.modules;
    const devMode = host.bootstrap?.profile.devMode === true;
    const rows: Hit[] = [];

    for (const entry of catalog) {
      const tab = cardTab(entry.id);
      if (tab === null) {
        continue;
      }
      const module = modules.find((row) => row.id === entry.id);
      const hidden = entry.devOnly && !devMode;
      rows.push({
        id: `module:${entry.id}`,
        name: entry.displayName,
        where: TAB_TITLES.get(tab) ?? tab,
        tab,
        moduleId: entry.id,
        enabled: module?.enabled ?? false,
        unavailable: hidden
          ? 'dev mode off'
          : module?.supported === false
            ? 'no bridge capability'
            : undefined,
      });
    }

    for (const tab of TABS) {
      rows.push({ id: `tab:${tab.id}`, name: tab.title, where: 'tab', tab: tab.id });
    }

    for (const [moduleId, settings] of Object.entries(MODULE_SETTINGS)) {
      const tab = cardTab(moduleId);
      for (const setting of settings) {
        if (ADAPTIVE_AIM_SETTINGS.includes(setting) && host.bootstrap?.profile.aimAssistAdvanced !== true) {
          continue;
        }
        rows.push({
          id: `setting:${moduleId}:${setting.key}`,
          name: `${TAB_TITLES.get(tab ?? 'combat') ?? ''}: ${setting.label}`,
          where: 'module setting',
          tab,
        });
      }
    }
    for (const settings of Object.values(PANEL_SETTINGS)) {
      for (const setting of settings) {
        if (!panelSettingAvailable(setting, host.bootstrap?.bridge)) continue;
        rows.push({
          id: `setting:panel:${setting.key}`,
          name: `General: ${setting.label}`,
          where: 'client setting',
          tab: 'settings',
        });
      }
    }
    return rows;
  }, [host.bootstrap, host.modules]);

  const filtered = useMemo(() => {
    const needle = query.trim().toLowerCase();
    if (needle === '') {
      return hits.slice(0, 40);
    }
    return hits
      .filter(
        (hit) =>
          hit.name.toLowerCase().includes(needle) || hit.where.toLowerCase().includes(needle),
      )
      .slice(0, 40);
  }, [hits, query]);

  const current = filtered[Math.min(active, Math.max(0, filtered.length - 1))];

  // A row the surface refuses is not a switch. With Developer Mode off, Kill Aura is a result
  // with a disabled switch and a reason beside it, and F2 used to flip the module underneath the
  // overlay anyway — the one gesture the managed search never made available for a hidden module.
  const toggle = (hit: Hit): void => {
    const { moduleId } = hit;
    if (moduleId === undefined || hit.unavailable !== undefined) {
      return;
    }
    void host.run(
      () => host.api.setModuleEnabled(moduleId, hit.enabled !== true),
      (state) => host.adoptModules(host.modules.map((row) => (row.id === state.id ? state : row))),
    );
  };

  return (
    <div
      className="scrim"
      role="dialog"
      aria-modal="true"
      aria-label="Search modules and settings"
      onPointerDown={(event) => {
        if (event.target === event.currentTarget) {
          onClose();
        }
      }}
    >
      <div className="sheet">
        <header className="sheet__head">
          <input
            ref={input}
            className="sheet__input"
            placeholder="Search modules and tabs"
            aria-label="Search modules and settings"
            value={query}
            onChange={(event) => {
              setQuery(event.target.value);
              setActive(0);
            }}
            onKeyDown={(event) => {
              if (event.key === 'Escape') {
                event.preventDefault();
                onClose();
              } else if (event.key === 'ArrowDown') {
                event.preventDefault();
                setActive((value) => Math.min(value + 1, filtered.length - 1));
              } else if (event.key === 'ArrowUp') {
                event.preventDefault();
                setActive((value) => Math.max(value - 1, 0));
              } else if (event.key === 'Enter') {
                event.preventDefault();
                if (current?.tab != null) {
                  onJump(current.tab);
                }
              } else if (event.key === 'F2') {
                event.preventDefault();
                if (current !== undefined) {
                  toggle(current);
                }
              }
            }}
          />
        </header>

        <div className="sheet__results" role="listbox" aria-label="Search results">
          {filtered.length === 0 ? (
            <p className="empty">Nothing matches “{query}”.</p>
          ) : (
            filtered.map((hit, index) => {
              const range = matchRange(hit.name, query.trim());
              return (
                <div
                  key={hit.id}
                  className="hit"
                  role="option"
                  aria-selected={index === active}
                  data-active={index === active}
                  onPointerEnter={() => setActive(index)}
                  onPointerDown={(event) => {
                    event.preventDefault();
                    if (hit.tab != null) {
                      onJump(hit.tab);
                    }
                  }}
                >
                  <div className="hit__main">
                    <span className="hit__name">
                      {range === null ? (
                        hit.name
                      ) : (
                        <>
                          {hit.name.slice(0, range[0])}
                          <mark>{hit.name.slice(range[0], range[1])}</mark>
                          {hit.name.slice(range[1])}
                        </>
                      )}
                    </span>
                    <span className="hit__where">{hit.where}</span>
                  </div>
                  {hit.unavailable === undefined ? null : (
                    <span className="hit__unavailable">{hit.unavailable}</span>
                  )}
                  {hit.moduleId === undefined ? null : (
                    <span
                      onPointerDown={(event) => event.stopPropagation()}
                      role="presentation"
                    >
                      <Switch
                        label={`${hit.name} switch`}
                        checked={hit.enabled === true}
                        disabled={hit.unavailable !== undefined}
                        reason={
                          hit.unavailable === 'dev mode off'
                            ? 'Developer mode is off, so this module is not part of the shipped surface.'
                            : 'The attached bridge does not advertise this module.'
                        }
                        onChange={() => toggle(hit)}
                      />
                    </span>
                  )}
                </div>
              );
            })
          )}
        </div>

      </div>
    </div>
  );
}
