import { describe, expect, it } from 'vitest';
import { relativeRange } from './relative';

describe('relative date keywords', () => {
  it('expands overdue to everything before today, with no lower bound', () => {
    expect(relativeRange('overdue', '2026-12-31')).toEqual({ from: '', to: '2026-12-30' });
    expect(relativeRange('overdue', '2027-01-01')).toEqual({ from: '', to: '2026-12-31' });
  });

  it('expands today to today on both ends', () => {
    expect(relativeRange('today', '2026-12-31')).toEqual({ from: '2026-12-31', to: '2026-12-31' });
  });

  it('expands a week to today plus six days, so it includes today', () => {
    expect(relativeRange('week', '2026-12-31')).toEqual({ from: '2026-12-31', to: '2027-01-06' });
  });

  it('expands a month to the calendar month, leap years included', () => {
    expect(relativeRange('month', '2026-12-15')).toEqual({ from: '2026-12-01', to: '2026-12-31' });
    expect(relativeRange('month', '2028-02-03')).toEqual({ from: '2028-02-01', to: '2028-02-29' });
  });
});
