#!/usr/bin/env node
// Builds the complete Windows release on one machine: both native bridges, the UI and the
// Tauri host — concurrently — then stages and zips through `scripts/package-windows.mjs`.
//
//   Windows host:  the build_dll.bat flow (AOKO_GXX, else C:\mingw64\mingw64\bin\g++.exe,
//                  else g++ on PATH; JDK headers from JAVA_HOME, the .bat default or a scan
//                  of the usual install roots) plus a native
//                  `cargo build -p aoko-tauri --release --features custom-protocol`.
//   Linux host:    the same sources cross-compiled with x86_64-w64-mingw32-g++. A Linux JDK
//                  ships no win32 `jni_md.h`, so the script writes Oracle's win32 header
//                  (dllexport/dllimport/__stdcall, jint=long, jlong=long long,
//                  jbyte=signed char) into the object cache and searches it before the JDK
//                  headers — the win32 x64 ABI is exact even when only Linux headers exist.
//                  cargo runs with `--target x86_64-pc-windows-gnu` and with LD_LIBRARY_PATH
//                  unset (a stale injected library path stops proc-macro dylibs loading).
//
// Single source of truth: every source list, -I, -D, -l and -Wl flag is parsed from
// `McInjector/build.bat` / `build_261.bat` instead of restated here, so the release build
// cannot drift from the .bat files, and an argument the parser does not know fails the run.
// The script only adds what a release needs and the .bat files omit: `-O2`, plus forced
// `-shared -static-libgcc -static-libstdc++` so no MinGW runtime DLL (libgcc_s_seh-1.dll,
// libstdc++-6.dll, libwinpthread-1.dll) is imported — checked below through objdump.
//
// Parallel: bridge translation units are compiled on a worker pool into
// `target/bridge-obj/{189,261}`, the UI build runs next to them in `high` mode (with cargo
// starting once UI finishes because `custom-protocol` embeds `ui/dist` at compile time),
// and sequentially (`ui -> bridges -> rust`) in `low` mode to keep peak RAM down on
// 4-core / 8 GB machines.
//
// Modes (`--mode auto|low|high`, default `auto`):
//   low:   4-core / 8 GB laptop preset — sequential stages, <=3 bridge workers, sequential
//          links, CARGO_BUILD_JOBS<=2, opt-level=2, lto=false, codegen-units=16, incremental.
//   high:  desktop preset (auto-picked on >4 threads and >=12 GB RAM) — overlapped stages,
//          all-core bridge pool, parallel links, lto=false, codegen-units=16, incremental.
//   --lto: keep Cargo.toml's full release profile (opt-level=3, lto=thin, codegen-units=1)
//          for final shipping builds.
//
// Incremental (ON by default; `--no-incremental` to force a full recompile, `--clean` to
// wipe the object cache): skips an object when `target/bridge-obj/<key>/.args` holds the
// matching compile recipe hash and its source plus every header recorded in `<obj>.d`
// (emitted via `-MMD -MF`) are older than the `.o`. Each object and dep file is written
// to `.tmp` and renamed into place on success so an interrupted compile cannot poison the
// next run.
//
// Usage:
//   node scripts/build-release.mjs [--out <dir>] [--zip <path>] [--mode <auto|low|high>]
//                                  [--jobs <n>] [--triple <triple>] [--clean]
//                                  [--incremental|--no-incremental] [--lto]
//                                  [--skip-bridges] [--skip-ui] [--skip-rust]
//                                  [--bridges-only] [--dry-run] [--help]
//
// Exit codes: 0 built and verified, 1 usage or build failure, 2 post-build check failure
// or an unexpected error.

import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { dirname, delimiter, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { cpus, totalmem } from 'node:os';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const MC = join(ROOT, 'McInjector');
const PACKAGE_SCRIPT = join(ROOT, 'scripts', 'package-windows.mjs');

/** Object cache for the parallel translation units; `target/` is gitignored. */
const OBJ_ROOT = join(ROOT, 'target', 'bridge-obj');

/** Name of the sidecar holding the compile recipe hash of one bridge cache directory. */
const RECIPE_FILE = '.args';

const BRIDGES = [
  { key: '189', label: 'bridge 1.8.9', bat: 'build.bat' },
  { key: '261', label: 'bridge 26.1', bat: 'build_261.bat' },
];

/**
 * Oracle's win32 `jni_md.h`, byte-for-byte in content. Windows x64 has a single calling
 * convention, so `__stdcall` is exact there; `long long` for `jlong` and `long` for `jint`
 * match what the game JVM expects of a 64-bit JNI library.
 */
const JNI_MD_WIN32 = `#ifndef _JAVASOFT_JNI_MD_H_
#define _JAVASOFT_JNI_MD_H_

#define JNIEXPORT __declspec(dllexport)
#define JNIIMPORT __declspec(dllimport)
#define JNICALL __stdcall

typedef long jint;
typedef long long jlong;
typedef signed char jbyte;

#endif /* !_JAVASOFT_JNI_MD_H_ */
`;

/** The only DLL imports a self-contained bridge may never carry. */
const MINGW_RUNTIME_DLLS = [/^libgcc_s.*\.dll$/i, /^libstdc\+\+.*\.dll$/i, /^libwinpthread.*\.dll$/i];

/** Performance presets; `auto` picks `low` on <=4 threads or <12 GB RAM, else `high`. */
const LOW_MODE_RAM_BYTES = 12 * 1024 * 1024 * 1024;
const MODES = {
  low: {
    name: 'low',
    label: 'low (4-core / 8 GB preset)',
    bridgeJobs: (cpuCount) => Math.max(1, Math.min(3, cpuCount - 1)),
    parallelLink: false,
    overlap: false,
    cargoJobs: (cpuCount) => Math.max(1, Math.min(2, cpuCount - 1)),
    cargoProfile: {
      CARGO_PROFILE_RELEASE_OPT_LEVEL: '2',
      CARGO_PROFILE_RELEASE_LTO: 'false',
      CARGO_PROFILE_RELEASE_CODEGEN_UNITS: '16',
      CARGO_PROFILE_RELEASE_INCREMENTAL: 'true',
    },
  },
  high: {
    name: 'high',
    label: 'high (desktop preset)',
    bridgeJobs: (cpuCount) => Math.max(2, cpuCount),
    parallelLink: true,
    overlap: true,
    cargoJobs: () => null,
    cargoProfile: {
      CARGO_PROFILE_RELEASE_OPT_LEVEL: '3',
      CARGO_PROFILE_RELEASE_LTO: 'false',
      CARGO_PROFILE_RELEASE_CODEGEN_UNITS: '16',
      CARGO_PROFILE_RELEASE_INCREMENTAL: 'true',
    },
  },
};

function resolveMode(requested) {
  const cpuCount = Math.max(1, cpus().length);
  const ramBytes = totalmem();
  const ramGb = (ramBytes / (1024 * 1024 * 1024)).toFixed(1);
  if (requested === 'low' || requested === 'high') {
    return { ...MODES[requested], cpuCount, ramGb, reason: 'requested' };
  }
  const picked = cpuCount <= 4 || ramBytes < LOW_MODE_RAM_BYTES ? 'low' : 'high';
  return { ...MODES[picked], cpuCount, ramGb, reason: `auto: ${cpuCount} threads, ${ramGb} GB RAM` };
}

function usage(code) {
  const text = [
    'usage: node scripts/build-release.mjs [--out <dir>] [--zip <path>] [--mode <auto|low|high>]',
    '                                      [--jobs <n>] [--triple <triple>] [--clean]',
    '                                      [--incremental|--no-incremental] [--lto]',
    '                                      [--skip-bridges] [--skip-ui] [--skip-rust]',
    '                                      [--bridges-only] [--dry-run] [--help]',
  ].join('\n');
  (code === 0 ? console.log : console.error)(text);
  process.exit(code);
}

function parseArgs(argv) {
  const options = {
    out: join(ROOT, 'dist', 'Aoko'),
    zip: join(ROOT, 'dist', 'Aoko.zip'),
    mode: 'auto',
    jobs: null,
    triple: null,
    clean: false,
    incremental: true,
    lto: false,
    skipBridges: false,
    skipUi: false,
    skipRust: false,
    bridgesOnly: false,
    dryRun: false,
  };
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
      case '--zip': options.zip = resolve(value()); break;
      case '--mode': {
        const mode = value().toLowerCase();
        if (mode !== 'auto' && mode !== 'low' && mode !== 'high') {
          console.error('--mode needs auto, low, or high');
          usage(1);
        }
        options.mode = mode;
        break;
      }
      case '--jobs': {
        const jobs = Number(value());
        if (!Number.isInteger(jobs) || jobs < 1) {
          console.error('--jobs needs a positive integer');
          usage(1);
        }
        options.jobs = jobs;
        break;
      }
      case '--triple': options.triple = value(); break;
      case '--clean': options.clean = true; break;
      case '--incremental': options.incremental = true; break;
      case '--no-incremental': options.incremental = false; break;
      case '--lto': options.lto = true; break;
      case '--skip-bridges': options.skipBridges = true; break;
      case '--skip-ui': options.skipUi = true; break;
      case '--bridges-only':
        options.bridgesOnly = options.skipUi = options.skipRust = true;
        break;
      case '--skip-rust': options.skipRust = true; break;
      case '--dry-run': options.dryRun = true; break;
      case '--help': case '-h': usage(0); break;
      default:
        console.error(`unknown argument ${flag}`);
        usage(1);
    }
  }
  if (options.bridgesOnly && options.skipBridges) usage(1);
  return options;
}

/** The host this build runs on: 'windows' builds natively, anything else cross-compiles. */
function hostKind() {
  return process.platform === 'win32' ? 'windows' : 'linux';
}

function whichSync(name) {
  const directories = (process.env.PATH ?? '').split(delimiter).filter(Boolean);
  const extensions = hostKind() === 'windows' ? ['', '.exe', '.cmd', '.bat'] : [''];
  for (const directory of directories) {
    for (const extension of extensions) {
      const candidate = join(directory, name + extension);
      try {
        if (statSync(candidate).isFile()) return candidate;
      } catch {
        // not here; keep scanning
      }
    }
  }
  return null;
}

/** Tokenizes a cmd line the way cmd would: double quotes group whitespace, the quote
 * characters themselves are dropped, so `-I"%JAVA_INC%"` arrives as `-I%JAVA_INC%`. */
function tokenizeBatLine(line) {
  const tokens = [];
  let current = '';
  let quoted = false;
  for (const char of line) {
    if (char === '"') {
      quoted = !quoted;
      continue;
    }
    if (!quoted && /\s/.test(char)) {
      if (current !== '') tokens.push(current);
      current = '';
      continue;
    }
    current += char;
  }
  if (current !== '') tokens.push(current);
  return tokens;
}

function expandBatVars(text, vars) {
  return text.replace(/%([A-Za-z_][A-Za-z0-9_]*)%/g, (whole, name) => (name in vars ? vars[name] : whole));
}

/**
 * Parses one build.bat into its compiler arguments. Unknown arguments throw: the parser is
 * the parity contract between the .bat files and this script, and a silently dropped flag
 * would build a different DLL than the documented Windows flow.
 */
function parseBuildBat(batPath) {
  const text = readFileSync(batPath, 'utf8');
  const gxxDefault = (text.match(/^set "GXX=(.+)"\s*$/m) ?? [])[1] ?? null;
  const javaDefault = (text.match(/^set "JAVA_INC=(.+)"\s*$/m) ?? [])[1] ?? null;
  const line = text.split(/\r?\n/).find((entry) => entry.includes('"%GXX%"'));
  if (!line) {
    throw new Error(`${batPath}: no "%GXX%" invocation line found — the .bat changed shape; update the parser`);
  }

  const tokens = tokenizeBatLine(line);
  const parsed = { output: null, sources: [], includes: [], defines: [], libs: [], flags: [] };
  for (let index = 1; index < tokens.length; index += 1) {
    const token = tokens[index];
    if (token === '-o') {
      parsed.output = tokens[(index += 1)];
      continue;
    }
    if (token.startsWith('-I') && token.length > 2) { parsed.includes.push(token.slice(2)); continue; }
    if (token.startsWith('-l') && token.length > 2) { parsed.libs.push(token.slice(2)); continue; }
    if (token.startsWith('-D') && token.length > 2) { parsed.defines.push(token.slice(2)); continue; }
    if (token.startsWith('-Wl,')) { parsed.flags.push(token); continue; }
    if (/\.(cpp|c)$/i.test(token)) { parsed.sources.push(token); continue; }
    if (token === '-m64' || token === '-shared' || token === '-static-libgcc' || token === '-static-libstdc++' || token.startsWith('-std=')) {
      parsed.flags.push(token);
      continue;
    }
    throw new Error(`${batPath}: unrecognized compiler argument ${token} — mirror it in the parser or the build drifts`);
  }
  if (!parsed.output || !parsed.output.toLowerCase().endsWith('.dll')) {
    throw new Error(`${batPath}: could not find a -o <name>.dll output`);
  }
  if (parsed.sources.length === 0) {
    throw new Error(`${batPath}: no source files parsed`);
  }
  return { gxxDefault, javaDefault, ...parsed };
}

/** Pushes `flag` onto `flags` unless it is already there; release-only flags the .bat
 * files may grow later must not end up duplicated. */
function withFlagOnce(flags, flag) {
  if (!flags.includes(flag)) flags.push(flag);
  return flags;
}

/** JAVA_HOME wins (as in the .bat), then the .bat's own default, then the usual install
 * roots, preferring JDK 17 to match the documented toolchain. */
function resolveJavaInclude(host, batDefault) {
  if (process.env.JAVA_HOME) {
    const include = `${process.env.JAVA_HOME.replace(/\\/g, '/')}/include`;
    if (existsSync(`${include}/jni.h`)) return include;
  }
  const candidates = [];
  if (host === 'windows') {
    if (batDefault) candidates.push(batDefault);
    for (const base of ['C:/Program Files/Java', 'C:/Program Files/Eclipse Adoptium', 'C:/Program Files/Microsoft', 'C:/Program Files/Zulu']) {
      if (!existsSync(base)) continue;
      for (const entry of readdirSync(base)) candidates.push(`${base}/${entry}/include`);
    }
  } else {
    const jvmBase = '/usr/lib/jvm';
    if (existsSync(jvmBase)) {
      for (const entry of readdirSync(jvmBase)) candidates.push(`${jvmBase}/${entry}/include`);
    }
  }
  const usable = candidates.filter((include) => existsSync(`${include}/jni.h`));
  if (usable.length === 0) {
    throw new Error(
      host === 'windows'
        ? 'no JDK headers found — set JAVA_HOME to a JDK 17 (or newer) installation'
        : 'no JDK headers found under /usr/lib/jvm — install a JDK (e.g. openjdk-17-jdk) or set JAVA_HOME',
    );
  }
  return usable.find((include) => /17/.test(include)) ?? usable[0];
}

function resolveCompiler(host, batDefault) {
  if (process.env.AOKO_GXX) {
    if (!existsSync(process.env.AOKO_GXX)) {
      throw new Error(`AOKO_GXX=${process.env.AOKO_GXX} does not exist`);
    }
    return process.env.AOKO_GXX;
  }
  if (host === 'windows') {
    if (batDefault && existsSync(batDefault)) return batDefault;
    if (whichSync('g++')) return 'g++';
    throw new Error('no g++ found — install MinGW-w64 at C:\\mingw64\\mingw64\\bin\\g++.exe or set AOKO_GXX');
  }
  const cross = whichSync('x86_64-w64-mingw32-g++');
  if (!cross) {
    throw new Error('x86_64-w64-mingw32-g++ not found — install gcc-mingw-w64-x86-64 to cross-compile the bridges from Linux');
  }
  return cross;
}

function resolveCargo() {
  const onPath = whichSync('cargo');
  if (onPath) return onPath;
  const home = hostKind() === 'windows' ? process.env.USERPROFILE : process.env.HOME;
  if (home) {
    const candidate = join(home, '.cargo', 'bin', hostKind() === 'windows' ? 'cargo.exe' : 'cargo');
    if (existsSync(candidate)) return candidate;
  }
  return null;
}

function resolveObjdump(host, compiler) {
  if (host === 'windows') {
    const beside = join(dirname(compiler), 'objdump.exe');
    if (existsSync(beside)) return beside;
    return whichSync('objdump');
  }
  return whichSync('x86_64-w64-mingw32-objdump') ?? whichSync('objdump');
}

/** Newest mtime across every header-like file under `dir`; the conservative stamp
 * `--incremental` compares objects against, so a touched header rebuilds everything. */
function newestTreeStamp(dir) {
  let newest = 0;
  const walk = (current) => {
    for (const entry of readdirSync(current, { withFileTypes: true })) {
      const path = join(current, entry.name);
      if (entry.isDirectory()) {
        walk(path);
      } else if (/\.(h|hpp|hh|inc)$/i.test(entry.name)) {
        newest = Math.max(newest, statSync(path).mtimeMs);
      }
    }
  };
  walk(dir);
  return newest;
}

/**
 * Everything that decides what a bridge object contains: the compiler, its flags, the
 * include path, the defines and the target triple. `--incremental` compares this hash
 * against the sidecar written by the run that produced the objects, which is the only
 * thing that can see a flag, an include or a JDK change — mtime cannot.
 */
function recipeHash(bridge, tools) {
  const bareCompiler = existsSync(tools.compiler) ? tools.compiler : whichSync(tools.compiler) ?? tools.compiler;
  const material = {
    compiler: tools.compiler,
    compilerPath: bareCompiler,
    triple: tools.triple ?? 'native',
    flags: [...bridge.compileFlags, '-O2'],
    defines: bridge.defines,
    includes: bridge.includes,
  };
  return createHash('sha256').update(JSON.stringify(material)).digest('hex');
}

/**
 * Resolves everything the build needs without running anything: the parsed .bat arguments,
 * the toolchain, the per-translation-unit compile commands and the link commands. `--dry-run`
 * prints exactly this and exits.
 */
function buildPlan(options) {
  const host = hostKind();
  const triple = options.triple ?? (host === 'linux' ? 'x86_64-pc-windows-gnu' : null);
  const shimDir = join(OBJ_ROOT, 'jni-shim');

  const bats = new Map();
  let batGxxDefault = null;
  if (!options.skipBridges) {
    for (const spec of BRIDGES) {
      const batPath = join(MC, spec.bat);
      if (!existsSync(batPath)) {
        throw new Error(`missing ${batPath} — the single source of truth for the bridge build is gone`);
      }
      const parsed = parseBuildBat(batPath);
      bats.set(spec.key, parsed);
      batGxxDefault ??= parsed.gxxDefault;
    }
  }

  const compiler = resolveCompiler(host, batGxxDefault);
  const javaInclude = resolveJavaInclude(host, bats.get('189')?.javaDefault ?? null);
  const cargo = resolveCargo();
  const objdump = resolveObjdump(host, compiler);

  const vars = { JAVA_INC: javaInclude, JAVA_HOME: process.env.JAVA_HOME ?? '', GXX: compiler };
  const expand = (text) => expandBatVars(text, vars);

  const bridges = [];
  for (const spec of BRIDGES) {
    if (!options.skipBridges) {
      const parsed = bats.get(spec.key);
      const compileFlags = parsed.flags.filter((flag) => flag === '-m64' || flag.startsWith('-std='));
      const wlFlags = parsed.flags.filter((flag) => flag.startsWith('-Wl,'));

      // The JDK include and its win32 sibling are replaced wholesale: on Linux the win32
      // directory does not exist and the generated shim stands in for it; on Windows the
      // real pair is kept in the .bat's order.
      const otherIncludes = [];
      let sawJdkRoot = false;
      let sawJdkWin32 = false;
      for (const raw of parsed.includes) {
        if (raw === '%JAVA_INC%') { sawJdkRoot = true; continue; }
        if (raw === '%JAVA_INC%/win32') { sawJdkWin32 = true; continue; }
        otherIncludes.push(expand(raw));
      }
      const includes = host === 'linux' ? [shimDir, javaInclude] : [];
      if (!sawJdkRoot || host === 'windows') includes.push(javaInclude);
      if (host === 'windows' && sawJdkWin32) includes.push(`${javaInclude}/win32`);
      includes.push(...otherIncludes);

      const tasks = [];
      const seenObjects = new Map();
      for (const source of parsed.sources) {
        const sourcePath = join(MC, source);
        if (!existsSync(sourcePath)) {
          throw new Error(`${spec.bat} lists ${source}, which does not exist under McInjector/`);
        }
        const objectRelative = source.replace(/\.(cpp|c)$/i, '.o');
        if (seenObjects.has(objectRelative.toLowerCase())) {
          throw new Error(`${spec.bat}: ${source} and ${seenObjects.get(objectRelative.toLowerCase())} would share one object file`);
        }
        seenObjects.set(objectRelative.toLowerCase(), source);
        tasks.push({ source: sourcePath, object: join(OBJ_ROOT, spec.key, objectRelative) });
      }

      bridges.push({
        ...spec,
        bat: join(MC, spec.bat),
        dll: join(MC, parsed.output),
        defines: parsed.defines,
        includes: [...new Set(includes)],
        compileFlags,
        wlFlags,
        libs: parsed.libs,
        tasks,
        timings: null,
      });
    }
  }

  for (const bridge of bridges) bridge.recipe = recipeHash(bridge, { compiler, triple });

  const mode = resolveMode(options.mode);
  const jobsOverridden = options.jobs !== null;
  const effectiveJobs = options.jobs ?? mode.bridgeJobs(mode.cpuCount);
  const cargoJobs = mode.cargoJobs(mode.cpuCount);
  const cargoEnv = options.lto ? {} : { ...mode.cargoProfile };
  if (cargoJobs !== null) cargoEnv.CARGO_BUILD_JOBS = String(cargoJobs);

  return { host, triple, compiler, javaInclude, shimDir, cargo, objdump, bridges, mode, effectiveJobs, jobsOverridden, cargoEnv };
}

function cargoCommand(plan) {
  const targetArgs = plan.triple ? ['--target', plan.triple] : [];
  return ['build', '-p', 'aoko-tauri', '--bin', 'aoko-tauri', '--release', ...targetArgs, '--features', 'custom-protocol'];
}

function compileArgs(bridge, task, output = task.object, depOutput = null) {
  const depArgs = depOutput ? ['-MMD', '-MF', depOutput] : [];
  return [
    ...bridge.compileFlags,
    '-O2',
    ...bridge.defines.map((define) => `-D${define}`),
    ...bridge.includes.map((include) => `-I${include}`),
    ...depArgs,
    '-c',
    task.source,
    '-o',
    output,
  ];
}

/**
 * Parses a GCC `-MMD` dependency file into header/source paths from its first rule.
 * Handles line continuations, backslash-escaped spaces (e.g. `Program\ Files`), and
 * Windows drive-letter colons (`C:/...`), and ignores any trailing `-MP` phony rules.
 */
function parseDepFile(depPath) {
  const firstRule = readFileSync(depPath, 'utf8')
    .replace(/\\\r?\n/g, ' ')
    .split(/\r?\n/, 1)[0] ?? '';
  const sep = firstRule.match(/:(?:\s|$)/);
  if (!sep || sep.index === undefined) return [];
  const rhs = firstRule.slice(sep.index + 1);
  const deps = [];
  let current = '';
  for (let i = 0; i < rhs.length; i += 1) {
    const ch = rhs[i];
    if (ch === '\\' && i + 1 < rhs.length && (rhs[i + 1] === ' ' || rhs[i + 1] === ':' || rhs[i + 1] === '\\')) {
      current += rhs[i + 1];
      i += 1;
      continue;
    }
    if (/\s/.test(ch)) {
      if (current !== '') deps.push(current);
      current = '';
      continue;
    }
    current += ch;
  }
  if (current !== '') deps.push(current);
  return [...new Set(deps)];
}

function isObjectUpToDate(task, depPath, headerStamp) {
  if (!existsSync(task.object)) return false;
  const objectTime = statSync(task.object).mtimeMs;
  if (objectTime < statSync(task.source).mtimeMs) return false;
  if (!existsSync(depPath)) return objectTime >= headerStamp;
  const deps = parseDepFile(depPath);
  if (deps.length === 0) return objectTime >= headerStamp;
  for (const dep of deps) {
    const fullPath = /^[A-Za-z]:[\\/]|^\//.test(dep) ? dep : join(MC, dep);
    if (!existsSync(fullPath)) return false;
    if (statSync(fullPath).mtimeMs > objectTime) return false;
  }
  return true;
}

function linkArgs(bridge, objects) {
  const flags = [...bridge.compileFlags, '-shared'];
  withFlagOnce(flags, '-O2');
  withFlagOnce(flags, '-static-libgcc');
  withFlagOnce(flags, '-static-libstdc++');
  flags.push(...bridge.wlFlags);
  return [...flags, '-o', bridge.dll, ...objects, ...bridge.libs.map((lib) => `-l${lib}`)];
}

function writeIfChanged(path, content) {
  try {
    if (readFileSync(path, 'utf8') === content) return false;
  } catch {
    // first write
  }
  writeFileSync(path, content, 'utf8');
  return true;
}

/** Writes the win32 `jni_md.h` the cross-compile needs into the object cache. */
function writeJniShim(plan) {
  mkdirSync(plan.shimDir, { recursive: true });
  writeIfChanged(join(plan.shimDir, 'jni_md.h'), JNI_MD_WIN32);
  // A JDK that ships a top-level jni_md.h would win the quoted-include search from its own
  // jni.h before any -I directory; a verbatim jni.h inside the shim (searched first) pins
  // the win32 ABI anyway.
  if (existsSync(join(plan.javaInclude, 'jni_md.h'))) {
    writeIfChanged(join(plan.shimDir, 'jni.h'), readFileSync(join(plan.javaInclude, 'jni.h'), 'utf8'));
    console.log(`[shim] ${plan.javaInclude} ships its own jni_md.h; jni.h copied beside the shim so the win32 ABI wins`);
  }
  console.log(`[shim] win32 jni_md.h at ${relative(ROOT, join(plan.shimDir, 'jni_md.h'))} (searched before the JDK headers)`);
}

function spawnCapture(command, args, options = {}) {
  return new Promise((resolvePromise) => {
    const child = spawn(command, args, {
      cwd: options.cwd ?? ROOT,
      env: options.env ?? process.env,
      stdio: ['ignore', 'pipe', 'pipe'],
      shell: options.shell ?? false,
    });
    let out = '';
    let err = '';
    let lineBuffer = '';
    child.stdout.on('data', (chunk) => {
      out += chunk;
      if (out.length > 400_000) out = out.slice(-200_000);
      if (options.onLine) {
        lineBuffer += chunk;
        const lines = lineBuffer.split(/\r?\n/);
        lineBuffer = lines.pop();
        for (const line of lines) options.onLine(line);
      }
    });
    child.stderr.on('data', (chunk) => {
      err += chunk;
      if (err.length > 400_000) err = err.slice(-200_000);
    });
    child.on('error', (error) => resolvePromise({ code: -1, stdout: out, stderr: `${err}\n${error.message}` }));
    child.on('close', (code) => {
      if (options.onLine && lineBuffer !== '') options.onLine(lineBuffer);
      resolvePromise({ code: code ?? -1, stdout: out, stderr: err });
    });
  });
}

const now = () => Date.now();
const seconds = (ms) => `${(ms / 1000).toFixed(1)}s`;

function tail(result, lines = 25) {
  return [result.stdout, result.stderr].join('\n').trimEnd().split(/\r?\n/).slice(-lines).join('\n');
}

/**
 * Compiles every bridge translation unit on one shared worker pool, then links each DLL.
 * The two bridges' objects live in separate cache directories because 26.1 carries extra
 * defines; a failure anywhere stops new compiles, drains the pool and skips the links.
 *
 * `--incremental` trusts an object only when the cache directory's recipe sidecar names the
 * same compile recipe this run resolved, and every object is written through a `.tmp` +
 * rename so an interrupted compile never leaves a half-written `.o` behind. The sidecar is
 * dropped *before* the first object of a new recipe is written and only rewritten once every
 * object of that bridge compiled, so a run that replaces half the cache and then fails leaves
 * no stamp claiming the cache matches a recipe it does not.
 */
async function compileBridges(plan, options) {
  const failures = [];
  const queue = [];
  for (const bridge of plan.bridges) {
    bridge.compiled = 0;
    bridge.upToDate = 0;
    if (options.clean) rmSync(join(OBJ_ROOT, bridge.key), { recursive: true, force: true });
    const recipePath = join(OBJ_ROOT, bridge.key, RECIPE_FILE);
    let recipeMatches = false;
    if (options.incremental) {
      try {
        recipeMatches = readFileSync(recipePath, 'utf8').trim() === bridge.recipe;
      } catch {
        recipeMatches = false;
      }
      if (!recipeMatches) {
        console.log(`[bridges] ${bridge.label}: no object of this cache carries the current compile recipe (compiler, flags, includes, defines or triple changed); rebuilding all of it`);
      }
    }
    // Invalidate the stamp here, before a single object of this recipe is written, rather than
    // at the end with the rewrite. The mixed-build case: the recipe changed, this run replaces
    // some of the cached objects with objects the new recipe produced, and then a compile fails.
    // Leaving the old stamp on disk would let a later run *of the old recipe* read it, trust
    // every `.o` in the cache — including the ones this failed run wrote with different flags —
    // and link a binary made of two recipes. A missing stamp costs a full rebuild; a stale one
    // costs a bridge that links and misbehaves.
    if (!recipeMatches) rmSync(recipePath, { force: true });
    bridge.recipePath = recipePath;
    let headerStamp = null;
    for (const task of bridge.tasks) {
      const depPath = `${task.object}.d`;
      let upToDate = false;
      if (options.incremental && recipeMatches && existsSync(task.object)) {
        if (!existsSync(depPath) && headerStamp === null) {
          headerStamp = newestTreeStamp(join(MC, 'src', 'main', 'cpp'));
        }
        upToDate = isObjectUpToDate(task, depPath, headerStamp ?? 0);
      }
      if (upToDate) {
        bridge.upToDate += 1;
      } else {
        mkdirSync(dirname(task.object), { recursive: true });
        queue.push({ bridge, task, depPath });
      }
    }
  }

  const total = plan.bridges.reduce((sum, bridge) => sum + bridge.tasks.length, 0);
  const poolStart = now();
  for (const bridge of plan.bridges) bridge.phaseStart = poolStart;
  const upToDate = plan.bridges.reduce((sum, bridge) => sum + bridge.upToDate, 0);
  console.log(`[bridges] compiling ${queue.length} of ${total} translation units (${plan.bridges.map((bridge) => `${bridge.tasks.length} ${bridge.label}`).join(', ')}) on ${Math.min(options.jobs, Math.max(queue.length, 1))} workers${upToDate > 0 ? `, ${upToDate} up to date` : ''}`);

  let cursor = 0;
  const worker = async () => {
    while (cursor < queue.length && failures.length === 0) {
      const entry = queue[cursor];
      cursor += 1;
      const staging = `${entry.task.object}.tmp`;
      const depStaging = `${entry.depPath}.tmp`;
      const result = await spawnCapture(plan.compiler, compileArgs(entry.bridge, entry.task, staging, depStaging), { cwd: MC });
      if (result.code !== 0) {
        rmSync(staging, { force: true });
        rmSync(depStaging, { force: true });
        failures.push({ bridge: entry.bridge.label, source: entry.task.source, output: [result.stdout, result.stderr].join('\n') });
        continue;
      }
      try {
        // Atomic: the object and its dep file only appear under their real names once
        // complete, so a killed compile cannot leave a truncated `.o` or `.d` behind.
        renameSync(staging, entry.task.object);
        if (existsSync(depStaging)) renameSync(depStaging, entry.depPath);
      } catch (error) {
        rmSync(staging, { force: true });
        rmSync(depStaging, { force: true });
        failures.push({
          bridge: entry.bridge.label,
          source: entry.task.source,
          output: `could not move ${relative(ROOT, staging)} into place: ${error.message}`,
        });
        continue;
      }
      entry.bridge.compiled += 1;
    }
  };
  await Promise.all(Array.from({ length: Math.min(options.jobs, Math.max(queue.length, 1)) }, worker));

  if (failures.length > 0) {
    for (const failure of failures.slice(0, 4)) {
      console.error(`\n[bridges] ${relative(ROOT, failure.source)} failed for ${failure.bridge}:`);
      console.error(failure.output.trimEnd());
    }
    if (failures.length > 4) console.error(`\n[bridges] …and ${failures.length - 4} more failures`);
    return false;
  }

  // Every object in the cache was built by this recipe: record it so the next
  // incremental run can tell whether its objects are still the ones it wants. Only here,
  // past the compile gate above: an object the failed pool left behind is exactly what a
  // stamp written earlier would have vouched for.
  for (const bridge of plan.bridges) {
    mkdirSync(dirname(bridge.recipePath), { recursive: true });
    writeIfChanged(bridge.recipePath, `${bridge.recipe}\n`);
  }

  const linkBridge = async (bridge) => {
    // Skip relinking when nothing in this bridge changed and its DLL already exists.
    if (options.incremental && bridge.compiled === 0 && existsSync(bridge.dll)) {
      bridge.linkMs = 0;
      bridge.timings = now() - bridge.phaseStart;
      console.log(`[bridges] ${bridge.label}: up to date (${bridge.upToDate} objects), skipped relink of ${relative(ROOT, bridge.dll)}`);
      return;
    }
    const started = now();
    const objects = bridge.tasks.map((task) => task.object);
    const result = await spawnCapture(plan.compiler, linkArgs(bridge, objects), { cwd: MC });
    if (result.code !== 0) {
      failures.push({ bridge: bridge.label, source: bridge.dll, output: [result.stdout, result.stderr].join('\n') });
      return;
    }
    bridge.linkMs = now() - started;
    bridge.timings = now() - bridge.phaseStart;
    console.log(`[bridges] ${bridge.label}: ${bridge.compiled} compiled, ${bridge.upToDate} up to date, linked ${relative(ROOT, bridge.dll)} in ${seconds(bridge.linkMs)}`);
  };
  if (options.jobs === 1 || !plan.mode.parallelLink) {
    for (const bridge of plan.bridges) await linkBridge(bridge);
  } else {
    await Promise.all(plan.bridges.map(linkBridge));
  }

  if (failures.length > 0) {
    for (const failure of failures) {
      console.error(`\n[bridges] linking ${relative(ROOT, failure.source)} failed for ${failure.bridge}:`);
      console.error(failure.output.trimEnd());
    }
    return false;
  }
  console.log(`[bridges] done in ${seconds(now() - poolStart)}`);
  return true;
}

async function runUi() {
  const started = now();
  const shell = hostKind() === 'windows';
  const spawnOptions = { shell };
  console.log('[ui] npm --prefix ui run build');
  if (!existsSync(join(ROOT, 'ui', 'node_modules'))) {
    console.log('[ui] ui/node_modules is missing; running npm ci first');
    const install = await spawnCapture('npm', ['--prefix', 'ui', 'ci', '--no-audit', '--no-fund'], spawnOptions);
    if (install.code !== 0) {
      console.error(`[ui] npm ci failed:\n${tail(install)}`);
      return { ok: false, ms: now() - started };
    }
  }
  const build = await spawnCapture('npm', ['--prefix', 'ui', 'run', 'build'], spawnOptions);
  if (build.code !== 0) {
    console.error(`[ui] vite build failed:\n${tail(build)}`);
    return { ok: false, ms: now() - started };
  }
  console.log(`[ui] ok in ${seconds(now() - started)}`);
  return { ok: true, ms: now() - started };
}

async function runRust(plan) {
  const started = now();
  const args = cargoCommand(plan);
  const env = { ...process.env, ...plan.cargoEnv };
  if (plan.host !== 'windows') delete env.LD_LIBRARY_PATH;
  const envSummary = Object.entries(plan.cargoEnv)
    .map(([key, value]) => `${key}=${value}`)
    .join(' ');
  console.log(`[rust] cargo ${args.join(' ')}${envSummary ? `  [${envSummary}]` : ''}${plan.host !== 'windows' ? '  (LD_LIBRARY_PATH unset)' : ''}`);
  if (!plan.cargo) {
    console.error('[rust] cargo not found on PATH or in ~/.cargo/bin');
    return { ok: false, ms: now() - started };
  }
  const result = await spawnCapture(plan.cargo, args, { env });
  if (result.code !== 0) {
    console.error(`[rust] cargo build failed:\n${tail(result)}`);
    return { ok: false, ms: now() - started };
  }
  console.log(`[rust] ok in ${seconds(now() - started)}`);
  return { ok: true, ms: now() - started };
}

async function runPackage(options, plan) {
  const started = now();
  const args = [PACKAGE_SCRIPT, '--out', options.out, '--zip', options.zip];
  if (plan.triple) args.push('--triple', plan.triple);
  const code = await new Promise((resolvePromise) => {
    const child = spawn(process.execPath, args, { cwd: ROOT, stdio: 'inherit' });
    child.on('error', (error) => {
      console.error(`[package] could not start node: ${error.message}`);
      resolvePromise(1);
    });
    child.on('close', (closeCode) => resolvePromise(closeCode ?? 1));
  });
  return { code, ms: now() - started };
}

/** The packaged host must embed the built Vite entry, exactly like the CI gate. */
function checkEmbeddedUi(outDir) {
  const assets = join(ROOT, 'ui', 'dist', 'assets');
  if (!existsSync(assets)) return 'ui/dist/assets is missing; build the UI first';
  const entry = readdirSync(assets).find((name) => /^index-.*\.js$/.test(name));
  if (!entry) return 'ui/dist/assets/index-*.js not found';
  const executable = join(outDir, 'Aoko.exe');
  if (!readFileSync(executable).includes(Buffer.from(entry))) {
    return `Aoko.exe does not embed ${entry}: the host was built without --features custom-protocol`;
  }
  console.log(`[check] Aoko.exe embeds the Vite entry ${entry}`);
  return null;
}

/** Both bridges must import no MinGW runtime DLL and export at least one symbol for the
 * injector's GetProcAddress lookup. */
async function checkBridgeBinary(dllPath, objdump) {
  if (!objdump) {
    console.log('[check] objdump not found; skipping the MinGW runtime DLL check');
    return null;
  }
  // `objdump -p` prints a thousands-of-lines unwind table after the export names, so the
  // interesting lines are extracted while the output streams, not from a capped buffer.
  const imports = [];
  const exports = [];
  let inNameTable = false;
  const result = await spawnCapture(objdump, ['-p', dllPath], {
    onLine: (line) => {
      const importMatch = line.match(/^\s*DLL Name: (.+)$/);
      if (importMatch) {
        imports.push(importMatch[1].trim());
        return;
      }
      if (line.includes('[Ordinal/Name Pointer] Table')) {
        inNameTable = true;
        return;
      }
      if (!inNameTable) return;
      if (/^The Function Table/.test(line.trim())) {
        inNameTable = false;
        return;
      }
      const exportMatch =
        line.match(/\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9A-Fa-f]+\s+(\S+)/) ??
        line.match(/^\s*\[\s*\d+\]\s+(\S+)\s*$/);
      if (exportMatch) exports.push(exportMatch[1]);
    },
  });
  if (result.code !== 0) return `objdump -p failed on ${relative(ROOT, dllPath)}`;
  const runtime = imports.filter((name) => MINGW_RUNTIME_DLLS.some((pattern) => pattern.test(name)));
  if (runtime.length > 0) {
    return `${relative(ROOT, dllPath)} imports MinGW runtime DLL(s) ${runtime.join(', ')} — the link lost -static-libgcc -static-libstdc++`;
  }
  if (exports.length === 0) return `${relative(ROOT, dllPath)} exports nothing; the injector could never find it`;
  console.log(`[check] ${relative(ROOT, dllPath)}: ${imports.length} imports (no MinGW runtime DLLs), exports ${exports.join(', ')}`);
  return null;
}

function printZipDigest(zipPath) {
  const size = statSync(zipPath).size;
  const digest = createHash('sha256').update(readFileSync(zipPath)).digest('hex');
  console.log(`[check] ${relative(ROOT, zipPath)}: ${(size / 1048576).toFixed(1)} MB, sha256 ${digest}`);
}

function printPlan(plan, options) {
  const cargoEnvText = Object.entries(plan.cargoEnv)
    .map(([key, value]) => `${key}=${value}`)
    .join(' ');
  console.log('dry-run plan (nothing was executed):');
  console.log(`  host            ${plan.host}`);
  console.log(`  mode            ${plan.mode.label} (${plan.mode.reason})`);
  console.log(`  scheduling      ${plan.mode.overlap ? 'overlapped (ui + bridges; rust starts after ui)' : 'sequential (ui -> bridges -> rust)'}`);
  console.log(`  bridge jobs     ${plan.effectiveJobs}${plan.jobsOverridden ? ' (overridden by --jobs)' : ''} (${plan.mode.parallelLink ? 'parallel links' : 'sequential links'})`);
  console.log(`  incremental     ${options.incremental ? 'on (per-TU .d depfiles + recipe hash)' : 'off (--no-incremental)'}`);
  console.log(`  compiler        ${plan.compiler}`);
  console.log(`  jdk include     ${plan.javaInclude}`);
  if (!options.skipBridges) {
    console.log(`  jni_md.h shim   ${plan.host === 'linux' ? `${relative(ROOT, join(plan.shimDir, 'jni_md.h'))} (win32 ABI, searched first)` : 'not needed (Windows JDK ships the win32 header)'}`);
  }
  console.log(`  objdump         ${plan.objdump ?? 'absent — the MinGW runtime DLL check will be skipped'}`);
  for (const bridge of plan.bridges) {
    console.log(`  ${bridge.label.padEnd(16)}${bridge.tasks.length} translation units -> ${relative(ROOT, bridge.dll)}${options.incremental ? ' (incremental: recipe hash + .d header deps)' : ''}${options.clean ? ' (clean: object cache wiped first)' : ''}`);
    console.log(`    defines: ${bridge.defines.length > 0 ? bridge.defines.join(' ') : '(none)'}; libs: ${bridge.libs.join(' ')}`);
    console.log(`    recipe: ${bridge.recipe.slice(0, 16)}${options.incremental ? ` (${relative(ROOT, join(OBJ_ROOT, bridge.key, RECIPE_FILE))})` : ''}`);
  }
  console.log(`  forced flags    -O2 -shared -static-libgcc -static-libstdc++`);
  console.log(`  ui              ${options.skipUi ? 'skipped' : 'npm --prefix ui run build'}`);
  console.log(`  rust            ${options.skipRust ? 'skipped' : `cargo ${cargoCommand(plan).join(' ')}${cargoEnvText ? `  [${cargoEnvText}]` : '  [Cargo.toml profile.release / LTO]'}${plan.host !== 'windows' ? '  (LD_LIBRARY_PATH unset)' : ''}`}`);
  if (options.bridgesOnly) {
    console.log('  package         skipped (bridges only)');
    return;
  }
  const packageArgs = [`--out ${relative(ROOT, options.out)}`, `--zip ${relative(ROOT, options.zip)}`];
  if (plan.triple) packageArgs.push(`--triple ${plan.triple}`);
  console.log(`  package         node scripts/package-windows.mjs ${packageArgs.join(' ')}`);
  console.log('  checks          Vite index-*.js embedded in Aoko.exe; zero MinGW runtime DLL imports on both bridges; zip size + sha256');
}

function printTimings(rows, totalMs, mode) {
  console.log('\ntimings:');
  for (const row of rows) {
    const value = row.ms === null ? 'skipped' : seconds(row.ms);
    console.log(`  ${row.label.padEnd(14)}${value.padStart(8)}${row.note ? `  (${row.note})` : ''}`);
  }
  const note = mode?.overlap
    ? 'bridges, ui and rust run concurrently; the wall time is what matters'
    : 'sequential low-memory mode (ui -> bridges -> rust)';
  console.log(`  ${'total wall'.padEnd(14)}${seconds(totalMs).padStart(8)}  (${note})`);
}

async function main() {
  const started = now();
  const options = parseArgs(process.argv.slice(2));
  options.host = hostKind();

  let plan;
  try {
    plan = buildPlan(options);
  } catch (error) {
    console.error(error.message);
    process.exit(1);
  }
  options.jobs = plan.effectiveJobs;

  if (options.dryRun) {
    printPlan(plan, options);
    return;
  }

  console.log(`aoko release build — host ${plan.host}, mode ${plan.mode.name} (${plan.mode.reason}), ${options.jobs} bridge jobs, incremental ${options.incremental ? 'on' : 'off'}${options.lto ? ', lto on' : ''}${plan.triple ? `, triple ${plan.triple}` : ', native target'}`);

  if (plan.host === 'linux' && !options.skipBridges) writeJniShim(plan);

  let bridgesOk = true;
  let uiResult = { ok: true, ms: null };
  let rustResult = { ok: true, ms: null };

  if (plan.mode.overlap) {
    const uiPromise = options.skipUi ? null : runUi();
    let rustPromise = null;
    if (!options.skipRust) {
      rustPromise = (uiPromise ?? Promise.resolve({ ok: true })).then(async (ui) => {
        if (ui.ok && ui.ms !== undefined) {
          console.log('[rust] starting cargo; bridges may still be compiling');
        }
        if (!ui.ok) return { ok: false, ms: null };
        return runRust(plan);
      });
    }

    bridgesOk = options.skipBridges ? true : await compileBridges(plan, options);
    uiResult = uiPromise === null ? { ok: true, ms: null } : await uiPromise;
    rustResult = rustPromise === null ? { ok: true, ms: null } : await rustPromise;
  } else {
    if (!options.skipUi) uiResult = await runUi();
    if (uiResult.ok && !options.skipBridges) bridgesOk = await compileBridges(plan, options);
    if (uiResult.ok && bridgesOk && !options.skipRust) rustResult = await runRust(plan);
  }

  if (!bridgesOk || !uiResult.ok || !rustResult.ok) {
    printTimings([
      { label: 'bridge 1.8.9', ms: plan.bridges[0]?.timings ?? null, note: bridgesOk ? undefined : 'failed' },
      { label: 'bridge 26.1', ms: plan.bridges[1]?.timings ?? null, note: bridgesOk ? undefined : 'failed' },
      { label: 'ui', ms: uiResult.ms, note: uiResult.ok ? undefined : 'failed' },
      { label: 'rust', ms: rustResult.ms, note: rustResult.ok ? undefined : 'failed' },
      { label: 'package', ms: null },
    ], now() - started, plan.mode);
    process.exit(1);
  }

  if (options.bridgesOnly) {
    for (const bridge of plan.bridges) {
      const failure = await checkBridgeBinary(bridge.dll, plan.objdump);
      if (failure) {
        console.error(failure);
        process.exitCode = 2;
      }
    }
    return;
  }

  const packageResult = await runPackage(options, plan);
  if (packageResult.code !== 0) {
    console.error(`[package] staging failed (exit ${packageResult.code})`);
    process.exit(1);
  }

  const checkFailures = [];
  if (!options.skipUi) {
    const embedded = checkEmbeddedUi(options.out);
    if (embedded) checkFailures.push(embedded);
  } else {
    console.log('[check] ui skipped; not verifying the embedded Vite bundle');
  }
  if (!options.skipBridges) {
    for (const bridge of plan.bridges) {
      const failure = await checkBridgeBinary(bridge.dll, plan.objdump);
      if (failure) checkFailures.push(failure);
    }
  }
  if (existsSync(options.zip)) printZipDigest(options.zip);

  printTimings([
    { label: 'bridge 1.8.9', ms: plan.bridges[0]?.timings ?? null },
    { label: 'bridge 26.1', ms: plan.bridges[1]?.timings ?? null },
    { label: 'ui', ms: uiResult.ms },
    { label: 'rust', ms: rustResult.ms },
    { label: 'package', ms: packageResult.ms },
  ], now() - started, plan.mode);

  if (checkFailures.length > 0) {
    for (const failure of checkFailures) console.error(`[check] FAILED: ${failure}`);
    process.exit(2);
  }
}

main().catch((error) => {
  // Post-build checks read the staged tree, so a missing file or an unreadable exe lands
  // here rather than in a stack trace with an exit code nothing documents.
  console.error(`[build] unexpected failure: ${error && error.stack ? error.stack : error}`);
  process.exit(2);
});
