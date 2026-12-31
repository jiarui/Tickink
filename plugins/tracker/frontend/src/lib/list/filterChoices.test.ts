import { describe, expect, it } from 'vitest';
import type { FieldDef } from '../api/types';
import type { FilterChoice } from './filterChoices';
import { defaultFilterLimit, filterChoices, filterLimitOf, tagChipLimit, usesPicker } from './filterChoices';

function choice(display: string, value?: string): FilterChoice {
  return { key: 'value:' + display, display, value, count: 1, active: false, pick: () => {} };
}

function field(extensions?: Record<string, unknown>): Pick<FieldDef, 'extensions'> {
  return { extensions: extensions as FieldDef['extensions'] };
}

describe('filterLimitOf', () => {
  it('defaults to never collapsing when the key is absent or malformed', () => {
    expect(filterLimitOf(field())).toBe(defaultFilterLimit);
    expect(filterLimitOf(field())).toBe(-1);
    expect(filterLimitOf(field({ filter: '6' }))).toBe(-1);
    expect(filterLimitOf(field({ filter: 1.5 }))).toBe(-1);
    expect(filterLimitOf(field({ filter: true }))).toBe(-1);
    expect(filterLimitOf(field({ filter: null }))).toBe(-1);
    expect(filterLimitOf(field({ filter: -2 }))).toBe(-1);
  });

  it('keeps every non-negative integer, including 0 and -1', () => {
    expect(filterLimitOf(field({ filter: 0 }))).toBe(0);
    expect(filterLimitOf(field({ filter: 6 }))).toBe(6);
    expect(filterLimitOf(field({ filter: -1 }))).toBe(-1);
  });
});

describe('usesPicker', () => {
  const make = (n: number) => Array.from({ length: n }, (_, i) => choice('v' + i));

  it('never collapses at -1', () => {
    expect(usesPicker(make(100), -1)).toBe(false);
  });

  it('always collapses a non-empty row at 0', () => {
    expect(usesPicker([], 0)).toBe(false);
    expect(usesPicker(make(1), 0)).toBe(true);
  });

  it('collapses only past the limit', () => {
    expect(usesPicker(make(6), 6)).toBe(false);
    expect(usesPicker(make(7), 6)).toBe(true);
  });

  it('uses the built-in tag row threshold', () => {
    expect(usesPicker(make(tagChipLimit), tagChipLimit)).toBe(false);
    expect(usesPicker(make(tagChipLimit + 1), tagChipLimit)).toBe(true);
  });
});

describe('filterChoices', () => {
  it('returns every choice in order when the query is blank', () => {
    const choices = [choice('甲'), choice('乙')];
    expect(filterChoices(choices, '')).toBe(choices);
    expect(filterChoices(choices, '  ')).toBe(choices);
  });

  it('matches labels case-insensitively, trimmed', () => {
    const choices = [choice('Alpha'), choice('beta'), choice('Gamma')];
    expect(filterChoices(choices, '  BET ').map((item) => item.display)).toEqual(['beta']);
  });

  it('also matches the raw value behind the label', () => {
    const choices = [choice('需求评审', 'REQ-001'), choice('设计评审', 'REQ-002')];
    expect(filterChoices(choices, 'req-002').map((item) => item.value)).toEqual(['REQ-002']);
  });

  it('returns an empty list when nothing matches', () => {
    expect(filterChoices([choice('甲')], '丙')).toEqual([]);
  });
});
