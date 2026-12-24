import { describe, expect, it } from 'vitest';
import { canHaveChildren, parentOf } from './children';

describe('children of a document', () => {
  it('uses the capability the engine gives instead of parsing the id', () => {
    expect(canHaveChildren({ canHaveChildren: true })).toBe(true);
    expect(canHaveChildren({ canHaveChildren: false })).toBe(false);
  });

  it('reads the parent number the engine computed', () => {
    expect(parentOf({ parentNumber: '' })).toBeNull();
    expect(parentOf({ parentNumber: 'T-0001' })).toBe('T-0001');
    expect(parentOf({ parentNumber: 'REQ-001-002' })).toBe('REQ-001-002');
  });
});
