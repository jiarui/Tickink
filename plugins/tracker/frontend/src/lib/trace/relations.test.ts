import { describe, expect, it } from 'vitest';
import type { FieldDef, TraceGroup, TypeDef } from '../api/types';
import { definitionsOf, draftTargetOf, groupListState, quickTargetOf, typeLabelOf, type LibraryShape, type TraceNode } from './relations';
import { groupTableHref, relationCondition, semanticListHref } from './head';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
// 启用了 trace/v1 的类型：声明都在 extensions 里，照接口下发的样子。
const type = (name: string, label: string, fields: FieldDef[]): TypeDef => ({
  name,
  label,
  valid: true,
  issues: [],
  fields,
  extensions: { semantics: 'trace/v1' },
});
const collection = (name: string, typeName: string): LibraryShape => ({
  name,
  type: typeName,
  idPrefix: typeName === 'requirement' ? 'REQ' : 'T',
  idWidth: 4,
  idFormat: ['prefix', 'number'],
});

// 形状照着种子：任务落实需求、依赖任务，需求的冲突是双向的。
const task = type('task', 'Task', [
  field('requirement', { type: 'ref', of: ['requirement'], label: 'Requirement', extensions: { trace: 'derive' } }),
  field('depends', { type: 'refs', of: ['task'], label: 'Depends on', extensions: { trace: 'depends' } }),
  field('guardian', { type: 'ref', label: 'Guardian' }),
]);
const requirement = type('requirement', 'Requirement', [
  field('conflict', { type: 'ref', of: ['requirement'], label: 'Conflicts with', symmetric: true }),
  field('project', { type: 'ref', of: ['project'], label: 'Project' }),
]);
const testcase = type('testcase', 'Test case', [
  field('covers', { type: 'refs', of: ['requirement'], label: 'Covers' }),
]);

const types = [task, requirement, testcase];
const collections = [
  collection('tasks', 'task'),
  collection('requirements', 'requirement'),
  collection('testcases', 'testcase'),
];
// 任务另有一个集合：写了 of 的字段要到那个类型的各个集合里去找。
const archived = [...collections, collection('tasks/archive', 'task')];

const node = (partial: Partial<TraceNode> & Pick<TraceNode, 'id' | 'type'>): TraceNode => ({
  collection: partial.type + 's',
  folder: '',
  childFolder: partial.id,
  ...partial,
});

// 照引擎送来的样子搭一组。默认是任务集合里按条件取的 depends。
const group = (partial: Partial<TraceGroup> = {}): TraceGroup => ({
  key: 'down:tasks:depends',
  side: 'downstream',
  kind: 'field',
  holderType: 'task',
  field: 'depends',
  targetTypes: ['task'],
  collections: [],
  inbound: [{ collection: 'tasks', type: 'task', field: 'depends' }],
  ids: null,
  total: 0,
  items: [],
  missing: [],
  ...partial,
});
const downstream = (collection: string, holder: TypeDef, name: string): TraceGroup =>
  group({
    key: `down:${collection}:${name}`,
    holderType: holder.name,
    field: name,
    targetTypes: [holder.name],
    inbound: [{ collection, type: holder.name, field: name }],
  });
const upstream = (name: string, extra: Partial<TraceGroup> = {}): TraceGroup =>
  group({ key: 'up:' + name, side: 'upstream', field: name, collections: ['tasks'], inbound: [], ids: [], ...extra });
const children = (holder: TypeDef, collection: string): TraceGroup =>
  group({
    key: 'down:@children',
    kind: 'children',
    holderType: holder.name,
    field: '',
    targetTypes: [holder.name],
    inbound: [{ collection, type: holder.name, field: '' }],
  });

describe('what the actions of a group do', () => {
  const doc = node({ id: 'REQ-001', type: 'requirement' });

  it('finds the definitions of the group in the types, and nothing when a type cannot be read', () => {
    const single = downstream('tasks', task, 'requirement');
    expect(definitionsOf(single, types)).toEqual({ holder: task, field: task.fields[0], target: task, targets: [task] });
    // 上级和子项没有字段；类型读不到的那几项是 null。
    expect(definitionsOf(children(requirement, 'requirements'), types)).toEqual({
      holder: requirement,
      field: null,
      target: requirement,
      targets: [requirement],
    });
    expect(definitionsOf({ ...single, holderType: 'gone', field: 'nope', targetTypes: ['gone'] }, types)).toEqual({
      holder: null,
      field: null,
      target: null,
      targets: [],
    });

    // 指向好几个类型的组：读得到的类型都在，但没有“那一个”；读不到的略过。标题把几个类型连起来。
    const both: TraceGroup = { ...single, targetTypes: ['requirement', 'task', 'gone'] };
    expect(definitionsOf(both, types)).toEqual({ holder: task, field: task.fields[0], target: null, targets: [requirement, task] });
    expect(typeLabelOf(definitionsOf(both, types), both, ' / ')).toBe('Requirement / Task');
    // 类型都读不到时退回类型的名字。
    const gone: TraceGroup = { ...single, targetTypes: ['gone'] };
    expect(typeLabelOf(definitionsOf(gone, types), gone, ' / ')).toBe('gone');
  });

  it('opens a draft that points back at the document, in the collection the holder type lives in', () => {
    const single = downstream('tasks', task, 'requirement');
    expect(draftTargetOf(single, definitionsOf(single, types), doc, collections)).toEqual({
      type: task,
      collection: 'tasks',
      folder: '',
      initial: { requirement: 'REQ-001' },
    });
    const list = downstream('testcases', testcase, 'covers');
    expect(draftTargetOf(list, definitionsOf(list, types), doc, collections)?.initial).toEqual({ covers: ['REQ-001'] });
    // 上游和相关自己这一头是按编号取的，走另一条路，不开草稿。
    const up = upstream('project', { holderType: 'requirement', targetTypes: ['project'] });
    expect(draftTargetOf(up, definitionsOf(up, types), doc, collections)).toBeNull();
    const related = group({
      key: 'rel:conflict',
      side: 'related',
      holderType: 'requirement',
      field: 'conflict',
      targetTypes: ['requirement'],
      collections: ['requirements'],
      inbound: [{ collection: 'requirements', type: 'requirement', field: 'conflict' }],
      ids: [],
    });
    expect(draftTargetOf(related, definitionsOf(related, types), doc, collections)).toBeNull();
  });

  it('opens the draft in the same collection and folder when the document itself is of the holder type', () => {
    const child = node({ id: 'T-0005', type: 'task', collection: 'tasks/archive', folder: '归档' });
    const depends = downstream('tasks/archive', task, 'depends');
    expect(draftTargetOf(depends, definitionsOf(depends, types), child, archived)).toEqual({
      type: task,
      collection: 'tasks/archive',
      folder: '归档',
      initial: { depends: ['T-0005'] },
    });
  });

  it('gives no draft when the holder type has several collections and the document is in none of them', () => {
    const holder = type('holder', 'Holder', [field('requirement', { type: 'ref', of: ['requirement'] })]);
    const group = downstream('holders/a', holder, 'requirement');
    const defs = definitionsOf(group, [holder]);
    // 只有一个集合时建在它的根目录；有两个又分不清该建在哪个时不给。
    expect(draftTargetOf(group, defs, doc, [...collections, collection('holders/a', 'holder')])).not.toBeNull();
    expect(
      draftTargetOf(group, defs, doc, [
        ...collections,
        collection('holders/a', 'holder'),
        collection('holders/b', 'holder'),
      ]),
    ).toBeNull();
  });

  it('puts a new sub-item into the folder named after the document, created on save', () => {
    const subItems = children(requirement, 'requirements');
    expect(draftTargetOf(subItems, definitionsOf(subItems, types), doc, collections)).toEqual({
      type: requirement,
      collection: 'requirements',
      folder: 'REQ-001',
      initial: {},
      mkdir: true,
    });
  });

  it('offers the quick creation only on the ids side, and only for a single reference', () => {
    const asking = type('requirement', 'Requirement', [
      ...requirement.fields,
      field('priority', { type: 'enum', values: ['low', 'high'], extensions: { ask: true } }),
    ]);
    const withAsking = [task, asking, testcase];
    const taskDoc = node({ id: 'T-0001', type: 'task', collection: 'tasks/archive', folder: '归档' });
    const need = upstream('requirement', { collections: ['requirements'] });
    const quick = quickTargetOf(need, definitionsOf(need, withAsking), taskDoc, withAsking, archived, 'zh-CN');
    expect(quick?.type).toBe(asking);
    // 文档所在的集合不属于目标类型：目标类型只有一个集合时建在它的根目录。
    expect(quick?.collection).toBe('requirements');
    expect(quick?.folder).toBe('');
    // 引用列表没有“新建…”：那条路只给单个引用的下拉框。
    const depends = upstream('depends');
    expect(quickTargetOf(depends, definitionsOf(depends, withAsking), taskDoc, withAsking, archived, 'zh-CN')).toBeNull();
    // 下游走草稿，不走这条路；文件夹里的上级没有可写回的字段。
    const down = downstream('tasks', task, 'depends');
    expect(quickTargetOf(down, definitionsOf(down, withAsking), taskDoc, withAsking, archived, 'zh-CN')).toBeNull();
    const subItems = children(task, 'tasks/archive');
    expect(quickTargetOf(subItems, definitionsOf(subItems, withAsking), taskDoc, withAsking, archived, 'zh-CN')).toBeNull();
    // 表单里没有要问的字段时不给。
    expect(
      quickTargetOf(need, definitionsOf(need, [task, requirement]), taskDoc, [task, requirement], archived, 'zh-CN'),
    ).toBeNull();
  });

  it('gives links groups a table address on @links and no way to create documents', () => {
    const linksGroups: TraceGroup[] = [
      group({
        key: 'up:@links',
        side: 'upstream',
        kind: 'links',
        holderType: 'task',
        field: '',
        targetTypes: ['task'],
        collections: ['tasks'],
        inbound: [],
        ids: null,
        total: 1,
        missing: ['T-9999.md'],
        missingInfo: [{ ref: 'T-9999.md', reason: 'notFound', target: '' }],
      }),
      group({
        key: 'down:@links',
        side: 'downstream',
        kind: 'links',
        holderType: '',
        field: '',
        targetTypes: ['task'],
        collections: ['tasks'],
        inbound: [],
        ids: null,
        total: 1,
      }),
      // 就算上游组带了编号或集合，links 组也不就地新建。
      group({
        key: 'up:@links',
        side: 'upstream',
        kind: 'links',
        holderType: 'task',
        field: '',
        targetTypes: ['task'],
        collections: ['tasks'],
        inbound: [],
        ids: ['T-0002'],
      }),
    ];
    const doc = node({ id: 'T-0001', type: 'task' });
    for (const links of linksGroups) {
      const defs = definitionsOf(links, types);
      // 上游是这篇正文链出去的，下游是链到这篇的；正文链接不限类型，落全库的表格，不带集合。
      const state = groupListState(links, doc)!;
      expect(state.collection).toBeUndefined();
      expect(state.expansion?.relation).toBe('@links');
      expect(state.expansion?.forward).toEqual(links.side === 'upstream' ? ['T-0001'] : []);
      expect(state.expansion?.reverse).toEqual(links.side === 'downstream' ? ['T-0001'] : []);
      expect(draftTargetOf(links, defs, doc, collections)).toBeNull();
      expect(quickTargetOf(links, defs, doc, types, collections, 'zh-CN')).toBeNull();
    }
    expect(groupTableHref(linksGroups[0]!, doc, '/tracker')).toBe('/tracker/home?view=table&points.%40links=T-0001');
  });
});

describe('where "show in table" leads', () => {
  const doc = node({ id: 'T-0001', type: 'task' });

  it('is the group as an expansion: what the document points to forward, what points at it backward, children by folder', () => {
    const need = upstream('requirement', {
      holderType: 'task',
      targetTypes: ['requirement'],
      ids: ['REQ-001'],
      collections: ['requirements'],
    });
    expect(groupListState(need, doc)).toEqual({
      collection: 'requirements',
      q: '',
      tags: [],
      conditions: [],
      semantic: [],
      relative: [],
      folder: undefined,
      sort: [],
      page: 1,
      expansion: { relation: 'task.requirement', forward: ['T-0001'], reverse: [] },
    });
    // 引用列表也是同一条路：不限篇数，不再截到 300 个编号；任务有两个集合，落全库的表格。
    const up = upstream('depends', { ids: ['T-0002', 'T-0003'], collections: ['tasks', 'tasks/archive'] });
    expect(groupListState(up, doc)).toMatchObject({
      collection: undefined,
      expansion: { relation: 'task.depends', forward: ['T-0001'], reverse: [] },
    });
    // 下游是指向这篇的：沿关系指进来的那一头。引用列表和单个引用一样。
    expect(groupListState(downstream('tasks', task, 'depends'), doc)).toMatchObject({
      collection: 'tasks',
      expansion: { relation: 'task.depends', forward: [], reverse: ['T-0001'] },
    });
    expect(groupListState(children(task, 'tasks'), doc)?.folder).toBe('T-0001');
    // 上级是这篇沿 @children 指向的。
    const parent = group({
      key: 'up:@parent',
      side: 'upstream',
      kind: 'parent',
      holderType: 'task',
      field: '',
      collections: ['tasks'],
      inbound: [],
      ids: ['T-0009'],
    });
    expect(groupListState(parent, doc)).toMatchObject({
      collection: 'tasks',
      expansion: { relation: 'task.@children', forward: ['T-0001'], reverse: [] },
    });
  });

  it('lands on the one collection the listed documents can only be in, or on the whole library', () => {
    // 同一个类型有好几个集合：入向说的仍是同一条关系，但落不到其中一个集合上，是全库的表格。
    const spread: TraceGroup = {
      ...downstream('tasks', task, 'guardian'),
      inbound: [
        { collection: 'tasks', type: 'task', field: 'guardian' },
        { collection: 'tasks/archive', type: 'task', field: 'guardian' },
      ],
    };
    expect(groupListState(spread, doc)).toMatchObject({
      collection: undefined,
      expansion: { relation: 'task.guardian', reverse: ['T-0001'] },
    });
    expect(groupTableHref(spread, doc, '/tracker')).toBe('/tracker/home?view=table&pointing.task.guardian=T-0001');
    expect(groupTableHref(downstream('tasks', task, 'guardian'), doc, '/tracker')).toBe('/tracker/c?col=tasks&pointing.task.guardian=T-0001');
    // 指向需求和测试用例两个类型的引用：各在各自的集合里，也是全库。
    const wide = upstream('subject', {
      ids: ['REQ-001', 'T-0001'],
      targetTypes: ['requirement', 'testcase'],
      collections: ['requirements', 'testcases'],
    });
    expect(groupListState(wide, doc)?.collection).toBeUndefined();
    // 入向是好几条关系：一条展开带不出。
    const several: TraceGroup = {
      ...spread,
      inbound: [...spread.inbound, { collection: 'notes', type: 'note', field: 'other' }],
    };
    expect(groupListState(several, doc)).toBeNull();
  });

  it('takes the end of a two-way relation that holds the documents, both when they are the same relation, and gives up when both do', () => {
    const me = node({ id: 'T-0001', type: 'ticket', collection: 'tickets' });
    // 两头都读了的一组：自己指向的按编号，指向自己的按条件，对面是另一条关系（issue.tickets）。
    const merged = (extra: Partial<TraceGroup> = {}): TraceGroup =>
      group({
        key: 'rel:relates',
        side: 'related',
        holderType: 'ticket',
        field: 'relates',
        targetTypes: ['issue'],
        collections: ['issues'],
        inbound: [{ collection: 'issues', type: 'issue', field: 'tickets' }],
        ids: ['T-0009'],
        total: 1,
        ...extra,
      });
    // 只有自己指向的那一头有文档：按编号那一头，落在编号所在的集合。
    expect(groupListState(merged(), me)).toMatchObject({
      collection: 'issues',
      expansion: { relation: 'ticket.relates', forward: ['T-0001'], reverse: [] },
    });
    // 自己没指向谁、对面指向自己：按条件那一头，落在持有字段的那些文档所在的集合。
    expect(groupListState(merged({ ids: [], total: 1 }), me)).toMatchObject({
      collection: 'issues',
      expansion: { relation: 'ticket.relates', forward: [], reverse: ['T-0001'] },
    });
    // 两头都有文档、又是两条不同的关系：一张表放不下“或者”，不给。
    expect(merged({ total: 2 })).not.toBeNull();
    expect(groupListState(merged({ total: 2 }), me)).toBeNull();
    // 引用指向的编号找不到不算有文档。
    expect(groupListState(merged({ missing: ['T-0009'], total: 1 }), me)).toMatchObject({
      expansion: { forward: [], reverse: ['T-0001'] },
    });
    // 两头是同一条关系且两头都有文档：两头都要，一篇只列一次；落不到一个集合，是全库。
    const both = merged({ inbound: [{ collection: 'tickets', type: 'ticket', field: 'relates' }], total: 2 });
    expect(groupListState(both, me)).toMatchObject({
      collection: undefined,
      expansion: { relation: 'ticket.relates', forward: ['T-0001'], reverse: ['T-0001'] },
    });
  });

  it('puts the semantic lists on the one collection their documents can only be in, or on the whole library', () => {
    // 准则带着判断、指着需求。
    const criterion = type('criterion', 'Criterion', [
      field('condition', { type: 'string', extensions: { judgment: true } }),
      field('milestone', { type: 'ref', of: ['requirement'], label: 'Milestone', extensions: { trace: 'derive' } }),
    ]);
    const released = type('requirement', 'Requirement', [field('state', { type: 'string' })]);
    const all = [criterion, released];
    const listed = downstream('criteria', criterion, 'milestone');
    expect(relationCondition('unreached', definitionsOf(listed, all))).toEqual({ kind: 'unreached', target: 'criterion.milestone' });
    // 没到的清单落在被指着的那一头（需求）的集合里，进它配置的默认视图。
    const notReached = { kind: 'unreached', target: 'criterion.milestone' } as const;
    expect(semanticListHref(notReached, all, collections, '/tracker')).toBe('/tracker/c?col=requirements&unreached.criterion.milestone=1');
    // 不满足落在准则自己的集合；库里没有那个集合时是全库的表格（一篇都不会列）。
    expect(semanticListHref({ kind: 'unmet', target: 'criterion' }, all, collections, '/tracker')).toBe('/tracker/home?view=table&unmet.criterion=1');
    // 同一个类型有好几个集合：落不到其中一个，是全库。
    const two = [...collections, collection('requirements/archive', 'requirement')];
    expect(semanticListHref(notReached, all, two, '/tracker')).toBe('/tracker/home?view=table&unreached.criterion.milestone=1');
    // 前提不满足的条件哪里都落不了：仍是全库的表格带着它，语义层算出空集。
    expect(semanticListHref({ kind: 'overlap', target: 'criterion.milestone' }, all, collections, '/tracker')).toBe(
      '/tracker/home?view=table&overlap.criterion.milestone=1',
    );
    // 重合只在没有独立性声明的关系上没有条件。
    expect(relationCondition('overlap', definitionsOf(upstream('depends'), types))).toBeUndefined();
    const review = type('review', 'Review', [
      field('target', { type: 'ref', of: ['page'], extensions: { independent: { by: 'a', from: 'b' } } }),
    ]);
    expect(relationCondition('overlap', definitionsOf(downstream('reviews', review, 'target'), [review]))).toEqual({
      kind: 'overlap',
      target: 'review.target',
    });
    // 上级、子项、正文链接的组没有字段关系。
    expect(relationCondition('unreached', definitionsOf(children(task, 'tasks'), types))).toBeUndefined();
  });
});
