// 把一个节点在每条整条关系里的那一组拼成追溯的组：上游、上级、下游、子项、相关，顺序和单篇追溯一样。
// 拼出来的组和 GET /api/doc/trace 的组是同一个形状，所以进展、未覆盖、阻塞、成环的判断和“在表格中查看”照用。
// 纯逻辑，不认识 Svelte 和消息表。
import type {
  Collection,
  FieldDef,
  FieldFacet,
  TraceCycle,
  TraceGroup,
  TraceInbound,
  TraceRow,
  TraceSide,
  TypeDef,
} from '../api/types';
import { collectionsOfType } from '../refs/titles';
import { distributionOf } from './judgments';
import { childrenField, relationsOf, type RelationIndex } from './graph';
import type { TraceNode } from './relations';

// 一组先画这么多行，多出来的写明还有多少篇，同单篇追溯的一页。
export const groupPageSize = 50;

// 拼的时候要查的两样：取到的整条关系（按“类型.字段”）和取到的行（按编号）。没有的是 undefined。
export interface GraphReader {
  relation(key: string): RelationIndex | undefined;
  row(id: string): TraceRow | undefined;
}

// 拼好的一组：给界面画的组，和它列的文档的编号。own 是按编号取的那一头（关系写在这个节点上），
// theirs 是按条件取的那一头（关系写在列出来的那一侧）。两头都读的相关两边都有，自己指向的排在前面。
export interface ViewGroup {
  group: TraceGroup;
  own: readonly string[];
  theirs: readonly string[];
  // 要画的行还没全取到。这时组里少行是在等，不是装不下。
  pending: boolean;
}

function isRef(field: FieldDef): boolean {
  return field.type === 'ref' || field.type === 'refs';
}

// 由行上的状态数出一个枚举字段的分布，口径同引擎：取值按声明顺序、没出现的也在，取值表之外的排在最后，
// 没有值的算进 unset。
function countStates(field: FieldDef, states: readonly string[]): FieldFacet {
  const declared = field.values ?? [];
  const counts = new Map<string, number>();
  const extra = new Set<string>();
  let unset = 0;
  for (const state of states) {
    if (state === '') {
      unset += 1;
      continue;
    }
    if (!declared.includes(state)) extra.add(state);
    counts.set(state, (counts.get(state) ?? 0) + 1);
  }
  const values = [...declared, ...[...extra].sort()].map((value) => ({ value, count: counts.get(value) ?? 0 }));
  return { field: field.name, values, unset };
}

// 两份同一个字段的分布相加：一头是数出来的，一头是整条关系给的。取值的顺序照第一份，它没有的接在后面。
function addFacet(base: FieldFacet, more: FieldFacet): FieldFacet {
  const values = base.values.map((value) => ({ ...value }));
  for (const value of more.values) {
    const found = values.find((item) => item.value === value.value);
    if (found === undefined) values.push({ ...value });
    else found.count += value.count;
  }
  return { field: base.field, values, unset: base.unset + more.unset };
}

// 连着这个类型的关系还没全取到时返回 undefined：组还不完整，先不拼，免得画出来又变。
export function groupsOf(
  node: TraceNode,
  graph: GraphReader,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type'>[],
): ViewGroup[] | undefined {
  const type = types.find((item) => item.name === node.type);
  if (type === undefined) return undefined;
  const loaded = new Map<string, RelationIndex>();
  for (const def of relationsOf(node.type, types)) {
    const found = graph.relation(def.key);
    if (found === undefined) return undefined;
    loaded.set(def.key, found);
  }

  const relation = (holder: string, field: string): RelationIndex | undefined => loaded.get(`${holder}.${field}`);
  // 这一篇是持有方：它指向的文档，和它指向的、找不到的编号。
  const pointingTo = (holder: string, field: string): readonly string[] =>
    relation(holder, field)?.byHolder.get(node.id) ?? [];
  const missingOf = (holder: string, field: string): readonly string[] =>
    relation(holder, field)?.missing.get(node.id) ?? [];
  // 这一篇被指向：指向它的文档，和它们的分布。
  const holdersOf = (holder: string, field: string): readonly string[] =>
    relation(holder, field)?.byTarget.get(node.id) ?? [];
  const spreadOf = (holder: string, field: string): FieldFacet | null =>
    relation(holder, field)?.distributions.get(node.id) ?? null;

  // 到哪些集合里找：写了 of 的是那个类型的各个集合（一个都没有时退回这一篇自己所在的集合），没写的只认
  // 这一篇所在的集合。按编号取的找的是关系指向的类型，按条件取的找的是持有这个字段的类型。
  const own = (): string[] => [node.collection];
  const ofType = (typeName: string | undefined): string[] => {
    if (typeName === undefined) return own();
    const names = collectionsOfType(collections, typeName);
    return names.length > 0 ? names : own();
  };
  const targetCollections = (field: FieldDef): string[] => ofType(field.of);
  const holderCollections = (holder: TypeDef, field: FieldDef): string[] => ofType(field.of === undefined ? undefined : holder.name);
  const stateField = (typeName: string): FieldDef | undefined =>
    distributionOf(types.find((item) => item.name === typeName) ?? null);
  const statesOf = (ids: readonly string[]): string[] => ids.map((id) => graph.row(id)?.state ?? '');
  const allLoaded = (ids: readonly string[]): boolean => ids.every((id) => graph.row(id) !== undefined);
  // 这一篇在环上时它所在的那个环，从这一篇起。
  const cycleFrom = (holder: string, field: string): TraceCycle | undefined => {
    const found = relation(holder, field)?.cycles.find((cycle) => cycle.members.includes(node.id));
    if (found === undefined) return undefined;
    const at = found.members.indexOf(node.id);
    return { members: [...found.members.slice(at), ...found.members.slice(0, at)], path: found.path };
  };

  interface Head {
    key: string;
    side: TraceSide;
    kind: TraceGroup['kind'];
    holderType: string;
    field: string;
    targetType: string;
    collections: string[];
    inbound: TraceInbound[];
  }

  const groups: ViewGroup[] = [];
  // byIds：这一组是不是按编号取的（关系写在这个节点上），按条件取的组传 false；列出来的文档是 own 接 theirs，
  // 重复的只留第一处。
  const add = (
    head: Head,
    byIds: boolean,
    own: readonly string[],
    theirs: readonly string[],
    missing: readonly string[],
    distribution: FieldFacet | null,
    cycle?: TraceCycle,
  ): void => {
    const listed = [...new Set([...own, ...theirs])];
    const group: TraceGroup = {
      ...head,
      // 按编号取的组，ids 照单篇追溯的口径：字段里写的编号都在，找不到的也在，篇数不含它们。
      ids: byIds ? [...own, ...missing] : null,
      total: listed.length,
      items: listed
        .slice(0, groupPageSize)
        .map((id) => graph.row(id))
        .filter((row): row is TraceRow => row !== undefined),
      distribution,
      missing: [...missing],
    };
    if (cycle !== undefined) group.cycle = cycle;
    // 按编号取的那一头要全部的行：上游的分布和阻塞看它。按条件取的只要第一页。
    const wanted = [...own, ...theirs.slice(0, groupPageSize)];
    groups.push({ group, own, theirs, pending: wanted.some((id) => graph.row(id) === undefined) });
  };

  // 上游：本类型的每个引用字段。双向的关系不分上下游，收到相关里。
  const relatedOwn: FieldDef[] = [];
  for (const field of type.fields) {
    if (!isRef(field)) continue;
    if (field.trace === 'related') {
      relatedOwn.push(field);
      continue;
    }
    const target = field.of ?? node.type;
    const ids = pointingTo(node.type, field.name);
    const state = stateField(target);
    add(
      {
        key: `up:${field.name}`,
        side: 'upstream',
        kind: 'field',
        holderType: node.type,
        field: field.name,
        targetType: target,
        collections: targetCollections(field),
        inbound: [],
      },
      true,
      ids,
      [],
      missingOf(node.type, field.name),
      state !== undefined && allLoaded(ids) ? countStates(state, statesOf(ids)) : null,
      field.trace === 'depends' ? cycleFrom(node.type, field.name) : undefined,
    );
  }
  // 文件夹里的上级：所在的文件夹以那一篇的编号命名。缺上级的照列出来，标“找不到”。
  const parent = pointingTo(node.type, childrenField);
  const parentMissing = missingOf(node.type, childrenField);
  if (parent.length > 0 || parentMissing.length > 0) {
    const state = stateField(node.type);
    add(
      { key: 'up:@parent', side: 'upstream', kind: 'parent', holderType: node.type, field: '', targetType: node.type, collections: own(), inbound: [] },
      true,
      parent,
      [],
      parentMissing,
      state !== undefined && allLoaded(parent) ? countStates(state, statesOf(parent)) : null,
    );
  }

  // 下游：指向这个类型的字段，写在各个类型里。一个关系一组，不分集合。双向的记下来收到相关里。
  const relatedInbound: { holder: TypeDef; field: FieldDef }[] = [];
  for (const holder of types) {
    for (const field of holder.fields) {
      if (!isRef(field) || (field.of ?? holder.name) !== node.type) continue;
      if (field.trace === 'related') {
        relatedInbound.push({ holder, field });
        continue;
      }
      add(
        {
          key: `down:${holder.name}:${field.name}`,
          side: 'downstream',
          kind: 'field',
          holderType: holder.name,
          field: field.name,
          targetType: holder.name,
          collections: [],
          inbound: holderCollections(holder, field).map((name) => ({ collection: name, type: holder.name, field: field.name })),
        },
        false,
        [],
        holdersOf(holder.name, field.name),
        [],
        spreadOf(holder.name, field.name),
      );
    }
  }
  // 子项在同名文件夹里。
  const children = holdersOf(node.type, childrenField);
  if (children.length > 0) {
    add(
      {
        key: 'down:@children',
        side: 'downstream',
        kind: 'children',
        holderType: node.type,
        field: '',
        targetType: node.type,
        collections: [],
        inbound: [{ collection: node.collection, type: node.type, field: '' }],
      },
      false,
      [],
      children,
      [],
      spreadOf(node.type, childrenField),
    );
  }

  // 相关：写一头就够，读的时候两头都看。自己这一头的每个相关字段一组，对面那一头写了相关字段指向这个类型的，
  // 并进来。两头都写了只算一条：这个类型里指向那个类型的相关字段恰好一个时才并；自指的相关字段只并它自己。
  // 多于一个就分不清该并给谁，各成一组，不猜。
  const merged = new Set<FieldDef>();
  for (const field of relatedOwn) {
    const target = field.of ?? node.type;
    const self = target === node.type;
    const ownCount = relatedOwn.filter((candidate) => (candidate.of ?? node.type) === target).length;
    const inbound: TraceInbound[] = [];
    const theirs: string[] = [];
    let theirsSpread: FieldFacet | null = null;
    for (const { holder, field: counterpart } of relatedInbound) {
      if (holder.name !== target || (self ? counterpart !== field : ownCount !== 1)) continue;
      merged.add(counterpart);
      for (const name of holderCollections(holder, counterpart)) {
        inbound.push({ collection: name, type: holder.name, field: counterpart.name });
      }
      theirs.push(...holdersOf(holder.name, counterpart.name));
      theirsSpread = spreadOf(holder.name, counterpart.name);
    }
    const ids = pointingTo(node.type, field.name);
    const state = stateField(target);
    const ownSpread = state !== undefined && allLoaded(ids) ? countStates(state, statesOf(ids)) : null;
    add(
      {
        key: `rel:${field.name}`,
        side: 'related',
        kind: 'field',
        holderType: node.type,
        field: field.name,
        targetType: target,
        collections: targetCollections(field),
        inbound,
      },
      true,
      ids,
      theirs,
      missingOf(node.type, field.name),
      ownSpread === null ? theirsSpread : theirsSpread === null ? ownSpread : addFacet(theirsSpread, ownSpread),
    );
  }
  // 没有并进去的对面那一头：各成一组，和下游一样读。
  for (const { holder, field } of relatedInbound) {
    if (merged.has(field)) continue;
    add(
      {
        key: `rel:${holder.name}:${field.name}`,
        side: 'related',
        kind: 'field',
        holderType: holder.name,
        field: field.name,
        targetType: holder.name,
        collections: [],
        inbound: ofType(field.of).map((name) => ({ collection: name, type: holder.name, field: field.name })),
      },
      false,
      [],
      holdersOf(holder.name, field.name),
      [],
      spreadOf(holder.name, field.name),
    );
  }
  return groups;
}
