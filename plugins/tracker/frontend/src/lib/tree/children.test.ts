import { describe, expect, it } from 'vitest';
import { canHaveChildren, parentOf } from './children';

const plain = { idPrefix: 'T', idWidth: 4, idFormat: ['prefix', 'number'] };
const nested = { idPrefix: 'REQ', idWidth: 3, idFormat: ['prefix', 'folder', 'number'] };

describe('children of a document', () => {
  it('only numbered documents can have children', () => {
    expect(canHaveChildren({ id: 'T-0001' })).toBe(true);
    expect(canHaveChildren({ id: 'REQ-SYS-SW-SECURITY-001' })).toBe(true);
    expect(canHaveChildren({ id: '~tasks/会议记录.md' })).toBe(false);
  });

  it('finds the parent from the folder the document sits in', () => {
    expect(parentOf({ folder: '' }, plain)).toBeNull();
    expect(parentOf({ folder: 'T-0001' }, plain)).toBe('T-0001');
    // 子项的子项：只认紧挨着的那一层。
    expect(parentOf({ folder: 'T-0001/T-0002' }, plain)).toBe('T-0002');
    // 普通的分组文件夹不是谁的编号。
    expect(parentOf({ folder: '官网改版' }, plain)).toBeNull();
    expect(parentOf({ folder: '官网改版/T-0003' }, plain)).toBe('T-0003');
  });

  it('follows the numbering style of the collection', () => {
    expect(parentOf({ folder: 'REQ-001' }, nested)).toBe('REQ-001');
    expect(parentOf({ folder: 'REQ-001/REQ-001-002' }, nested)).toBe('REQ-001-002');
    // 进了编号的分组文件夹（SYS/SW/SECURITY）不是上级。
    expect(parentOf({ folder: 'SYS/SW/SECURITY' }, nested)).toBeNull();
    // 同一个文件夹名，换个编号方式就不再像编号。
    expect(parentOf({ folder: 'SYS/SW/SECURITY' }, plain)).toBeNull();
    expect(parentOf({ folder: 'REQ-001' }, { idPrefix: 'T', idWidth: 4, idFormat: plain.idFormat })).toBeNull();
  });
});
