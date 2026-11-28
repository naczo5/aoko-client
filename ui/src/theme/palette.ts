// Palette roles to CSS custom properties.
//
// The ten roles are the ones the host sends in `bootstrap().palettes`, straight from
// `aoko_protocol::palettes::BUILTIN_PALETTES` — the same table `MainWindow.GuiPalettes` carried.
// Nothing here invents a colour: the seven used roles are written as they arrive, and the
// supporting tokens a web surface needs (hairlines, washes, the rail floor) are derived in
// TypeScript rather than in CSS so the derivation is the same on every engine.
//
// `accentSecondary` is carried by the table and read by nothing. That is not an oversight here:
// the managed app populated it for all eighteen palettes and no code path ever read it
// (`docs/rust/UI_INVENTORY.md` section 3), so it stays inert.

import type { Palette, PaletteRoles } from '../ipc/contract';

/** One `#RRGGBB` channel triple. */
interface Rgb {
  r: number;
  g: number;
  b: number;
}

function parse(hex: string): Rgb {
  const clean = hex.replace('#', '').trim();
  const full =
    clean.length === 3
      ? clean
          .split('')
          .map((character) => character + character)
          .join('')
      : clean;
  return {
    r: Number.parseInt(full.slice(0, 2), 16) || 0,
    g: Number.parseInt(full.slice(2, 4), 16) || 0,
    b: Number.parseInt(full.slice(4, 6), 16) || 0,
  };
}

function channel(value: number): number {
  return Math.max(0, Math.min(255, Math.round(value)));
}

function toHex({ r, g, b }: Rgb): string {
  return `#${[r, g, b].map((value) => channel(value).toString(16).padStart(2, '0')).join('')}`;
}

/** `rgba(r, g, b, a)` from a hex role, for hairlines and washes. */
export function alpha(hex: string, value: number): string {
  const { r, g, b } = parse(hex);
  return `rgba(${r}, ${g}, ${b}, ${value.toFixed(3)})`;
}

/** Per-channel linear interpolation, the managed `Blend` (`MainWindow.xaml.cs:1268`). */
export function blend(from: string, to: string, amount: number): string {
  const a = parse(from);
  const b = parse(to);
  return toHex({
    r: a.r + (b.r - a.r) * amount,
    g: a.g + (b.g - a.g) * amount,
    b: a.b + (b.b - a.b) * amount,
  });
}

/** Each channel toward white by `amount`, the managed `Lighten` (`:1262`). */
export function lighten(hex: string, amount: number): string {
  return blend(hex, '#ffffff', amount);
}

/** Whether black or white text reads better on `hex`; used for accent-filled buttons. */
export function onColor(hex: string): string {
  const { r, g, b } = parse(hex);
  const luminance = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255;
  return luminance > 0.62 ? '#07090d' : '#f4f7fb';
}

/** The property bag, ready for `style.setProperty`. */
export type Vars = Record<string, string>;

/** The ten roles of a palette document, as the host sent them. */
export function rolesOf(palette: Palette | null, fallback: PaletteRoles): PaletteRoles {
  return palette?.roles ?? fallback;
}

/**
 * The custom properties one palette paints.
 *
 * The first nine are the managed roles, unchanged. The rest are the derived tokens the shell
 * needs: a hairline, its hover weight, the ambient wash behind a card, and the rail floor,
 * which is the app background nudged toward the panel so the rail reads as a separate plane
 * rather than a rectangle drawn on the same colour.
 */
export function cssVars(roles: PaletteRoles): Vars {
  const { background, panel, sliderBackground, sliderForeground, accent, text, dimText } = roles;
  const tabSelected = roles.tabSelected;
  const tabHover = roles.tabHover;

  return {
    '--bg': background,
    '--panel': panel,
    '--panel-raised': lighten(panel, 0.035),
    '--slider-bg': sliderBackground,
    '--slider-fg': sliderForeground,
    '--accent': accent,
    '--accent-soft': alpha(accent, 0.16),
    '--accent-dim': alpha(accent, 0.32),
    '--accent-text': onColor(accent),
    '--text': text,
    '--dim-text': dimText,
    '--tab-selected': tabSelected,
    '--tab-hover': tabHover,
    '--rail': blend(background, panel, 0.45),
    '--border': alpha(lighten(panel, 0.4), 0.16),
    '--border-strong': alpha(lighten(panel, 0.55), 0.3),
    '--hairline': alpha(text, 0.07),
    '--wash': alpha(text, 0.04),
    '--wash-strong': alpha(text, 0.08),
    '--mono-on': blend(dimText, text, 0.55),
    '--danger': '#e2705f',
    '--ok': '#6fbf8f',
    '--warn': '#d9a44e',
    '--shadow-card': '0 10px 30px rgba(0, 0, 0, 0.28)',
    '--shadow-float': '0 24px 60px rgba(0, 0, 0, 0.5)',
  };
}
