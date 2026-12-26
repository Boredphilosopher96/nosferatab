import react from '@vitejs/plugin-react'
import { defineConfig } from 'vite'

const target = process.env.API ?? 'https://127.0.0.1:4443'

export default defineConfig({
  plugins: [react()],
  clearScreen: false,
  server: { host: '127.0.0.1', strictPort: true, proxy: { '/api': { target, secure: false } } },
})
