import { defineConfig } from 'vitest/config';
import { svelte } from '@sveltejs/vite-plugin-svelte';

// 构建产物直接写进 ../web：宿主把 plugins/tracker/web 整个目录挂在 /tracker/ 下。
export default defineConfig({
  base: '/tracker/',
  plugins: [svelte()],
  build: {
    outDir: '../web',
    emptyOutDir: true,
    // 目标浏览器都支持 modulepreload，不注入 polyfill，少一段脚本。
    modulePreload: { polyfill: false },
  },
  server: {
    // 引擎用 --no-open 跑着，开发时前端热更新，接口走代理。
    proxy: {
      '/api': 'http://127.0.0.1:7465',
      '/raw': 'http://127.0.0.1:7465',
    },
  },
  test: {
    environment: 'node',
    include: ['src/**/*.test.ts'],
  },
});
