import { describe, expect, it } from 'vitest';
import type { FieldDef, RelationTrace, TypeDef } from '../api/types';
import { childrenField, indexRelation, relationNamed, relationsOf, requestOf } from './graph';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const type = (name: string, fields: FieldDef[]): TypeDef => ({ name, label: name, valid: true, issues: [], fields });

// 同种子的形状：任务落实需求、依赖任务，需求另有指向任务的相关字段；备注带着一个不写 of 的引用。
const task = type('task', [
  field('state', { type: 'enum', values: ['todo', 'done'] }),
  field('requirement', { type: 'ref', of: 'requirement', trace: 'derive' }),
  field('depends', { type: 'refs', of: 'task', trace: 'depends' }),
]);
const requirement = type('requirement', [
  field('state', { type: 'enum', values: ['draft', 'released'] }),
  field('tasks', { type: 'refs', of: 'task', trace: 'related' }),
]);
const note = type('note', [field('sibling', { type: 'ref' })]);
const leaf = type('leaf', [field('title', { type: 'string' })]);
const types = [task, requirement, note, leaf];
const keysOf = (typeName: string): string[] => relationsOf(typeName, types).map((def) => def.key);

describe('the relations that touch a type', () => {
  it('lists its own reference fields, the fields of other types pointing at it, and the folder hierarchy, each once', () => {
    expect(keysOf('task')).toEqual([
      'task.requirement',
      'task.depends',
      'requirement.tasks',
      'task.@children',
    ]);
    expect(keysOf('requirement')).toEqual(['requirement.tasks', 'task.requirement', 'requirement.@children']);
    // 没有任何引用字段的类型只剩文件夹里的层级。
    expect(keysOf('leaf')).toEqual(['leaf.@children']);
    // 没写 of 的引用指向自己所在的类型：连不上别的类型。
    expect(keysOf('note')).toEqual(['note.sibling', 'note.@children']);
    expect(relationsOf('nope', types)).toEqual([]);
  });

  it('tells where a relation is written and what it points at', () => {
    const [own, inbound, hierarchy] = relationsOf('requirement', types);
    expect(own).toEqual({
      key: 'requirement.tasks',
      holder: 'requirement',
      field: 'tasks',
      target: 'task',
      list: true,
      trace: 'related',
    });
    expect(inbound?.target).toBe('requirement');
    expect(inbound?.list).toBe(false);
    expect(hierarchy).toEqual({
      key: 'requirement.@children',
      holder: 'requirement',
      field: childrenField,
      target: 'requirement',
      list: true,
    });
  });

  it('asks for the distribution by the first enum field of the holder, and for cycles only on depends', () => {
    expect(requestOf(relationsOf('task', types)[0], types)).toEqual({ by: 'state' });
    expect(requestOf(relationsOf('task', types)[1], types)).toEqual({ by: 'state', cycles: true });
    expect(requestOf(relationsOf('leaf', types)[0], types)).toEqual({});
  });
});

describe('the index of one relation', () => {
  it('is looked up by the document pointed at and by the holder, with what cannot be found and the cycles', () => {
    const relation: RelationTrace = {
      relation: { type: 'task', field: 'depends', list: true, targetType: 'task', trace: 'depends' },
      groups: [
        {
          id: 'T-0001',
          total: 2,
          holders: ['T-0002', 'T-0003'],
          distribution: { field: 'state', values: [{ value: 'todo', count: 1 }, { value: 'done', count: 1 }], unset: 0 },
        },
        { id: 'T-0002', total: 1, holders: ['T-0003'] },
      ],
      unset: ['T-0004'],
      uncovered: ['T-0003', 'T-0004'],
      missing: [{ id: 'T-0002', ref: 'T-0099' }],
      cycles: [{ members: ['T-0001', 'T-0002'], path: ['T-0001', 'T-0002', 'T-0001'] }],
    };
    const index = indexRelation(relation);
    expect(index.byTarget.get('T-0001')).toEqual(['T-0002', 'T-0003']);
    expect(index.byTarget.has('T-0004')).toBe(false);
    // 一个持有方指向的几篇按被指向的编号排：响应里没有字段里的顺序。
    expect(index.byHolder.get('T-0003')).toEqual(['T-0001', 'T-0002']);
    expect(index.missing.get('T-0002')).toEqual(['T-0099']);
    expect(index.distributions.get('T-0001')).toEqual(relation.groups[0].distribution);
    expect(index.distributions.has('T-0002')).toBe(false);
    expect(index.cycles).toEqual(relation.cycles);
    // 字段没设置的，和没有任何文档指向的，照响应里的给。
    expect(index.unset).toEqual(['T-0004']);
    expect(index.uncovered).toEqual(['T-0003', 'T-0004']);
  });

  it('finds the relation written as <type>.<field> among the types', () => {
    const types: TypeDef[] = [
      { name: 'task', label: 'Task', valid: true, issues: [], fields: [
        { name: 'title', type: 'string', required: true, label: 'Title' },
        { name: 'requirement', type: 'ref', required: false, label: 'Requirement', of: 'requirement', trace: 'derive' },
      ] },
    ];
    expect(relationNamed('task.requirement', types)).toEqual(relationsOf('task', types)[0]);
    // 不是引用字段、类型或字段读不到、写法不对都是 undefined。
    expect(relationNamed('task.state', types)).toBeUndefined();
    expect(relationNamed('task.nope', types)).toBeUndefined();
    expect(relationNamed('note.requirement', types)).toBeUndefined();
    expect(relationNamed('task', types)).toBeUndefined();
  });
});
