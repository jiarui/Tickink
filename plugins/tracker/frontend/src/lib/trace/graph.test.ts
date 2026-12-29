import { describe, expect, it } from 'vitest';
import type { FieldDef, RelationTrace, TypeDef } from '../api/types';
import { indexRelation, relationNamed, type RelationDef } from './graph';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
// 启用了 trace/v1 的类型：声明都在 extensions 里，照接口下发的样子。
const type = (name: string, fields: FieldDef[]): TypeDef => ({ name, label: name, valid: true, issues: [], fields, extensions: { semantics: 'trace/v1' } });

// 同种子的形状：任务落实需求、依赖任务，需求另有指向任务的相关字段。
const task = type('task', [
  field('state', { type: 'enum', values: ['todo', 'done'], extensions: { done: ['done'] } }),
  field('requirement', { type: 'ref', of: ['requirement'], extensions: { trace: 'derive' } }),
  field('depends', { type: 'refs', of: ['task'], extensions: { trace: 'depends' } }),
]);
const requirement = type('requirement', [
  field('state', { type: 'enum', values: ['draft', 'released'], extensions: { done: ['released'] } }),
  field('tasks', { type: 'refs', of: ['task'], symmetric: true }),
]);
const types = [task, requirement];

// “类型.字段”写的那条关系；读不到就是测试写错了。
const named = (key: string): RelationDef => {
  const def = relationNamed(key, types);
  if (def === undefined) throw new Error(`no relation is written as ${key}`);
  return def;
};

describe('the index of one relation', () => {
  it('is looked up by the document pointed at and by the holder, with what cannot be found', () => {
    // 响应里只有原始的邻接和断链：分布、名单和环都不在，由语义层在投影上算。
    const relation: RelationTrace = {
      relation: { type: 'task', field: 'depends', list: true, targetTypes: ['task'] },
      groups: [
        { id: 'T-0001', total: 2, holders: ['T-0002', 'T-0003'] },
        { id: 'T-0002', total: 1, holders: ['T-0003'] },
      ],
      missing: [{ id: 'T-0002', ref: 'T-0099' }],
    };
    const index = indexRelation(relation);
    expect(index.byTarget.get('T-0001')).toEqual(['T-0002', 'T-0003']);
    expect(index.byTarget.has('T-0004')).toBe(false);
    // 一个持有方指向的几篇按被指向的编号排：响应里没有字段里的顺序。
    expect(index.byHolder.get('T-0003')).toEqual(['T-0001', 'T-0002']);
    expect(index.missing.get('T-0002')).toEqual(['T-0099']);
    expect(index.missing.has('T-0001')).toBe(false);
    // 索引上没有名单：界面各处读语义层（lib/semantics）的结论。
    expect(Object.keys(index).sort()).toEqual(['byHolder', 'byTarget', 'missing']);
  });

  it('finds the relation written as <type>.<field> among the types', () => {
    // 关系写在持有方的哪个字段上、指向哪个类型：写了 of 是它，没写是字段所在的类型。
    expect(named('task.requirement')).toEqual({
      key: 'task.requirement',
      holder: 'task',
      field: 'requirement',
      targets: ['requirement'],
      list: false,
      symmetric: false,
      trace: 'derive',
    });
    expect(named('task.depends').targets).toEqual(['task']);
    // 两头互相看得见的相关字段：symmetric，不再是 trace 的取值。
    expect(named('requirement.tasks').symmetric).toBe(true);
    expect(named('requirement.tasks').trace).toBeUndefined();
    // 不是引用字段、类型或字段读不到、写法不对都是 undefined。
    expect(relationNamed('task.state', types)).toBeUndefined();
    expect(relationNamed('task.nope', types)).toBeUndefined();
    expect(relationNamed('note.requirement', types)).toBeUndefined();
    expect(relationNamed('task', types)).toBeUndefined();
  });
});
