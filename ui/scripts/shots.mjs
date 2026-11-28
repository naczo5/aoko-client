// The visual verification pass.
//
// Captures every tab, the Ctrl+K search and the game window picker, in two themes (the dark and
// the light default) and at the two window sizes the app is reviewed at, from the built bundle
// with mocked IPC data.
//
// Usage:
//   npm --prefix ui run build && npm --prefix ui run preview &
//   npm --prefix ui run shots            # writes ui/shots/<size>/<palette>-<name>.png

import { chromium } from '@playwright/test';
import { mkdir, rm } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const uiDir = join(dirname(fileURLToPath(import.meta.url)), '..');
const outDir = join(uiDir, 'shots');
const base = process.env.AOKO_SHOTS_URL ?? 'http://127.0.0.1:4173';

const SIZES = [
  { width: 1020, height: 760 },
  { width: 1280, height: 820 },
];
const PALETTES = ['Frost Night', 'Frost', 'Steel'];
const TABS = ['Combat', 'Render', 'Utility', 'Risky', 'Beta', 'Servers', 'Stats', 'Settings'];

const slug = (text) => text.toLowerCase().replaceAll(' ', '-');

async function run() {
  await rm(outDir, { recursive: true, force: true });
  const browser = await chromium.launch();
  let count = 0;

  for (const size of SIZES) {
    const dir = join(outDir, `${size.width}x${size.height}`);
    await mkdir(dir, { recursive: true });
    for (const palette of PALETTES) {
      const page = await browser.newPage({ viewport: size });
      page.on('pageerror', (error) => {
        throw error;
      });
      await page.goto(`${base}/?mock=${encodeURIComponent(palette)}`);
      await page.waitForSelector('.tab');
      await page.evaluate(() => document.fonts.ready);

      const shoot = async (name) => {
        await page.waitForTimeout(200);
        await page.screenshot({ path: join(dir, `${slug(palette)}-${name}.png`), animations: 'disabled' });
        count += 1;
      };

      for (const tab of TABS) {
        await page.click(`.tab:text-is("${tab}")`);
        await shoot(slug(tab));
      }

      await page.click('.tab:text-is("Combat")');
      await page.keyboard.press('Control+k');
      await page.keyboard.type('chest');
      await shoot('search');
      await page.keyboard.press('Escape');

      await page.click('.status');
      await shoot('picker');
      await page.close();
    }
  }

  await browser.close();
  console.log(`wrote ${count} captures under ${outDir}`);
}

await run();
