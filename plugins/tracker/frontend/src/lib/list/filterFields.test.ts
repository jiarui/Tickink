import { describe, expect, it } from 'vitest';
import type { Facets, FieldDef, TypeDef } from '../api/types';
import { filterRows } from './filterFields';

function field(name: string, type: FieldDef['type'], patch: Partial<FieldDef> = {}): FieldDef {
  return { name, type, required: false, label: name, ...patch };
}

function typeOf(fields: FieldDef[]): TypeDef {
  return {
    name: 'task',
    label: 'Task',
    valid: true,
    issues: [],
    sections: [],
    extensions: {},
    extensionLines: {},
    fields,
  } as unknown as TypeDef;
}

function facetsOf(fields: { field: string; values?: { value: string; count: number }[] }[]): Facets {
  return {
    total: 0,
    tags: [],
    fields: fields.map((item) => ({ field: item.field, values: item.values ?? [], unset: 0 })),
  };
}

function kinds(type: TypeDef | null, facets: Facets | null, hiddenField?: string): string[] {
  return filterRows(type, facets, hiddenField).map((row) => `${row.kind}:${row.field.name}`);
}

describe('filterRows', () => {
  const taskType = typeOf([
    field('title', 'string'),
    field('state', 'enum', { values: ['todo', 'done'] }),
    field('priority', 'enum', { values: ['low', 'high'] }),
    field('due', 'date'),
    field('assignee', 'strings'),
    field('milestone', 'ref', { of: ['milestone'] }),
    field('tagfree', 'ref'),
  ]);

  it('enum and date rows come out even before facets arrive', () => {
    expect(kinds(taskType, null)).toEqual([
      'values:state',
      'values:priority',
      'dates:due',
    ]);
  });

  it('a strings field with aggregated values gets a values row', () => {
    const facets = facetsOf([{ field: 'assignee', values: [{ value: 'alice', count: 3 }] }]);
    expect(kinds(taskType, facets)).toContain('values:assignee');
  });

  it('a strings field without aggregated values degrades to a text row, in an empty library and over the cap alike', () => {
    const empty = facetsOf([{ field: 'assignee' }]);
    expect(kinds(taskType, empty)).toContain('text:assignee');
    const overCap = facetsOf([]);
    expect(kinds(taskType, overCap)).toContain('text:assignee');
  });

  it('the title never gets a text row: it has its own search box', () => {
    expect(kinds(taskType, facetsOf([]))).not.toContain('text:title');
  });

  it('a ref field keeps its three shapes: values, search-then-pick over the cap, and absent when merely unset', () => {
    const withValues = facetsOf([{ field: 'milestone', values: [{ value: 'M-0001', count: 2 }] }]);
    expect(kinds(taskType, withValues)).toContain('values:milestone');

    const overCap = facetsOf([]);
    expect(kinds(taskType, overCap)).toContain('pick:milestone');

    const unset = facetsOf([{ field: 'milestone' }]);
    expect(kinds(taskType, unset)).not.toContain('values:milestone');
    expect(kinds(taskType, unset)).not.toContain('pick:milestone');
  });

  it('a ref field without declared targets never gets a pick row, but keeps values when it has them', () => {
    const withValues = facetsOf([{ field: 'tagfree', values: [{ value: 'T-0001', count: 1 }] }]);
    expect(kinds(taskType, withValues)).toContain('values:tagfree');
    expect(kinds(taskType, facetsOf([]))).not.toContain('pick:tagfree');
  });

  it('the board groupBy field is hidden', () => {
    expect(kinds(taskType, null, 'state')).not.toContain('values:state');
  });

  it('a judgment sentence field never becomes a wall of value chips', () => {
    const judged = typeOf([
      ...taskType.fields,
      field('condition', 'string', { extensions: { judgment: true } }),
    ]);
    judged.extensions = { semantics: 'trace/v1' };
    const facets = facetsOf([
      { field: 'condition', values: [{ value: 'all task state in done', count: 12 }] },
    ]);
    expect(kinds(judged, facets)).not.toContain('values:condition');
    expect(kinds(judged, facets)).not.toContain('text:condition');
  });
});
