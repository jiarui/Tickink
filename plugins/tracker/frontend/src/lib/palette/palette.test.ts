import { describe, expect, it } from 'vitest';
import { isPaletteKey, matchItems, type PaletteItem } from './palette';

const item = (key: string, label: string, extra: Partial<PaletteItem> = {}): PaletteItem => ({
  key,
  label,
  run: () => {},
  ...extra,
});

describe('matching palette items', () => {
  const items = [
    item('action:home', '首页'),
    item('view:table', '表格', { detail: '任务' }),
    item('collection:tasks', 'tasks'),
    item('doc:T-0042', '实现登录页', { alias: 'T-0042' }),
    item('doc:T-0007', '登录失败要锁定', { alias: 'T-0007' }),
  ];

  it('returns the registered order when the query is empty', () => {
    expect(matchItems(items, '').map((entry) => entry.key)).toEqual([
      'action:home',
      'view:table',
      'collection:tasks',
      'doc:T-0042',
      'doc:T-0007',
    ]);
  });

  it('filters by substring, ignoring case', () => {
    // 「登录」打头的那篇排前面。
    expect(matchItems(items, '登录').map((entry) => entry.key)).toEqual(['doc:T-0007', 'doc:T-0042']);
    expect(matchItems(items, 'TASKS').map((entry) => entry.key)).toEqual(['collection:tasks']);
    expect(matchItems(items, '没有的东西')).toEqual([]);
  });

  it('ranks items whose label starts with the query first', () => {
    const ranked = [
      item('doc:A', '重新读取'),
      item('doc:B', '点一下重新读取'),
      item('doc:C', '别的'),
    ];
    expect(matchItems(ranked, '重新').map((entry) => entry.key)).toEqual(['doc:A', 'doc:B']);
  });

  it('finds documents by their number through the alias', () => {
    expect(matchItems(items, 'T-0042').map((entry) => entry.key)).toEqual(['doc:T-0042']);
  });

  it('caps the list', () => {
    const many = Array.from({ length: 20 }, (_, at) => item('doc:' + at, '文档 ' + at));
    expect(matchItems(many, '文档', 12)).toHaveLength(12);
    expect(matchItems(many, '', 3)).toHaveLength(3);
  });
});

describe('the palette key', () => {
  const press = (parts: Partial<Parameters<typeof isPaletteKey>[0]>): boolean =>
    isPaletteKey({ key: 'k', ctrlKey: false, metaKey: false, altKey: false, shiftKey: false, ...parts });
  it('answers to Ctrl and ⌘, not to shifted or Alt combinations', () => {
    expect(press({ ctrlKey: true })).toBe(true);
    expect(press({ metaKey: true })).toBe(true);
    expect(press({ key: 'K', ctrlKey: true })).toBe(true);
    expect(press({})).toBe(false);
    expect(press({ shiftKey: true, ctrlKey: true })).toBe(false);
    expect(press({ altKey: true, ctrlKey: true })).toBe(false);
  });
});
