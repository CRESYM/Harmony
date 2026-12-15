import { defineConfig } from 'vite'
import react from '@vitejs/plugin-react'

// The GUI talks to the Python server (python -m harmony gui, port 8765).
// `npm run dev` proxies /api there; `npm run build` writes gui/dist, which the
// server serves directly.
export default defineConfig({
  plugins: [react()],
  base: './',
  build: { chunkSizeWarningLimit: 800 },
  server: {
    proxy: { '/api': 'http://127.0.0.1:8765' },
    fs: { allow: ['..'] },
  },
})
