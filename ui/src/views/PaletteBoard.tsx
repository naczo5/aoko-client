// The palette board: every built-in palette as a preview, painted with its own roles.
//
// Selecting one calls `palette_apply`, which writes `guiTheme` through `update_profile`, so the
// choice persists and reaches the bridge by the same path as every other setting. There is no
// custom palette editor: it had no store to save to, so it is not shown.

import { Card } from '../components/Card';
import { useHost } from '../host/HostProvider';

export function PaletteBoard() {
  const host = useHost();
  const palettes = host.bootstrap?.palettes ?? [];
  const current = host.bootstrap?.currentPalette ?? '';

  const apply = (name: string): void => {
    void host.run(
      () => host.api.paletteApply(name),
      (document) => {
        host.adoptProfile(document);
        void host.reload();
      },
    );
  };

  return (
    <Card title="Theme">
      <div className="palettes">
        {palettes.map((entry) => (
          <button
            key={entry.name}
            type="button"
            className="palette"
            aria-pressed={entry.name === current}
            onClick={() => apply(entry.name)}
          >
            <span className="palette__preview" style={{ background: entry.roles.background }}>
              <span className="palette__panel" style={{ background: entry.roles.panel }} />
              <span className="palette__accent" style={{ background: entry.roles.accent }} />
            </span>
            <span className="palette__name">{entry.name}</span>
          </button>
        ))}
      </div>
    </Card>
  );
}
