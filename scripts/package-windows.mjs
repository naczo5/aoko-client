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
// Exit codes: 0 staged, 1 usage, unsafe --out or --zip, or missing input, 2 bridges missing, 3 zip failed.
//
// `--triple` names the build to stage, so only `target/<triple>/{release,debug}` is searched for the
// executable: a cross-build must not pick up the host's own binary from `target/<profile>` and stage
// it under the name of the Windows target.
//
// `--out` is replaced, never merged: everything is written to a sibling staging directory first and
// only renamed into place once complete, so a failed run leaves whatever was there untouched. A
// directory holding anything outside `BUNDLE_FILES`, or any destination that is a root, the
// repository, the home directory or the working directory, is refused outright — so `--out` can
// never delete an unrelated folder.

import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFileSync, cpSync, existsSync, lstatSync, mkdirSync, readdirSync, readFileSync, realpathSync, renameSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { basename, dirname, join, parse, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import { crc32, deflateRawSync } from 'node:zlib';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');

/** The two bridges, both required: injection picks one from the detected Minecraft version. */
const BRIDGES = ['bridge.dll', 'bridge_261.dll'];

/** Both bridges read the overlay font by name from their own folder. */
const ASSETS = {
  'Manrope-Medium.ttf': join(ROOT, 'McInjector', 'assets', 'Manrope-Medium.ttf'),
  'Manrope-OFL.md': join(ROOT, 'McInjector', 'assets', 'Manrope-OFL.md'),
  LICENSE: join(ROOT, 'LICENSE'),
  'THIRD_PARTY_NOTICES.md': join(ROOT, 'THIRD_PARTY_NOTICES.md'),
};

/**
 * The WebView2 loader. A MinGW (`*-windows-gnu`) build imports it as a DLL, while an MSVC build
 * links it in statically. Cargo drops the DLL beside the executable, so it is copied from there;
 * an executable that imports it without one beside it dies at launch with "WebView2Loader.dll
 * was not found".
 */
const WEBVIEW_LOADER = 'WebView2Loader.dll';

/**
 * Everything a staged folder may ever hold. An existing `--out` is only replaced when it contains
 * nothing else, so a mistyped destination (`--out ~/Documents`, `--out .`) is refused instead of
 * emptied.
 */
const BUNDLE_FILES = ['Aoko.exe', WEBVIEW_LOADER, ...BRIDGES, ...Object.keys(ASSETS), 'README.txt'];

/** Runtime log directory kept across a bundle replacement. */
const PRESERVED_DIRS = ['logs'];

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

Logs are written to the logs folder beside Aoko.exe; the current log and the previous ten
sessions are kept for each log file.

Select Connect in Aoko and choose your Minecraft window if prompted.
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

/**
 * Where `cargo build -p aoko-tauri --release [--target <triple>]` leaves the host binary.
 *
 * `--triple` names the build that is wanted, so only that target's directories are searched. The
 * untripled `target/<profile>` is the host's own build — on a Linux cross-build, a Linux
 * executable, and on a Windows machine, whatever was built last — and staging it under the name of
 * the target that was asked for is the kind of mistake that only shows up when the bundle is
 * double-clicked.
 */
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
      const base = options.triple === null
        ? join(directory, profile)
        : join(directory, options.triple, profile);
      for (const name of ['aoko-tauri.exe', 'aoko-tauri']) {
        const candidate = join(base, name);
        if (existsSync(candidate)) {
          return candidate;
        }
      }
    }
  }
  console.error(options.triple === null
    ? 'no aoko-tauri binary; run: cargo build -p aoko-tauri --release --features custom-protocol'
    : `no aoko-tauri binary for ${options.triple}; run: cargo build -p aoko-tauri --release --features custom-protocol --target ${options.triple}`);
  process.exit(1);
}

/**
 * Every source the bundle copies from, resolved and checked before a single directory is created:
 * a build that is missing an input must exit with the destination folder exactly as it found it.
 * Returns the inputs plus the bridges that are absent, which `--allow-missing-bridges` tolerates.
 */
function resolveInputs(options) {
  const executable = findExecutable(options);

  if (!executable.endsWith('.exe')) {
    console.error(`refusing to stage ${executable}: it is not a Windows executable`);
    console.error('build the Windows target first: cargo build -p aoko-tauri --release --features custom-protocol --target x86_64-pc-windows-gnu');
    process.exit(1);
  }

  const inputs = [{ name: 'Aoko.exe', from: executable }];

  if (readFileSync(executable).includes(Buffer.from(WEBVIEW_LOADER))) {
    const loader = join(dirname(executable), WEBVIEW_LOADER);
    if (!existsSync(loader)) {
      console.error(`${executable} imports ${WEBVIEW_LOADER}, but none sits beside it; rebuild the target so cargo emits it`);
      process.exit(1);
    }
    inputs.push({ name: WEBVIEW_LOADER, from: loader });
  }

  const missing = [];
  for (const bridge of BRIDGES) {
    const source = join(ROOT, 'McInjector', bridge);
    if (existsSync(source)) {
      inputs.push({ name: bridge, from: source });
    } else {
      missing.push(bridge);
    }
  }

  for (const [name, source] of Object.entries(ASSETS)) {
    if (!existsSync(source)) {
      console.error(`missing asset ${source}`);
      process.exit(1);
    }
    inputs.push({ name, from: source });
  }

  return { executable, inputs, missing };
}

/**
 * Refuses a `--zip` that lands on or inside `--out`.
 *
 * The bundle folder is *replaced* on every run: the previous copy is renamed aside and deleted
 * once the new one is in place. An archive written under it would therefore be carried into the
 * replacement — `<out>/aoko.zip` is not in `BUNDLE_FILES`, so the next run refuses the folder it
 * wrote — while `<out>/Aoko.exe` overwrites the staged executable the archive had just read. Both
 * failures are silent and both leave the folder in a state the script will not accept again, so
 * the pair is refused before a single directory is created. Case is folded on Windows, where the
 * two paths are the same file.
 */
function assertZipOutsideOutput(options) {
  if (options.zip === null) {
    return;
  }
  const fold = (path) => (process.platform === 'win32' ? path.toLowerCase() : path);
  const out = fold(options.out);
  const zip = fold(options.zip);
  const outPrefix = out.endsWith(sep) ? out : `${out}${sep}`;
  if (zip === out || zip.startsWith(outPrefix)) {
    console.error(`refusing --zip ${options.zip}: it is inside --out ${options.out}, which is replaced on every run`);
    process.exit(1);
  }
}

/**
 * `path` with every symbolic link in it resolved, as far as the filesystem can.
 *
 * A destination that does not exist yet is resolved through its parent, which is the half that
 * matters for an `--out` spelled through a link. A parent that does not exist either is returned as
 * it is: `mkdirSync` will create real directories under it.
 */
function resolveThroughLinks(path) {
  try {
    return realpathSync(path);
  } catch {
    // Not there yet, or a dangling link: put the leaf back on its resolved parent.
  }
  try {
    return join(realpathSync(dirname(path)), basename(path));
  } catch {
    return path;
  }
}

/**
 * Refuses an `--out` whose replacement could destroy something that is not a bundle: a filesystem
 * root, the repository, a directory containing it, the home or working directory, a symbolic link,
 * and any directory holding a file this script does not stage. Nothing here writes or removes.
 *
 * Every destination is judged twice when the two spellings differ: once as written, and once
 * resolved through `resolveThroughLinks`. A symlinked parent (`--out /tmp/link/bundle` with
 * `link -> /`) makes the destination `/bundle` to the OS while the text of the path says nothing of
 * the sort, and the renames and the `rmSync` in `promote` act on the directory, not on the spelling.
 */
function assertReplaceableOutput(options) {
  const out = options.out;
  const refuse = (reason) => {
    console.error(`refusing --out ${out}: ${reason}`);
    process.exit(1);
  };

  const resolvedOut = resolveThroughLinks(out);
  const destinations = resolvedOut === out ? [out] : [out, resolvedOut];
  const repository = resolveThroughLinks(ROOT);
  const working = resolve('.');

  for (const destination of destinations) {
    if (destination === parse(destination).root) {
      refuse('it is the filesystem root');
    }
    for (const variable of ['HOME', 'USERPROFILE']) {
      const home = process.env[variable];
      if (home !== undefined && resolve(home) === destination) {
        refuse(`it is ${variable}`);
      }
    }
    if (destination === ROOT || destination === repository) {
      refuse('it is the repository root');
    }
    const prefix = destination.endsWith(sep) ? destination : `${destination}${sep}`;
    if (ROOT.startsWith(prefix) || repository.startsWith(prefix)) {
      refuse('it contains the repository');
    }
    if (destination === working || destination === resolve('..')) {
      refuse('it is the working directory or its parent');
    }
  }

  // `lstatSync` rather than `existsSync`: `existsSync` answers `false` for a *dangling* symlink, so
  // the link would skip every check below and fail the rename in `promote` instead — after the
  // staging directory was created. `lstat` sees the link itself, which is the case this refuses.
  let leaf;
  try {
    leaf = lstatSync(out);
  } catch {
    return;
  }
  if (leaf.isSymbolicLink()) {
    refuse('it is a symbolic link, not a directory');
  }
  if (!leaf.isDirectory()) {
    refuse('it is a file, not a directory');
  }

  const unknown = [];
  const notFiles = [];
  for (const name of readdirSync(resolvedOut)) {
    if (PRESERVED_DIRS.includes(name) && statSync(join(resolvedOut, name)).isDirectory()) {
      continue;
    }
    if (!BUNDLE_FILES.includes(name)) {
      unknown.push(name);
    } else if (!statSync(join(resolvedOut, name)).isFile()) {
      notFiles.push(name);
    }
  }
  if (unknown.length > 0) {
    unknown.sort();
    const listed = unknown.slice(0, 5).join(', ');
    const more = unknown.length > 5 ? ` and ${unknown.length - 5} more` : '';
    refuse(`it holds ${listed}${more}, which this script does not stage; it is not a previous Aoko bundle`);
  }
  if (notFiles.length > 0) {
    refuse(`its ${notFiles.sort().join(', ')} ${notFiles.length === 1 ? 'is' : 'are'} not a file`);
  }
}

/**
 * Puts the finished staging directory in place of `out`: the previous folder moves aside, the new
 * one is renamed in, and only then is the old copy removed. A rename that fails puts the previous
 * folder back, so a destination never ends up half-written or empty.
 */
function promote(staging, out, aside) {
  const previous = existsSync(out);
  if (previous) {
    renameSync(out, aside);
  }
  try {
    renameSync(staging, out);
  } catch (error) {
    if (previous) {
      try {
        renameSync(aside, out);
      } catch (restoreError) {
        console.error(`could not restore ${out} from ${aside}: ${restoreError.message}`);
      }
    }
    throw error;
  }
  if (previous) {
    try {
      rmSync(aside, { recursive: true, force: true });
    } catch (error) {
      console.error(`staged ${out}, but could not remove ${aside}: ${error.message}`);
    }
  }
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
  // Every refusal comes before any write. These three only read — `resolveInputs` resolves and
  // checks each source without creating a directory — and the first thing that creates or removes
  // anything is the staging directory below, so a bad `--out`, a bad `--zip` or a missing input
  // exits with the destination exactly as it was found.
  assertZipOutsideOutput(options);
  assertReplaceableOutput(options);
  const { executable, inputs, missing } = resolveInputs(options);

  if (missing.length > 0) {
    console.error(`missing native bridge(s): ${missing.join(', ')}`);
    console.error('build them on Windows with build_dll.bat (MinGW-w64 + JDK 17 headers); a bundle without them cannot inject.');
    if (!options.allowMissingBridges) {
      process.exit(2);
    }
    console.error('--allow-missing-bridges given: staging an executable-only folder, which is NOT shippable.');
  }

  const staging = `${options.out}.staging-${process.pid}`;
  const aside = `${options.out}.old-${process.pid}`;
  for (const path of [staging, aside]) {
    if (existsSync(path)) {
      console.error(`${path} is left over from an earlier run; remove it and run again`);
      process.exit(1);
    }
  }

  const staged = [];
  try {
    mkdirSync(staging, { recursive: true });
    for (const input of inputs) {
      copyFileSync(input.from, join(staging, input.name));
      staged.push({ name: input.name, from: input.from });
    }
    writeFileSync(join(staging, 'README.txt'), README, 'utf8');
    staged.push({ name: 'README.txt', from: '(generated)' });
    for (const name of PRESERVED_DIRS) {
      const preserved = join(options.out, name);
      if (existsSync(preserved) && statSync(preserved).isDirectory()) {
        cpSync(preserved, join(staging, name), { recursive: true });
      }
    }
    promote(staging, options.out, aside);
  } catch (error) {
    rmSync(staging, { recursive: true, force: true });
    console.error(`staging into ${options.out} failed, leaving it as it was: ${error.message}`);
    process.exit(1);
  }

  const files = staged.map((entry) => ({ ...entry, path: join(options.out, entry.name) }));

  console.log(`staged ${files.length} files in ${options.out}`);
  for (const entry of files) {
    const size = statSync(entry.path).size;
    console.log(`  ${entry.name.padEnd(22)} ${String(size).padStart(10)} bytes   <- ${entry.from === executable ? 'cargo target' : entry.from.replace(`${ROOT}/`, '')}`);
  }

  if (options.zip !== null) {
    // The folder is staged and in place by now, so a failed archive is exit 3 and leaves it alone:
    // the zip is the transport, not the bundle. An unwritable destination — a missing parent
    // directory, a path that is a directory — used to surface as an uncaught exception after the
    // folder had already been replaced.
    let result;
    try {
      result = writeZip(files, options.zip);
    } catch (error) {
      console.error(`staged ${options.out}, but could not write ${options.zip}: ${error.message}`);
      process.exit(3);
    }
    console.log(`wrote ${options.zip} (${result.bytes} bytes, sha256 ${result.digest}…)`);
  }

  const names = readdirSync(options.out).sort();
  console.log(`folder listing: ${names.join(', ')}`);
}

main();
