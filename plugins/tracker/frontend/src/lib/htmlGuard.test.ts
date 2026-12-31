import { describe, expect, it } from 'vitest';

// 整个前端只允许一个 {@html} 入口：components/Preview.svelte，插入前必须过 DOMPurify.sanitize。
// 组件没有 DOM 级测试，这条线只能在源码文本上守：扫 src/ 下所有 .svelte 和非测试 .ts，
// 谁多写一处 {@html}、删掉消毒，或者换 innerHTML 这类写入口塞 HTML，这里直接失败。
const modules = {
  ...import.meta.glob('../**/*.svelte', { query: '?raw', eager: true }),
  ...import.meta.glob('../**/*.ts', { query: '?raw', eager: true }),
} as Record<string, unknown>;

// 路径统一成正斜杠，断言的结果不随平台变；夹具和测试文件自己不算源码。
const sources = Object.entries(modules)
  .filter(([path]) => !path.endsWith('.test.ts') && !path.includes('__fixtures__'))
  .map(([path, value]): [string, string] => {
    const text = typeof value === 'string' ? value : (value as { default: string }).default;
    return [path.replace(/\\/g, '/'), text];
  });

describe('htmlGuard', () => {
  it('整个前端只有 Preview.svelte 一处 {@html}，而且插入前过了 DOMPurify', () => {
    const withHtml = sources.filter(([, text]) => text.includes('{@html')).map(([path]) => path);
    expect(
      [...withHtml].sort(),
      `只允许 components/Preview.svelte 用 {@html}，出问题的有：${withHtml.join('、') || '（没有，Preview.svelte 反而不见了）'}`,
    ).toEqual(['../components/Preview.svelte']);

    const preview = sources.find(([path]) => path === '../components/Preview.svelte');
    if (preview === undefined) throw new Error('源码清单里没有 ../components/Preview.svelte');
    expect(preview[1], '../components/Preview.svelte 里的 HTML 没过 DOMPurify.sanitize').toContain('DOMPurify.sanitize(');
  });

  it('没有别的 DOM 写入口在塞 HTML', () => {
    const banned = ['innerHTML', 'outerHTML', 'insertAdjacentHTML(', 'document.write('];
    const offenders: string[] = [];
    for (const [path, text] of sources) {
      for (const token of banned) {
        if (text.includes(token)) offenders.push(`${path} 里出现了 ${token}`);
      }
    }
    expect(offenders, offenders.join('；')).toEqual([]);
  });
});
