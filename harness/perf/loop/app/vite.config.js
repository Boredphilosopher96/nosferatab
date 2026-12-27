import react from '@vitejs/plugin-react'
import { defineConfig } from 'vite'

const target = process.env.API ?? 'https://127.0.0.1:4443'

export default defineConfig({
  plugins: [react()],
  clearScreen: false,
  // On macOS Vite's watcher waits 100 ms before it tells of a change. See the README.
  server: { ...(process.env.FS_WATCH && { watch: { useFsEvents: false, usePolling: false } }), host: '127.0.0.1', strictPort: true, proxy: { '/api': { target, secure: false } } },
})
