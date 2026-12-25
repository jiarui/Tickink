import { describe, expect, it } from 'vitest';
import type { FieldDef, RelationTrace, TypeDef } from '../api/types';
import { indexRelation, relationNamed, requestOf, type RelationDef } from './graph';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const type = (name: string, fields: FieldDef[]): TypeDef => ({ name, label: name, valid: true, issues: [], fields });

// 同种子的形状：任务落实需求、依赖任务，需求另有指向任务的相关字段。
const task = type('task', [
  field('state', { type: 'enum', role: 'lifecycle', values: ['todo', 'done'] }),
  field('requirement', { type: 'ref', of: ['requirement'], trace: 'derive' }),
  field('depends', { type: 'refs', of: ['task'], trace: 'depends' }),
]);
const requirement = type('requirement', [
  field('state', { type: 'enum', role: 'lifecycle', values: ['draft', 'released'] }),
  field('tasks', { type: 'refs', of: ['task'], trace: 'related' }),
]);
const types = [task, requirement];

// “类型.字段”写的那条关系；读不到就是测试写错了。
const named = (key: string): RelationDef => {
  const def = relationNamed(key, types);
  if (def === undefined) throw new Error(`no relation is written as ${key}`);
  return def;
};

describe('what a relation asks for', () => {
  it('asks for the distribution by the lifecycle field of the holder, and for cycles only on depends', () => {
    expect(requestOf(named('task.requirement'), types)).toEqual({ by: 'state' });
    expect(requestOf(named('task.depends'), types)).toEqual({ by: 'state', cycles: true });
    // 文件夹里的层级不落在字段上：没有分布可要，也没有环。
    const hierarchy: RelationDef = { key: 'leaf.@children', holder: 'leaf', field: '@children', targets: ['leaf'], list: true };
    expect(requestOf(hierarchy, types)).toEqual({});
    // 类型没有显式生命周期字段时不带 by，不拿别的枚举顶替。
    const note = type('note', [field('priority', { type: 'enum', values: ['low', 'high'] })]);
    const noteDef: RelationDef = { key: 'note.x', holder: 'note', field: 'x', targets: ['note'], list: false };
    expect(requestOf(noteDef, [note])).toEqual({});
  });
});

describe('the index of one relation', () => {
  it('is looked up by the document pointed at and by the holder, with what cannot be found and the cycles', () => {
    const relation: RelationTrace = {
      relation: { type: 'task', field: 'depends', list: true, targetTypes: ['task'], trace: 'depends' },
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
      unreferenced: ['T-0003', 'T-0004'],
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
    expect(index.unreferenced).toEqual(['T-0003', 'T-0004']);
  });

  it('finds the relation written as <type>.<field> among the types', () => {
    // 关系写在持有方的哪个字段上、指向哪个类型：写了 of 是它，没写是字段所在的类型。
    expect(named('task.requirement')).toEqual({
      key: 'task.requirement',
      holder: 'task',
      field: 'requirement',
      targets: ['requirement'],
      list: false,
      trace: 'derive',
    });
    expect(named('task.depends').targets).toEqual(['task']);
    // 不是引用字段、类型或字段读不到、写法不对都是 undefined。
    expect(relationNamed('task.state', types)).toBeUndefined();
    expect(relationNamed('task.nope', types)).toBeUndefined();
    expect(relationNamed('note.requirement', types)).toBeUndefined();
    expect(relationNamed('task', types)).toBeUndefined();
  });

  it('carries the holders whose condition is not met, and nothing when the response has none', () => {
    const base: RelationTrace = {
      relation: { type: 'work', field: 'waits', list: true, targetTypes: ['work'] },
      groups: [],
      unset: [],
      unreferenced: [],
      missing: [],
      cycles: [],
    };
    expect(indexRelation(base).unmet).toBeUndefined();
    expect(indexRelation({ ...base, unmet: ['T-0004'] }).unmet).toEqual(['T-0004']);
  });
});
