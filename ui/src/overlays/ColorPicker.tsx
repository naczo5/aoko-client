// The colour picker, and the one way any surface asks for a colour.
//
// The managed dialog was a `Canvas` with layered gradients because WPF had them; the WebView has
// them too, so this is the one widget that ports at full fidelity: an HSV square, a hue bar, a
// hex field and the three channel sliders. `useColorPicker().pick(hex, callback)` opens it from
// anywhere in the tree — the block list's swathes and the theme studio's role cells both do.

import {
  createContext,
  useCallback,
  useContext,
  useMemo,
  useState,
  type PointerEvent as ReactPointerEvent,
  type ReactNode,
} from 'react';

import { Button, TextInput } from '../components/controls';

interface PickRequest {
  readonly id: number;
  readonly initial: string;
  readonly onPick: (hex: string) => void;
}

type Pick = (initial: string, onPick: (hex: string) => void) => void;

const PickerContext = createContext<Pick | null>(null);

/** Opens the picker. The callback receives a `#rrggbb` string. */
export function useColorPicker(): Pick {
  const pick = useContext(PickerContext);
  if (pick === null) {
    throw new Error('useColorPicker must be used inside <ColorPickerProvider>');
  }
  return pick;
}

export function ColorPickerProvider({ children }: { children: ReactNode }) {
  const [request, setRequest] = useState<PickRequest | null>(null);
  const pick = useCallback<Pick>((initial, onPick) => {
    setRequest({ id: Date.now(), initial, onPick });
  }, []);

  return (
    <PickerContext.Provider value={pick}>
      {children}
      {request === null ? null : (
        <ColorPickerModal
          key={request.id}
          initial={request.initial}
          onCancel={() => setRequest(null)}
          onAccept={(hex) => {
            request.onPick(hex);
            setRequest(null);
          }}
        />
      )}
    </PickerContext.Provider>
  );
}

interface Hsv {
  h: number;
  s: number;
  v: number;
}

function clamp(value: number, min: number, max: number): number {
  return Math.max(min, Math.min(max, value));
}

function channel(value: number): string {
  return clamp(Math.round(value), 0, 255).toString(16).padStart(2, '0');
}

function hsvToHex({ h, s, v }: Hsv): string {
  const c = v * s;
  const x = c * (1 - Math.abs(((h / 60) % 2) - 1));
  const m = v - c;
  const [r, g, b] =
    h < 60
      ? [c, x, 0]
      : h < 120
        ? [x, c, 0]
        : h < 180
          ? [0, c, x]
          : h < 240
            ? [0, x, c]
            : h < 300
              ? [x, 0, c]
              : [c, 0, x];
  return `#${channel((r + m) * 255)}${channel((g + m) * 255)}${channel((b + m) * 255)}`;
}

function hexToHsv(hex: string): Hsv {
  const clean = hex.replace('#', '').trim();
  const full =
    clean.length === 3
      ? clean
          .split('')
          .map((character) => character + character)
          .join('')
      : clean.padEnd(6, '0').slice(0, 6);
  const r = (Number.parseInt(full.slice(0, 2), 16) || 0) / 255;
  const g = (Number.parseInt(full.slice(2, 4), 16) || 0) / 255;
  const b = (Number.parseInt(full.slice(4, 6), 16) || 0) / 255;
  const max = Math.max(r, g, b);
  const min = Math.min(r, g, b);
  const delta = max - min;
  let h = 0;
  if (delta !== 0) {
    if (max === r) {
      h = 60 * (((g - b) / delta) % 6);
    } else if (max === g) {
      h = 60 * ((b - r) / delta + 2);
    } else {
      h = 60 * ((r - g) / delta + 4);
    }
  }
  return { h: h < 0 ? h + 360 : h, s: max === 0 ? 0 : delta / max, v: max };
}

function channelsOf(hex: string): [number, number, number] {
  const clean = hex.replace('#', '').padEnd(6, '0');
  return [
    Number.parseInt(clean.slice(0, 2), 16) || 0,
    Number.parseInt(clean.slice(2, 4), 16) || 0,
    Number.parseInt(clean.slice(4, 6), 16) || 0,
  ];
}

function ColorPickerModal({
  initial,
  onCancel,
  onAccept,
}: {
  initial: string;
  onCancel: () => void;
  onAccept: (hex: string) => void;
}) {
  const [hsv, setHsv] = useState<Hsv>(() => hexToHsv(initial));
  const [text, setText] = useState(initial.toLowerCase());
  const hex = useMemo(() => hsvToHex(hsv), [hsv]);
  const [r, g, b] = channelsOf(hex);

  const move = (event: ReactPointerEvent<HTMLDivElement>): void => {
    const rect = event.currentTarget.getBoundingClientRect();
    const s = clamp((event.clientX - rect.left) / rect.width, 0, 1);
    const v = 1 - clamp((event.clientY - rect.top) / rect.height, 0, 1);
    setHsv((current) => ({ ...current, s, v }));
    setText(hsvToHex({ ...hsv, s, v }).toLowerCase());
  };

  return (
    <div className="scrim" role="dialog" aria-modal="true" aria-label="Colour picker">
      <div className="picker">
        <header className="picker__head">
          <h3 className="picker__title">Colour</h3>
          <code className="picker__hex">{hex.toUpperCase()}</code>
        </header>

        <div
          className="picker__square"
          style={{
            background: `linear-gradient(to top, #000, transparent), linear-gradient(to right, #fff, hsl(${hsv.h} 100% 50%))`,
          }}
          onPointerDown={(event) => {
            event.currentTarget.setPointerCapture(event.pointerId);
            move(event);
          }}
          onPointerMove={(event) => {
            if (event.buttons === 1) {
              move(event);
            }
          }}
        >
          <span
            className="picker__dot"
            style={{ left: `${hsv.s * 100}%`, top: `${(1 - hsv.v) * 100}%` }}
          />
        </div>

        <input
          type="range"
          className="picker__hue"
          aria-label="Hue"
          min={0}
          max={359}
          value={Math.round(hsv.h)}
          onChange={(event) => {
            const next = { ...hsv, h: Number(event.target.value) };
            setHsv(next);
            setText(hsvToHex(next).toLowerCase());
          }}
        />

        <div className="picker__row">
          <TextInput
            label="Hex colour"
            value={text}
            mono
            onChange={setText}
            onCommit={(next) => {
              const candidate = next.startsWith('#') ? next : `#${next}`;
              if (/^#([0-9a-fA-F]{3}|[0-9a-fA-F]{6})$/.test(candidate)) {
                setHsv(hexToHsv(candidate));
                setText(candidate.toLowerCase());
              } else {
                setText(hex.toLowerCase());
              }
            }}
          />
          {[['R', r], ['G', g], ['B', b]].map(([name, value]) => (
            <span key={String(name)} className="picker__channel">
              <span className="picker__channel-name">{name}</span>
              <span className="picker__channel-value">{value}</span>
            </span>
          ))}
        </div>

        <footer className="picker__foot">
          <Button variant="ghost" onClick={onCancel}>
            Cancel
          </Button>
          <Button variant="primary" onClick={() => onAccept(hex)}>
            Use colour
          </Button>
        </footer>
      </div>
    </div>
  );
}
