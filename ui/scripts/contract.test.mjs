// The TypeScript half of the IPC contract.
//
// The Rust test (`cargo test -p aoko-tauri --test ipc_contract`) parses the same declarations
// and compares them with the compiled DTOs. Running the check here as well is deliberate: two
// independent implementations of one comparison is what turns "the mirror looks right" into
// "the mirror is right", and this half runs without a Rust toolchain (`npm run test:contract`).
//
// It reads, never writes. `npm run contract:snapshot` is the generator.

import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import test from 'node:test';

const uiDir = join(dirname(fileURLToPath(import.meta.url)), '..');
const snapshot = JSON.parse(readFileSync(join(uiDir, 'src/ipc/contract.snapshot.json'), 'utf8'));
const contractSource = readFileSync(join(uiDir, 'src/ipc/contract.ts'), 'utf8');
const commandsSource = readFileSync(join(uiDir, 'src/ipc/commands.ts'), 'utf8');

/** Every `export interface Name { field: type; }` body, as `name -> fields`. */
function interfaces(source) {
  const found = new Map();
  let current = null;
  for (const line of source.split('\n')) {
    const open = line.match(/^export interface (\w+) \{/);
    if (open) {
      current = { name: open[1], fields: new Set() };
      continue;
    }
    if (current === null) {
      continue;
    }
    if (line.trim() === '}') {
      found.set(current.name, current.fields);
      current = null;
      continue;
    }
    const field = line.trim().match(/^(\w+)\??:/);
    if (field) {
      current.fields.add(field[1]);
    }
  }
  return found;
}

const declared = interfaces(contractSource);

test('the snapshot is the committed one, with every catalog module', () => {
  assert.equal(snapshot.modules.length, 42);
  assert.equal(new Set(snapshot.modules).size, 42, 'no duplicated module id');
  assert.equal(snapshot.modules[0], 'autoclicker');
  assert.equal(snapshot.stateEvent, 'aoko://state');
  assert.equal(snapshot.paletteRoleCount, 10);
  assert.equal(snapshot.palettes.length, 20);
  assert.ok(snapshot.patchKeys.length >= 100, 'the profile schema is carried');
});

test('every module id and palette name reaches the TypeScript consts', () => {
  assert.match(contractSource, /export const MODULE_IDS: readonly string\[\] = snapshot\.modules;/);
  assert.match(contractSource, /export const PALETTE_NAMES: readonly string\[\] = snapshot\.palettes;/);
  assert.match(contractSource, /export const PATCH_KEYS: readonly string\[\] = snapshot\.patchKeys;/);
});

test('every generated shape has an interface with exactly those fields', () => {
  for (const [name, fields] of Object.entries(snapshot.shapes)) {
    const mirror = declared.get(name);
    assert.ok(mirror, `contract.ts declares no ${name} interface`);
    assert.deepEqual(
      [...mirror].sort(),
      [...fields].sort(),
      `${name} disagrees with the Rust payload`,
    );
  }
  for (const name of declared.keys()) {
    assert.ok(name in snapshot.shapes, `contract.ts declares ${name}, which Rust does not send`);
  }
});

test('the palette roles are the ten the host paints', () => {
  const roles = declared.get('PaletteRoles');
  assert.ok(roles, 'the PaletteRoles interface');
  assert.equal(roles.size, 10);
  assert.deepEqual([...roles].sort(), [...snapshot.shapes.PaletteRoles].sort());
});

test('the error codes are the union the UI branches on', () => {
  const union = contractSource.match(/export type ErrorCode =([^;]+);/);
  assert.ok(union, 'the ErrorCode union');
  for (const code of snapshot.errorCodes) {
    assert.ok(union[1].includes(`'${code}'`), `the union is missing ${code}`);
  }
});

test('every Rust command has a wrapper, and every wrapper names a real command', () => {
  // The command names the host registers, as written in `crates/aoko-tauri/src/commands/`.
  const rustNames = new Set(
    [...readRustCommands().matchAll(/pub (?:async )?fn (\w+)\(/g)].map((match) => match[1]),
  );
  assert.ok(rustNames.size >= 30, 'the Rust surface is found');

  // Only the `COMMANDS` table: the file also spells error codes as string literals.
  const table = commandsSource.match(/export const COMMANDS = \{([\s\S]*?)\} as const;/);
  assert.ok(table, 'the COMMANDS table');
  const declaredNames = [...table[1].matchAll(/(\w+): '([a-z_]+)',/g)].map((match) => match[2]);
  assert.equal(
    new Set(declaredNames).size,
    declaredNames.length,
    'a wrapper repeats a command name',
  );
  for (const name of declaredNames) {
    assert.ok(rustNames.has(name), `commands.ts calls ${name}, which no Rust module declares`);
  }
  for (const name of rustNames) {
    assert.ok(declaredNames.includes(name), `the host declares ${name}, which the UI cannot call`);
  }
});

/** The command bodies, concatenated. */
function readRustCommands() {
  // The directory listing, not a list of names: a new module must not have to be added here
  // and remembered.
  const dir = join(uiDir, '..', 'crates', 'aoko-tauri', 'src', 'commands');
  return readdirSync(dir)
    .filter((name) => name.endsWith('.rs'))
    .map((name) => readFileSync(join(dir, name), 'utf8'))
    .join('\n');
}
