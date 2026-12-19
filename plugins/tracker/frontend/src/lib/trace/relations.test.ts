import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import {
  draftTargetOf,
  groupListState,
  quickTargetOf,
  tableCollectionsOf,
  tableSideOf,
  traceGroups,
  type GroupData,
  type LibraryShape,
  type TraceNode,
} from './relations';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const type = (name: string, label: string, fields: FieldDef[]): TypeDef => ({
  name,
  label,
  valid: true,
  issues: [],
  fields,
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
  field('requirement', { type: 'ref', of: 'requirement', label: 'Requirement', trace: 'derive' }),
  field('depends', { type: 'refs', of: 'task', label: 'Depends on', trace: 'depends' }),
  field('guardian', { type: 'ref', label: 'Guardian' }),
]);
const requirement = type('requirement', 'Requirement', [
  field('conflict', { type: 'ref', of: 'requirement', label: 'Conflicts with', trace: 'related' }),
  field('project', { type: 'ref', of: 'project', label: 'Project' }),
]);
const testcase = type('testcase', 'Test case', [
  field('covers', { type: 'refs', of: 'requirement', label: 'Covers' }),
]);
const project = type('project', 'Project', [field('title', { required: true })]);

const collections = [
  collection('tasks', 'task'),
  collection('requirements', 'requirement'),
  collection('testcases', 'testcase'),
];
// 任务另有一个集合：写了 of 的字段要去那个类型的各个集合里找。
const archived = [...collections, collection('tasks/archive', 'task')];

const node = (partial: Partial<TraceNode> & Pick<TraceNode, 'id' | 'type'>): TraceNode => ({
  collection: partial.type + 's',
  folder: '',
  title: partial.id,
  fields: {},
  hasErrors: false,
  ...partial,
});

const keys = (groups: { key: string }[]): string[] => groups.map((group) => group.key);
const params = (query: { params: URLSearchParams }): [string, string][] => [...query.params.entries()];

describe('the groups of a document', () => {
  it('reads its own reference fields as upstream, one group per field, in the order of the type', () => {
    const doc = node({
      id: 'T-0001',
      type: 'task',
      fields: { requirement: ' REQ-001 ', depends: ['T-0002', 'T-0003', 'T-0002', ' '] },
    });
    const groups = traceGroups(doc, [task, requirement, testcase], archived);
    const requirementGroup = groups.find((group) => group.key === 'up:requirement')!;
    expect(requirementGroup.side).toBe('upstream');
    expect(requirementGroup.field?.name).toBe('requirement');
    expect(requirementGroup.holderType).toBe(task);
    expect(requirementGroup.targetType).toBe(requirement);
    expect(requirementGroup.ids).toEqual(['REQ-001']); // 两头的空白去掉
    expect(requirementGroup.collections).toEqual(['requirements']);
    expect(requirementGroup.queries).toBeNull();
    expect(requirementGroup.create).toBe('quick');
    // 重复的编号只列一次，空白的不要。
    const depends = groups.find((group) => group.key === 'up:depends')!;
    expect(depends.ids).toEqual(['T-0002', 'T-0003']);
    // 写了 of：指向的类型有几个集合就都去找。
    expect(depends.collections).toEqual(['tasks', 'tasks/archive']);
  });

  it("reads a field without of as pointing at the document's own collection only", () => {
    const doc = node({ id: 'T-0001', type: 'task', fields: { guardian: 'T-0009' } });
    const guardian = traceGroups(doc, [task, requirement], archived).find((group) => group.key === 'up:guardian')!;
    expect(guardian.targetType).toBe(task);
    expect(guardian.collections).toEqual(['tasks']);
    expect(guardian.ids).toEqual(['T-0009']);
  });

  it("falls back to the document's own collection when the target type has no collection", () => {
    const doc = node({ id: 'REQ-001', type: 'requirement', fields: { project: 'P-0001' } });
    const groups = traceGroups(doc, [requirement, project], collections);
    expect(groups.find((group) => group.key === 'up:project')?.collections).toEqual(['requirements']);
    // 目标类型读不到（of 指向不存在的类型）：照样列出编号，只是不下判断。
    const lost = traceGroups(doc, [requirement], collections).find((group) => group.key === 'up:project')!;
    expect(lost.targetType).toBeNull();
    expect(lost.collections).toEqual(['requirements']);
  });

  it('lists the folder parent as upstream, and only numbered documents get the children group', () => {
    const child = node({ id: 'T-0005', type: 'task', folder: 'T-0001' });
    const groups = traceGroups(child, [task], collections);
    const parent = groups.find((group) => group.key === 'up:@parent')!;
    expect(parent.ids).toEqual(['T-0001']);
    expect(parent.field).toBeNull();
    expect(parent.targetType).toBe(task);
    expect(parent.create).toBe('none');
    const children = groups.find((group) => group.key === 'down:@children')!;
    expect(children.children).toBe(true);
    expect(children.queries?.[0].collection).toBe('tasks');
    expect(children.queries?.[0].params.get('folder')).toBe('T-0001/T-0005');
    expect(children.queries?.[0].params.get('pageSize')).toBe('50');
    expect(children.create).toBe('child');

    // 在普通的分组文件夹里没有上级；路径型 id 的文档没有子项。
    const grouped = traceGroups(node({ id: 'T-0002', type: 'task', folder: '官网改版' }), [task], collections);
    expect(keys(grouped)).not.toContain('up:@parent');
    const pathId = traceGroups(node({ id: '~tasks/会议记录.md', type: 'task' }), [task], collections);
    expect(keys(pathId)).not.toContain('down:@children');
  });

  it('reads every field of other types that points at this type as downstream, one group per collection', () => {
    const doc = node({ id: 'REQ-001', type: 'requirement' });
    const groups = traceGroups(doc, [task, requirement, testcase], archived);
    const downstream = groups.filter((group) => group.side === 'downstream');
    expect(keys(downstream)).toEqual([
      'down:tasks:requirement',
      'down:tasks/archive:requirement',
      'down:testcases:covers',
      'down:@children',
    ]);
    const single = downstream[0];
    expect(single.holderType).toBe(task);
    expect(single.targetType).toBe(task);
    expect(single.create).toBe('draft');
    expect(params(single.queries![0])).toEqual([
      ['name', 'tasks'],
      ['in.requirement', 'REQ-001'],
      ['pageSize', '50'],
    ]);
    // 引用列表是“含有”。
    expect(downstream[2].queries![0].params.get('has.covers')).toBe('REQ-001');
    expect(downstream[2].queries![0].params.has('in.covers')).toBe(false);
  });

  it("looks for a field without of in the document's own collection only, on the downstream side too", () => {
    const doc = node({ id: 'T-0001', type: 'task', collection: 'tasks/archive' });
    const groups = traceGroups(doc, [task], archived);
    expect(keys(groups.filter((group) => group.side === 'downstream'))).toEqual([
      'down:tasks:depends',
      'down:tasks/archive:depends',
      'down:tasks/archive:guardian',
      'down:@children',
    ]);
  });

  it('puts upstream before downstream, each in one stretch', () => {
    const groups = traceGroups(node({ id: 'T-0001', type: 'task' }), [task, requirement], collections);
    expect(keys(groups)).toEqual([
      'up:requirement',
      'up:depends',
      'up:guardian',
      'down:tasks:depends',
      'down:tasks:guardian',
      'down:@children',
    ]);
    expect(groups.slice(0, 3).every((group) => group.side === 'upstream')).toBe(true);
    expect(groups.slice(3).every((group) => group.side === 'downstream')).toBe(true);
  });

  it('only has the children group for a type nobody relates to', () => {
    const loner = type('milestone', 'Milestone', [field('title', { required: true })]);
    expect(keys(traceGroups(node({ id: 'M-0001', type: 'milestone' }), [task, requirement, loner], collections))).toEqual([
      'down:@children',
    ]);
  });

  it('reads a self-related field from both ends as one group', () => {
    const doc = node({ id: 'REQ-001', type: 'requirement', fields: { conflict: 'REQ-002' } });
    const groups = traceGroups(doc, [task, requirement], collections);
    const related = groups.filter((group) => group.side === 'related');
    expect(keys(related)).toEqual(['rel:conflict']);
    expect(related[0].ids).toEqual(['REQ-002']);
    expect(related[0].targetType).toBe(requirement);
    expect(params(related[0].queries![0])).toEqual([
      ['name', 'requirements'],
      ['in.conflict', 'REQ-001'],
      ['pageSize', '50'],
    ]);
    expect(related[0].create).toBe('quick');
    // 没有并进下游：同一个关系只算一条。
    expect(keys(groups)).not.toContain('down:requirements:conflict');
    // 相关排在下游之后。
    expect(keys(groups).slice(-1)).toEqual(['rel:conflict']);
  });

  it('shows a relation declared on the other type to the type it points at', () => {
    const change = type('change', 'Change', [
      field('affects', { type: 'refs', of: 'task', label: 'Affects', trace: 'related' }),
    ]);
    const doc = node({ id: 'T-0001', type: 'task' });
    const groups = traceGroups(doc, [task, change], [...collections, collection('changes', 'change')]);
    const related = groups.filter((group) => group.side === 'related');
    expect(keys(related)).toEqual(['rel:changes:affects']);
    expect(related[0].ids).toBeNull();
    expect(related[0].queries?.[0].params.get('has.affects')).toBe('T-0001');
    expect(related[0].create).toBe('draft');
  });

  it('merges a relation declared at both ends into one group', () => {
    const ticket = type('ticket', 'Ticket', [
      field('relates', { type: 'ref', of: 'issue', label: 'Relates', trace: 'related' }),
    ]);
    const issue = type('issue', 'Issue', [
      field('relates', { type: 'ref', of: 'ticket', label: 'Relates', trace: 'related' }),
    ]);
    const shape = [collection('tickets', 'ticket'), collection('issues', 'issue')];
    const doc = node({ id: 'T-0001', type: 'ticket', collection: 'tickets', fields: { relates: 'T-0009' } });
    const related = traceGroups(doc, [ticket, issue], shape).filter((group) => group.side === 'related');
    // 一组里两头都读：它指向的（按编号），和指向它的（按条件）。
    expect(keys(related)).toEqual(['rel:relates']);
    expect(related[0].ids).toEqual(['T-0009']);
    expect(related[0].targetType).toBe(issue);
    expect(related[0].queries?.map((query) => query.collection)).toEqual(['issues']);
    expect(related[0].queries?.[0].params.get('in.relates')).toBe('T-0001');
    expect(related[0].create).toBe('quick');

    // 从对面读是同一组：镜像。
    const other = node({ id: 'T-0002', type: 'issue', collection: 'issues' });
    const mirrored = traceGroups(other, [ticket, issue], shape).filter((group) => group.side === 'related');
    expect(keys(mirrored)).toEqual(['rel:relates']);
    expect(mirrored[0].collections).toEqual(['tickets']);
  });

  it('does not merge when it cannot tell which of its own fields the other end pairs with', () => {
    const ticket = type('ticket', 'Ticket', [
      field('relates', { type: 'ref', of: 'issue', label: 'Relates', trace: 'related' }),
      field('duplicates', { type: 'ref', of: 'issue', label: 'Duplicates', trace: 'related' }),
    ]);
    const issue = type('issue', 'Issue', [
      field('relates', { type: 'ref', of: 'ticket', label: 'Relates', trace: 'related' }),
    ]);
    const shape = [collection('tickets', 'ticket'), collection('issues', 'issue')];
    const doc = node({ id: 'T-0001', type: 'ticket', collection: 'tickets' });
    const related = traceGroups(doc, [ticket, issue], shape).filter((group) => group.side === 'related');
    // 自己有两个相关字段指向那个类型：分不清对面那一条该并给谁，各成一组。
    expect(keys(related)).toEqual(['rel:relates', 'rel:duplicates', 'rel:issues:relates']);
    expect(related[0].queries).toEqual([]);
    expect(related[2].create).toBe('draft');
  });
});

describe('what the actions of a group do', () => {
  const doc = node({ id: 'REQ-001', type: 'requirement', fields: { project: 'P-0001', conflict: 'REQ-002' } });

  it('opens a draft that points back at the document, in the collection the holder type lives in', () => {
    const groups = traceGroups(doc, [task, requirement, testcase], collections);
    const single = groups.find((group) => group.key === 'down:tasks:requirement')!;
    expect(draftTargetOf(single, doc, collections)).toEqual({
      type: task,
      collection: 'tasks',
      folder: '',
      initial: { requirement: 'REQ-001' },
    });
    const list = groups.find((group) => group.key === 'down:testcases:covers')!;
    expect(draftTargetOf(list, doc, collections)?.initial).toEqual({ covers: ['REQ-001'] });
    // 上游和相关自己这一头走另一条路，不开草稿。
    expect(draftTargetOf(groups.find((group) => group.key === 'up:project')!, doc, collections)).toBeNull();
    expect(draftTargetOf(groups.find((group) => group.key === 'rel:conflict')!, doc, collections)).toBeNull();
  });

  it('opens the draft in the same collection and folder when the document itself is of the holder type', () => {
    const child = node({ id: 'T-0005', type: 'task', collection: 'tasks/archive', folder: '归档' });
    const group = traceGroups(child, [task], archived).find((item) => item.key === 'down:tasks/archive:depends')!;
    expect(draftTargetOf(group, child, archived)).toEqual({
      type: task,
      collection: 'tasks/archive',
      folder: '归档',
      initial: { depends: ['T-0005'] },
    });
  });

  it('gives no draft when the holder type has several collections and the document is in none of them', () => {
    const holder = type('holder', 'Holder', [field('requirement', { type: 'ref', of: 'requirement' })]);
    const one = [...collections, collection('holders/a', 'holder')];
    const groups = traceGroups(doc, [holder], one);
    expect(keys(groups.filter((item) => item.key.startsWith('down:holders')))).toEqual(['down:holders/a:requirement']);
    // 只有一个集合时建在它的根目录；有两个又分不清该建在哪个时不给。
    expect(draftTargetOf(groups.find((item) => item.key === 'down:holders/a:requirement')!, doc, one)).not.toBeNull();
    const two = [...one, collection('holders/b', 'holder')];
    const both = traceGroups(doc, [holder], two).filter((item) => item.key.startsWith('down:holders'));
    expect(both).toHaveLength(2);
    for (const item of both) expect(draftTargetOf(item, doc, two)).toBeNull();
  });

  it('puts a new sub-item into the folder named after the document, created on save', () => {
    const group = traceGroups(doc, [requirement], collections).find((item) => item.key === 'down:@children')!;
    expect(draftTargetOf(group, doc, collections)).toEqual({
      type: requirement,
      collection: 'requirements',
      folder: 'REQ-001',
      initial: {},
      mkdir: true,
    });
  });

  it('offers the quick creation only on the upstream side, and only for a single reference', () => {
    const asking = type('requirement', 'Requirement', [
      ...requirement.fields,
      field('priority', { type: 'enum', values: ['low', 'high'], ask: true }),
    ]);
    const types = [task, asking, testcase];
    const taskDoc = node({ id: 'T-0001', type: 'task', collection: 'tasks/archive', folder: '归档' });
    const groups = traceGroups(taskDoc, types, archived);
    const quick = quickTargetOf(groups.find((group) => group.key === 'up:requirement')!, taskDoc, types, archived);
    expect(quick?.type).toBe(asking);
    // 文档所在的集合不属于目标类型：目标类型只有一个集合时建在它的根目录。
    expect(quick?.collection).toBe('requirements');
    expect(quick?.folder).toBe('');
    // 引用列表没有“新建…”：那条路只给单个引用的下拉框。
    expect(quickTargetOf(groups.find((group) => group.key === 'up:depends')!, taskDoc, types, archived)).toBeNull();
    // 下游和相关对面那一头走草稿，不走这条路；文件夹里的上级没有可写回的字段。
    expect(quickTargetOf(groups.find((group) => group.key === 'down:tasks:depends')!, taskDoc, types, archived)).toBeNull();
    expect(quickTargetOf(groups.find((group) => group.key === 'down:@children')!, taskDoc, types, archived)).toBeNull();
    // 表单里没有要问的字段时不给。
    const silent = quickTargetOf(
      groups.find((group) => group.key === 'up:requirement')!,
      taskDoc,
      [task, requirement],
      archived,
    );
    expect(silent).toBeNull();
  });
});

describe('where "show in table" leads', () => {
  const doc = node({ id: 'T-0001', type: 'task', fields: { requirement: 'REQ-001', depends: ['T-0002', 'T-0003'] } });

  it('carries the condition of a single reference, of a batch of numbers, or of the folder', () => {
    const groups = traceGroups(doc, [task, requirement], collections);
    expect(groupListState(groups.find((group) => group.key === 'up:requirement')!, doc, 'requirements')).toEqual({
      collection: 'requirements',
      q: '',
      tags: [],
      conditions: [{ field: 'id', values: ['REQ-001'], unset: false, other: false, from: '', to: '' }],
      folder: undefined,
      sort: [],
      page: 1,
    });
    const children = groups.find((group) => group.key === 'down:@children')!;
    expect(groupListState(children, doc, 'tasks')?.folder).toBe('T-0001');
  });

  it('has no address for a reference list: the list state cannot say has.<field>', () => {
    const groups = traceGroups(doc, [task], collections);
    expect(groupListState(groups.find((group) => group.key === 'down:tasks:depends')!, doc, 'tasks')).toBeNull();
    // 上游的引用列表是按编号取的，照样能落到表格里。
    const upstream = groups.find((group) => group.key === 'up:depends')!;
    expect(tableCollectionsOf(upstream)).toEqual(['tasks']);
    expect(groupListState(upstream, doc, 'tasks')?.conditions[0].values).toEqual(['T-0002', 'T-0003']);
  });

  it('follows the end of a two-way relation that holds the documents, and gives up when both do', () => {
    const ticket = type('ticket', 'Ticket', [
      field('relates', { type: 'ref', of: 'issue', label: 'Relates', trace: 'related' }),
    ]);
    const issue = type('issue', 'Issue', [
      field('relates', { type: 'ref', of: 'ticket', label: 'Relates', trace: 'related' }),
    ]);
    const shape = [collection('tickets', 'ticket'), collection('issues', 'issue')];
    const me = node({ id: 'T-0001', type: 'ticket', collection: 'tickets', fields: { relates: 'T-0009' } });
    const group = traceGroups(me, [ticket, issue], shape).find((item) => item.key === 'rel:relates')!;
    const one = (items: string[], missing: string[] = []): GroupData => ({ items: [], total: items.length, facets: null, missing });
    // 普通的组：按编号取的走编号，按条件取的走条件。
    const plain = traceGroups(node({ id: 'T-0001', type: 'task' }), [task, requirement], collections);
    expect(tableSideOf(plain.find((item) => item.key === 'up:requirement')!, one([]))).toBe('ids');
    expect(tableSideOf(plain.find((item) => item.key === 'down:tasks:depends')!, one([]))).toBe('query');
    // 只有自己指向的那一头有文档：按编号。
    expect(tableSideOf(group, one(['T-0009']))).toBe('ids');
    expect(tableCollectionsOf(group, 'ids')).toEqual(['issues']);
    // 自己没指向谁、对面指向自己：按条件。
    expect(tableSideOf({ ...group, ids: [] }, one(['T-0002']))).toBe('query');
    // 按条件的那一头是持有字段的那些文档所在的集合。
    expect(tableCollectionsOf({ ...group, ids: [] }, 'query')).toEqual(['issues']);
    // 两头都有：一张表放不下“或者”，不给。
    expect(tableSideOf(group, one(['T-0009', 'T-0002']))).toBeNull();
    // 引用指向的编号找不到不算有文档。
    expect(tableSideOf(group, one(['T-0002'], ['T-0009']))).toBe('query');
  });

  it('names the collections a group can lead to', () => {
    const groups = traceGroups(doc, [task, requirement], archived);
    expect(tableCollectionsOf(groups.find((group) => group.key === 'down:tasks:depends')!)).toEqual(['tasks']);
    expect(tableCollectionsOf(groups.find((group) => group.key === 'up:requirement')!)).toEqual(['requirements']);
    expect(tableCollectionsOf(groups.find((group) => group.key === 'up:depends')!)).toEqual(['tasks', 'tasks/archive']);
  });
});
