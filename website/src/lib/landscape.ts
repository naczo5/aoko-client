interface LandscapePalette {
  sky: string[];
  cloudPrimary: string;
  cloudSecondary: string;
  sun: string;
  sunHaze: string;
  star: string;
  bird: string;
  lake: string[];
  shimmerMain: string;
  shimmerAlt: string;
  ridges: [string, string, string];
  dark: string;
}

const palette: LandscapePalette = {
  sky: ['#e7b5d3', '#ffc7b1', '#ffdcac', '#ff987e'],
  cloudPrimary: '#ffe1b290',
  cloudSecondary: '#fff0c04a',
  sun: '#fff4bf',
  sunHaze: '#ffb289',
  star: '#fff9de',
  bird: '#704563',
  lake: ['#ffac80', '#cf7090', '#714576', '#392849'],
  shimmerMain: '#ffebac',
  shimmerAlt: '#f9b8af55',
  ridges: ['#d77988', '#92547b', '#573963'],
  dark: '#211931',
};

// Render at landscape pixel resolution. CSS scales the canvas to the hero.
function landscape(
  canvas: HTMLCanvasElement,
  ctx: CanvasRenderingContext2D,
  seconds = 0,
) {
  const small = window.matchMedia('(max-width:620px)').matches;
  const h = small ? 254 : 204;
  const w = Math.round((canvas.clientWidth * h) / canvas.clientHeight);
  if (canvas.width !== w) canvas.width = w;
  if (canvas.height !== h) canvas.height = h;
  const x0 = Math.floor(w * (small ? 0.71 : 0.758)),
    y0 = small ? 183 : 119,
    horizon = small ? 208 : 151;
  // Repeat the same terrain on each resize.
  let seed = 105;
  const rand = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  function rect(x: number, y: number, a: number, b: number, color: string | CanvasGradient) {
    ctx.fillStyle = color;
    ctx.fillRect(Math.floor(x), Math.floor(y), a, b);
  }
  function gradient(top: number, bottom: number, colors: string[]) {
    const g = ctx.createLinearGradient(0, top, 0, bottom);
    colors.forEach((c, i) => g.addColorStop(i / (colors.length - 1), c));
    rect(0, top, w, bottom - top, g);
  }
  gradient(0, horizon, palette.sky);
  for (let i = 0; i < 28; i++) {
    const x = rand() * w,
      y = rand() * horizon;
    if ((x < w * 0.55 && y < horizon * 0.81) || (small && y < 140)) continue;
    const drift = 9 * Math.sin(seconds * 0.12 + i) - 9 * Math.sin(i);
    for (let j = 0; j < 5; j++)
      rect(
        x + drift + rand() * 19,
        y - j,
        5 + Math.floor(rand() * 34),
        1,
        j < 2 ? palette.cloudPrimary : palette.cloudSecondary,
      );
  }
  const r = small ? 21 : 31;
  for (let y = -r; y <= r; y++) {
    const a = Math.round(Math.sqrt(r * r - y * y));
    rect(x0 - a, y0 + y, 2 * a + 1, 1, palette.sun);
  }
  for (let i = 0; i < 9; i++)
    rect(
      x0 - r - 12 + rand() * 50,
      y0 + 10 + rand() * 17,
      12 + Math.floor(rand() * 39),
      1,
      palette.sunHaze,
    );
  for (const [x, y] of [
    [-43, -24],
    [36, -37],
    [-18, -46],
    [50, -8],
  ]) {
    if (small && y < -40) continue;
    const light = (1 + Math.cos(seconds * 1.8 + x)) / 2;
    const arm = light > 0.72 ? 2 : 1;
    ctx.globalAlpha = 0.35 + light * 0.65;
    rect(x0 + x - arm, y0 + y, 2 * arm + 1, 1, palette.star);
    rect(x0 + x, y0 + y - arm, 1, 2 * arm + 1, palette.star);
  }
  // Keep the flock on the sun side of the copy, fading between passes.
  const flight = (seconds * 6 + 12) % 160;
  ctx.globalAlpha = Math.min(1, flight / 12, (160 - flight) / 12);
  for (let i = 0; i < 3; i++) {
    const x = x0 - 58 + flight + i * 9;
    const y = y0 - 5 - i * 5 + (i % 2) * 8 - flight * 0.12 + 2 * Math.sin(seconds + i);
    const wing = seconds === 0 ? 0 : Math.round(Math.sin(seconds * 5 + i * 2)) + 1;
    rect(x, y + wing, 2, 1, palette.bird);
    rect(x + 2, y + 1, 1, 1, palette.bird);
    rect(x + 3, y + wing, 2, 1, palette.bird);
  }
  ctx.globalAlpha = 1;
  gradient(horizon, h, palette.lake);
  for (let i = 0; i < w * 2; i++) {
    const y = horizon + rand() * (h - horizon),
      x = rand() * w;
    const wave = Math.sin(seconds * 2 + y * 1.5 + x * 0.2);
    ctx.globalAlpha = 0.72 + wave * 0.28;
    rect(
      x + wave * 2,
      y,
      1 + Math.floor(rand() * 10),
      1,
      Math.abs(x - x0) < rand() * 28 ? palette.shimmerMain : palette.shimmerAlt,
    );
  }
  ctx.globalAlpha = 1;
  function pine(x: number, y: number, size: number, c: string) {
    rect(x - 1, y - size, 2, size, c);
    for (let n = 0; n < 4; n++) {
      const a = Math.floor(size * (0.09 + n * 0.037));
      for (let j = 0; j <= a; j++)
        rect(x - j, y - size + Math.floor(n * size * 0.16) + j * 2, 2 * j + 1, 2, c);
    }
  }
  // Each ridge obscures part of the lake and the previous ridge.
  for (let layer = 0; layer < 3; layer++) {
    const c = palette.ridges[layer],
      base = horizon + layer * 7;
    for (let x = 0; x < w; x += 3) {
      const d = Math.abs(x - x0) / w;
      const rise =
        (d - 0.043 - layer * 0.054) * 194 +
        Math.sin(x * 0.054 + layer) * 6 +
        Math.sin(x * 0.14) * 2;
      const top = base - Math.floor(Math.min(rise, small ? 22 : 24 + layer * 2) / 3) * 3;
      if (top >= base) continue;
      rect(x, top, 3, base - top, c);
      if (layer && rand() < 0.44) pine(x, top + 2, 4 + Math.floor(rand() * 7), c);
    }
  }
  const dark = palette.dark;
  for (let x = 0; x < w; x += 4) {
    const edge = Math.max(0, 0.61 - x / w, x / w - 0.84);
    const y = h - 5 - Math.floor((edge * 62 + Math.sin(x * 0.049) * 3) / 3) * 3;
    rect(x, y, 4, h - y, dark);
    if (rand() < 0.43) pine(x, y + 3, 4 + Math.floor(rand() * 9), dark);
  }
  for (const [x, y, s] of [
    [0.98, 9, 83],
    [0.92, 7, 55],
    [0.875, 4, 36],
    [0.05, 27, 42],
    [0.12, 24, 28],
    [0.26, 14, 24],
    [0.39, 10, 19],
  ]) {
    rect(x * w - 1, h - y, 2, y, dark);
    pine(Math.floor(x * w), h - y, small ? Math.floor(s * 0.67) : s, dark);
  }
  rect(0, h - 4, w, 4, dark);
}

export function animateLandscape() {
  const canvas = document.querySelector<HTMLCanvasElement>('[data-sky]');
  const toggle = document.querySelector<HTMLButtonElement>('.motion-toggle');
  const context = canvas?.getContext('2d');
  if (!canvas || !toggle || !context) return;

  const reduced = window.matchMedia('(prefers-reduced-motion: reduce)');
  let visible = false;
  let paused = false;
  let seconds = 0;
  let timer: number | undefined;

  const draw = () => landscape(canvas, context, seconds);

  function updatePlayback() {
    window.clearInterval(timer);
    toggle.hidden = reduced.matches;
    if (paused || reduced.matches || !visible || document.hidden) return;
    timer = window.setInterval(() => {
      seconds += 0.1;
      draw();
    }, 100);
  }

  toggle.addEventListener('click', () => {
    paused = !paused;
    toggle.classList.toggle('paused', paused);
    toggle.setAttribute('aria-label', paused ? 'Play landscape animation' : 'Pause landscape animation');
    updatePlayback();
  });
  reduced.addEventListener('change', updatePlayback);
  document.addEventListener('visibilitychange', updatePlayback);
  new IntersectionObserver(([entry]) => {
    visible = entry.isIntersecting;
    updatePlayback();
  }).observe(canvas);
  new ResizeObserver(draw).observe(canvas);
  draw();
}
