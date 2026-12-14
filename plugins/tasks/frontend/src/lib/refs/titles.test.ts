import { describe, expect, it } from 'vitest';
import { collectionsOfType, titleOf } from './titles';

describe('reference options', () => {
  it('finds the collections that belong to a type', () => {
    const collections = [
      { name: 'tasks', type: 'task' },
      { name: 'wqar/tasks', type: 'task' },
      { name: 'milestones', type: 'milestone' },
    ];
    expect(collectionsOfType(collections, 'task')).toEqual(['tasks', 'wqar/tasks']);
    expect(collectionsOfType(collections, 'nope')).toEqual([]);
    expect(collectionsOfType(null, 'task')).toEqual([]);
    expect(collectionsOfType(undefined, 'task')).toEqual([]);
  });

  it('resolves only the numbers it has a title for', () => {
    const title = titleOf([
      { value: 'M-0001', label: 'Release 1.0' },
      { value: 'M-0002', label: 'eADL support' },
    ]);
    expect(title('M-0002')).toBe('eADL support');
    expect(title('M-9999')).toBeUndefined();
  });
});
