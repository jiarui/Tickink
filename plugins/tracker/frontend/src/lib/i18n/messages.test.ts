import { describe, expect, it } from 'vitest';
import { ERROR_CODES, ISSUE_CODES, VIEW_CODES, type CodeParams } from './codes';
import { en } from './messages/en';
import { zhCN } from './messages/zh-CN';

type Table = Record<string, unknown>;

function flatten(table: Table, prefix = '', out = new Map<string, unknown>()): Map<string, unknown> {
  for (const [key, value] of Object.entries(table)) {
    const path = prefix === '' ? key : prefix + '.' + key;
    if (typeof value === 'object' && value !== null) flatten(value as Table, path, out);
    else out.set(path, value);
  }
  return out;
}

const zh = flatten(zhCN as unknown as Table);
const english = flatten(en as unknown as Table);

describe('message tables', () => {
  it('have the same keys in both languages', () => {
    expect([...english.keys()].sort()).toEqual([...zh.keys()].sort());
  });

  it('never contain an empty string', () => {
    for (const [key, value] of zh) {
      if (typeof value === 'string') expect(value.trim(), key).not.toBe('');
    }
    for (const [key, value] of english) {
      if (typeof value === 'string') expect(value.trim(), key).not.toBe('');
    }
  });

  it('use the same kind of value for the same key', () => {
    for (const [key, value] of zh) {
      expect(typeof english.get(key), key).toBe(typeof value);
    }
  });

  it('translate every error, issue and view code', () => {
    const params: CodeParams = {};
    for (const code of ERROR_CODES) {
      expect(zhCN.errors[code](params)).not.toBe('');
      expect(en.errors[code](params)).not.toBe('');
    }
    for (const code of ISSUE_CODES) {
      expect(zhCN.issues[code](params)).not.toBe('');
      expect(en.issues[code](params)).not.toBe('');
    }
    for (const code of VIEW_CODES) {
      expect(zhCN.views[code](params)).not.toBe('');
      expect(en.views[code](params)).not.toBe('');
    }
  });

  it('interpolate parameters', () => {
    expect(zhCN.errors.COLLECTION_NOT_FOUND({ collection: 'tasks' })).toContain('tasks');
    expect(en.issues.DOC_FIELD_REQUIRED({ field: 'title' })).toContain('title');
  });

  it('pluralise English counts with Intl.PluralRules', () => {
    expect(en.home.count(1)).toBe('1 document');
    expect(en.home.count(0)).toBe('0 documents');
    expect(en.home.count(2)).toBe('2 documents');
    expect(en.list.total(1)).toBe('1 document');
    expect(en.list.page(2, 1)).toBe('Page 2 · 1 document');
    expect(en.board.hiddenLane('Done', 1)).toContain('holds 1 document and is hidden');
    expect(en.board.hiddenLane('Done', 3)).toContain('holds 3 documents and is hidden');
  });

  it('format counts through Intl.NumberFormat in both tables', () => {
    expect(zhCN.home.count(1)).toBe('1 篇文档');
    expect(zhCN.home.count(12345)).toBe('12,345 篇文档');
    expect(zhCN.list.page(2, 30)).toBe('第 2 页 · 共 30 篇');
    expect(zhCN.board.hiddenLane('已完成', 12345)).toContain('“已完成”里有 12,345 篇文档');
    expect(en.board.conflictMany(['A', 'B'])).toContain('A, B');
    expect(zhCN.board.conflictMany(['甲', '乙'])).toContain('甲、乙');
  });

  it('pluralise the reminder about the state, and count through Intl in the new trace texts', () => {
    expect(en.doc.trace.stateButUnmet('Reached', 1)).toBe('The state is “Reached”, but 1 is not met');
    expect(en.doc.trace.stateButUnmet('Reached', 3)).toBe('The state is “Reached”, but 3 are not met');
    expect(zhCN.doc.trace.satisfied(5, 7)).toBe('满足 5/7');
    expect(zhCN.doc.trace.unjudged(12345)).toBe('未判 12,345');
    expect(en.matrix.unmet(2)).toBe('Not met 2');
  });
});
