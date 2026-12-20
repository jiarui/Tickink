import { describe, expect, it } from 'vitest';
import { formatDate, formatDateTime, formatList, formatNumber } from './format';

describe('formatting', () => {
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

  it('joins a list by locale', () => {
    expect(formatList(['T-0001'], 'en')).toBe('T-0001');
    expect(formatList(['T-0001', 'T-0004'], 'zh-CN')).toBe('T-0001、T-0004');
    expect(formatList(['T-0001', 'T-0004'], 'en')).toBe('T-0001, T-0004');
  });
});
