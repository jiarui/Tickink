import { describe, expect, it } from 'vitest';
import type { FieldDef, TraceGroup, TypeDef } from '../api/types';
import {
  blockedListState,
  cycleListState,
  definitionsOf,
  draftTargetOf,
  groupListState,
  overlapListState,
  pendingListState,
  quickTargetOf,
  tableCollectionsOf,
  tableSideOf,
  typeLabelOf,
  type LibraryShape,
  type TraceNode,
  unreachedListState,
} from './relations';
import { buildSearch } from '../state/listState';
import type { GroupSemantics } from '../semantics/evaluate';
import {
  blockedHrefOf,
  cycleHrefOf,
  overlapHrefOf,
  pendingHrefOf,
  tableHref,
  uncoveredHrefOf,
  unreachedHrefOf,
} from './head';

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
// 语义层给一组的结论，默认只有篇数。
const semantics = (partial: Partial<GroupSemantics> = {}): GroupSemantics => ({
  total: 0,
  nonDropped: 0,
  lifecycleDistribution: null,
  progress: [],
  uncovered: false,
  unsourced: false,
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

  it('gives links groups no table condition and no way to create documents', () => {
    const tables = [
      { name: 'tasks', type: 'task', views: [{ view: 'table', id: 'list', name: 'List', columns: ['id'] }] },
    ];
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
      // 就算上游组带了编号或集合，links 组也不进表格、不就地新建。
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
      expect(tableSideOf(links)).toBeNull();
      expect(tableCollectionsOf(links)).toEqual([]);
      expect(tableCollectionsOf(links, 'ids')).toEqual([]);
      expect(tableCollectionsOf(links, 'query')).toEqual([]);
      expect(groupListState(links, doc, types, 'tasks')).toBeNull();
      expect(draftTargetOf(links, defs, doc, collections)).toBeNull();
      expect(quickTargetOf(links, defs, doc, types, collections, 'zh-CN')).toBeNull();
      expect(tableHref(links, doc, types, tables, 'zh-CN')).toBeUndefined();
    }
  });
});

describe('where "show in table" leads', () => {
  const doc = node({ id: 'T-0001', type: 'task' });

  it('carries the condition of a batch of numbers, or of the folder', () => {
    const need = upstream('requirement', { holderType: 'task', targetTypes: ['requirement'], ids: ['REQ-001'], collections: ['requirements'] });
    expect(groupListState(need, doc, types, 'requirements')).toEqual({
      collection: 'requirements',
      q: '',
      tags: [],
      conditions: [{ field: 'id', values: ['REQ-001'], unset: false, other: false, from: '', to: '' }],
      semantic: [],
      relative: [],
      folder: undefined,
      sort: [],
      page: 1,
    });
    expect(groupListState(children(task, 'tasks'), doc, types, 'tasks')?.folder).toBe('T-0001');
  });

  it('has no address for a reference list on the query side; an upstream list goes by numbers', () => {
    const depends = downstream('tasks', task, 'depends');
    expect(groupListState(depends, doc, types, 'tasks')).toBeNull();
    // 上游的引用列表是按编号取的，照样能落到表格里。
    const up = upstream('depends', { ids: ['T-0002', 'T-0003'], collections: ['tasks', 'tasks/archive'] });
    expect(tableCollectionsOf(up)).toEqual(['tasks', 'tasks/archive']);
    expect(groupListState(up, doc, types, 'tasks')?.conditions[0].values).toEqual(['T-0002', 'T-0003']);
    // 单个引用的下游带 in.<字段>，用的是入向那一头的字段，不是组里自己的名字。
    const guardian = downstream('tasks', task, 'guardian');
    expect(groupListState(guardian, doc, types, 'tasks')?.conditions).toEqual([
      { field: 'guardian', values: ['T-0001'], unset: false, other: false, from: '', to: '' },
    ]);
  });

  it('lands on the collection asked for when a group spans every collection of a type', () => {
    // 追溯视图里一个关系一组：同一个类型有好几个集合时，入向说的是同一条关系，落在调用方要的那个集合上。
    const spread: TraceGroup = {
      ...downstream('tasks', task, 'guardian'),
      inbound: [
        { collection: 'tasks', type: 'task', field: 'guardian' },
        { collection: 'tasks/archive', type: 'task', field: 'guardian' },
      ],
    };
    expect(groupListState(spread, doc, types, 'tasks/archive')).toMatchObject({
      collection: 'tasks/archive',
      conditions: [{ field: 'guardian', values: ['T-0001'] }],
    });
    expect(groupListState(spread, doc, types, 'tasks')?.collection).toBe('tasks');
    // 不在入向里的集合不行；入向说的是好几条关系时带不出条件。
    expect(groupListState(spread, doc, types, 'notes')).toBeNull();
    const several: TraceGroup = {
      ...spread,
      inbound: [...spread.inbound, { collection: 'notes', type: 'note', field: 'other' }],
    };
    expect(groupListState(several, doc, types, 'tasks')).toBeNull();
  });

  it('gives no address into the table when the listed documents come from several types', () => {
    const tables = [
      { name: 'requirements', type: 'requirement', views: [{ view: 'table', id: 'list', name: 'List', columns: ['id'] }] },
      { name: 'testcases', type: 'testcase', views: [{ view: 'table', id: 'list', name: 'List', columns: ['id'] }] },
    ];
    // 指向需求和测试用例两个类型的引用：条件带得出来，但只能进其中一个集合，其余的在那张表里看不见。
    const wide = upstream('subject', {
      ids: ['REQ-001', 'T-0001'],
      targetTypes: ['requirement', 'testcase'],
      collections: ['requirements', 'testcases'],
    });
    expect(tableHref(wide, doc, types, tables, 'en')).toBeUndefined();
    // 只指向一个类型时照常落到它的集合。
    const single = upstream('subject', { ids: ['REQ-001'], targetTypes: ['requirement'], collections: ['requirements'] });
    expect(tableHref(single, doc, types, tables, 'en')).toContain('col=requirements');
  });

  it('lands the unreached badge on the list of everything not reached in this collection', () => {
    // 准则指着需求。没到的徽章旁边那条链接带着 unreached 条件，落到被指着的那一头的集合里。
    const criterion = type('criterion', 'Criterion', [
      field('milestone', { type: 'ref', of: ['requirement'], label: 'Milestone', extensions: { trace: 'derive' } }),
    ]);
    const released = type('requirement', 'Requirement', [field('state', { type: 'string' })]);
    // 表格视图的列只有需求自己的一个字段：视图要按这一篇自己的类型认，按组里列出来的准则认就一列都不剩。
    const tables = [
      { name: 'requirements', type: 'requirement', views: [{ view: 'table', id: 'list', name: 'List', columns: ['state'] }] },
    ];
    const open = node({ id: 'REQ-0001', type: 'requirement' });
    const all = [criterion, released];
    const listed = (extra: Partial<TraceGroup>): TraceGroup => ({ ...downstream('criteria', criterion, 'milestone'), ...extra });
    expect(buildSearch(unreachedListState({ holder: criterion, field: criterion.fields[0] }, 'requirements'))).toBe(
      '?col=requirements&unreached.criterion.milestone=1',
    );
    const listedGroup = listed({});
    const defs = definitionsOf(listedGroup, all);
    expect(unreachedHrefOf(semantics({ reached: { reached: false, total: 2, met: 1, unjudged: 0 } }), open, defs, all, tables, 'en')).toContain(
      'col=requirements&view=list&unreached.criterion.milestone=1',
    );
    // 到了的时候清单是空的；语义层没判（这一篇作废、结论没到）时没有徽章。几种都不给链接。
    expect(unreachedHrefOf(semantics({ reached: { reached: true, total: 1, met: 1, unjudged: 0 } }), open, defs, all, tables, 'en')).toBeUndefined();
    expect(unreachedHrefOf(semantics(), open, defs, all, tables, 'en')).toBeUndefined();
    expect(unreachedHrefOf(undefined, open, defs, all, tables, 'en')).toBeUndefined();
    // 未覆盖的那条链接是同一个道理。
    expect(uncoveredHrefOf(semantics({ uncovered: true }), open, defs, all, tables, 'en')).toContain(
      'col=requirements&view=list&unreferenced.criterion.milestone=1',
    );
    expect(uncoveredHrefOf(semantics(), open, defs, all, tables, 'en')).toBeUndefined();
  });

  it('lands the blocked and cycle badges on the lists of everything blocked or on a cycle in this collection', () => {
    const tables = [{ name: 'tasks', type: 'task', views: [{ view: 'table', id: 'list', name: 'List', columns: ['guardian'] }] }];
    const member = node({ id: 'T-0001', type: 'task' });
    const listed = upstream('depends', { ids: ['T-0002'], collections: ['tasks'] });
    const defs = definitionsOf(listed, types);
    const depends = task.fields.find((item) => item.name === 'depends')!;
    expect(buildSearch(blockedListState({ holder: task, field: depends }, 'tasks'))).toBe('?col=tasks&blocked.task.depends=1');
    expect(buildSearch(cycleListState({ holder: task, field: depends }, 'tasks'))).toBe('?col=tasks&cycle.task.depends=1');
    expect(blockedHrefOf(semantics({ blocked: 2 }), member, defs, types, tables, 'en')).toContain(
      'col=tasks&view=list&blocked.task.depends=1',
    );
    expect(cycleHrefOf(semantics({ cycle: { members: ['T-0001', 'T-0002'], path: ['T-0001', 'T-0002', 'T-0001'], file: '', line: 0 } }), member, defs, types, tables, 'en')).toContain(
      'col=tasks&view=list&cycle.task.depends=1',
    );
    // 没有阻塞的、不在环上的：没有徽章，也就没有链接。
    expect(blockedHrefOf(semantics({ blocked: 0 }), member, defs, types, tables, 'en')).toBeUndefined();
    expect(blockedHrefOf(semantics(), member, defs, types, tables, 'en')).toBeUndefined();
    expect(cycleHrefOf(semantics(), member, defs, types, tables, 'en')).toBeUndefined();
  });

  it('lands the pending and overlap badges on the lists of documents still waiting or overlapping', () => {
    const need = type('need', 'Need', [field('state', {})]);
    const report = type('report', 'Report', [
      field('state', {}),
      field('affects', { type: 'refs', of: ['need'], label: 'Affects', extensions: { trace: 'affects' } }),
    ]);
    const page = type('page', 'Page', [field('author', { type: 'strings' })]);
    const review = type('review', 'Review', [
      field('reviewer', { type: 'strings' }),
      field('target', { type: 'ref', of: ['page'], label: 'Target', extensions: { independent: { by: 'reviewer', from: 'author' } } }),
    ]);
    const all = [need, report, page, review];
    const tables = [
      { name: 'reports', type: 'report', views: [{ view: 'table', id: 'list', name: 'List', columns: ['state'] }] },
      { name: 'needs', type: 'need', views: [{ view: 'table', id: 'list', name: 'List', columns: ['state'] }] },
      { name: 'reviews', type: 'review', views: [{ view: 'table', id: 'list', name: 'List', columns: ['reviewer'] }] },
    ];
    const affects = report.fields.find((item) => item.name === 'affects')!;
    expect(buildSearch(pendingListState({ holder: report, field: affects }, 'needs'))).toBe('?col=needs&pending.report.affects=1');
    expect(buildSearch(overlapListState({ holder: review, field: review.fields[1] }, 'reviews'))).toBe(
      '?col=reviews&overlap.review.target=1',
    );
    // 还没做完挂在 affects 的下游组上：节点是被指着的那一头，链接落回它自己的集合。
    const about = node({ id: 'N-0001', type: 'need', collection: 'needs' });
    const aboutGroup = group({
      key: 'down:reports:affects',
      side: 'downstream',
      holderType: 'report',
      field: 'affects',
      targetTypes: ['need'],
      collections: [],
      inbound: [{ collection: 'reports', type: 'report', field: 'affects' }],
      ids: null,
    });
    const aboutDefs = definitionsOf(aboutGroup, all);
    expect(pendingHrefOf(semantics({ pending: 1 }), about, aboutDefs, all, tables, 'en')).toContain(
      'col=needs&view=list&pending.report.affects=1',
    );
    expect(pendingHrefOf(semantics({ pending: 0 }), about, aboutDefs, all, tables, 'en')).toBeUndefined();
    // 重合两头都有：自己指向的组里节点是持有方，落在自己的集合；对面指过来的组里持有方是列出来的评审记录。
    const own = node({ id: 'R-0001', type: 'review', collection: 'reviews' });
    const ownGroup = upstream('target', { holderType: 'review', targetTypes: ['page'], ids: ['P-0001'], collections: ['pages'] });
    const ownDefs = definitionsOf(ownGroup, all);
    expect(overlapHrefOf(semantics({ overlap: 1 }), own, ownGroup, ownDefs, all, tables, 'en')).toContain(
      'col=reviews&view=list&overlap.review.target=1',
    );
    const seen = node({ id: 'P-0001', type: 'page', collection: 'pages' });
    const seenGroup = group({
      key: 'down:pages:target',
      side: 'downstream',
      holderType: 'review',
      field: 'target',
      targetTypes: ['page'],
      collections: [],
      inbound: [{ collection: 'reviews', type: 'review', field: 'target' }],
      ids: null,
    });
    const seenDefs = definitionsOf(seenGroup, all);
    expect(overlapHrefOf(semantics({ overlap: 1 }), seen, seenGroup, seenDefs, all, tables, 'en')).toContain(
      'col=reviews&view=list&overlap.review.target=1',
    );
    // 集合没带类型时认不出持有方是哪个类型，不给链接；没有重合时不带链接。
    expect(
      overlapHrefOf(semantics({ overlap: 1 }), seen, seenGroup, seenDefs, all, [{ name: 'reviews', views: tables[2].views }], 'en'),
    ).toBeUndefined();
    expect(overlapHrefOf(semantics({ overlap: 0 }), own, ownGroup, ownDefs, all, tables, 'en')).toBeUndefined();
    // 没声明 independent 的关系没有重合。
    const plain = upstream('depends', { ids: ['T-0002'], collections: ['tasks'] });
    expect(
      overlapHrefOf(semantics({ overlap: 1 }), node({ id: 'T-0001', type: 'task' }), plain, definitionsOf(plain, types), types, [
        { name: 'tasks', type: 'task', views: [{ view: 'table', id: 'list', name: 'List', columns: ['guardian'] }] },
      ], 'en'),
    ).toBeUndefined();
  });

  it('follows the end of a two-way relation that holds the documents, and gives up when both do', () => {
    const ticket = type('ticket', 'Ticket', [
      field('relates', { type: 'ref', of: ['issue'], label: 'Relates', symmetric: true }),
    ]);
    const issue = type('issue', 'Issue', [
      field('tickets', { type: 'ref', of: ['ticket'], label: 'Tickets', symmetric: true }),
    ]);
    const both = [ticket, issue];
    const me = node({ id: 'T-0001', type: 'ticket', collection: 'tickets' });
    // 两头都读了的一组：自己指向的按编号，指向自己的按条件。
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
    // 普通的组：按编号取的走编号，按条件取的走条件。
    expect(tableSideOf(upstream('guardian', { ids: [] }))).toBe('ids');
    expect(tableSideOf(downstream('tasks', task, 'depends'))).toBe('query');
    // 只有自己指向的那一头有文档：按编号。
    expect(tableSideOf(merged())).toBe('ids');
    expect(tableCollectionsOf(merged(), 'ids')).toEqual(['issues']);
    // 自己没指向谁、对面指向自己：按条件，落在持有字段的那些文档所在的集合。
    expect(tableSideOf(merged({ ids: [], total: 1 }))).toBe('query');
    expect(tableCollectionsOf(merged({ ids: [], total: 1 }), 'query')).toEqual(['issues']);
    expect(groupListState(merged({ ids: [], total: 1 }), me, both, 'issues', 'query')?.conditions[0]).toMatchObject({
      field: 'tickets',
      values: ['T-0001'],
    });
    // 两头都有：一张表放不下“或者”，不给。
    expect(tableSideOf(merged({ total: 2 }))).toBeNull();
    // 引用指向的编号找不到不算有文档。
    expect(tableSideOf(merged({ missing: ['T-0009'] }))).toBe('query');
  });

  it('names the collections a group can lead to', () => {
    expect(tableCollectionsOf(downstream('tasks', task, 'depends'))).toEqual(['tasks']);
    const need = upstream('requirement', { collections: ['requirements'] });
    expect(tableCollectionsOf(need)).toEqual(['requirements']);
    const depends = upstream('depends', { collections: ['tasks', 'tasks/archive'] });
    expect(tableCollectionsOf(depends)).toEqual(['tasks', 'tasks/archive']);
  });
});
