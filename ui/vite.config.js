import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// The built files are compiled into the plugin binary and looked up by file name,
// so output names are fixed (no content hashes) and assets are never inlined.
export default defineConfig({
  plugins: [react()],
  base: './',
  server: { port: 5173, strictPort: true },
  build: {
    outDir: 'dist',
    emptyOutDir: true,
    assetsInlineLimit: 0,
    rollupOptions: {
      output: {
        entryFileNames: 'assets/[name].js',
        chunkFileNames: 'assets/[name].js',
        assetFileNames: 'assets/[name][extname]',
      },
    },
  },
});
