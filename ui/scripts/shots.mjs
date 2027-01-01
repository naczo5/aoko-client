// The visual verification pass.
//
// Captures every tab, the Ctrl+K search and the game window picker, in two themes (the dark and
// the light default) and at the window sizes the app is reviewed at, from the built bundle
// with mocked IPC data.
//
// Usage:
//   npm --prefix ui run build && npm --prefix ui run preview &
//   npm --prefix ui run shots            # writes ui/shots/<size>/<palette>-<name>.png

import { chromium } from '@playwright/test';
import assert from 'node:assert/strict';
import { mkdir, rm } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const uiDir = join(dirname(fileURLToPath(import.meta.url)), '..');
const outDir = join(uiDir, 'shots');
const base = process.env.AOKO_SHOTS_URL ?? 'http://127.0.0.1:4173';

const SIZES = [
  { width: 892, height: 760 },
  { width: 1020, height: 760 },
  { width: 1280, height: 820 },
];
const PALETTES = ['Frost Night', 'Frost', 'Steel', 'Sundown'];
const TABS = ['Combat', 'Render', 'Utility', 'Risky', 'Beta', 'Accounts', 'Servers', 'Stats', 'Settings'];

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

      const buttons = await page.locator('.winbtns button').evaluateAll((controls) =>
        controls.map((control) => {
          const { left, right, width } = control.getBoundingClientRect();
          return {
            label: control.getAttribute('aria-label'),
            fits: width > 0 && left >= 0 && right <= window.innerWidth,
          };
        }),
      );
      assert.equal(buttons.length, 3);
      for (const { label, fits } of buttons) {
        assert.ok(fits, `${label} is clipped at ${size.width}px in ${palette}`);
      }

      const shoot = async (name) => {
        await page.waitForTimeout(200);
        await page.screenshot({ path: join(dir, `${slug(palette)}-${name}.png`), animations: 'disabled' });
        count += 1;
      };

      for (const tab of TABS) {
        await page.click(`.tab:text-is("${tab}")`);
        await shoot(slug(tab));
        if (tab === 'Stats') {
          const reset = page.getByRole('button', { name: 'Reset', exact: true });
          const before = await reset.boundingBox();
          const scrollable = await page.locator('.chart-viewport').evaluate((viewport) => {
            const start = viewport.scrollLeft;
            viewport.scrollLeft = start > 0 ? 0 : viewport.scrollWidth;
            return viewport.scrollLeft !== start;
          });
          assert.ok(scrollable, `CPS histogram cannot scroll at ${size.width}px`);
          assert.deepEqual(await reset.boundingBox(), before, 'chart scroll moved the Reset button');
        }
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
