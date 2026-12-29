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
    // 只听 IPv4 回环：Windows 上 localhost 先解析成 ::1，默认的监听会漏掉 127.0.0.1。
    host: '127.0.0.1',
    proxy: {
      // 引擎用 --no-open 跑着，开发时前端热更新，接口走代理。
      // 引擎的守卫要求写请求的 Origin 与 Host 同源；字符串写法会把 Host 换成引擎的地址，Origin 却还是页面的，
      // POST、PATCH 全会被拒，所以 /api 用对象写法把 Origin 也换成引擎的。
      '/api': {
        target: 'http://127.0.0.1:7465',
        changeOrigin: true,
        headers: { origin: 'http://127.0.0.1:7465' },
      },
      '/raw': 'http://127.0.0.1:7465',
    },
  },
  test: {
    environment: 'node',
    include: ['src/**/*.test.ts'],
  },
});
