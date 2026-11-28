// The left rail: the search trigger, the nine tabs, and the footer that carries the version and
// the armed count.
//
// The rail is the shell's fixed 196 px, so the active indicator, the search keycap and the footer
// rows all have a known width. That is what stops the two defects the playbook calls out: a
// `Ctrl K` keycap clipped by its label (the label truncates, the keycap never shrinks) and a
// footer that wraps onto two lines (each row is `nowrap` with the value pinned right).

import type { TabId } from '../data/tabs';
import { TAB_TITLES, TABS } from '../data/tabs';
import { useHost } from '../host/HostProvider';

const GLYPHS: Record<TabId, string> = {
  combat: 'M8 2v3M8 11v3M2 8h3M11 8h3M8 5.6a2.4 2.4 0 1 0 0 4.8 2.4 2.4 0 0 0 0-4.8Z',
  render: 'M1.6 8S4 3.6 8 3.6 14.4 8 14.4 8 12 12.4 8 12.4 1.6 8 1.6 8ZM8 6.2a1.8 1.8 0 1 0 0 3.6 1.8 1.8 0 0 0 0-3.6Z',
  utility: 'M9.6 2.2a2.6 2.6 0 0 0-3.4 3.3l-4 4a1.5 1.5 0 0 0 2.1 2.1l4-4a2.6 2.6 0 0 0 3.3-3.4L10 5.9 9 4.9l.6-2.7Z',
  risky: 'M8 1.8 14 13H2L8 1.8ZM8 6.2v3.2M8 11.2v.6',
  beta: 'M6 2h4M7 2v3.2L3.6 11a1.6 1.6 0 0 0 1.4 2.4h6a1.6 1.6 0 0 0 1.4-2.4L9 5.2V2',
  accounts: 'M8 8.2a2.6 2.6 0 1 0 0-5.2 2.6 2.6 0 0 0 0 5.2ZM3 13.4c0-2.2 2.2-3.6 5-3.6s5 1.4 5 3.6',
  servers: 'M8 1.8a6.2 6.2 0 1 0 0 12.4A6.2 6.2 0 0 0 8 1.8ZM1.8 8h12.4M8 1.8c3 3.4 3 9 0 12.4M8 1.8c-3 3.4-3 9 0 12.4',
  stats: 'M2.6 13V8.4M6.4 13V4.6M10.2 13V6.6M14 13V2.6',
  settings:
    'M8 5.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4ZM8 1.6l1 1.6 1.9-.4.4 1.9 1.6 1-1 1.7 1 1.7-1.6 1-.4 1.9-1.9-.4-1 1.6-1-1.6-1.9.4-.4-1.9-1.6-1 1-1.7-1-1.7 1.6-1 .4-1.9 1.9.4 1-1.6Z',
};

export function Rail({
  tab,
  onTab,
  onSearch,
}: {
  tab: TabId;
  onTab: (next: TabId) => void;
  onSearch: () => void;
}) {
  const host = useHost();
  const modules = host.bootstrap?.modules ?? [];
  const catalog = host.bootstrap?.catalog.entries ?? [];
  const enabled = new Set(host.state?.enabled ?? []);
  const armed = host.state?.armed === true;

  const countFor = (id: TabId): number => {
    if (id === 'accounts' || id === 'servers' || id === 'stats' || id === 'settings') {
      return 0;
    }
    const tabSpec = TABS.find((entry) => entry.id === id);
    if (tabSpec === undefined) {
      return 0;
    }
    return tabSpec.cards.filter(
      (card) => enabled.has(card.id) && catalog.some((entry) => entry.id === card.id),
    ).length;
  };

  return (
    <nav className="rail" aria-label="Tabs">
      <button type="button" className="rail__search" onClick={onSearch}>
        <span className="rail__search-label" title="Search modules and tabs (Ctrl+K)">
          Search modules
        </span>
        <span className="keycap">Ctrl K</span>
      </button>

      <div className="rail__nav">
        {TABS.map((entry) => {
          const count = countFor(entry.id);
          return (
            <button
              key={entry.id}
              type="button"
              className="rail__item"
              data-tab={entry.id}
              aria-current={entry.id === tab ? "page" : undefined}
              onClick={() => onTab(entry.id)}
            >
              <span className="rail__item-glyph" aria-hidden="true">
                <svg viewBox="0 0 16 16">
                  <path d={GLYPHS[entry.id]} />
                </svg>
              </span>
              <span className="rail__item-name">{entry.title}</span>
              {count > 0 ? (
                <span className="rail__count" aria-label={`${count} modules on`}>
                  {count}
                </span>
              ) : null}
            </button>
          );
        })}

        <span className="rail__group-label eyebrow" style={{ marginTop: '10px' }}>
          session
        </span>
        {(['accounts', 'servers', 'stats', 'settings'] as TabId[]).map((id) => (
          <button
            key={id}
            type="button"
            className="rail__item"
            data-tab={id}
            aria-current={id === tab ? 'page' : undefined}
            onClick={() => onTab(id)}
          >
            <span className="rail__item-glyph" aria-hidden="true">
              <svg viewBox="0 0 16 16">
                <path d={GLYPHS[id]} />
              </svg>
            </span>
            <span className="rail__item-name">
              {TAB_TITLES[id]}
            </span>
          </button>
        ))}
      </div>

      <div className="rail__foot">
        <div className="rail__foot-row">
          <span className="rail__foot-label">version</span>
          <span className="rail__foot-value">{host.bootstrap?.host.version ?? '—'}</span>
        </div>
        <div className="rail__foot-row">
          <span className="rail__foot-label">modules on</span>
          <span className="rail__foot-value">{enabled.size}</span>
        </div>
        <div className="rail__foot-row">
          <span className="rail__foot-label">click stream</span>
          <span className="rail__foot-value">{armed ? 'armed' : 'idle'}</span>
        </div>
        <div className="rail__foot-row">
          <span className="rail__foot-label">{host.api.mode === 'mock' ? 'mocked host' : 'host'}</span>
          <span className="rail__foot-value">{modules.length} modules</span>
        </div>
      </div>
    </nav>
  );
}
