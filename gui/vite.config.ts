import tailwindcss from '@tailwindcss/vite';
import react from '@vitejs/plugin-react';
import { defineConfig } from 'vite';

// Dev: http://localhost:3100, /api chuyển tới cầu nối gateway.py (mặc định cổng 8100).
// Bản build (dist/) do chính gateway.py phục vụ.
export default defineConfig({
  plugins: [tailwindcss(), react()],
  server: {
    proxy: { '/api': { target: process.env.GATEWAY_URL ?? 'http://127.0.0.1:8100', changeOrigin: true } },
  },
});
