import { afterEach, describe, expect, it, vi } from 'vitest';
import { formatDate, formatDateTime, formatList, formatNumber } from './format';
import { counted } from '../i18n/plural';

describe('formatting', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('formats a date without shifting the day', () => {
    expect(formatDate('2026-12-05', 'en')).toContain('2026');
    expect(formatDate('2026-12-05', 'zh-CN')).toContain('2026');
    expect(formatDate('2026-12-05', 'en')).not.toContain('12-05');
  });

  it('keeps an unparseable value as it is', () => {
    expect(formatDate('下周三', 'zh-CN')).toBe('下周三');
    expect(formatDateTime('下周三', 'zh-CN')).toBe('下周三');
  });

  it('formats a UTC timestamp', () => {
    expect(formatDateTime('2026-12-05T10:00:00Z', 'en')).toContain('2026');
  });

  it('groups numbers by locale', () => {
    expect(formatNumber(1234, 'en')).toBe('1,234');
    expect(formatNumber(1234, 'zh-CN')).toBe('1,234');
  });

  it('builds one formatter per language and style, not one per call', () => {
    // 列表一页几十行、每行几个数字：格式器要是每次现建，渲染的时间就全花在建它上面。
    const numbers = vi.spyOn(Intl, 'NumberFormat');
    const dates = vi.spyOn(Intl, 'DateTimeFormat');
    const lists = vi.spyOn(Intl, 'ListFormat');
    const plurals = vi.spyOn(Intl, 'PluralRules');
    for (let i = 0; i < 50; i += 1) {
      formatNumber(i, 'fr');
      formatDate('2026-01-01', 'fr');
      formatDateTime('2026-01-01T10:00:00Z', 'fr');
      formatList(['a', 'b'], 'fr');
      counted(i, 'fr', 'one #', 'other #');
      formatNumber(i, 'de');
    }
    expect(numbers.mock.calls.filter((call) => call[0] === 'fr')).toHaveLength(1);
    expect(numbers.mock.calls.filter((call) => call[0] === 'de')).toHaveLength(1);
    expect(dates).toHaveBeenCalledTimes(2);
    expect(lists).toHaveBeenCalledTimes(1);
    expect(plurals).toHaveBeenCalledTimes(1);
    // 法文和德文的数字排法照各自的规矩来。
    expect(formatNumber(1234.5, 'fr')).toBe('1 234,5');
    expect(formatNumber(1234.5, 'de')).toBe('1.234,5');
  });

  it('joins a list by locale', () => {
    expect(formatList(['T-0001'], 'en')).toBe('T-0001');
    expect(formatList(['T-0001', 'T-0004'], 'zh-CN')).toBe('T-0001、T-0004');
    expect(formatList(['T-0001', 'T-0004'], 'en')).toBe('T-0001, T-0004');
  });
});
