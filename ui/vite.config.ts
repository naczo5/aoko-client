import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// The host serves the built bundle from `dist`. During development Tauri points the WebView at
// the dev server (`build.devUrl` in `tauri.conf.json`), so this config only has to produce a
// static bundle with a stable asset layout.
export default defineConfig({
  plugins: [react()],
  build: {
    outDir: 'dist',
    emptyOutDir: true,
    target: 'es2022',
    // One chunk: the window is a control panel, and a second request on first paint is a
    // visible flash on a WebView.
    rollupOptions: { output: { manualChunks: undefined } },
  },
  server: {
    // Tauri's dev URL. Fixed so the host and the dev server cannot disagree.
    port: 5173,
    strictPort: true,
  },
});
