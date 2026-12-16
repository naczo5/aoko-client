// Render at landscape pixel resolution. CSS scales the canvas to the hero.
export function landscape(canvas: HTMLCanvasElement, ctx: CanvasRenderingContext2D) {
  const small = window.matchMedia('(max-width:620px)').matches;
  const h = (canvas.height = small ? 254 : 204),
    w = (canvas.width = Math.round((canvas.clientWidth * h) / canvas.clientHeight));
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
  gradient(0, horizon, ['#e7b5d3', '#ffc7b1', '#ffdcac', '#ff987e']);
  for (let i = 0; i < 28; i++) {
    const x = rand() * w,
      y = rand() * horizon;
    if ((x < w * 0.55 && y < horizon * 0.81) || (small && y < 140)) continue;
    for (let j = 0; j < 5; j++)
      rect(
        x + rand() * 19,
        y - j,
        5 + Math.floor(rand() * 34),
        1,
        j < 2 ? '#ffe1b290' : '#fff0c04a',
      );
  }
  const r = small ? 21 : 31;
  for (let y = -r; y <= r; y++) {
    const a = Math.round(Math.sqrt(r * r - y * y));
    rect(x0 - a, y0 + y, 2 * a + 1, 1, '#fff4bf');
  }
  for (let i = 0; i < 9; i++)
    rect(
      x0 - r - 12 + rand() * 50,
      y0 + 10 + rand() * 17,
      12 + Math.floor(rand() * 39),
      1,
      '#ffb289',
    );
  for (const [x, y] of [
    [-43, -24],
    [36, -37],
    [-18, -46],
    [50, -8],
  ]) {
    if (small && y < -40) continue;
    rect(x0 + x - 2, y0 + y, 5, 1, '#fff9de');
    rect(x0 + x, y0 + y - 2, 1, 5, '#fff9de');
  }
  for (let i = 0; i < 3; i++) {
    const x = x0 - 46 + i * 9,
      y = y0 - 6 - i * 5 + (i % 2) * 8;
    rect(x, y, 2, 1, '#704563');
    rect(x + 2, y + 1, 1, 1, '#704563');
    rect(x + 3, y, 2, 1, '#704563');
  }
  gradient(horizon, h, ['#ffac80', '#cf7090', '#714576', '#392849']);
  for (let i = 0; i < w * 2; i++) {
    const y = horizon + rand() * (h - horizon),
      x = rand() * w;
    rect(
      x,
      y,
      1 + Math.floor(rand() * 10),
      1,
      Math.abs(x - x0) < rand() * 28 ? '#ffebac' : '#f9b8af55',
    );
  }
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
    const c = ['#d77988', '#92547b', '#573963'][layer],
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
  const dark = '#211931';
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
