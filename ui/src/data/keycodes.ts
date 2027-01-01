// Virtual-key codes, spelled the way the window shows them.
//
// The names the managed keybind buttons used (`InputHooks` + `MainWindow`'s capture handler),
// including the mouse pseudo-keys the low-level hook reports: `0x05`/`0x06` are XBUTTON1/2,
// which is why a side button can be bound from a WebView it could never be captured in.
//
// `0` is the host's unbind sentinel (`UNBIND_VK`), not a key.

const NAMED: Record<number, string> = {
  0x01: 'LMB',
  0x02: 'RMB',
  0x04: 'MMB',
  0x05: 'X1',
  0x06: 'X2',
  0x08: 'Backspace',
  0x09: 'Tab',
  0x0d: 'Enter',
  0x10: 'Shift',
  0x11: 'Ctrl',
  0x12: 'Alt',
  0x13: 'Pause',
  0x14: 'CapsLock',
  0x1b: 'Esc',
  0x20: 'Space',
  0x21: 'PageUp',
  0x22: 'PageDown',
  0x23: 'End',
  0x24: 'Home',
  0x25: 'Left',
  0x26: 'Up',
  0x27: 'Right',
  0x28: 'Down',
  0x2c: 'PrtScrn',
  0x2d: 'Insert',
  0x2e: 'Delete',
  0x5b: 'WinLeft',
  0x5c: 'WinRight',
  0x5d: 'Menu',
  0x60: 'Num0',
  0x61: 'Num1',
  0x62: 'Num2',
  0x63: 'Num3',
  0x64: 'Num4',
  0x65: 'Num5',
  0x66: 'Num6',
  0x67: 'Num7',
  0x68: 'Num8',
  0x69: 'Num9',
  0x6a: 'Num*',
  0x6b: 'Num+',
  0x6d: 'Num-',
  0x6e: 'Num.',
  0x6f: 'Num/',
  0x90: 'NumLock',
  0x91: 'ScrollLock',
  0xa0: 'LShift',
  0xa1: 'RShift',
  0xa2: 'LCtrl',
  0xa3: 'RCtrl',
  0xa4: 'LAlt',
  0xa5: 'RAlt',
  0xba: ';',
  0xbb: '=',
  0xbc: ',',
  0xbd: '-',
  0xbe: '.',
  0xbf: '/',
  0xc0: '`',
  0xdb: '[',
  0xdc: '\\',
  0xdd: ']',
  0xde: "'",
};

/** The label for a stored virtual-key code. `0` reads as unbound. */
export function keyName(vk: number): string {
  if (!Number.isFinite(vk) || vk <= 0) {
    return 'Unbound';
  }
  const named = NAMED[vk];
  if (named !== undefined) {
    return named;
  }
  if (vk >= 0x30 && vk <= 0x39) {
    return String.fromCharCode(vk);
  }
  if (vk >= 0x41 && vk <= 0x5a) {
    return String.fromCharCode(vk);
  }
  if (vk >= 0x70 && vk <= 0x87) {
    return `F${vk - 0x6f}`;
  }
  return `VK ${vk.toString(16).toUpperCase().padStart(2, '0')}`;
}
