import { describe, expect, it } from 'vitest';
import { continueList, isBoldKey, isItalicKey, isPlainUrl, linkSelection, wrapWith } from './text';

const key = (parts: Partial<Parameters<typeof isBoldKey>[0]>): Parameters<typeof isBoldKey>[0] => ({
  key: 'b',
  ctrlKey: false,
  metaKey: false,
  altKey: false,
  isComposing: false,
  ...parts,
});

describe('bold and italic keys', () => {
  it('answer to Ctrl and ⌘, not to Alt or while composing', () => {
    expect(isBoldKey(key({ ctrlKey: true }))).toBe(true);
    expect(isBoldKey(key({ metaKey: true }))).toBe(true);
    expect(isBoldKey(key({ key: 'B', ctrlKey: true }))).toBe(true);
    expect(isBoldKey(key({ key: 'B' }))).toBe(false);
    expect(isBoldKey(key({ altKey: true, ctrlKey: true }))).toBe(false);
    expect(isBoldKey(key({ isComposing: true, ctrlKey: true }))).toBe(false);
    expect(isItalicKey(key({ key: 'i', ctrlKey: true }))).toBe(true);
    expect(isItalicKey(key({ key: 'i' }))).toBe(false);
  });
});

describe('wrapping with paired markers', () => {
  it('wraps the selected text and keeps it selected', () => {
    expect(wrapWith('登录失败后锁定', 0, 4, '**')).toEqual({ value: '**登录失败**后锁定', caret: 2, caretEnd: 6 });
  });

  it('inserts an empty pair when nothing is selected', () => {
    expect(wrapWith('ab', 1, 1, '*')).toEqual({ value: 'a**b', caret: 2, caretEnd: 2 });
  });

  it('unwraps when the selection is already wrapped', () => {
    expect(wrapWith('**登录失败**后锁定', 0, 8, '**')).toEqual({ value: '登录失败后锁定', caret: 0, caretEnd: 4 });
  });

  it('does not double-wrap when the neighbours already carry the marker', () => {
    expect(wrapWith('*ab*cd', 1, 3, '*')).toEqual({ value: '*ab*cd', caret: 1, caretEnd: 3 });
  });

  it('wraps a selection that merely starts with the marker', () => {
    expect(wrapWith('a*bc', 1, 4, '**')).toEqual({ value: 'a***bc**', caret: 3, caretEnd: 6 });
  });
});

describe('continuing lists on Enter', () => {
  it('continues a bullet with the same mark and indent', () => {
    expect(continueList('- 第一条', 5)).toEqual({ value: '- 第一条\n- ', caret: 8 });
  });

  it('continues an ordered item with the next number', () => {
    expect(continueList('3. 第三条', 6)).toEqual({ value: '3. 第三条\n4. ', caret: 10 });
    expect(continueList('2) 另一条', 6)?.value).toBe('2) 另一条\n3) ');
  });

  it('continues a task item as an unchecked one', () => {
    expect(continueList('- [x] 已验收', 9)).toEqual({ value: '- [x] 已验收\n- [ ] ', caret: 16 });
  });

  it('exits the list when the line holds nothing but the marker', () => {
    expect(continueList('- ', 2)).toEqual({ value: '', caret: 0 });
    expect(continueList('1. ', 3)).toEqual({ value: '', caret: 0 });
    expect(continueList('前文\n- ', 6)).toEqual({ value: '前文\n', caret: 3 });
  });

  it('splits the line when the caret is in the middle', () => {
    expect(continueList('- 前半后半', 4)).toEqual({ value: '- 前半\n- 后半', caret: 7 });
  });

  it('returns null for plain text', () => {
    expect(continueList('一段文字', 4)).toBeNull();
    expect(continueList('', 0)).toBeNull();
    // 减号后面没有空格的不是列表项。
    expect(continueList('-x', 2)).toBeNull();
  });
});

describe('pasting an address over a selection', () => {
  it('recognises bare http(s) addresses', () => {
    expect(isPlainUrl('https://example.com/a?b=1')).toBe(true);
    expect(isPlainUrl('http://example.com')).toBe(true);
    expect(isPlainUrl('  https://example.com  ')).toBe(true);
    expect(isPlainUrl('ftp://example.com')).toBe(false);
    expect(isPlainUrl('https://example.com 然后')).toBe(false);
    expect(isPlainUrl('看这个 https://example.com')).toBe(false);
  });

  it('wraps the selection into a link with the pasted address', () => {
    expect(linkSelection('登录失败后锁定', 0, 4, 'https://example.com')).toEqual({
      value: '[登录失败](https://example.com)后锁定',
      caret: 27,
    });
  });

  it('refuses when nothing is selected or the text carries brackets', () => {
    expect(linkSelection('abc', 1, 1, 'https://example.com')).toBeNull();
    expect(linkSelection('a[b]c', 0, 5, 'https://example.com')).toBeNull();
  });
});
