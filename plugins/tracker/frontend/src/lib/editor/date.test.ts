import { describe, expect, it } from 'vitest';
import { isInsertDateKey, localDate } from './date';

describe('inserting today’s date', () => {
  it('writes the local calendar date the way date fields are written', () => {
    expect(localDate(new Date(2026, 11, 19, 9, 8, 7))).toBe('2026-12-19');
    expect(localDate(new Date(2026, 0, 5, 0, 5))).toBe('2026-01-05');
    // 刚过午夜和快到午夜都算本地的那一天。
    expect(localDate(new Date(2026, 11, 19, 23, 59))).toBe('2026-12-19');
  });

  it('answers to Ctrl+; and ⌘+;, but not while an input method is composing', () => {
    const pressed = (keys: Partial<Parameters<typeof isInsertDateKey>[0]>) =>
      isInsertDateKey({ key: ';', ctrlKey: false, metaKey: false, isComposing: false, ...keys });
    expect(pressed({ ctrlKey: true })).toBe(true);
    expect(pressed({ metaKey: true })).toBe(true);
    expect(pressed({})).toBe(false);
    expect(pressed({ ctrlKey: true, key: ':' })).toBe(false);
    expect(pressed({ ctrlKey: true, isComposing: true })).toBe(false);
  });
});
