import { describe, expect, it } from 'vitest';
import type { ExtensionValue, FieldDef, TypeDef } from '../api/types';
import {
  doneValuesOf,
  droppedValuesOf,
  isEnabled,
  judgmentFieldOf,
  lifecycleFieldOf,
  readDeclarations,
  traceKindOf,
} from './declare';

// 手拼一个类型：字段写成“名字: 种类”，extensions 和行号另给。启不启用看 semantics。
function typeOf(
  name: string,
  fields: Record<string, Partial<FieldDef> & { extensions?: Record<string, ExtensionValue>; extensionLines?: Record<string, number> }>,
  options: { enabled?: boolean; semanticsLine?: number; issues?: TypeDef['issues'] } = {},
): TypeDef {
  const enabled = options.enabled ?? true;
  return {
    name,
    label: name,
    valid: true,
    file: `types/${name}.yaml`,
    issues: options.issues ?? [],
    extensions: enabled ? { semantics: 'trace/v1' } : {},
    extensionLines: enabled && options.semanticsLine !== undefined ? { semantics: options.semanticsLine } : {},
    fields: Object.entries(fields).map(([fieldName, field]) => ({
      name: fieldName,
      label: fieldName,
      required: false,
      symmetric: false,
      type: 'string',
      ...field,
      extensions: field.extensions ?? {},
      extensionLines: field.extensionLines ?? {},
    })),
  };
}

const codes = (types: TypeDef[]): string[] => readDeclarations(types).issues.map((issue) => issue.code);

describe('trace/v1 declarations are read fail-closed', () => {
  it('a type without semantics: trace/v1 is not enabled and its semantic keys are ignored, with one warning', () => {
    const task = typeOf(
      'task',
      {
        state: { type: 'enum', values: ['todo', 'done'], extensions: { done: ['done'] }, extensionLines: { done: 7 } },
        depends: { type: 'refs', of: ['task'], extensions: { trace: 'depends' }, extensionLines: { trace: 9 } },
        condition: { extensions: { judgment: true } },
      },
      { enabled: false },
    );
    expect(isEnabled(task)).toBe(false);
    expect(lifecycleFieldOf(task)).toBeUndefined();
    expect(doneValuesOf(task, task.fields[0])).toBeUndefined();
    expect(traceKindOf(task, task.fields[1])).toBeUndefined();
    expect(judgmentFieldOf(task)).toBeUndefined();
    const decl = readDeclarations([task]);
    expect(decl.byName.get('task')?.enabled).toBe(false);
    // 一条提醒指到第一个写了的键，带上全部写了语义键的字段。
    expect(decl.issues).toHaveLength(1);
    expect(decl.issues[0]).toMatchObject({ code: 'TYPE_SEMANTICS_MISSING', file: 'types/task.yaml', line: 7, params: { type: 'task', fields: 'state, depends, condition' } });
  });

  it('another semantics version name is the same as not declaring it, and the warning points at that line', () => {
    const task = typeOf('task', { state: { type: 'enum', values: ['a'], extensions: { done: ['a'] }, extensionLines: { done: 4 } } }, { semanticsLine: 2 });
    task.extensions = { semantics: 'trace/v2' };
    task.extensionLines = { semantics: 2 };
    const decl = readDeclarations([task]);
    expect(decl.byName.get('task')?.enabled).toBe(false);
    expect(decl.issues[0]).toMatchObject({ code: 'TYPE_SEMANTICS_MISSING', line: 2 });
  });

  it('a type without semantic keys stays silent even when not enabled', () => {
    expect(codes([typeOf('note', { title: {} }, { enabled: false })])).toEqual([]);
  });

  it('trace accepts the three business kinds on reference fields only', () => {
    const ok = typeOf('task', {
      a: { type: 'ref', of: ['task'], extensions: { trace: 'derive' } },
      b: { type: 'refs', of: ['task'], extensions: { trace: 'depends' } },
      c: { type: 'ref', of: ['task'], extensions: { trace: 'affects' } },
    });
    expect(ok.fields.map((field) => traceKindOf(ok, field))).toEqual(['derive', 'depends', 'affects']);
    const bad = typeOf('task', {
      related: { type: 'ref', of: ['task'], extensions: { trace: 'related' }, extensionLines: { trace: 3 } },
      text: { extensions: { trace: 'depends' }, extensionLines: { trace: 4 } },
      empty: { type: 'ref', of: ['task'], extensions: { trace: null } },
    });
    expect(bad.fields.map((field) => traceKindOf(bad, field))).toEqual([undefined, undefined, undefined]);
    const decl = readDeclarations([bad]);
    expect(decl.issues.map((issue) => [issue.code, issue.line, issue.params.field])).toEqual([
      ['TYPE_FIELD_TRACE_INVALID', 3, 'related'],
      ['TYPE_FIELD_TRACE_INVALID', 4, 'text'],
    ]);
  });

  it('done and dropped must be lists of the enum values; one unknown value voids the whole list', () => {
    const task = typeOf('task', {
      state: {
        type: 'enum',
        values: ['todo', 'doing', 'done', 'voided'],
        extensions: { done: ['done', 'done'], dropped: ['voided'] },
        extensionLines: { done: 5, dropped: 6 },
      },
      priority: { type: 'enum', values: ['low', 'high'], extensions: { done: ['low', 'nosuch'] }, extensionLines: { done: 8 } },
      text: { extensions: { done: 'done' }, extensionLines: { done: 9 } },
      title: { extensions: { dropped: ['x'] }, extensionLines: { dropped: 10 } },
      broken: { type: 'enum', values: [], extensions: { done: ['x'] } },
    });
    const state = task.fields[0];
    expect(doneValuesOf(task, state)).toEqual(['done']);
    expect(droppedValuesOf(task, state)).toEqual(['voided']);
    expect(doneValuesOf(task, task.fields[1])).toBeUndefined();
    expect(doneValuesOf(task, task.fields[2])).toBeUndefined();
    const issues = readDeclarations([task]).issues;
    expect(issues.map((issue) => [issue.code, issue.line, issue.params])).toEqual([
      ['TYPE_ENUM_DONE_INVALID', 8, { field: 'priority' }],
      ['TYPE_ENUM_DONE_INVALID', 9, { field: 'text' }],
      ['TYPE_ENUM_DROPPED_INVALID', 10, { field: 'title' }],
    ]);
  });

  it('a value both done and dropped voids dropped, pointing at the dropped line', () => {
    const task = typeOf('task', {
      state: { type: 'enum', values: ['a', 'b'], extensions: { done: ['a'], dropped: ['a'] }, extensionLines: { done: 3, dropped: 4 } },
    });
    const state = task.fields[0];
    expect(droppedValuesOf(task, state)).toBeUndefined();
    expect(doneValuesOf(task, state)).toEqual(['a']);
    expect(readDeclarations([task]).issues[0]).toMatchObject({ code: 'TYPE_ENUM_DROPPED_INVALID', line: 4, params: { field: 'state', value: 'a' } });
  });

  it('the lifecycle field is derived: the one with dropped, else the only one with done, else the only enum, else none', () => {
    const byDropped = typeOf('t', {
      a: { type: 'enum', values: ['x'], extensions: { dropped: ['x'] } },
      b: { type: 'enum', values: ['y'], extensions: { done: ['y'] } },
      c: { type: 'enum', values: ['z'] },
    });
    expect(lifecycleFieldOf(byDropped)?.name).toBe('a');
    const byDone = typeOf('t', {
      a: { type: 'enum', values: ['x'] },
      b: { type: 'enum', values: ['y'], extensions: { done: ['y'] } },
      c: { type: 'enum', values: ['z'] },
    });
    expect(lifecycleFieldOf(byDone)?.name).toBe('b');
    const sole = typeOf('t', { a: { type: 'enum', values: ['x'] }, b: {} });
    expect(lifecycleFieldOf(sole)?.name).toBe('a');
    const none = typeOf('t', { a: { type: 'enum', values: ['x'] }, b: { type: 'enum', values: ['y'] } });
    expect(lifecycleFieldOf(none)).toBeUndefined();
    const empty = typeOf('t', { a: {} });
    expect(lifecycleFieldOf(empty)).toBeUndefined();
  });

  it('two enum fields declaring dropped void both, each with a warning on its own dropped line', () => {
    const task = typeOf('task', {
      a: { type: 'enum', values: ['x'], extensions: { dropped: ['x'] }, extensionLines: { dropped: 2 } },
      b: { type: 'enum', values: ['y'], extensions: { dropped: ['y'] }, extensionLines: { dropped: 3 } },
    });
    const decl = readDeclarations([task]);
    expect(decl.byName.get('task')?.lifecycle).toBeUndefined();
    expect(droppedValuesOf(task, task.fields[0])).toBeUndefined();
    expect(decl.issues.map((issue) => [issue.code, issue.line, issue.params.field])).toEqual([
      ['TYPE_ENUM_DROPPED_INVALID', 2, 'a'],
      ['TYPE_ENUM_DROPPED_INVALID', 3, 'b'],
    ]);
  });
});

describe('judgment fields', () => {
  it('judgment: true marks a string field; false is just not declared', () => {
    const type = typeOf('t', { a: { extensions: { judgment: true } }, b: { extensions: { judgment: false } } });
    expect(judgmentFieldOf(type)?.name).toBe('a');
    expect(codes([type])).toEqual([]);
  });

  it('a non-boolean value or another field kind is a warning on the judgment line and the field stays plain', () => {
    const type = typeOf('t', {
      yes: { extensions: { judgment: 'yes' }, extensionLines: { judgment: 4 } },
      onEnum: { type: 'enum', values: ['a'], extensions: { judgment: true }, extensionLines: { judgment: 5 } },
      onRef: { type: 'ref', of: ['t'], extensions: { judgment: true }, extensionLines: { judgment: 6 } },
    });
    expect(judgmentFieldOf(type)).toBeUndefined();
    expect(readDeclarations([type]).issues.map((issue) => [issue.code, issue.line, issue.params.field])).toEqual([
      ['TYPE_FIELD_JUDGMENT_INVALID', 4, 'yes'],
      ['TYPE_FIELD_JUDGMENT_INVALID', 5, 'onEnum'],
      ['TYPE_FIELD_JUDGMENT_INVALID', 6, 'onRef'],
    ]);
  });

  it('more than one valid judgment field: the whole class is not judged, the warning points at the extra one', () => {
    const type = typeOf('t', {
      a: { extensions: { judgment: true }, extensionLines: { judgment: 2 } },
      b: { extensions: { judgment: true }, extensionLines: { judgment: 3 } },
    });
    expect(judgmentFieldOf(type)).toBeUndefined();
    expect(readDeclarations([type]).issues).toEqual([
      expect.objectContaining({ code: 'TYPE_FIELD_JUDGMENT_MULTIPLE', file: 'types/t.yaml', line: 3, params: { type: 't' } }),
    ]);
  });

  it('judgment keys on a type that is not enabled are not judged and not complained about as invalid', () => {
    const type = typeOf('t', { a: { type: 'enum', values: ['x'], extensions: { judgment: true } } }, { enabled: false });
    expect(judgmentFieldOf(type)).toBeUndefined();
    expect(codes([type])).toEqual(['TYPE_SEMANTICS_MISSING']);
  });
});

describe('independence and relation targets', () => {
  const review = (rule: ExtensionValue, extra: Partial<FieldDef> = {}): TypeDef =>
    typeOf('review', {
      author: { type: 'strings' },
      reviewed: { type: 'ref', of: ['item'], extensions: { independent: rule }, extensionLines: { independent: 6 }, ...extra },
    });
  const item = typeOf('item', { author: { type: 'strings' } });
  const note = typeOf('note', { owner: { type: 'string' } });

  it('a valid declaration needs by on the holder and from on every pointed-to type', () => {
    const decl = readDeclarations([review({ by: 'author', from: 'author' }), item]);
    expect(decl.byName.get('review')?.fields[1].independent).toEqual({ by: 'author', from: 'author' });
    expect(decl.issues).toEqual([]);
    // 指向的两个类型里 note 没有 author 字段：当作没写，报 from。
    const bad = readDeclarations([review({ by: 'author', from: 'author' }, { of: ['item', 'note'] }), item, note]);
    expect(bad.byName.get('review')?.fields[1].independent).toBeUndefined();
    expect(bad.issues).toEqual([
      expect.objectContaining({ code: 'TYPE_FIELD_INDEPENDENT_INVALID', line: 6, params: { field: 'reviewed', independent: 'author' } }),
    ]);
    // by 得是本类型的字符串字段。
    const wrongBy = readDeclarations([review({ by: 'nosuch', from: 'author' }), item]);
    expect(wrongBy.issues[0]).toMatchObject({ code: 'TYPE_FIELD_INDEPENDENT_INVALID', params: { independent: 'nosuch' } });
  });

  it('shape errors: not a mapping, missing keys, non-identifiers, or on a non-reference field', () => {
    const shapeless = readDeclarations([
      review({ by: 'author' }),
      typeOf('t2', { a: { extensions: { independent: { by: 'x', from: 'y' } }, extensionLines: { independent: 1 } } }),
      typeOf('t3', { a: { type: 'ref', of: ['t3'], extensions: { independent: 'author' }, extensionLines: { independent: 2 } } }),
      item,
    ]);
    expect(shapeless.issues.map((issue) => issue.code)).toEqual(['TYPE_FIELD_INDEPENDENT_INVALID', 'TYPE_FIELD_INDEPENDENT_INVALID', 'TYPE_FIELD_INDEPENDENT_INVALID']);
  });

  it('an of naming a missing type is left to the engine warning: independence is not cross-checked', () => {
    const decl = readDeclarations([review({ by: 'author', from: 'author' }, { of: ['ghost'] })]);
    expect(decl.byName.get('review')?.fields[1].independent).toEqual({ by: 'author', from: 'author' });
    expect(decl.issues).toEqual([]);
  });

  it('a traced relation whose target type is not enabled gets a target warning on the trace line', () => {
    const task = typeOf('task', {
      item: { type: 'ref', of: ['item'], extensions: { trace: 'derive' }, extensionLines: { trace: 5 } },
      plain: { type: 'ref', of: ['item'] },
    });
    const itemOff = typeOf('item', { state: { type: 'enum', values: ['a'], extensions: { done: ['a'] } } }, { enabled: false });
    const decl = readDeclarations([task, itemOff]);
    expect(decl.issues.filter((issue) => issue.code === 'TYPE_SEMANTICS_MISSING' && issue.params.reason === 'target')).toEqual([
      expect.objectContaining({ file: 'types/task.yaml', line: 5, params: { field: 'item', targetType: 'item', reason: 'target' } }),
    ]);
  });

  it('a criterion relation without trace still needs its target enabled, because reached is judged on it', () => {
    const criterion = typeOf('criterion', {
      condition: { extensions: { judgment: true }, extensionLines: { judgment: 3 } },
      milestone: { type: 'ref', of: ['milestone'] },
    });
    const milestoneOff = typeOf('milestone', {}, { enabled: false });
    const decl = readDeclarations([criterion, milestoneOff]);
    expect(decl.issues).toEqual([expect.objectContaining({ code: 'TYPE_SEMANTICS_MISSING', line: 0, params: { field: 'milestone', targetType: 'milestone', reason: 'target' } })]);
    // 目标启用了就不报。
    expect(readDeclarations([criterion, typeOf('milestone', {})]).issues).toEqual([]);
  });
});
