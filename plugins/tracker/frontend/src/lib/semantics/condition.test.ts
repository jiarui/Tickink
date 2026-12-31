import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import { readDeclarations } from './declare';
import { conditionProblem, judgmentOptionsOf, parseJudgment, settle, shapesOf } from './condition';
import type { ExtensionValue, FieldDef, JudgmentTypeOption } from '../api/types';

function typeOf(name: string, fields: Record<string, { type: FieldDef['type']; of?: string[]; values?: string[]; done?: string[] }>, enabled = true): TypeDef {
  const extensions: Record<string, ExtensionValue> = enabled ? { semantics: 'trace/v1' } : {};
  return {
    name,
    label: name === 'criterion' ? 'Criterion' : name,
    valid: true,
    file: `types/${name}.yaml`,
    issues: [],
    extensions,
    extensionLines: {},
    fields: Object.entries(fields).map(([fieldName, field]): FieldDef => {
      const fieldExtensions: Record<string, ExtensionValue> = {};
      if (field.done !== undefined) fieldExtensions.done = field.done;
      return {
        name: fieldName,
        label: field.type === 'ref' || field.type === 'refs' ? `${name}.${fieldName}` : fieldName,
        required: false,
        symmetric: false,
        type: field.type,
        of: field.of,
        values: field.values,
        extensions: fieldExtensions,
        extensionLines: {},
      };
    }),
  };
}

const criterion = typeOf('criterion', {
  condition: { type: 'string' },
  milestone: { type: 'ref', of: ['milestone'] },
  level: { type: 'enum', values: ['low', 'high'] },
});
const task = typeOf('task', {
  state: { type: 'enum', values: ['todo', 'doing', 'done'], done: ['done'] },
  milestone: { type: 'ref', of: ['milestone'] },
  depends: { type: 'refs', of: ['task'] },
  owner: { type: 'ref', of: ['person'] },
  level: { type: 'enum', values: ['low', 'high'] },
  priority: { type: 'enum', values: ['low', 'high'] },
});
// 里程碑类型上的 milestone 是枚举：和准则上的引用锚点配不上。
const milestone = typeOf('milestone', { state: { type: 'enum', values: ['planned', 'reached'] }, title: { type: 'string' }, milestone: { type: 'enum', values: ['x'] } });
const person = typeOf('person', { role: { type: 'enum', values: ['admin', 'user'] } }, false);
const note = typeOf('note', { item: { type: 'ref', of: ['task'] }, state: { type: 'enum', values: ['x'] } }, false);
const types = [criterion, task, milestone, person, note];
const decl = readDeclarations(types);

describe('conditionProblem names the six reasons', () => {
  const problem = (text: string, holder = 'criterion') => conditionProblem(decl, holder, parseJudgment(text)!);

  it('a field that is missing or of the wrong kind is target; an unknown value is values', () => {
    expect(problem('all task nosuch in done')).toEqual({ problem: 'target', name: 'nosuch' });
    expect(problem('all task milestone in done')).toEqual({ problem: 'target', name: 'milestone' });
    expect(problem('all task has state')).toEqual({ problem: 'target', name: 'state' });
    expect(problem('all task has nosuch')).toEqual({ problem: 'target', name: 'nosuch' });
    expect(problem('all task state in nosuch')).toEqual({ problem: 'values', name: 'nosuch' });
    expect(problem('all task state in done')).toBeUndefined();
  });

  it('a type that does not exist or is not enabled is semantics, telling the two apart', () => {
    expect(problem('all ghost state in done')).toEqual({ problem: 'semantics', name: 'ghost', missing: true });
    expect(problem('all person role in admin')).toEqual({ problem: 'semantics', name: 'person' });
    expect(problem('all task has ghost.field')).toEqual({ problem: 'semantics', name: 'ghost', missing: true });
    expect(problem('all task has note.item')).toEqual({ problem: 'semantics', name: 'note' });
  });

  it('an incoming reference must point at the checked type: relation', () => {
    expect(problem('all task has task.depends')).toBeUndefined();
    expect(problem('all milestone has task.depends')).toEqual({ problem: 'relation', name: 'task.depends' });
    expect(problem('all milestone has task.milestone')).toBeUndefined();
    expect(problem('all milestone has task.nosuch')).toEqual({ problem: 'target', name: 'task.nosuch' });
  });

  it('where is checked on every pointed-to type', () => {
    expect(problem('all task has owner where role in nosuch')).toEqual({ problem: 'values', name: 'nosuch' });
    expect(problem('all task has owner where nosuch in admin')).toEqual({ problem: 'target', name: 'nosuch' });
    expect(problem('all milestone has task.milestone where state in done')).toBeUndefined();
    expect(problem('all milestone has task.milestone where state in nosuch')).toEqual({ problem: 'values', name: 'nosuch' });
  });

  it('the scope must connect on both ends: scope', () => {
    // 两头的 milestone 都指向 milestone 类型：连得上。
    expect(problem('all task of milestone state in done')).toBeUndefined();
    expect(problem('all task of nosuch state in done')).toEqual({ problem: 'scope', name: 'nosuch' });
    // 枚举锚点配枚举归属：两头的取值有相同的才连得上。
    expect(problem('all task of level priority in high')).toBeUndefined();
    // 里程碑类型上的 milestone 是枚举，配不上准则上的引用锚点。
    expect(problem('all milestone of milestone state in reached')).toEqual({ problem: 'scope', name: 'milestone' });
    expect(problem('all milestone of level state in reached')).toEqual({ problem: 'scope', name: 'level' });
  });

  it('the subject filter must be an enum field of the checked type, with values from its table', () => {
    expect(problem('all task where level in low and state in done')).toBeUndefined();
    expect(problem('all task where nosuch in low and state in done')).toEqual({ problem: 'target', name: 'nosuch' });
    // 引用字段筛不了：只看只认枚举。
    expect(problem('all task where milestone in low and state in done')).toEqual({ problem: 'target', name: 'milestone' });
    expect(problem('all task where level in nosuch and state in done')).toEqual({ problem: 'values', name: 'nosuch' });
    // 类型不在判断的范围里时先报类型。
    expect(problem('all person where role in admin and state in done')).toEqual({ problem: 'semantics', name: 'person' });
  });

  it('the six kinds come out of the evaluator with the same classification', () => {
    // 切不出形状的在这里之前就挡住了：parseJudgment 给 null，evaluate 报 syntax。
    expect(parseJudgment('all  task state in done')).toBeNull();
    expect(parseJudgment('all task state in done extra')).toBeNull();
    expect(parseJudgment('all task state in')).toBeNull();
  });
});

describe('judgment options come from the declarations', () => {
  it('only enabled types can be checked; scopes are the holder fields that connect', () => {
    const options = judgmentOptionsOf(decl, 'criterion');
    expect(options.map((option) => option.value)).toEqual(['criterion', 'milestone', 'task']);
    const taskOption = options.find((option) => option.value === 'task')!;
    expect(taskOption.scopes).toEqual([{ value: 'milestone', label: 'criterion.milestone' }, { value: 'level', label: 'level' }]);
    expect(options.find((option) => option.value === 'milestone')!.scopes).toEqual([]);
    // 不给持有方时没有锚点候选。
    expect(judgmentOptionsOf(decl)[0].scopes).toBeUndefined();
  });

  it('each shape lists its candidates with where fields intersected across the pointed-to types', () => {
    const taskOption = judgmentOptionsOf(decl, 'criterion').find((option) => option.value === 'task')!;
    expect(shapesOf(taskOption)).toEqual(['field', 'link', 'incoming']);
    expect(taskOption.enums.map((option) => [option.value, option.done, option.values.map((item) => item.value)])).toEqual([
      ['state', ['done'], ['todo', 'doing', 'done']],
      ['level', [], ['low', 'high']],
      ['priority', [], ['low', 'high']],
    ]);
    expect(taskOption.links.map((option) => [option.value, option.wheres.map((where) => where.value)])).toEqual([
      ['milestone', ['state', 'milestone']],
      ['depends', ['state', 'level', 'priority']],
      ['owner', ['role']],
    ]);
    expect(taskOption.incoming.map((option) => [option.value, option.label, option.wheres.map((where) => where.value)])).toEqual([
      ['task.depends', 'task · task.depends', ['state', 'level', 'priority']],
    ]);
  });

  it('a where field needs a shared value on every pointed-to type, or it is not offered', () => {
    const mixed = typeOf('mixed', { item: { type: 'ref', of: ['task', 'milestone'] } });
    const decl2 = readDeclarations([mixed, task, milestone]);
    const option = judgmentOptionsOf(decl2, 'criterion').find((item) => item.value === 'mixed')!;
    expect(option.links[0].wheres).toEqual([]);
    const option2 = judgmentOptionsOf(decl2, 'criterion').find((item) => item.value === 'task')!;
    expect(option2.links.find((link) => link.value === 'milestone')!.wheres.map((where) => where.value)).toEqual(['state', 'milestone']);
  });

  it('settle keeps a stored sentence when the options have not arrived', () => {
    const spec = parseJudgment('all task of milestone state in done')!;
    expect(settle(spec, { values: ['todo'] }, undefined)).toEqual({ ...spec, values: ['todo'] });
    const taskOption = judgmentOptionsOf(decl, 'criterion').find((option) => option.value === 'task')!;
    // 换成查里程碑：它配不出任何锚点，范围清掉；形状 field 的字段换成它的第一个枚举，
    // 里程碑的 state 没写 done，默认勾选第一个取值。
    const settled = settle(spec, { type: 'milestone' }, judgmentOptionsOf(decl, 'criterion').find((option) => option.value === 'milestone'));
    expect(settled).toMatchObject({ type: 'milestone', scope: '', shape: 'field', target: 'state', values: ['planned'] });
    // 形状 link 的 where 配不上时回到还配得上的第一项。
    const link = settle(parseJudgment('all task has milestone where state in todo')!, {}, taskOption);
    // 里程碑的 state 没写 done：默认勾选第一个取值。
    expect(link).toMatchObject({ shape: 'link', target: 'milestone', where: 'state', whereValues: ['planned'] });
    const incoming: JudgmentTypeOption = taskOption;
    const settled2 = settle(parseJudgment('all task has task.depends where priority in low')!, { shape: 'incoming' }, incoming);
    expect(settled2).toMatchObject({ shape: 'incoming', target: 'task.depends', where: 'priority', whereValues: ['low'] });
    // 只看的字段换了类型就配不上：清掉。
    const filtered = parseJudgment('all task where priority in high and state in done')!;
    const settled3 = settle(filtered, { type: 'milestone' }, judgmentOptionsOf(decl, 'criterion').find((option) => option.value === 'milestone'));
    expect(settled3).toMatchObject({ type: 'milestone', filter: '', filterValues: [], target: 'state', values: ['planned'] });
  });
});
