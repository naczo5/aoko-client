// @ts-check
import { defineConfig } from 'astro/config';
import starlight from '@astrojs/starlight';
import { DISCORD_URL, REPO_URL } from './src/lib/links.mjs';

// The site is published to GitHub Pages at https://naczo5.github.io/aoko-client/
// The landing page is `src/pages/index.astro`, served at the site root ("/aoko-client/").
// Starlight owns the documentation routes underneath it (e.g. /getting-started/, /modules/...).
export default defineConfig({
  site: 'https://naczo5.github.io',
  base: '/aoko-client',
  trailingSlash: 'always',
  integrations: [
    starlight({
      title: 'aoko docs',
      logo: { src: './src/assets/aoko.svg', alt: '' },
      favicon: '/favicon.ico',
      description: 'Set up Aoko for Minecraft, configure modules and customise your keybinds.',
      head: [{ tag: 'meta', attrs: { property: 'og:site_name', content: 'Aoko Docs' } }],
      // Link the docs back to the landing page (served at the site root).
      social: [
        { icon: 'discord', label: 'Discord', href: DISCORD_URL },
        {
          icon: 'github',
          label: 'GitHub',
          href: REPO_URL,
        },
      ],
      components: { Head: './src/components/DocsHead.astro' },
      customCss: ['./src/styles/docs.css'],
      sidebar: [
        {
          label: 'Basics',
          items: [
            { label: 'Getting started', slug: 'getting-started' },
            { label: 'Profiles & keybinds', slug: 'profiles-keybinds' },
            { label: 'Panic', slug: 'panic' },
          ],
        },
        {
          label: 'External GUI',
          items: [
            { label: 'Module search', slug: 'gui/module-search' },
            { label: 'Accounts', slug: 'gui/accounts' },
            { label: 'Servers', slug: 'gui/servers' },
          ],
        },
        {
          label: 'Modules',
          items: [
            {
              label: 'Combat',
              items: [
                { label: 'Autoclicker', slug: 'modules/combat/autoclicker' },
                { label: 'Aim Assist', slug: 'modules/combat/aim-assist' },
                { label: 'Triggerbot', slug: 'modules/combat/triggerbot' },
                { label: 'Auto Rod', slug: 'modules/combat/auto-rod' },
                { label: 'Backtrack', slug: 'modules/combat/backtrack' },
                { label: 'Reach', slug: 'modules/combat/reach' },
                { label: 'Velocity', slug: 'modules/combat/velocity' },
                { label: 'Jump Reset', slug: 'modules/beta/jump-reset' },
              ],
            },
            {
              label: 'Movement',
              items: [
                { label: 'SpeedBridge', slug: 'modules/movement/speedbridge' },
                { label: 'PixelParty Assist', slug: 'modules/movement/pixelparty-assist' },
              ],
            },
            {
              label: 'Visual',
              items: [
                { label: 'Nametags', slug: 'modules/visual/nametags' },
                { label: 'Closest Player', slug: 'modules/visual/closest-player' },
                { label: 'Fight Status', slug: 'modules/visual/fight-status' },
                { label: 'Chest ESP', slug: 'modules/visual/chest-esp' },
                { label: 'Block ESP', slug: 'modules/visual/block-esp' },
                { label: 'BedPlates', slug: 'modules/visual/bedplates' },
                { label: 'Fireball Warning', slug: 'modules/visual/fireball-warning' },
                { label: 'Radar', slug: 'modules/visual/radar' },
                { label: 'Player ESP', slug: 'modules/visual/player-esp' },
                { label: 'Pointers', slug: 'modules/visual/pointers' },
                { label: 'Fullbright', slug: 'modules/visual/fullbright' },
                { label: 'Freecam', slug: 'modules/visual/freecam' },
                { label: 'Base Finder', slug: 'modules/visual/base-finder' },
                { label: 'Mascots', slug: 'modules/visual/mascots' },
                { label: 'Trajectories', slug: 'modules/beta/trajectories' },
                { label: 'TNT Timer', slug: 'modules/visual/tnt-timer' },
                { label: 'Hit Particles', slug: 'modules/visual/hit-particles' },
                { label: 'Jump Circles', slug: 'modules/visual/jump-circles' },
                { label: 'Break Progress', slug: 'modules/beta/break-progress' },
                { label: 'Module List & Logo', slug: 'modules/visual/module-list' },
                { label: 'HUD Editor', slug: 'modules/visual/hud-editor' },
              ],
            },
            {
              label: 'Utility',
              items: [
                { label: 'AutoTool', slug: 'modules/utility/auto-tool' },
                { label: 'Nick Hider', slug: 'modules/utility/nick-hider' },
                { label: 'Hit Delay Fix', slug: 'modules/utility/hit-delay-fix' },
                { label: 'Chest Stealer', slug: 'modules/utility/chest-stealer' },
                { label: 'Refill', slug: 'modules/utility/refill' },
                { label: 'Throwpot', slug: 'modules/utility/throwpot' },
                { label: 'AutoHeal', slug: 'modules/utility/autoheal' },
                { label: 'GTB Helper', slug: 'modules/utility/gtb-helper' },
                { label: 'AntiDebuff', slug: 'modules/utility/antidebuff' },
                { label: 'Block In', slug: 'modules/utility/block-in' },
                { label: 'Clutch', slug: 'modules/utility/clutch' },
                { label: 'Sprint', slug: 'modules/movement/sprint' },
              ],
            },
            {
              label: 'Beta',
              items: [
                { label: 'AutoTotem', slug: 'modules/combat/autototem' },
                { label: 'AutoMace', slug: 'modules/combat/auto-mace' },
                { label: 'Hit Select', slug: 'modules/beta/hit-select' },
                { label: 'WTap', slug: 'modules/combat/wtap' },
                { label: 'Murder Mystery', slug: 'modules/beta/murder-mystery' },
                { label: 'No Hurt Cam', slug: 'modules/visual/no-hurt-cam' },
                { label: 'Fast Place', slug: 'modules/utility/fast-place' },
                { label: 'No Jump Delay', slug: 'modules/beta/no-jump-delay' },
              ],
            },
            {
              label: 'Developer mode',
              items: [
                { label: 'Kill Aura', slug: 'modules/combat/killaura' },
                { label: 'AutoCrystal', slug: 'modules/combat/autocrystal' },
                { label: 'Anchor Aura', slug: 'modules/combat/anchoraura' },
              ],
            },
          ],
        },
        {
          label: 'Integration',
          items: [
            { label: 'Discord Rich Presence', slug: 'integration/discord-rpc' },
            { label: 'GUI Customization', slug: 'integration/gui-customization' },
          ],
        },
        {
          // A page under src/pages/ rather than a docs collection entry, so it links by path.
          label: 'Project',
          items: [
            { label: 'Changelog', link: '/changelog/' },
          ],
        },
      ],
    }),
  ],
});
