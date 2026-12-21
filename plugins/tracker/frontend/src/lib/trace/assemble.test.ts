import { describe, expect, it } from 'vitest';
import type { FieldDef, FieldFacet, RelationTrace, TraceKind, TraceRow, TypeDef } from '../api/types';
import { groupsOf, type GraphReader } from './assemble';
import { childrenField, indexRelation, type RelationIndex } from './graph';
import { progressOf } from './judgments';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const type = (name: string, fields: FieldDef[]): TypeDef => ({ name, label: name, valid: true, issues: [], fields });

// 同引擎测试的那一套：落实（任务 → 需求）、依赖（任务 → 任务）、自指的相关（任务的冲突）、两头都写了的
// 相关（任务 ↔ 需求）、只在对面写了的相关（备注阻塞任务），和一个不写 trace 的普通引用。
const task = type('task', [
  field('title', { type: 'string', required: true }),
  field('state', { type: 'enum', values: ['todo', 'doing', 'done'], done: ['done'] }),
  field('requirement', { type: 'ref', of: 'requirement', trace: 'derive' }),
  field('depends', { type: 'refs', of: 'task', trace: 'depends' }),
  field('conflict', { type: 'refs', of: 'task', trace: 'related' }),
  field('linked', { type: 'ref', of: 'requirement', trace: 'related' }),
]);
const requirement = type('requirement', [
  field('title', { type: 'string', required: true }),
  field('state', { type: 'enum', values: ['draft', 'released'], done: ['released'] }),
  field('tasks', { type: 'refs', of: 'task', trace: 'related' }),
]);
const note = type('note', [
  field('title', { type: 'string', required: true }),
  field('task', { type: 'ref', of: 'task' }),
  field('blocking', { type: 'refs', of: 'task', trace: 'related' }),
  field('sibling', { type: 'ref' }),
]);
const leaf = type('leaf', [field('title', { type: 'string', required: true })]);
const types = [task, requirement, note, leaf];
const collections = [
  { name: 'tasks', type: 'task' },
  { name: 'archive', type: 'task' },
  { name: 'requirements', type: 'requirement' },
  { name: 'notes', type: 'note' },
  { name: 'leaves', type: 'leaf' },
];

// 一篇文档：类型、子文件夹、状态和引用字段。集合按类型定。
interface Doc {
  id: string;
  type: string;
  folder?: string;
  state?: string;
  refs?: Record<string, string[]>;
}
const collectionOf: Record<string, string> = {
  task: 'tasks',
  requirement: 'requirements',
  note: 'notes',
  leaf: 'leaves',
};
const doc = (typeName: string, id: string, extra: Partial<Doc> = {}): Doc => ({
  id,
  type: typeName,
  ...extra,
});
const rowOf = (d: Doc): TraceRow => ({
  id: d.id,
  title: d.id,
  type: d.type,
  collection: collectionOf[d.type],
  folder: d.folder ?? '',
  state: d.state ?? '',
  hasErrors: false,
  expandable: true,
});
const tally = (facet: FieldFacet | null): string[] | null =>
  facet === null
    ? null
    : [...facet.values.map((value) => `${value.value}=${value.count}`), `unset=${facet.unset}`];
const idsOf = (rows: TraceRow[]): string[] => rows.map((row) => row.id);

// 照引擎的算法把每条关系的响应算出来：谁指向谁、谁找不到，文件夹里的层级也一样。
function responsesOf(docs: Doc[]): Record<string, RelationTrace> {
  const out: Record<string, RelationTrace> = {};
  const sorted = (groups: Map<string, string[]>): RelationTrace['groups'] =>
    [...groups].map(([id, holders]) => ({ id, total: holders.length, holders }));
  const add = (groups: Map<string, string[]>, target: string, holder: string): void => {
    const list = groups.get(target);
    if (list === undefined) groups.set(target, [holder]);
    else list.push(holder);
  };
  for (const holder of types) {
    for (const fieldDef of holder.fields) {
      if (fieldDef.type !== 'ref' && fieldDef.type !== 'refs') continue;
      const target = fieldDef.of ?? holder.name;
      const groups = new Map<string, string[]>();
      const missing: RelationTrace['missing'] = [];
      for (const d of docs.filter((item) => item.type === holder.name)) {
        for (const id of d.refs?.[fieldDef.name] ?? []) {
          const hit = docs.find((item) => item.id === id && item.type === target);
          if (hit === undefined) missing.push({ id: d.id, ref: id });
          else add(groups, hit.id, d.id);
        }
      }
      const relation: RelationTrace['relation'] = { type: holder.name, field: fieldDef.name, list: fieldDef.type === 'refs', targetType: target };
      if (fieldDef.trace !== undefined) relation.trace = fieldDef.trace as TraceKind;
      out[`${holder.name}.${fieldDef.name}`] = { relation, groups: sorted(groups), unset: [], uncovered: [], missing, cycles: [] };
    }
    // 子项只认自己所在的集合；文件夹名不像编号的是分组文件夹，不算上级。
    const groups = new Map<string, string[]>();
    const missing: RelationTrace['missing'] = [];
    for (const d of docs.filter((item) => item.type === holder.name)) {
      const parent = d.folder ?? '';
      if (!/^[A-Z]+-\d{4,}$/.test(parent)) continue;
      const hit = docs.find((item) => item.id === parent && collectionOf[item.type] === collectionOf[d.type]);
      if (hit === undefined) missing.push({ id: d.id, ref: parent });
      else add(groups, hit.id, d.id);
    }
    out[`${holder.name}.${childrenField}`] = {
      relation: { type: holder.name, field: childrenField, list: true, targetType: holder.name },
      groups: sorted(groups),
      unset: [],
      uncovered: [],
      missing,
      cycles: [],
    };
  }
  return out;
}

// 拼组时要查的东西。extra 盖过算出来的响应（带分布、带环的那些）；without 是还没取到的关系；rowless 是还没取到的行。
function readerOf(docs: Doc[], options: { extra?: Record<string, RelationTrace>; without?: string[]; rowless?: string[] } = {}) {
  const responses = { ...responsesOf(docs), ...(options.extra ?? {}) };
  const indexes = new Map<string, RelationIndex>();
  for (const key of Object.keys(responses)) {
    if (options.without?.includes(key) === true) continue;
    indexes.set(key, indexRelation(responses[key]));
  }
  const rows = new Map(docs.filter((d) => !options.rowless?.includes(d.id)).map((d) => [d.id, rowOf(d)]));
  const reader: GraphReader = {
    relation: (key) => indexes.get(key),
    row: (id) => rows.get(id),
  };
  return reader;
}
const nodeOf = (d: Doc): { id: string; type: string; collection: string; folder: string } => ({
  id: d.id,
  type: d.type,
  collection: collectionOf[d.type],
  folder: d.folder ?? '',
});
const groupsFor = (d: Doc, reader: GraphReader) => groupsOf(nodeOf(d), reader, types, collections);
const keysOf = (groups: ReturnType<typeof groupsOf>): string[] | undefined => groups?.map((view) => view.group.key);

const fixture = (): Doc[] => [
  doc('requirement', 'REQ-0001', { state: 'draft' }),
  doc('requirement', 'REQ-0002', { state: 'released', refs: { tasks: ['T-0001'] } }),
  doc('task', 'T-0001', {
    state: 'todo',
    refs: { requirement: ['REQ-0001'], depends: ['T-0002', 'T-0099'], conflict: ['T-0003'], linked: ['REQ-0001'] },
  }),
  doc('task', 'T-0002', { state: 'done' }),
  doc('task', 'T-0003', { refs: { conflict: ['T-0001'] } }),
  doc('task', 'T-0004', { state: 'todo', refs: { depends: ['T-0001'] } }),
  doc('task', 'T-0005', { folder: 'T-0001' }),
  doc('note', 'N-0001', { refs: { task: ['T-0001'] } }),
  doc('note', 'N-0002', { refs: { blocking: ['T-0001'] } }),
];

describe('the groups of one node, put together from the whole relations', () => {
  it('lists upstream, downstream, children and related in the order of a single document trace', () => {
    const groups = groupsFor(fixture()[2], readerOf(fixture()));
    // 上游（字段的顺序）、下游（类型的顺序；一个关系一组，任务的两个集合并在一起）、子项、相关（自己的在前）。
    expect(keysOf(groups)).toEqual([
      'up:requirement',
      'up:depends',
      'down:task:depends',
      'down:note:task',
      'down:@children',
      'rel:conflict',
      'rel:linked',
      'rel:note:blocking',
    ]);
  });

  it('fills an upstream group from the rows of what the node points at', () => {
    const groups = groupsFor(fixture()[2], readerOf(fixture()));
    const requirementGroup = groups?.[0].group;
    expect(requirementGroup).toMatchObject({
      side: 'upstream',
      kind: 'field',
      holderType: 'task',
      field: 'requirement',
      targetType: 'requirement',
      collections: ['requirements'],
      inbound: [],
      ids: ['REQ-0001'],
      total: 1,
      missing: [],
    });
    expect(idsOf(requirementGroup?.items ?? [])).toEqual(['REQ-0001']);
    // 上游的分布由目标行的状态数出来：取值按声明顺序，没出现的也在。
    expect(tally(requirementGroup?.distribution ?? null)).toEqual(['draft=1', 'released=0', 'unset=0']);
    expect(groups?.[0].pending).toBe(false);

    // 找不到的编号不占篇数，单独报出来；ids 里照旧带着它，同单篇追溯的口径。
    const depends = groups?.[1].group;
    expect(depends?.ids).toEqual(['T-0002', 'T-0099']);
    expect(depends?.missing).toEqual(['T-0099']);
    expect(depends?.total).toBe(1);
    expect(idsOf(depends?.items ?? [])).toEqual(['T-0002']);
    expect(tally(depends?.distribution ?? null)).toEqual(['todo=0', 'doing=0', 'done=1', 'unset=0']);
  });

  it('gives a downstream group every collection of the holder type and the distribution the relation carried', () => {
    const docs = fixture();
    const spread: FieldFacet = { field: 'state', values: [{ value: 'todo', count: 1 }, { value: 'done', count: 0 }], unset: 0 };
    const reader = readerOf(docs, {
      extra: {
        'task.requirement': {
          relation: { type: 'task', field: 'requirement', list: false, targetType: 'requirement', trace: 'derive' },
          groups: [{ id: 'REQ-0001', total: 1, holders: ['T-0001'], distribution: spread }],
          unset: [],
          uncovered: [],
          missing: [],
          cycles: [],
        },
      },
    });
    const groups = groupsFor(docs[2], reader);
    // 指向任务的依赖：持有方是任务的两个集合里的，一组。
    expect(groups?.[2].group).toMatchObject({
      side: 'downstream',
      kind: 'field',
      holderType: 'task',
      field: 'depends',
      targetType: 'task',
      collections: [],
      inbound: [
        { collection: 'tasks', type: 'task', field: 'depends' },
        { collection: 'archive', type: 'task', field: 'depends' },
      ],
      ids: null,
      total: 1,
      missing: [],
    });
    expect(idsOf(groups?.[2].group.items ?? [])).toEqual(['T-0004']);
    // 需求那一头：下游的分布直接用关系响应里的，进展的判断照用。
    const uncovered = groupsFor(docs[0], reader)?.find((view) => view.group.key === 'down:task:requirement')?.group;
    expect(uncovered?.distribution).toEqual(spread);
    expect(uncovered === undefined ? undefined : progressOf(task, uncovered)).toEqual({ done: 0, total: 1 });
  });

  it('lists the children in the same-named folder, and the parent the folder is named after', () => {
    const docs = [
      doc('task', 'T-0001'),
      doc('task', 'T-0002', { folder: 'T-0001', refs: { depends: ['T-0001'] } }),
      // 以一个不存在的编号命名的文件夹：里面的文档缺上级。
      doc('task', 'T-0003', { folder: 'T-0042' }),
      // 普通的分组文件夹：没有上级。
      doc('task', 'T-0004', { folder: 'backlog' }),
      // 文件名不是编号：路径型 id，也有它的上级。
      doc('task', '~tasks/T-0001/misc.md', { folder: 'T-0001' }),
    ];
    const reader = readerOf(docs);
    const child = groupsFor(docs[1], reader);
    // 上级排在上游的各组后面、下游的前面。空的组照样拼出来（同单篇追溯），画不画由拍平的时候定。
    expect(keysOf(child)).toEqual([
      'up:requirement',
      'up:depends',
      'up:@parent',
      'down:task:depends',
      'down:note:task',
      'rel:conflict',
      'rel:linked',
      'rel:note:blocking',
    ]);
    expect(child?.[2].group).toMatchObject({
      side: 'upstream',
      kind: 'parent',
      holderType: 'task',
      field: '',
      targetType: 'task',
      collections: ['tasks'],
      inbound: [],
      ids: ['T-0001'],
      total: 1,
      missing: [],
    });
    expect(idsOf(child?.[2].group.items ?? [])).toEqual(['T-0001']);

    const orphan = groupsFor(docs[2], reader)?.find((view) => view.group.key === 'up:@parent');
    expect(orphan?.group.total).toBe(0);
    expect(orphan?.group.items).toEqual([]);
    expect(orphan?.group.missing).toEqual(['T-0042']);
    // 分组文件夹里的没有这一组。
    expect(keysOf(groupsFor(docs[3], reader))?.includes('up:@parent')).toBe(false);

    const parent = groupsFor(docs[0], reader)?.find((view) => view.group.key === 'down:@children');
    expect(parent?.group).toMatchObject({ side: 'downstream', kind: 'children', inbound: [{ collection: 'tasks', type: 'task', field: '' }] });
    expect(idsOf(parent?.group.items ?? [])).toEqual(['T-0002', '~tasks/T-0001/misc.md']);
    // 路径型 id 的那一篇有上级，没有子项那一组。
    const misc = groupsFor(docs[4], reader);
    expect(misc?.map((view) => view.group.key)).toEqual([
      'up:requirement',
      'up:depends',
      'up:@parent',
      'down:task:depends',
      'down:note:task',
      'rel:conflict',
      'rel:linked',
      'rel:note:blocking',
    ]);
    expect(misc?.[2].group).toMatchObject({ kind: 'parent', ids: ['T-0001'] });
  });

  it('merges a relation written on both sides into one group, own side first, and leaves the rest on their own', () => {
    const groups = groupsFor(fixture()[2], readerOf(fixture()));
    const byKey = new Map(groups?.map((view) => [view.group.key, view.group]));
    // 自指的相关两头读的是同一个字段：T-0003 和 T-0001 互相冲突，只列一次。入向按库给出的集合顺序。
    expect(byKey.get('rel:conflict')).toMatchObject({
      side: 'related',
      ids: ['T-0003'],
      inbound: [
        { collection: 'tasks', type: 'task', field: 'conflict' },
        { collection: 'archive', type: 'task', field: 'conflict' },
      ],
      total: 1,
    });
    expect(idsOf(byKey.get('rel:conflict')?.items ?? [])).toEqual(['T-0003']);
    // 两头都写了的相关并成一组：自己指向的需求在前，指向自己的在后。
    expect(byKey.get('rel:linked')).toMatchObject({
      holderType: 'task',
      targetType: 'requirement',
      ids: ['REQ-0001'],
      collections: ['requirements'],
      inbound: [{ collection: 'requirements', type: 'requirement', field: 'tasks' }],
      total: 2,
    });
    expect(idsOf(byKey.get('rel:linked')?.items ?? [])).toEqual(['REQ-0001', 'REQ-0002']);
    // 没并进去的对面那一头各成一组，和下游一样读。
    expect(byKey.get('rel:note:blocking')).toMatchObject({ holderType: 'note', targetType: 'note', ids: null });
    expect(idsOf(byKey.get('rel:note:blocking')?.items ?? [])).toEqual(['N-0002']);
  });

  it('waits until every relation of the type has arrived', () => {
    const docs = fixture();
    expect(groupsFor(docs[2], readerOf(docs, { without: ['task.depends'] }))).toBeUndefined();
    // 别的类型的、和它连不上的关系没到不影响。
    expect(groupsFor(docs[2], readerOf(docs, { without: ['note.sibling'] }))).toBeDefined();
    // 类型都读不到时也拼不出来。
    expect(groupsOf(nodeOf(docs[2]), readerOf(docs), [], collections)).toBeUndefined();
  });

  it('marks a group whose rows are still on their way, and leaves its distribution out until they are here', () => {
    const docs = fixture();
    const waiting = groupsFor(docs[2], readerOf(docs, { rowless: ['T-0002'] }))?.[1];
    expect(waiting?.group.items).toEqual([]);
    expect(waiting?.group.distribution).toBeNull();
    expect(waiting?.pending).toBe(true);
    // 下游的分布不靠行，等行的时候就已经有了。
    const downstream = groupsFor(docs[2], readerOf(docs, { rowless: ['T-0004'] }))?.[2];
    expect(downstream?.pending).toBe(true);
    expect(downstream?.own).toEqual([]);
    expect(downstream?.theirs).toEqual(['T-0004']);
  });

  it('reports the cycle the node is on, starting from the node', () => {
    const docs = [
      doc('task', 'T-0001', { refs: { depends: ['T-0004'] } }),
      doc('task', 'T-0004', { refs: { depends: ['T-0001'] } }),
      doc('task', 'T-0007', { refs: { depends: ['T-0007'] } }),
      doc('task', 'T-0030', { refs: { depends: ['T-0001'] } }),
    ];
    const cycle = { members: ['T-0001', 'T-0004'], path: ['T-0001', 'T-0004', 'T-0001'] };
    const plain = responsesOf(docs)['task.depends'];
    const reader = readerOf(docs, { extra: { 'task.depends': { ...plain, cycles: [cycle, { members: ['T-0007'], path: ['T-0007', 'T-0007'] }] } } });
    const dependsOf = (d: Doc) => groupsFor(d, reader)?.find((view) => view.group.key === 'up:depends')?.group.cycle;
    expect(dependsOf(docs[0])?.members).toEqual(['T-0001', 'T-0004']);
    expect(dependsOf(docs[1])?.members).toEqual(['T-0004', 'T-0001']);
    expect(dependsOf(docs[2])?.members).toEqual(['T-0007']);
    // 指进环里但不在环上：没有。
    expect(dependsOf(docs[3])).toBeUndefined();
    // 别的组都不带。
    expect(groupsFor(docs[0], reader)?.find((view) => view.group.key === 'down:task:depends')?.group.cycle).toBeUndefined();
  });

  it('counts a state outside the enum after the declared values, and no state as unset', () => {
    const docs = [
      doc('task', 'T-0001', { refs: { depends: ['T-0002', 'T-0003', 'T-0004'] } }),
      doc('task', 'T-0002', { state: 'done' }),
      doc('task', 'T-0003'),
      doc('task', 'T-0004', { state: 'someday' }),
    ];
    const depends = groupsFor(docs[0], readerOf(docs))?.find((view) => view.group.key === 'up:depends');
    expect(tally(depends?.group.distribution ?? null)).toEqual(['todo=0', 'doing=0', 'done=1', 'someday=1', 'unset=1']);
  });
});
