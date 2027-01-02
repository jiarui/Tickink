import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import type { Semantics } from '../semantics/evaluate';
import { parseListState, withExpansion } from '../state/listState';
import { derivedColumns, derivedTableView, effectiveTypes, fieldAgreement, impliedTypes, isSortableAcross, scopeTypes, withDerivedTable } from './scope';

function field(name: string, type: FieldDef['type'], patch: Partial<FieldDef> = {}): FieldDef {
  return { name, type, required: false, label: name, ...patch };
}

function typeOf(name: string, fields: FieldDef[]): TypeDef {
  return { name, label: name.toUpperCase(), valid: true, issues: [], fields } as unknown as TypeDef;
}

const task = typeOf('task', [
  field('title', 'string'),
  field('state', 'enum', { values: ['todo', 'done'] }),
  field('project', 'ref', { of: ['project'] }),
  field('due', 'date'),
]);
const report = typeOf('report', [
  field('title', 'string'),
  field('state', 'enum', { values: ['open', 'closed'] }),
  field('project', 'ref', { of: ['project'] }),
  field('author', 'strings'),
  field('due', 'date'),
]);
const note = typeOf('note', [field('title', 'string'), field('due', 'string')]);
const types = [task, report, note];

// 两个任务集合、一个问题报告集合、一个备注集合；project 类型定义了却没有集合。
const collections = [
  { name: 'archive', type: 'task' },
  { name: 'notes', type: 'note' },
  { name: 'reports', type: 'report' },
  { name: 'tasks', type: 'task' },
];

describe('the types of a scope', () => {
  it('is the one type of the collection, or every type with a collection in collection order', () => {
    expect(scopeTypes(parseListState('?col=reports'), collections, types).map((item) => item.name)).toEqual(['report']);
    expect(scopeTypes(parseListState('?q=x'), collections, types).map((item) => item.name)).toEqual(['task', 'note', 'report']);
    // 类型读不到的集合不出类型。
    expect(scopeTypes(parseListState('?col=nope'), collections, types)).toEqual([]);
  });

  it('drops the types that lack a condition field, but not for conditions on id, folder and tags', () => {
    const state = parseListState('?in.project=P-0001&in.id=T-0001&folder=sub&in.tags=x');
    expect(effectiveTypes(state, collections, types, null).map((item) => item.name)).toEqual(['task', 'report']);
    expect(effectiveTypes(parseListState('?unset.author=1'), collections, types, null).map((item) => item.name)).toEqual(['report']);
    // due 在备注里是字符串但字段在：条件合法与否是引擎的事，这里只看有没有这个字段。
    expect(effectiveTypes(parseListState('?from.due=2026-01-01'), collections, types, null).map((item) => item.name)).toEqual([
      'task',
      'note',
      'report',
    ]);
  });

  it('narrows to the types an expansion implies: targets forward, the holder backward, both for children', () => {
    const base = parseListState('?q=');
    expect(impliedTypes(withExpansion(base, 'task.project', { forward: ['P-0001'] }), types, null)).toEqual(['project']);
    expect(impliedTypes(withExpansion(base, 'task.project', { reverse: ['P-0001'] }), types, null)).toEqual(['task']);
    expect(impliedTypes(withExpansion(base, 'task.project', { forward: ['P-0001'], reverse: ['P-0001'] }), types, null)).toEqual([
      'project',
      'task',
    ]);
    expect(impliedTypes(withExpansion(base, 'task.@children', { reverse: ['T-0001'] }), types, null)).toEqual(['task']);
    // 正文链接不限类型；写法不对的类型什么都不隐含。
    expect(impliedTypes(withExpansion(base, '@links', { reverse: ['T-0001'] }), types, null)).toEqual([]);
    expect(impliedTypes(withExpansion(base, 'nope.project', { reverse: ['P-0001'] }), types, null)).toEqual([]);
    // 范围里没有的类型（没有集合）隐含了也不算。
    expect(effectiveTypes(withExpansion(base, 'task.project', { forward: ['P-0001'] }), collections, types, null)).toEqual([]);
  });

  it('takes the targets of semantic conditions from the semantics of this round', () => {
    const semantics = {
      filterTargets: (kind: string, target: string) => (kind === 'unmet' && target === 'report' ? ['report'] : []),
    } as unknown as Semantics;
    const state = parseListState('?unmet.report=1');
    expect(impliedTypes(state, types, semantics)).toEqual(['report']);
    expect(impliedTypes(state, types, null)).toEqual([]);
    expect(effectiveTypes(state, collections, types, semantics).map((item) => item.name)).toEqual(['report']);
  });
});

describe('whether a field is the same field across the types of a scope', () => {
  it('reads absent, partial, conflict, display and ordered', () => {
    expect(fieldAgreement('title', types)).toBe('ordered');
    expect(fieldAgreement('state', types)).toBe('partial');
    expect(fieldAgreement('state', [task, report])).toBe('display');
    expect(fieldAgreement('due', [task, report])).toBe('ordered');
    expect(fieldAgreement('due', [task, note])).toBe('conflict');
    expect(fieldAgreement('due', [task, report, note])).toBe('conflict');
    expect(fieldAgreement('author', types)).toBe('partial');
    expect(fieldAgreement('nope', types)).toBe('absent');
    expect(fieldAgreement('title', [])).toBe('absent');
  });
});

describe('the derived table', () => {
  it('has id, type when the scope spans several types, title, then the dense fields in first-appearance order', () => {
    expect(derivedColumns([task])).toEqual(['id', 'title', 'state', 'project', 'due']);
    expect(derivedColumns([task, report])).toEqual(['id', 'type', 'title', 'state', 'project', 'due']);
    // 备注的 due 是字符串：三种类型在一起时这一列对不上，不列。
    expect(derivedColumns(types)).toEqual(['id', 'type', 'title']);
    expect(derivedColumns([])).toEqual(['id', 'title']);
    expect(derivedTableView([task, report], 'Table')).toEqual({
      type: 'table',
      id: 'table',
      name: 'Table',
      columns: ['id', 'type', 'title', 'state', 'project', 'due'],
      sort: [],
    });
  });

  it('is the only view when nothing configured is usable, and is appended when the configured views have no table', () => {
    const kanban = { type: 'kanban' as const, id: 'board', name: 'Board', sort: [], groupBy: 'state', groupKind: 'enum' as const, order: [], show: [], colors: {}, lanes: {}, other: {} };
    expect(withDerivedTable([], task, 'Table').map((view) => view.id)).toEqual(['table']);
    expect(withDerivedTable([kanban], task, 'Table').map((view) => view.id)).toEqual(['board', 'table']);
    // 已经有表格视图，或者配置占了 table 这个 id，就不追加。
    const table = { type: 'table' as const, id: 'grid', name: 'Grid', sort: [], columns: ['id'] };
    expect(withDerivedTable([table], task, 'Table').map((view) => view.id)).toEqual(['grid']);
    expect(withDerivedTable([{ ...kanban, id: 'table' }], task, 'Table').map((view) => view.id)).toEqual(['table']);
  });
});

describe('sorting across the types of a scope', () => {
  it('follows the engine: id and folder always, tags and type never, a field only when it is the same field everywhere and not a list', () => {
    expect(isSortableAcross('id', types)).toBe(true);
    expect(isSortableAcross('folder', types)).toBe(true);
    expect(isSortableAcross('tags', types)).toBe(false);
    expect(isSortableAcross('type', [task, report])).toBe(false);
    expect(isSortableAcross('title', types)).toBe(true);
    // 取值表不同的枚举没有共同的顺序。
    expect(isSortableAcross('state', [task, report])).toBe(false);
    expect(isSortableAcross('state', [task])).toBe(true);
    expect(isSortableAcross('state', types)).toBe(false);
    expect(isSortableAcross('author', [task, report])).toBe(false);
    expect(isSortableAcross('due', [task, note])).toBe(false);
    expect(isSortableAcross('due', [task, report])).toBe(true);
    expect(isSortableAcross('nope', [task])).toBe(false);
  });
});
