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
  return luminance > 0.5 ? '#07101f' : '#ffffff';
}

/** The property bag, ready for `style.setProperty`. */
export type Vars = Record<string, string>;

/** The ten roles of a palette document, as the host sent them. */
export function rolesOf(palette: Palette | null, fallback: PaletteRoles): PaletteRoles {
  return palette?.roles ?? fallback;
}

/** Relative brightness of a hex colour, 0 (black) to 1 (white). */
export function brightness(hex: string): number {
  const { r, g, b } = parse(hex);
  return (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255;
}

/**
 * The custom properties one palette paints.
 *
 * The first block is the palette's own roles. The rest are derived from them: hairlines and
 * washes come from the text colour at low alpha, so they read the same on a dark palette and a
 * light one, and `--inset` is the field colour (the window nudged toward the panel).
 */
export function cssVars(roles: PaletteRoles): Vars {
  const { background, panel, sliderBackground, sliderForeground, accent, text, dimText } = roles;
  const light = brightness(background) > 0.55;

  return {
    '--bg': background,
    '--panel': panel,
    '--slider-bg': sliderBackground,
    '--slider-fg': sliderForeground,
    '--accent': accent,
    '--accent-soft': alpha(accent, light ? 0.12 : 0.18),
    '--accent-text': onColor(accent),
    '--text': text,
    '--dim-text': dimText,
    '--tab-selected': roles.tabSelected,
    '--tab-hover': roles.tabHover,
    '--inset': blend(background, panel, 0.5),
    '--border': alpha(text, 0.14),
    '--hairline': alpha(text, 0.08),
    '--wash': alpha(text, 0.05),
    '--danger': light ? '#c4412f' : '#f0816f',
    '--ok': light ? '#1f8a55' : '#6fcf9b',
    '--warn': light ? '#a86a00' : '#e0b25a',
    '--shadow-panel': light ? '0 1px 3px rgba(20, 40, 90, 0.12)' : '0 1px 2px rgba(0, 0, 0, 0.5)',
    '--shadow-float': light ? '0 24px 60px rgba(20, 40, 90, 0.28)' : '0 24px 60px rgba(0, 0, 0, 0.6)',
    'color-scheme': light ? 'light' : 'dark',
  };
}
