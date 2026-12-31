import { describe, expect, it } from 'vitest';
import { addDays, diffDays, endOfMonth, startOfMonth } from './calendar';

describe('day arithmetic on YYYY-MM-DD', () => {
  it('counts whole calendar days, across months, years and leap days', () => {
    expect(diffDays('2026-12-31', '2026-12-31')).toBe(0);
    expect(diffDays('2026-12-31', '2027-01-01')).toBe(1);
    expect(diffDays('2027-01-31', '2027-02-28')).toBe(28);
    expect(diffDays('2028-02-28', '2028-03-01')).toBe(2);
    expect(diffDays('2027-02-28', '2027-03-01')).toBe(1);
    expect(diffDays('2026-12-31', '2026-12-30')).toBe(-1);
  });

  it('gives nothing for text that is not a date field value', () => {
    expect(diffDays('2026-12-31', '2026-12-31T00:00:00Z')).toBeNull();
    expect(diffDays('yesterday', '2026-12-31')).toBeNull();
    expect(diffDays('2026-1-5', '2026-12-31')).toBeNull();
  });

  it('adds days across month and year boundaries, and backwards', () => {
    expect(addDays('2026-12-31', 1)).toBe('2027-01-01');
    expect(addDays('2027-01-31', 6)).toBe('2027-02-06');
    expect(addDays('2028-02-28', 1)).toBe('2028-02-29');
    expect(addDays('2027-03-01', -1)).toBe('2027-02-28');
    expect(addDays('2028-03-01', -1)).toBe('2028-02-29');
    expect(addDays('2027-01-01', -1)).toBe('2026-12-31');
    expect(addDays('nope', 1)).toBeNull();
  });

  it('finds the first and last day of the month, leap years included', () => {
    expect(startOfMonth('2026-12-15')).toBe('2026-12-01');
    expect(endOfMonth('2026-12-15')).toBe('2026-12-31');
    expect(endOfMonth('2027-02-10')).toBe('2027-02-28');
    expect(endOfMonth('2028-02-10')).toBe('2028-02-29');
    expect(startOfMonth('nope')).toBeNull();
    expect(endOfMonth('nope')).toBeNull();
  });
});
