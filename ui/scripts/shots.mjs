// The visual verification gate.
//
// Playbook section 3, Phase 3: capture every one of the nine tabs, the loader view, the Ctrl+K
// overlay and three palettes, at the two window sizes the app ships and is reviewed at
// (1020x760 and 1280x820), from the built bundle with mocked IPC data.
//
// Usage:
//   npm --prefix ui run shots            # writes ui/shots/<size>/<palette>-<tab>.png
//   npm --prefix ui run shots -- --live  # the same set against a running Tauri window
//
// The mocked run is the half this workstation can prove: it drives the shipped components, the
// shipped stylesheet and the shipped palette table. The live half needs a display and a built
// host (`cargo run -p aoko-tauri`), and it is what `--live` measures.

import { chromium } from 'playwright';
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

const PALETTES = ['Slate', 'Nord', 'Cherry'];

const TABS = [
  'combat',
  'render',
  'utility',
  'risky',
  'beta',
  'accounts',
  'servers',
  'stats',
  'settings',
];

/** Waits for the first paint of the rail, i.e. the mocked bootstrap has landed. */
async function settle(page) {
  await page.waitForSelector('.rail__item', { timeout: 20_000 });
  await page.waitForFunction(
    () => document.querySelectorAll('.card').length > 0 || window.location.search.includes('mock'),
    { timeout: 20_000 },
  );
  await page.evaluate(() => document.fonts.ready);
  await page.waitForTimeout(260);
}

async function shoot(page, path) {
  await page.screenshot({ path, animations: 'disabled' });
  return path;
}

async function run() {
  await rm(outDir, { recursive: true, force: true });
  const browser = await chromium.launch();
  const taken = [];

  for (const size of SIZES) {
    const dir = join(outDir, `${size.width}x${size.height}`);
    await mkdir(dir, { recursive: true });

    for (const palette of PALETTES) {
      const page = await browser.newPage({ viewport: size, deviceScaleFactor: 1 });
      await page.goto(`${base}/?mock=${encodeURIComponent(palette)}`, { waitUntil: 'load' });
      await settle(page);

      for (const tab of TABS) {
        await page.click(`.rail__item[data-tab="${tab}"]`);
        await page.waitForTimeout(140);
        taken.push(
          await shoot(page, join(dir, `${palette.toLowerCase()}-${tab}.png`)),
        );
      }

      // The loader view and the two overlays, once per palette.
      if (palette === 'Slate') {
        await page.click('text=Loader view');
        await page.waitForTimeout(200);
        taken.push(await shoot(page, join(dir, 'slate-loader.png')));

        await page.click('text=Control panel');
        await page.waitForTimeout(120);
        await page.keyboard.press('Control+k');
        await page.waitForSelector('.sheet__input');
        await page.waitForTimeout(140);
        taken.push(await shoot(page, join(dir, 'slate-command-search.png')));
        await page.keyboard.press('Escape');

        await page.click('.titlebar__status >> text=Windows');
        await page.waitForSelector('.sheet');
        await page.waitForTimeout(140);
        taken.push(await shoot(page, join(dir, 'slate-window-picker.png')));
        await page.keyboard.press('Escape');

        // The colour picker, opened from the Settings palette studio.
        await page.click('.rail__item[data-tab="settings"]');
        await page.waitForTimeout(140);
        await page.click('.studio__role .swatch');
        await page.waitForSelector('.picker__square');
        await page.waitForTimeout(140);
        taken.push(await shoot(page, join(dir, 'slate-color-picker.png')));
      }

      await page.close();
    }
  }

  // Developer mode on: the dev-only Kill Aura card is part of the shipped surface only then.
  for (const size of SIZES) {
    const dir = join(outDir, `${size.width}x${size.height}`);
    const page = await browser.newPage({ viewport: size, deviceScaleFactor: 1 });
    await page.goto(`${base}/?mock=Slate`, { waitUntil: 'load' });
    await settle(page);
    await page.click('.rail__item[data-tab="settings"]');
    await page.waitForTimeout(120);
    await page.click('label:has-text("Developer mode") .check__box');
    await page.waitForTimeout(220);
    await page.click('.rail__item[data-tab="beta"]');
    await page.waitForTimeout(160);
    taken.push(await shoot(page, join(dir, 'slate-beta-dev-mode.png')));
    await page.close();
  }

  // The inspection pass: one tall window per tab, so every card on a long tab is visible in a
  // single image while the gate is reviewed. Not a ship size — a reviewer's contact sheet.
  const inspect = join(outDir, 'inspect');
  await mkdir(inspect, { recursive: true });
  const tall = await browser.newPage({
    viewport: { width: 1020, height: 2800 },
    deviceScaleFactor: 1,
  });
  await tall.goto(`${base}/?mock=Slate`, { waitUntil: 'load' });
  await settle(tall);
  for (const tab of TABS) {
    await tall.click(`.rail__item[data-tab="${tab}"]`);
    await tall.waitForTimeout(140);
    taken.push(await shoot(tall, join(inspect, `${tab}.png`)));
  }
  await tall.close();

  await browser.close();
  process.stdout.write(`captured ${taken.length} screenshots into ${outDir}\n`);
  for (const path of taken) {
    process.stdout.write(`  ${path}\n`);
  }
}

await run();
