import { describe, expect, it } from 'vitest';
import { optionsOf, relationParts, soleTargetOf, targetsOf } from './targets';

describe('the types a reference points at', () => {
  it('is the list when of is written, in the order written, and the holder otherwise', () => {
    expect(targetsOf({ of: ['task', 'milestone'] }, 'note')).toEqual(['task', 'milestone']);
    expect(targetsOf({ of: ['task'] }, 'note')).toEqual(['task']);
    expect(targetsOf({}, 'note')).toEqual(['note']);
    // 空列表和没写是一回事。
    expect(targetsOf({ of: [] }, 'note')).toEqual(['note']);
  });

  it('is a single type only when there is exactly one', () => {
    expect(soleTargetOf({ of: ['task'] }, 'note')).toBe('task');
    expect(soleTargetOf({}, 'note')).toBe('note');
    expect(soleTargetOf({ of: ['task', 'milestone'] }, 'note')).toBeUndefined();
  });

  it('takes the candidates from every pointed-to type, one type after another, without repeats', () => {
    const options = {
      get: (typeName: string) =>
        ({ task: [{ value: 'T-0001', label: 'One' }, { value: 'T-0002', label: 'Two' }], note: [{ value: 'T-0002', label: 'Two again' }, { value: 'N-0001', label: 'Note' }] })[
          typeName
        ] ?? [],
    };
    expect(optionsOf({ of: ['task', 'note'] }, 'x', options)).toEqual([
      { value: 'T-0001', label: 'One' },
      { value: 'T-0002', label: 'Two' },
      { value: 'N-0001', label: 'Note' },
    ]);
    // 没写 of 的只看文档自己的类型。
    expect(optionsOf({}, 'note', options)).toEqual([{ value: 'T-0002', label: 'Two again' }, { value: 'N-0001', label: 'Note' }]);
  });

  it('splits a relation written as <type>.<field>', () => {
    expect(relationParts('task.requirement')).toEqual({ holder: 'task', field: 'requirement' });
    expect(relationParts('task.@children')).toEqual({ holder: 'task', field: '@children' });
    expect(relationParts('task')).toBeUndefined();
    expect(relationParts('.field')).toBeUndefined();
    expect(relationParts('type.')).toBeUndefined();
  });
});
