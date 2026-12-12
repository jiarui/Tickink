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
});
