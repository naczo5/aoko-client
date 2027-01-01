---
name: design-aesthetic
description: >-
  Sundown pixel art for the website and docs. Visual design, typography and UI/UX
  aesthetic rules for Aoko. Covers TYPE-MOON inspired visual novel aesthetics
  (Witch on the Holy Night / Mahoyo, Tsukihime: A piece of blue glass moon),
  deep midnight backdrops, luminous cyan/blue glass, crimson/coral accents,
  editorial typography, and cinematic motion across the app GUI
  and overlays.
---

# Aoko Visual Design Aesthetic

For the website and docs, use the Web Landing Page & Documentation section below. The blue palette, glass effects and control rules apply to the desktop client and overlay.

## 0. Content and Chrome Rules (apply before any styling)

A control panel is read in a glance while a game runs in another window. Every element has to earn its place. These rules win over every aesthetic rule below.

1. **Ask of every line: does the user want to see this, is it worth knowing, does it need a description?** If any answer is no, delete it.
2. **No subtitles by default.** Tab headers, cards and settings get a label and nothing under it. A description is allowed only when the name cannot say what the control does or when a wrong setting is costly (a risk warning, a destructive action). Aim for fewer than one in ten controls having one. The deleted WPF client had almost none, and that is the bar.
3. **No eyebrows.** No small label above a title that repeats the title or its category ("CLICKING" over "Combat", "AUTOCLICKER" over "AutoClicker").
4. **No stat chips or pills.** Do not show module counts, "N on", "42 modules", version strings, addresses, sequence numbers or state age. The connection state to the game appears once, as plain text with a dot, and nowhere else.
5. **No developer copy in user text.** Never expose implementation facts ("writes one bit of the config frame", "deleted with the GPUI host", "mocked host", "read by the click loop"). A feature that does not exist yet is hidden, not shown with an explanation.
6. **No duplicated state.** Title bar, rail footer, tab header and dock must not each restate connected, version or count. One place per fact.
7. **No telemetry footer.** A permanent status bar full of internal counters is a dev tool. Surface a message only when the user can act on it (missing permission, lost link), as a banner that disappears when resolved.
8. **Sentence case labels.** No uppercase tracked labels, no monospace for labels. Monospace is for code blocks and, if wanted, numeric readouts.
9. **Values belong inline.** A slider value is plain text next to its label, not a boxed pill. A key bind is plain text. An unset bind shows nothing until hover or focus, not the word "Unbound".
10. **Pick controls by option count.** Three or fewer options is a segmented control. A dropdown is for long lists.
11. **Surfaces are earned.** No card inside a card, no border and shadow around every module. Rows with hairline dividers beat boxes for lists.
12. **Default theme is Sundown.** Keep the plum and peach palette consistent across the desktop and overlay.

## 1. Core Heritage & Creative Philosophy

Aoko is named directly after **Aoko Aozaki** (the Fifth Magician / *Miss Blue*), drawing its visual soul and art direction from TYPE-MOON's modern visual novels:
- **Witch on the Holy Night (*Mahoutsukai no Yoru* / *Mahoyo*):** Atmospheric night landscapes, deep indigo-purple starry skies, luminous night blossoms, quiet supernatural mystery, and cinematic emotional depth.
- **Tsukihime (*A piece of blue glass moon*):** Pristine celestial moonlight, ethereal "blue glass" transparency, subtle chromatic rim aberration (magenta/crimson accents), crystalline minimalism, and razor-sharp elegance.

```
       [ Deep Nocturne Void ]  (#020711 / #050B17 / #0A0B0F)
                 │
  ┌──────────────┴──────────────┐
  ▼                             ▼
[ Luminous Blue Glass ]     [ Celestial Moon & Crimson Rim ]
(#7F9EFF / #9DB0FF / #38BDF8)   (#C7625A / #F43F5E / #EDF3F7)
  │                             │
  └──────────────┬──────────────┘
                 ▼
     [ Cinematic Elegance ]
  (Fraunces + Manrope typography,
   frosted glass, hairline borders,
   whisper-soft ambient glow)
```

### Guiding Principles

1. **The Contrast of Light and Void:** High-contrast, crystal-clear elements resting on deep, rich abyssal backdrops. The background is never flat grey—it is an expansive midnight sky infused with subtle radial gradients of twilight indigo and sea-teal haze.
2. **"Blue Glass" Transparency (Glassmorphism Done Right):** Surfaces feel like polished dark glass exposed to moonlight—semi-translucent, subtly blurred, with whisper-light 1px hairline borders and delicate specular top highlights.
3. **Editorial Typographic Restraint:** Sophisticated serif headers paired with ultra-clean modern geometric sans for UI text. Wide tracking on all-caps labels, generous whitespace, and purposeful layout breathing room.
4. **Cinematic Atmosphere Over Clutter:** Every glow, gradient, and transition serves the nocturnal mood. No garish RGB rainbow spam, no generic dashboard overload, and no tacky neon tropes.

---

## 2. Color Palette & Design Tokens

### Primary Palette (Nocturne & Blue Glass)

| Token | Hex / Value | Description | Usage |
| :--- | :--- | :--- | :--- |
| `--bg-void` | `#020711` | Pure abyssal midnight black-blue | Base background, deep contrast floor |
| `--bg-night` | `#050B17` / `#0A0B0F` | Midnight sky base | Page background, root window fill |
| `--surface-glass` | `rgba(11, 29, 42, 0.76)` | Translucent ocean-night glass | Cards, dialogs, floating panels (`backdrop-filter: blur(16px)`) |
| `--surface-solid` | `#0B1D2A` / `#12141A` | Solid dark navy-slate | Base panel containers, dropdown popups |
| `--surface-raised` | `#10283A` / `#181B22` | Raised element surface | Sliders, inputs, inactive tracks |
| `--surface-border` | `rgba(142, 177, 204, 0.18)` | Delicate hairline border | 1px borders on glass cards and inputs |
| `--surface-border-strong` | `rgba(157, 176, 255, 0.38)` | Active / focused border | Hovered cards, focused inputs, active tabs |

### Accent & Luminescence Tokens

| Token | Hex / Value | Motif / Origin | Usage |
| :--- | :--- | :--- | :--- |
| `--accent-magic` | `#7F9EFF` | Magic Blue / Moonbeam | Primary CTAs, active switch tracks, key glow effects |
| `--accent-bright` | `#9DB0FF` | Electric Starfire | Inline code highlights, hovered links, button text |
| `--accent-deep` | `#2B3A86` | Twilight Leyline Indigo | Background radial shadows, deep button gradients |
| `--accent-flora` | `#38BDF8` / `#8EC9AC` | Mahoyo Meadow Cyan / Mint | Success states, special module tags, ethereal indicators |
| `--accent-crimson` | `#C7625A` / `#F43F5E` | Tsukihime Rim / Aoko Coral | Focus highlights, sliders, keybind badges, combat accents |
| `--accent-crimson-deep`| `rgba(199, 98, 90, 0.22)`| Coral Ember Veil | Subtle crimson background glow, warning states |

### Text & Starlight Tokens

| Token | Hex / Value | Description | Usage |
| :--- | :--- | :--- | :--- |
| `--text-starlight` | `#EDF3F7` / `#E8EAEE` | Luminous crisp silver-white | Primary headings, body copy, active labels |
| `--text-muted` | `#9CAFBC` / `#7A8290` | Misty ambient blue-grey | Secondary descriptions, subheadings, subtitles |
| `--text-dim` | `#698092` / `#505A69` | Distant twilight shadow | Inactive placeholders, shortcut keys, disabled text |

---

## 3. Typography Hierarchy & Styling Rules

```
DISPLAY SERIF    Fraunces / Zen Old Mincho / Cinzel
                 "aoko client"  ──  "T S U K I H I M E"
                 (Lyrical, high-contrast, editorial elegance)
                        │
SANS-SERIF       Manrope / Inter / Segoe UI
                 "A free, open-source utility client..."
                 (Crisp, legible, balanced weight 400-600)
                        │
MONOSPACE        JetBrains Mono / Fira Code
                 "scoop bucket add aoko"  ──  [ LSHIFT ]
                 (Glass pill badges, terminal snippets, binds)
```

### Font Pairings

- **Primary Display / Titling:** `Fraunces` (variable optical size 9–144, weights 500–700) or high-contrast editorial serifs (`Cinzel`, `Cormorant Garamond`, `Zen Old Mincho` / `Noto Serif JP`).
- **Interface & Body:** `Manrope` (weights 400, 500, 600, 700) or clean modern sans (`Inter`, `Segoe UI`, `system-ui`).
- **Code & Keybind Badges:** `Manrope` / `JetBrains Mono` / `Fira Code`.

### Typographic Rules

**App GUI exception.** Inside the desktop GUI use one sans family, sentence case and normal tracking. A serif brand mark with a tracked mono "CLIENT" beside it reads as templated.

1. **Title Case & Spacing:**
   - Visual Novel Subtitles & Eyebrow Badges: Use wide letter-spacing (`letter-spacing: 0.12em` to `0.25em`), uppercase, font size `0.75rem`–`0.85rem` (e.g. `A PIECE OF BLUE GLASS MOON`, `ARCHITECTURE OVERVIEW`).
   - Brand Logo: Understated lowercase (`aoko` or `aoko client`) with high-contrast serif font weight.
2. **Line Heights & Readability:**
   - Body copy line height: `1.6`–`1.8` for effortless readability against dark backgrounds.
   - Headings: Tight, balanced line height (`1.1`–`1.25`) with slight negative letter-spacing (`-0.02em`) on large display text.
3. **Contrast:**
   - Never use `#FFFFFF` on pitch black for dense text (causes eye fatigue). Use `--text-starlight` (`#EDF3F7`) with crisp font smoothing (`-webkit-font-smoothing: antialiased`).

---

## 4. Surfaces, Glassmorphism & Atmospheric Lighting

### The "Blue Glass" Card Formula

When building cards, modal panels, or floating windows:

```css
.glass-panel {
  background: var(--surface-glass); /* rgba(11, 29, 42, 0.76) */
  backdrop-filter: blur(16px);
  -webkit-backdrop-filter: blur(16px);
  border: 1px solid var(--surface-border); /* rgba(142, 177, 204, 0.18) */
  border-radius: 12px;
  box-shadow:
    inset 0 1px 0 0 rgba(255, 255, 255, 0.08),  /* Specular top rim light */
    0 8px 32px 0 rgba(2, 7, 17, 0.45);          /* Deep ambient drop shadow */
  transition: all 0.25s cubic-bezier(0.16, 1, 0.3, 1);
}

.glass-panel:hover {
  border-color: var(--surface-border-strong);
  box-shadow:
    inset 0 1px 0 0 rgba(255, 255, 255, 0.14),
    0 12px 40px 0 rgba(127, 158, 255, 0.12);    /* Soft lunar back-glow */
  transform: translateY(-2px);
}
```

### Atmospheric Depth Layering

Layer web pages and visual presentations using depth planes:

1. **Backdrop Plane (Z: -3):** Deep gradient canvas with midnight-navy to void (`linear-gradient(180deg, #050d1c 0%, #050b17 42%, #020711 100%)`).
2. **Nebula / Atmospheric Haze (Z: -2):** Soft radial gradients:
   - Upper right / center: Radial glow in twilight indigo (`rgba(43, 58, 134, 0.28)`).
   - Mid left / horizon: Subtle aquatic teal / misty glow (`rgba(32, 84, 93, 0.16)`).
3. **Celestial Plane (Z: -1):** Moon, parallax starlight field, and floating moon-dust particles.
4. **Foreground Silhouettes / Flora:** Night forest layers or glowing nemophila/star flower silhouettes.
5. **Interactive UI Plane (Z: 1+):** Frosted glass panels, typography, and controls.

---

## 5. UI Components & Platform Guidelines

### A. Web Landing Page & Documentation (`website/`)

- **Sundown.** Pair the stepped A and small star in `src/assets/aoko.svg` with the lowercase wordmark. Keep the mark legible at favicon size.
- **Composition.** Left-align the title and download action against a peach sky. Keep the low pixel sun, lake and pine silhouettes to the right, below the copy on phones. Draw the static landscape with `src/lib/landscape.ts` on resize.
- **Palette.** Use plum ink (#30203f) on the sky, warm white (#fff2df) on deep plum (#211931), with peach (#ffbf91) and lilac (#d0b4ff) accents. Keep the Starlight light and dark themes readable.
- **Type.** Use bold, tightly spaced lowercase sans for the wordmark and headline. Use sentence case for actions, plain sans for body copy and monospace for commands.
- **Downloads.** Link to public GitHub Releases and use the compatibility guide for platform and Minecraft version requirements.
- **Public site.** Keep the preview, module descriptions, setup, source and changelog current. Check the public release before sharing compatibility claims.

### B. Desktop GUI (Tauri `ui/`)

- **Accent Theme:** Sundown uses peach and lilac accents on plum surfaces.
- **Tauri GUI (`ui/`):** top bar with the nine tab names, no sidebar and no footer. Module tabs are a list (name and switch per row) beside a detail pane for the selected module. One sans family (Instrument Sans), sentence case, large slider readouts, segmented controls for three options or fewer. The default palette is `Sundown`. Every built-in palette goes through the same tokens, so any of them works. The connection status in the bar is also the way to pick a game window.

### C. In-Game Overlay & ImGui HUD (`McInjector/`)

- **Minimalist & Distraction-Free:** High contrast against Minecraft world textures without blocking vision.
- **Colors:** Deep translucent black-blue background (`rgba(5, 11, 23, 0.82)`), clean white text, and customizable accent highlights (Moonlit Cyan or Coral Crimson).
- **Typography:** Crisp bitmap/TrueType font rendering with subtle drop shadow for readability against snow, sky, and sun.

### D. Agent Artifacts & Presentations

- **Theme Consistency:** When writing markdown artifacts, documentation, or design specs, format tables, alerts, and mermaid diagrams to harmonize with this aesthetic.
- **Mermaid Diagrams:** Use dark mode configuration with sapphire nodes, cyan edges, and crimson highlight states:
  ```mermaid
  %%{init: {'theme': 'dark', 'themeVariables': { 'primaryColor': '#10283A', 'primaryTextColor': '#EDF3F7', 'primaryBorderColor': '#7F9EFF', 'lineColor': '#9DB0FF', 'secondaryColor': '#0B1D2A', 'tertiaryColor': '#050B17' }}}%%
  graph TD
      A[Nocturne Sky] --> B[Blue Glass Moon]
      B --> C[Luminous Interface]
  ```

---

## 6. Motion & Micro-Interactions

| Interaction | Duration | Timing Curve | Visual Behavior |
| :--- | :--- | :--- | :--- |
| **Card Hover Lift** | `200ms–250ms` | `cubic-bezier(0.16, 1, 0.3, 1)` | `translateY(-2px)`, border lightens, soft ambient glow expands |
| **Button Press** | `80ms` | `ease-out` | `scale(0.96)` for tactile tactile response |
| **Toggle Switch** | `200ms` | `ease-out` | Thumb slides horizontally with easing, track opacity sweeps |
| **Slider Grab** | `120ms` | `ease-out` | Thumb scales up to `1.4x` width, glowing halo expands |
| **Celestial Parallax**| Continuous | Smooth requestAnimationFrame | Subtle moon / starfield offset linked to scroll position |

---

## 7. Forbidden Clichés & Anti-Patterns

❌ **DO NOT:**
1. **Generic Purple-on-Dark ("AI Neon"):** Avoid generic saturated purple/magenta grids, neon synthwave pinks, or violet overload. Stay anchored in midnight navy, deep sapphire, starlight white, and subtle coral/crimson rims.
2. **Chunky, High-Contrast Borders:** Never use solid 2px+ white or bright colored borders. Always use semi-transparent 1px hairlines (`rgba(142, 177, 204, 0.18)`).
3. **Over-Cluttered Dashboard Bento Boxes:** Avoid filling every pixel with unrelated stat boxes, arbitrary badges, and decorative fluff. Embrace intentional whitespace.
4. **Flat Grey-on-Black:** Avoid sterile `#111111` or `#1E1E1E` without depth. Layer rich navy-slate tones and ambient radial lighting.
5. **Template chrome:** tracked uppercase eyebrows, pill-shaped neon status chips, subtitles that restate the title, monospace micro-labels, `A · B · C` meta strings, and a footer of internal counters.
6. **Noisy Textures & Heavy Drop Shadows:** Avoid grainy retro noise overlays or harsh solid drop shadows. Use diffused atmospheric ambient shadows.

---

## 8. Verification Checklist

When building or reviewing any visual surface in Aoko:

- [ ] **Section 0 passed:** every line justified, no subtitles or eyebrows, no chips, no developer copy, each fact shown once.
- [ ] **Palette Harmony:** Use the Sundown colors for the website and docs. Respect the active palette in the app and overlay.
- [ ] **Typography:** Website: bold sans headline and readable body text. App GUI: one sans family, sentence case.
- [ ] **Glassmorphism:** Where the design uses frosted panels, use semi-transparency, blur, 1px hairlines, and top specular highlights.
- [ ] **Contrast & Legibility:** Text is effortlessly legible on dark surfaces without harsh blinding white glare.
- [ ] **Micro-Interactions:** Hover states and transitions are smooth, tactile, and fast (<250ms).
- [ ] **Atmospheric Depth:** Backgrounds possess depth (radial light, subtle starlight, moonlight haze).
- [ ] **Platform Consistency:** Website and docs use Sundown. The app and overlays retain their own palette.
