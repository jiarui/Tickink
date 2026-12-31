import { describe, expect, it } from 'vitest';
import type { JudgmentTypeOption, TypeDef } from '../api/types';
import { en } from '../i18n/messages/en';
import { zhCN } from '../i18n/messages/zh-CN';
import {
  defaultValues,
  formatJudgment,
  judgmentLabel,
  parseJudgment,
  settle,
  shapesOf,
  targetsOf,
  type JudgmentSpec,
} from './condition';

const option = (value: string, label = value) => ({ value, label });

// 照引擎送来的样子：一个能查的类型带三种形状各自的候选。
const task: JudgmentTypeOption = {
  value: 'task',
  label: '任务',
  scopes: [option('milestone', '里程碑')],
  enums: [
    {
      value: 'state',
      label: '状态',
      done: ['done'],
      values: [option('todo', '待办'), option('doing', '在做'), option('done', '已完成')],
    },
  ],
  links: [
    {
      value: 'milestone',
      label: '里程碑',
      wheres: [{ value: 'state', label: '状态', values: [option('planned', '计划中'), option('reached', '已到达')] }],
    },
    { value: 'depends', label: '依赖', wheres: [] },
  ],
  incoming: [
    {
      value: 'review.target',
      label: '评审 · 对象',
      wheres: [{ value: 'result', label: '结论', done: ['pass'], values: [option('pass', '通过'), option('fail', '不通过')] }],
    },
  ],
};
// 同名字段在别的类型上取值不同；没有指过来的，也没有引用。
const other: JudgmentTypeOption = {
  value: 'other',
  label: '其他',
  enums: [{ value: 'state', label: '状态', values: [option('open'), option('closed')] }],
  links: [],
  incoming: [],
};
// 三种形状都配不出的类型。
const bare: JudgmentTypeOption = { value: 'note', label: '备注', enums: [], links: [], incoming: [] };

const base: JudgmentSpec = {
  quantifier: 'all',
  type: 'task',
  scope: '',
  filter: '',
  filterValues: [],
  ifAny: false,
  shape: 'field',
  target: 'state',
  values: ['done'],
  where: '',
  whereValues: [],
};

describe('a judgment sentence', () => {
  it('is cut on single spaces into quantifier, type, scope, if and one of three shapes', () => {
    expect(parseJudgment('all task state in done')).toEqual(base);
    expect(parseJudgment('any task state in done')).toEqual({ ...base, quantifier: 'any' });
    expect(parseJudgment('all task of milestone if state in todo,doing')).toEqual({
      ...base,
      scope: 'milestone',
      ifAny: true,
      values: ['todo', 'doing'],
    });
    expect(parseJudgment('all task has milestone')).toEqual({ ...base, shape: 'link', target: 'milestone', values: [] });
    expect(parseJudgment('any task if has milestone where state in planned,reached')).toEqual({
      ...base,
      quantifier: 'any',
      ifAny: true,
      shape: 'link',
      target: 'milestone',
      values: [],
      where: 'state',
      whereValues: ['planned', 'reached'],
    });
    expect(parseJudgment('all task of milestone has review.target where result in pass')).toEqual({
      ...base,
      scope: 'milestone',
      shape: 'incoming',
      target: 'review.target',
      values: [],
      where: 'result',
      whereValues: ['pass'],
    });
    // 字段恰好叫关键字：按位置读，不和关键字混淆。
    expect(parseJudgment('all has state in done')).toEqual({ ...base, type: 'has' });
    expect(parseJudgment('all task of has state in done')).toEqual({ ...base, scope: 'has' });
    expect(parseJudgment('all task in in done')).toEqual({ ...base, target: 'in' });
  });

  it('cuts the subject filter where <字段> in <取值> and off the front of the sentence, after the scope and before if', () => {
    expect(parseJudgment('any task where state in todo and has milestone')).toEqual({
      ...base,
      quantifier: 'any',
      filter: 'state',
      filterValues: ['todo'],
      shape: 'link',
      target: 'milestone',
      values: [],
    });
    expect(parseJudgment('all task of milestone where state in todo,doing and if has review.target where result in pass')).toEqual({
      ...base,
      scope: 'milestone',
      filter: 'state',
      filterValues: ['todo', 'doing'],
      ifAny: true,
      shape: 'incoming',
      target: 'review.target',
      values: [],
      where: 'result',
      whereValues: ['pass'],
    });
    expect(parseJudgment('all task where state in todo and state in done')).toEqual({ ...base, filter: 'state', filterValues: ['todo'] });
    // 后面接不上 and 的 where 照旧是字段：恰好叫 where 的枚举字段在第一种形状里还写得出。
    expect(parseJudgment('all task where in done')).toEqual({ ...base, target: 'where' });
  });

  it('is null when the shape is off', () => {
    for (const text of [
      // 旧写法一个都不留。
      'undone task',
      'uncovered hlr.source',
      'unset code_unit.implements',
      'unpassed test_result',
      // 量词和空白：大小写、连续的空格、两头的空格、制表符。
      'Undone task state in done',
      'some task state in done',
      'ALL task state in done',
      'all Task state in done',
      'all  task state in done',
      ' all task state in done',
      'all task state in done ',
      'all\ttask state in done',
      'all task state in done extra',
      '',
      'all',
      'all task',
      // 字段形状：取值是逗号隔开的标识符，不留空。
      'all task state done',
      'all task state in',
      'all task state in done,',
      'all task state in a,,b',
      'all task state in Done',
      // 范围和 if：of 后面恰好一个字段名；if 紧跟在类型或者范围后面，后面还得有 P。
      'all task of',
      'all task of milestone',
      'all task of milestone.milestone state in done',
      'all task of _x state in done',
      'all task if',
      'all task if if state in done',
      'all task state in done if',
      'all task if of milestone state in done',
      'all task if extra state in done',
      'all task if in done',
      // has：自己的引用字段，或者对面的“类型.字段”。
      'all task has',
      'all task has milestone.',
      'all task has .milestone',
      'all task has criterion.milestone.extra',
      'all task has 9field',
      'all task has milestone extra',
      // where：<字段> in <取值>，只许一段。
      'all task has milestone where',
      'all task has milestone where state',
      'all task has milestone where state in',
      'all task has milestone where state done',
      'all task has milestone where state in done extra',
      'all task has milestone where state in done where state in done',
      // 主语筛选：where <字段> in <取值> and，五段齐全，后面还得有 P，只许一段。
      'all task where state in todo',
      'all task where state in todo and',
      'all task where state todo and has milestone',
      'all task where state in todo, and has milestone',
      'all task where state in todo extra and has milestone',
      'all task where state in todo and where state in todo and state in done',
      'all task where _x in todo and state in done',
      'all task where state in todo and and state in done',
    ]) {
      expect(parseJudgment(text), JSON.stringify(text)).toBeNull();
    }
  });

  it('joins the parts with exactly one space, and parseJudgment reads it back', () => {
    expect(formatJudgment(base)).toBe('all task state in done');
    const samples: JudgmentSpec[] = [
      base,
      { ...base, quantifier: 'any', scope: 'milestone', ifAny: true },
      { ...base, shape: 'link', target: 'milestone', values: [] },
      { ...base, shape: 'link', target: 'milestone', values: [], where: 'state', whereValues: ['planned', 'reached'] },
      { ...base, shape: 'incoming', target: 'review.target', values: [], where: 'result', whereValues: ['pass'] },
      { ...base, quantifier: 'any', scope: 'milestone', filter: 'state', filterValues: ['todo', 'doing'], ifAny: true },
      { ...base, filter: 'state', filterValues: ['todo'], shape: 'link', target: 'milestone', values: [] },
    ];
    for (const spec of samples) expect(parseJudgment(formatJudgment(spec)), formatJudgment(spec)).toEqual(spec);
    expect(formatJudgment(samples[1])).toBe('any task of milestone if state in done');
    expect(formatJudgment(samples[4])).toBe('all task has review.target where result in pass');
    expect(formatJudgment(samples[5])).toBe('any task of milestone where state in todo,doing and if state in done');
    expect(formatJudgment(samples[6])).toBe('all task where state in todo and has milestone');
  });
});

describe('the candidates of a type', () => {
  it('list the shapes it can form, the targets under a shape, and the values checked by default', () => {
    expect(shapesOf(task)).toEqual(['field', 'link', 'incoming']);
    expect(shapesOf(other)).toEqual(['field']);
    expect(shapesOf(bare)).toEqual([]);
    expect(targetsOf(task, 'link').map((item) => item.value)).toEqual(['milestone', 'depends']);
    expect(targetsOf(task, 'incoming').map((item) => item.value)).toEqual(['review.target']);
    // 默认勾选：声明了 done 就是它，否则是第一个取值。
    expect(defaultValues(task.enums[0])).toEqual(['done']);
    expect(defaultValues(task.incoming[0].wheres[0])).toEqual(['pass']);
    expect(defaultValues(task.links[0].wheres[0])).toEqual(['planned']);
    expect(defaultValues(undefined)).toEqual([]);
  });
});

describe('the cascade', () => {
  const pointed: JudgmentSpec = {
    ...base,
    scope: 'milestone',
    shape: 'incoming',
    target: 'review.target',
    values: [],
    where: 'result',
    whereValues: ['pass'],
  };

  it('keeps everything else when one part changes', () => {
    expect(settle(pointed, { quantifier: 'any' }, task)).toEqual({ ...pointed, quantifier: 'any' });
    expect(settle(pointed, { ifAny: true }, task)).toEqual({ ...pointed, ifAny: true });
    expect(settle(pointed, { whereValues: ['pass', 'fail'] }, task)).toEqual({ ...pointed, whereValues: ['pass', 'fail'] });
  });

  it('drops what no longer fits and takes the first that does', () => {
    // 换成没有锚点的类型：范围回全库；指来的没有了，形状退回第一种；字段同名就留着，取值不在表里就取默认的。
    expect(settle(pointed, { type: 'other' }, other)).toEqual({
      ...base,
      type: 'other',
      target: 'state',
      values: ['open'],
    });
    // 候选配不出任何形状的类型：只把改动合进去，不替用户改。
    expect(settle(pointed, { type: 'note' }, bare)).toEqual({ ...pointed, type: 'note' });
    // 候选还没到，或者类型库里没有它：同上。
    expect(settle(pointed, { type: 'nosuchtype' }, undefined)).toEqual({ ...pointed, type: 'nosuchtype' });
  });

  it('starts a sentence from a chosen type', () => {
    const empty: JudgmentSpec = { ...base, type: 'note', target: '', values: [] };
    expect(settle(empty, { type: 'task' }, task)).toEqual({ ...base, values: ['done'] });
    expect(settle({ ...empty, shape: 'incoming' }, { type: 'other' }, other)).toEqual({
      ...base,
      type: 'other',
      target: 'state',
      values: ['open'],
    });
  });

  it('resets the where when the target or the shape changes', () => {
    const link: JudgmentSpec = { ...base, shape: 'link', target: 'milestone', values: [], where: 'state', whereValues: ['planned'] };
    // 换到一个配不上 where 的目标：附加条件清掉。
    expect(settle(link, { target: 'depends' }, task)).toEqual({ ...link, target: 'depends', where: '', whereValues: [] });
    // 同一种形状里目标配得上、where 也配得上：都留着。
    expect(settle(link, { target: 'milestone' }, task)).toEqual(link);
    // 选了 where 的字段还没选取值：取默认的。
    expect(settle({ ...link, where: '', whereValues: [] }, { where: 'state' }, task)).toEqual(link);
    // 换形状：目标退回这种形状的第一个，附加条件清掉。
    expect(settle({ ...link, target: 'depends' }, { shape: 'incoming' }, task)).toEqual({
      ...link,
      shape: 'incoming',
      target: 'review.target',
      where: '',
      whereValues: [],
    });
    // 字段形状没有附加条件；取值空了就取默认的。
    expect(settle({ ...pointed, shape: 'field', target: 'state', values: [] }, {}, task)).toEqual({
      ...base,
      scope: 'milestone',
      values: ['done'],
    });
  });

  it('takes default values when the subject filter is chosen, and re-fits it when the type changes', () => {
    const filtered: JudgmentSpec = { ...base, filter: 'state', filterValues: ['todo'] };
    // 选了只看的字段还没选取值：取默认勾选。
    expect(settle(base, { filter: 'state' }, task)).toEqual({ ...base, filter: 'state', filterValues: ['done'] });
    // 勾的取值还在表里：留着；改回不限：取值清掉。
    expect(settle(filtered, { filterValues: ['todo', 'doing'] }, task)).toEqual({ ...filtered, filterValues: ['todo', 'doing'] });
    expect(settle(filtered, { filter: '' }, task)).toEqual(base);
    // 换到字段同名、取值不同的类型：字段留着，取值回到那一头的默认勾选。
    expect(settle(filtered, { type: 'other' }, other)).toEqual({ ...base, type: 'other', filter: 'state', filterValues: ['open'], values: ['open'] });
  });
});

describe('a judgment shown as words', () => {
  const types: TypeDef[] = [
    {
      name: 'task',
      label: '任务',
      valid: true,
      issues: [],
      fields: [
        { name: 'state', type: 'enum', required: false, label: '状态', values: ['todo', 'done'], labels: { todo: '待办', done: '已完成' } },
        { name: 'milestone', type: 'ref', required: false, label: '里程碑', of: ['milestone'] },
      ],
    },
    {
      name: 'milestone',
      label: '里程碑',
      valid: true,
      issues: [],
      fields: [{ name: 'state', type: 'enum', required: false, label: '状态', values: ['planned', 'done'], labels: { planned: '计划中' } }],
    },
    {
      name: 'review',
      label: '评审',
      valid: true,
      issues: [],
      fields: [
        { name: 'target', type: 'refs', required: false, label: '对象', of: ['task'] },
        { name: 'result', type: 'enum', required: false, label: '结论', values: ['pass'], labels: { pass: '通过' } },
      ],
    },
  ];

  it('names the quantifier, the type, the scope, the condition and the values', () => {
    expect(judgmentLabel('all task state in todo,done', types, zhCN.doc.trace)).toBe('全部任务 状态在待办、已完成');
    expect(judgmentLabel('any task state in done', types, en.doc.trace)).toBe('Any 任务 状态 is 已完成');
    expect(judgmentLabel('all task has milestone', types, zhCN.doc.trace)).toBe('全部任务 有里程碑');
    // where 的字段在对面那一篇上：has <字段> 的对面是这个引用指向的类型。
    expect(judgmentLabel('all task has milestone where state in planned', types, zhCN.doc.trace)).toBe('全部任务 有里程碑，且状态在计划中');
    // has <类型>.<字段> 的对面写明了类型。
    expect(judgmentLabel('all task has review.target where result in pass', types, zhCN.doc.trace)).toBe(
      '全部任务 有评审的对象指向，且结论在通过',
    );
    // 只看的字段在查的那个类型自己身上，不在对面。
    expect(judgmentLabel('any task where state in todo and has milestone', types, zhCN.doc.trace)).toBe('任一任务（只看状态在待办的） 有里程碑');
    expect(judgmentLabel('all task where state in todo and state in done', types, en.doc.trace)).toBe('Every 任务 (only 状态 is 待办) 状态 is 已完成');
  });

  it('says which field limits the scope, with the name from the type that holds the field', () => {
    expect(judgmentLabel('all task of milestone if state in done', types, zhCN.doc.trace, types[0])).toBe(
      '全部任务（按里程碑限定）（如果有的话） 状态在已完成',
    );
    expect(judgmentLabel('all task of milestone state in done', types, en.doc.trace, types[0])).toBe(
      'Every 任务 (limited by 里程碑) 状态 is 已完成',
    );
    // 没给持有方的类型：锚点显示原名。
    expect(judgmentLabel('all task of milestone state in done', types, zhCN.doc.trace)).toBe('全部任务（按milestone限定） 状态在已完成');
  });

  it('shows the raw value when it does not parse, and raw names when they are not there', () => {
    expect(judgmentLabel('foo bar', types, zhCN.doc.trace)).toBe('foo bar');
    expect(judgmentLabel('undone task', types, zhCN.doc.trace)).toBe('undone task');
    expect(judgmentLabel('all nosuchtype state in done', types, zhCN.doc.trace)).toBe('全部nosuchtype state在done');
    expect(judgmentLabel('all task nosuchfield in done', types, zhCN.doc.trace)).toBe('全部任务 nosuchfield在done');
  });
});
