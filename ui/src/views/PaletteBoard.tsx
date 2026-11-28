// The palette board and the custom-palette studio.
//
// The board is the eighteen built-in palettes as preview cards, each painted with its own roles:
// background, panel, accent and text, not a decorative gradient. Selecting one calls
// `palette_apply`, which writes `guiTheme` through `update_profile`, so the choice persists and
// reaches the bridge by the same path as every other setting.
//
// The studio edits the ten roles live as a *preview* and refuses to save, because `palette_save`
// has no store to write to: user palettes live in `views::palette_store` in `crates/aoko-app`.
// The refusal is rendered where the button is, so the button is never a silent no-op.

import { useEffect, useState } from 'react';

import { Card, RefusalNote } from '../components/Card';
import { Button, Chip, Swatch, TextInput } from '../components/controls';
import { useColorPicker } from '../overlays/ColorPicker';
import { useHost } from '../host/HostProvider';
import type { Palette, PaletteRoles } from '../ipc/contract';
import { refusal as refusalOf } from '../ipc/commands';
import { cssVars, rolesOf } from '../theme/palette';

const ROLE_KEYS: Array<[keyof PaletteRoles, string]> = [
  ['background', 'Background'],
  ['panel', 'Panel'],
  ['sliderBackground', 'Slider background'],
  ['sliderForeground', 'Slider foreground'],
  ['accent', 'Accent'],
  ['text', 'Text'],
  ['dimText', 'Dim text'],
  ['tabSelected', 'Tab selected'],
  ['tabHover', 'Tab hover'],
];

export function PaletteBoard() {
  const host = useHost();
  const palettes = host.bootstrap?.palettes ?? [];
  const current = host.bootstrap?.currentPalette ?? 'Slate';
  const palette = palettes.find((entry) => entry.name === current) ?? null;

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
    <Card
      title="Appearance"
      subject="theme"
      caption="A palette is written as the profile theme, so it survives a restart and reaches the bridge."
      actions={<Chip mono>{current}</Chip>}
    >
      <div className="palettes">
        {palettes.map((entry) => (
          <button
            key={entry.name}
            type="button"
            className="palette"
            aria-pressed={entry.name === current}
            onClick={() => apply(entry.name)}
          >
            <span
              className="palette__preview"
              style={{ background: entry.roles.background, border: `1px solid ${entry.roles.sliderForeground}` }}
            >
              <span className="palette__bar" style={{ background: entry.roles.panel, width: '100%' }} />
              <span
                className="palette__bar"
                style={{ background: entry.roles.sliderForeground, width: '72%' }}
              />
              <span
                className="palette__bar"
                style={{ background: entry.roles.accent, width: '38%' }}
              />
            </span>
            <span className="palette__name">
              <span>{entry.name}</span>
              <span
                className="palette__dot"
                style={{ background: entry.roles.accent }}
                aria-hidden="true"
              />
            </span>
          </button>
        ))}
      </div>
      <CustomPalette studio={palette} />
    </Card>
  );
}

/** The ten-role editor: preview now, save refused with the host's reason. */
function CustomPalette({ studio }: { studio: Palette | null }) {
  const host = useHost();
  const pick = useColorPicker();
  const [draft, setDraft] = useState<PaletteRoles | null>(null);
  const [name, setName] = useState('My Palette');
  const [refusal, setRefusal] = useState<string | null>(null);

  const hostRoles = studio?.roles;
  const roles = draft ?? (hostRoles ? rolesOf(studio, hostRoles) : null);

  // A preview never outlives the board: leaving Settings puts the host's palette back.
  useEffect(() => {
    if (draft === null || hostRoles === undefined) {
      return;
    }
    const root = document.documentElement;
    const vars = cssVars(draft);
    for (const [property, value] of Object.entries(vars)) {
      root.style.setProperty(property, value);
    }
    return () => {
      const restored = cssVars(hostRoles);
      for (const [property, value] of Object.entries(restored)) {
        root.style.setProperty(property, value);
      }
    };
  }, [draft, hostRoles]);

  if (roles === null) {
    return null;
  }

  const base = roles;

  return (
    <div className="studio">
      <div className="studio__head">
        <span className="blocks__title">Custom palette</span>
        {draft === null ? null : <Chip tone="accent">previewing</Chip>}
      </div>
      <div className="studio__roles">
        {ROLE_KEYS.map(([key, caption]) => (
          <div key={key} className="studio__role">
            <Swatch
              hex={base[key]}
              label={caption}
              onClick={() =>
                pick(base[key], (hex) => setDraft({ ...base, [key]: hex }))
              }
            />
            <span className="studio__role-name">{caption}</span>
            <code className="studio__role-hex">{base[key].toUpperCase()}</code>
          </div>
        ))}
      </div>
      <div className="studio__foot">
        <TextInput label="Palette name" value={name} onChange={setName} />
        <Button
          variant="ghost"
          disabled={draft === null}
          reason="Nothing is being previewed yet."
          onClick={() => setDraft(null)}
        >
          Stop preview
        </Button>
        <Button
          variant="primary"
          onClick={() => {
            setRefusal(null);
            void host.api
              .paletteSave(name)
              .then(() => setRefusal('the host accepted the save'))
              .catch((error: unknown) => setRefusal(refusalOf(error).message));
          }}
        >
          Save palette
        </Button>
      </div>
      {refusal === null ? null : (
        <RefusalNote title="Saving a user palette" reason={refusal} />
      )}
    </div>
  );
}
