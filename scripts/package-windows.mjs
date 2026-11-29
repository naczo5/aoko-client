#!/usr/bin/env node
// Stages the runnable Windows folder (and optionally its zip).
//
// The bundle is a directory, not an installer: `Aoko.exe`, the two native bridges it injects,
// the overlay face those bridges load by name, and a README that says what each file is for.
// The executable carries the whole UI — `ui/dist` is compiled into it by the
// `custom-protocol` feature — so nothing else has to sit beside it.
//
// One implementation for the Windows runner and for a Linux cross-build, because the two
// paths must produce the same folder. No dependency: the zip writer below deflates through
// `node:zlib`, so the script neither shells out to an archiver that may be missing nor ships
// an uncompressed archive more than twice the size of what it carries.
//
// Usage:
//   node scripts/package-windows.mjs [--out <dir>] [--exe <path>] [--triple <target-triple>]
//                                    [--zip <path>] [--allow-missing-bridges]
//
// Exit codes: 0 staged, 1 usage or missing input, 2 bridges missing, 3 zip failed.

import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync, copyFileSync, existsSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { crc32, deflateRawSync } from 'node:zlib';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');

/** The two bridges, both required: injection picks one from the detected Minecraft version. */
const BRIDGES = ['bridge.dll', 'bridge_261.dll'];

/** The overlay face and its licence; both bridges read the TTF by name from their own folder. */
const ASSETS = ['Manrope-Medium.ttf', 'Manrope-OFL.md'];

/**
 * The WebView2 loader. A MinGW (`*-windows-gnu`) build imports it as a DLL, while an MSVC build
 * links it in statically. Cargo drops the DLL beside the executable, so it is copied from there;
 * an executable that imports it without one beside it dies at launch with "WebView2Loader.dll
 * was not found".
 */
const WEBVIEW_LOADER = 'WebView2Loader.dll';

const README = `aoko — Rust + Tauri host

Run Aoko.exe. There is no installer and nothing to install first: the window, its fonts and
the word list are compiled into the executable.

Keep WebView2Loader.dll beside it when the bundle has one. Aoko.exe fails to start without it.

Keep bridge.dll and bridge_261.dll beside it. Which one is injected is decided by the
Minecraft version detected in the client's command line: bridge_261.dll for 26.x and 1.21.x,
bridge.dll for 1.8.9 and anything unnamed. Removing either one breaks injection for half the
supported versions.

Keep Manrope-Medium.ttf beside them too. The in-game overlay loads it by name from the
bridge's own folder; without it the HUD, nametags and module list fall back to ImGui's small
bitmap face. Manrope-OFL.md is its licence and has to travel with it.

The first launch writes its profile under %APPDATA%\\Aoko. Windows 10/11 already ship the
WebView2 runtime the window renders in; Microsoft Edge WebView2 Runtime is the install if a
stripped-down image lacks it.

Accounts, servers and custom palettes: this build reads none of them. Those rows say so in
the window rather than failing on a press.
`;

function usage(code) {
  const text = 'usage: node scripts/package-windows.mjs [--out <dir>] [--exe <path>] [--triple <triple>] [--zip <path>] [--allow-missing-bridges]';
  (code === 0 ? console.log : console.error)(text);
  process.exit(code);
}

function parseArgs(argv) {
  const options = { out: join(ROOT, 'dist', 'Aoko'), exe: null, triple: null, zip: null, allowMissingBridges: false };
  for (let index = 0; index < argv.length; index += 1) {
    const flag = argv[index];
    const value = () => {
      const next = argv[index + 1];
      if (next === undefined || next.startsWith('--')) {
        console.error(`missing value for ${flag}`);
        usage(1);
      }
      index += 1;
      return next;
    };
    switch (flag) {
      case '--out': options.out = resolve(value()); break;
      case '--exe': options.exe = resolve(value()); break;
      case '--triple': options.triple = value(); break;
      case '--zip': options.zip = resolve(value()); break;
      case '--allow-missing-bridges': options.allowMissingBridges = true; break;
      case '--help': case '-h': usage(0); break;
      default:
        console.error(`unknown argument ${flag}`);
        usage(1);
    }
  }
  return options;
}

/** The Cargo target directory, honouring `CARGO_TARGET_DIR`, the workspace default, and a
 * `.cargo/config.toml` that moves it (this repository's parent directory does). */
function targetDirectories() {
  const configured = [process.env.CARGO_TARGET_DIR, join(ROOT, 'target')].filter(Boolean);
  const directories = configured.map((entry) => resolve(entry));
  try {
    const metadata = execFileSync('cargo', ['metadata', '--no-deps', '--format-version', '1'], {
      cwd: ROOT,
      encoding: 'utf8',
      stdio: ['ignore', 'pipe', 'ignore'],
    });
    const directory = JSON.parse(metadata).target_directory;
    if (typeof directory === 'string' && !directories.includes(resolve(directory))) {
      directories.unshift(resolve(directory));
    }
  } catch {
    // No cargo on PATH: the two guesses above are all this needs on a machine that has one.
  }
  return directories;
}

/** Where `cargo build -p aoko-tauri --release [--target <triple>]` leaves the host binary. */
function findExecutable(options) {
  if (options.exe !== null) {
    if (!existsSync(options.exe)) {
      console.error(`no executable at ${options.exe}`);
      process.exit(1);
    }
    return options.exe;
  }
  const profiles = ['release', 'debug'];
  for (const directory of targetDirectories()) {
    for (const profile of profiles) {
      const bases = [join(directory, profile)];
      if (options.triple !== null) {
        bases.unshift(join(directory, options.triple, profile));
      }
      for (const base of bases) {
        for (const name of ['aoko-tauri.exe', 'aoko-tauri']) {
          const candidate = join(base, name);
          if (existsSync(candidate)) {
            return candidate;
          }
        }
      }
    }
  }
  console.error('no aoko-tauri binary; run: cargo build -p aoko-tauri --release --features custom-protocol');
  process.exit(1);
}

/** The DOS timestamp a zip entry carries. */
function dosStamp(date) {
  const time = (date.getHours() << 11) | (date.getMinutes() << 5) | Math.floor(date.getSeconds() / 2);
  const day = ((date.getFullYear() - 1980) << 9) | ((date.getMonth() + 1) << 5) | date.getDate();
  return { time, day };
}

/**
 * Writes a deflated zip: every entry carries standard DEFLATE (method 8), and only an entry
 * that deflating would not shrink — a tiny already-compact file — falls back to stored
 * (method 0), which is always the smaller of the two.
 *
 * The payload is mostly the host executable and the two bridges, so this is what keeps the
 * download well under half the folder instead of a mirror image of it. The CRC-32 and the
 * uncompressed size describe the raw bytes, the compressed size the deflated ones; that is
 * the contract `unzip -t` checks an entry against.
 */
function writeZip(entries, destination) {
  const locals = [];
  const central = [];
  let offset = 0;
  for (const entry of entries) {
    const data = readFileSync(entry.path);
    const deflated = deflateRawSync(data);
    const stored = deflated.length >= data.length;
    const method = stored ? 0 : 8;
    const payload = stored ? data : deflated;
    const name = Buffer.from(entry.name, 'utf8');
    const stamp = dosStamp(statSync(entry.path).mtime);
    const crc = crc32(data);

    const local = Buffer.alloc(30);
    local.writeUInt32LE(0x04034b50, 0);
    local.writeUInt16LE(20, 4); // version needed
    local.writeUInt16LE(0x0800, 6); // utf-8 names
    local.writeUInt16LE(method, 8);
    local.writeUInt16LE(stamp.time, 10);
    local.writeUInt16LE(stamp.day, 12);
    local.writeUInt32LE(crc, 14);
    local.writeUInt32LE(payload.length, 18); // compressed size
    local.writeUInt32LE(data.length, 22); // uncompressed size
    local.writeUInt16LE(name.length, 26);
    local.writeUInt16LE(0, 28);
    locals.push(local, name, payload);

    const header = Buffer.alloc(46);
    header.writeUInt32LE(0x02014b50, 0);
    header.writeUInt16LE(20, 4); // version made by
    header.writeUInt16LE(20, 6); // version needed
    header.writeUInt16LE(0x0800, 8);
    header.writeUInt16LE(method, 10);
    header.writeUInt16LE(stamp.time, 12);
    header.writeUInt16LE(stamp.day, 14);
    header.writeUInt32LE(crc, 16);
    header.writeUInt32LE(payload.length, 20); // compressed size
    header.writeUInt32LE(data.length, 24); // uncompressed size
    header.writeUInt16LE(name.length, 28);
    header.writeUInt32LE(offset, 42);
    central.push(header, name);

    offset += local.length + name.length + payload.length;
  }

  const centralSize = central.reduce((total, buffer) => total + buffer.length, 0);
  const end = Buffer.alloc(22);
  end.writeUInt32LE(0x06054b50, 0);
  end.writeUInt16LE(entries.length, 8);
  end.writeUInt16LE(entries.length, 10);
  end.writeUInt32LE(centralSize, 12);
  end.writeUInt32LE(offset, 16);

  const archive = Buffer.concat([...locals, ...central, end]);
  writeFileSync(destination, archive);
  return { bytes: archive.length, digest: createHash('sha256').update(archive).digest('hex').slice(0, 16) };
}

function main() {
  const options = parseArgs(process.argv.slice(2));
  const executable = findExecutable(options);

  if (!executable.endsWith('.exe')) {
    console.error(`refusing to stage ${executable}: it is not a Windows executable`);
    console.error('build the Windows target first: cargo build -p aoko-tauri --release --features custom-protocol --target x86_64-pc-windows-gnu');
    process.exit(1);
  }

  rmSync(options.out, { recursive: true, force: true });
  mkdirSync(options.out, { recursive: true });

  const staged = [];
  copyFileSync(executable, join(options.out, 'Aoko.exe'));
  staged.push({ name: 'Aoko.exe', path: join(options.out, 'Aoko.exe'), from: executable });

  if (readFileSync(executable).includes(Buffer.from(WEBVIEW_LOADER))) {
    const loader = join(dirname(executable), WEBVIEW_LOADER);
    if (!existsSync(loader)) {
      console.error(`${executable} imports ${WEBVIEW_LOADER}, but none sits beside it; rebuild the target so cargo emits it`);
      process.exit(1);
    }
    copyFileSync(loader, join(options.out, WEBVIEW_LOADER));
    staged.push({ name: WEBVIEW_LOADER, path: join(options.out, WEBVIEW_LOADER), from: loader });
  }

  const missing = [];
  for (const bridge of BRIDGES) {
    const source = join(ROOT, 'McInjector', bridge);
    if (!existsSync(source)) {
      missing.push(bridge);
      continue;
    }
    copyFileSync(source, join(options.out, bridge));
    staged.push({ name: bridge, path: join(options.out, bridge), from: source });
  }

  for (const asset of ASSETS) {
    const source = join(ROOT, 'McInjector', 'assets', asset);
    if (!existsSync(source)) {
      console.error(`missing asset ${source}`);
      process.exit(1);
    }
    copyFileSync(source, join(options.out, asset));
    staged.push({ name: asset, path: join(options.out, asset), from: source });
  }

  writeFileSync(join(options.out, 'README.txt'), README, 'utf8');
  staged.push({ name: 'README.txt', path: join(options.out, 'README.txt'), from: '(generated)' });

  if (missing.length > 0) {
    console.error(`missing native bridge(s): ${missing.join(', ')}`);
    console.error('build them on Windows with build_dll.bat (MinGW-w64 + JDK 17 headers); a bundle without them cannot inject.');
    if (!options.allowMissingBridges) {
      process.exit(2);
    }
    console.error('--allow-missing-bridges given: staging an executable-only folder, which is NOT shippable.');
  }

  console.log(`staged ${staged.length} files in ${options.out}`);
  for (const entry of staged) {
    const size = statSync(entry.path).size;
    console.log(`  ${entry.name.padEnd(22)} ${String(size).padStart(10)} bytes   <- ${entry.from === executable ? 'cargo target' : entry.from.replace(`${ROOT}/`, '')}`);
  }

  if (options.zip !== null) {
    const result = writeZip(staged, options.zip);
    console.log(`wrote ${options.zip} (${result.bytes} bytes, sha256 ${result.digest}…)`);
  }

  const names = readdirSync(options.out).sort();
  console.log(`folder listing: ${names.join(', ')}`);
}

main();
