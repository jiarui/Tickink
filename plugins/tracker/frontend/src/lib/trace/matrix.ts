// 矩阵视图的纯逻辑：行是列表的一页，列是关系的另一头的文档，格子是连接它们的持有方。数据来自整条关系
// （GET /api/trace），这里只管把它们排成一张表：行是哪一头、列怎么排、超过上限怎么并、顶上的三个数各是哪些文档、
// 格子是什么色调。判断只沿类型文件里声明过的关系下，同追溯面板。不认识 Svelte 和消息表。
import type { Collection, DocSummary, FieldDef, TraceGroup, TypeDef } from '../api/types';
import { collectionsOfType } from '../refs/titles';
import { soleTargetOf, targetsOf } from '../refs/targets';
import type { BoardTone, MatrixView } from '../views/config';
import { relationNamed, type RelationDef, type RelationIndex } from './graph';
import { tableViewHref, tableHref } from './head';
import { judgmentFieldOf, type Verdict } from './judgments';
import { uncoveredListState, unmetListState, unsetListState, type TraceNode } from './relations';

// 最多画这么多列，多出来的并成一列。
export const columnLimit = 100;

// 矩阵上的那条关系。
export interface MatrixLink {
  holder: TypeDef;
  field: FieldDef;
  // 关系指向的各个类型，都读得到才有这条链接。
  targets: TypeDef[];
  // 只指向一个类型时它是谁。行是持有方时列就是它，所以那时一定有；行是被指向的一头而关系指向好几个类型时是 null，
  // 列是持有方，用不上它。
  target: TypeDef | null;
  // 行是写关系的这一头（集合的类型就是持有方）：格子和行是同一篇文档。否则行是被指向的一头，格子和列是同一篇。
  // 自指的关系两头都是集合的类型，行按持有方算。
  rowsHold: boolean;
  // 格子按持有方的哪个枚举字段着色；类型没有枚举字段时是 undefined。
  status: FieldDef | undefined;
  colors: Record<string, BoardTone>;
  // 要取的整条关系，每条一个请求：先是关系自己，再是对面那一头的。
  relations: RelationDef[];
  // 持有方的类型里第一个 condition 字段。有它、并且响应带了 unmet 时这条关系按求值着色；没有是 undefined。
  condition: FieldDef | undefined;
}

// 关系所在的类型里，只指向那个类型的相关字段有几个。指向好几个类型的不算：分不清它指回来的是哪个。
function relatedCount(holder: TypeDef, target: string): number {
  return holder.fields.filter(
    (field) =>
      (field.type === 'ref' || field.type === 'refs') &&
      field.trace === 'related' &&
      soleTargetOf(field, holder.name) === target,
  ).length;
}

// 视图配置里的那条关系。类型读不到、行所在的类型不在关系的两头时是 null。
// 相关的关系两头都读：对面那一头写了相关字段指回来的，并进来。两头都写了只算一条：这边指向那个类型的相关字段
// 恰好一个时才并；多于一个就分不清该并给谁，不并。并法同单篇追溯。
export function linkOf(view: MatrixView, rowType: TypeDef | null, types: TypeDef[]): MatrixLink | null {
  const holder = types.find((item) => item.name === view.link.holder) ?? null;
  if (rowType === null || holder === null) return null;
  const field = holder.fields.find((item) => item.name === view.link.field);
  const own = relationNamed(`${holder.name}.${view.link.field}`, types);
  if (field === undefined || own === undefined) return null;
  const targets = targetsOf(field, holder.name).map((name) => types.find((item) => item.name === name) ?? null);
  // 关系指向的类型读不到，或者行所在的类型不在两头：画不成。
  if (targets.some((target) => target === null)) return null;
  const rowsHold = rowType.name === holder.name;
  if (!rowsHold && rowType.name !== holder.name && !own.targets.includes(rowType.name)) return null;
  // 只指向一个类型时它是谁。
  const target = targets.length === 1 ? (targets[0] ?? null) : null;
  // 行是持有方时列是被指向的类型：不止一个就画不成，列的类型得只有一个。
  if (rowsHold && target === null) return null;

  const relations: RelationDef[] = [own];
  // 两头都写了的相关才并；指向好几个类型的不并，同 relatedCount。
  if (field.trace === 'related' && target !== null && target.name !== holder.name && relatedCount(holder, target.name) === 1) {
    for (const counterpart of target.fields) {
      if (counterpart.trace !== 'related' || soleTargetOf(counterpart, target.name) !== holder.name) continue;
      const def = relationNamed(`${target.name}.${counterpart.name}`, types);
      if (def !== undefined) relations.push(def);
    }
  }
  return {
    holder,
    field,
    targets: targets.filter((item): item is TypeDef => item !== null),
    target,
    rowsHold,
    status: holder.fields.find((item) => item.name === view.status),
    colors: view.colors,
    relations,
    condition: judgmentFieldOf(holder),
  };
}

export interface MatrixRow {
  doc: DocSummary;
  node: TraceNode;
  // 列的编号 → 格子里的持有方。
  cells: ReadonlyMap<string, readonly string[]>;
  // 并进“其余”那一列的格子：列的编号 → 持有方。
  overflow: ReadonlyMap<string, readonly string[]>;
  // 行是被指向的一头、没有不作废的文档指向它（未覆盖）；行是持有方、字段没有设置（无来源）。
  // 都只在 trace: derive 下判，读的是引擎算好的清单。
  uncovered: boolean;
  unlinked: boolean;
}

export interface MatrixColumn {
  id: string;
  // 这一列在本页的行里有几个格子。
  count: number;
}

// 引用指向的编号找不到：哪一篇、指向谁。
export interface BrokenLink {
  holder: string;
  ref: string;
}

export interface MatrixModel {
  rows: MatrixRow[];
  columns: MatrixColumn[];
  // 并成一列的列数，没有并的是 0。
  merged: number;
  // 只在 trace: derive 的关系上判未覆盖和无来源。
  derive: boolean;
  // 覆盖判断有效时才给未覆盖清单：evidence 声明写错时不下覆盖判断。
  covered: boolean;
  uncovered: readonly string[];
  unlinked: readonly string[];
  broken: readonly BrokenLink[];
  // 持有方里条件不满足的编号。关系不带条件、或者响应里没有时是空数组。
  unmet: readonly string[];
  // 格子按求值着色：持有方的类型里有 condition 字段，并且引擎的响应带了 unmet。旧引擎不带，照旧按状态着色。
  judged: boolean;
  // 并成一列的格子上“在表格中查看”用的组：和接口给的组同一个形状，条件带不带得出来由追溯现成的规则定。
  mergedGroup: TraceGroup;
  // 关系带 evidence 约束时，合格的持有方编号；没有约束或者覆盖判断无效时是 null。
  qualified: ReadonlySet<string> | null;
  // 本页有没有不合格的边：格子里画中性样式并在图例里说明。
  unqualified: boolean;
}

function push(into: Map<string, string[]>, key: string, value: string): void {
  const list = into.get(key);
  if (list === undefined) into.set(key, [value]);
  else list.push(value);
}

// 把一页文档和取到的整条关系排成矩阵。indexes 和 link.relations 一一对应，都要已经取到。
export function buildMatrix(
  docs: readonly DocSummary[],
  link: MatrixLink,
  indexes: readonly RelationIndex[],
  collections: Pick<Collection, 'name' | 'type'>[],
): MatrixModel {
  // 一行的格子。行是持有方时读它指向的，是被指向的一头时读指向它的。自指的相关两头都是它，两头都读；
  // 自指的有向关系（依赖）只读持有方这一头，行里列出它指向的。关系指向好几个类型时，行所在的类型得在它们里面。
  const cellsOf = (doc: DocSummary): Map<string, string[]> => {
    const cells = new Map<string, string[]>();
    link.relations.forEach((def, at) => {
      const index = indexes[at];
      const readsTarget = def.trace === 'related' || def.holder !== doc.type;
      if (def.holder === doc.type) {
        for (const column of index.byHolder.get(doc.id) ?? []) push(cells, column, doc.id);
      }
      if (readsTarget && def.targets.includes(doc.type)) {
        for (const holder of index.byTarget.get(doc.id) ?? []) push(cells, holder, holder);
      }
    });
    return cells;
  };
  // 列是哪一头：行是持有方，列就是被指向的（那时关系只指向一个类型）；反过来就是持有方。
  const columnType = link.rowsHold ? (link.target?.name ?? link.holder.name) : link.holder.name;
  // 一列在全库里有几篇连着它：本页的格子数一样多时，多的排前面。自指的关系两头都是列的类型，数它指向的。
  const totalOf = (id: string): number =>
    link.relations.reduce((sum, def, at) => {
      const index = indexes[at];
      const links = def.holder === columnType ? index.byHolder.get(id) : index.byTarget.get(id);
      return sum + (links?.length ?? 0);
    }, 0);

  const cells = docs.map(cellsOf);
  const counts = new Map<string, number>();
  for (const row of cells) {
    for (const [column] of row) counts.set(column, (counts.get(column) ?? 0) + 1);
  }
  // 列按关联数从多到少排：先看本页的格子数，一样多看全库的，再按编号。
  const sorted = [...counts.keys()].sort(
    (a, b) =>
      (counts.get(b) ?? 0) - (counts.get(a) ?? 0) ||
      totalOf(b) - totalOf(a) ||
      (a < b ? -1 : a > b ? 1 : 0),
  );
  const shown = new Set(sorted.slice(0, columnLimit));
  const columns = sorted.slice(0, columnLimit).map((id) => ({ id, count: counts.get(id) ?? 0 }));

  const derive = link.field.trace === 'derive';
  const own = indexes[0];
  // 覆盖判断只在有效的 derive 关系上成立：evidence 写错时清单不再当“已覆盖”。
  const covered = derive && own.uncoveredValid;
  const qualified = covered ? own.qualified : null;
  // 顶上的“不满足”读引擎算好的清单。只在关系写在带 condition 字段的类型上、响应里有 unmet 时才下判断；
  // 旧引擎不带 unmet：格子照旧按状态着色，顶上没有这个数。
  const condition = link.condition !== undefined ? own.unmet : undefined;
  // 顶上的三个数是整条关系的。行旗标各看各的那一头，读引擎算好的清单，不按格子重算：
  // 格子只看得见本页的列，作废的文档也不在其中。
  const uncoveredList = covered ? own.uncovered : [];
  const unlinkedList = derive ? own.unset : [];
  const rowUncovered = covered && !link.rowsHold ? own.uncovered : [];
  const rowUnlinked = derive && link.rowsHold ? own.unset : [];
  const rows: MatrixRow[] = docs.map((doc, at) => {
    const rowCells = cells[at];
    const overflow = new Map([...rowCells].filter(([column]) => !shown.has(column)));
    return {
      doc,
      node: {
      id: doc.id,
      type: doc.type,
      collection: doc.collection,
      folder: doc.folder,
      childFolder: doc.childFolder,
    },
      cells: rowCells,
      overflow,
      uncovered: rowUncovered.includes(doc.id),
      unlinked: rowUnlinked.includes(doc.id),
    };
  });

  const broken: BrokenLink[] = [];
  for (const index of indexes) {
    for (const [holder, refs] of index.missing) {
      for (const ref of refs) broken.push({ holder, ref });
    }
  }

  // 并成一列的格子上“在表格中查看”的组：行是持有方时是上游（按编号，ids 在调用时按行填），列是被指向的那一头时
  // 是下游（按条件，落在持有方的各个集合里）。
  const holderCollections = collectionsOfType(collections, link.holder.name);
  const mergedGroup: TraceGroup =
    link.rowsHold && link.target !== null
      ? {
          key: 'matrix',
          side: 'upstream',
          kind: 'field',
          holderType: link.holder.name,
          field: link.field.name,
          targetTypes: [link.target.name],
          collections: collectionsOfType(collections, link.target.name),
          inbound: [],
          ids: [],
          total: 0,
          nonDropped: 0,
          items: [],
          lifecycleDistribution: null,
          verdictDistribution: null,
          missing: [],
        }
      : {
          key: 'matrix',
          side: 'downstream',
          kind: 'field',
          holderType: link.holder.name,
          field: link.field.name,
          targetTypes: [link.holder.name],
          collections: [],
          inbound: holderCollections.map((name) => ({
            collection: name,
            type: link.holder.name,
            field: link.field.name,
          })),
          ids: null,
          total: 0,
          nonDropped: 0,
          items: [],
          lifecycleDistribution: null,
          verdictDistribution: null,
          missing: [],
        };

  let unqualified = false;
  if (qualified !== null) {
    for (const row of rows) {
      for (const holders of row.cells.values()) {
        if (holders.some((holder) => !qualified.has(holder))) unqualified = true;
      }
    }
  }

  return {
    rows,
    columns,
    merged: sorted.length - columns.length,
    derive,
    covered,
    uncovered: uncoveredList,
    unlinked: unlinkedList,
    broken,
    unmet: condition ?? [],
    judged: condition !== undefined,
    mergedGroup,
    qualified,
    unqualified,
  };
}

// 并成一列的格子上“在表格中查看”：行是持有方时看这一行并进去的那些；列是被指向的那一头时看指向这一行的全部，
// 其中就有并进去的。引用列表的条件地址栏里表达不了，这样的关系没有链接。
export function mergedHref(
  model: MatrixModel,
  row: MatrixRow,
  link: MatrixLink,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type' | 'views'>[],
  lang: string,
): string | undefined {
  if (!link.rowsHold) return tableHref(model.mergedGroup, row.node, types, collections, lang);
  // 没有并进去的就没有要看的东西：空的一组在表格里是整个集合。
  const ids = [...row.overflow.keys()];
  if (ids.length === 0) return undefined;
  return tableHref({ ...model.mergedGroup, ids, total: ids.length }, row.node, types, collections, lang);
}

// “无来源”的清单在表格里看：持有方的集合里第一个有表格视图的，带“字段未设置”的条件。
export function unlinkedHref(
  link: MatrixLink,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type' | 'views'>[],
  lang: string,
): string | undefined {
  const state = (collection: string) => unsetListState(link, collection);
  return tableViewHref(collections, collectionsOfType(collections, link.holder.name), link.holder, types, lang, state);
}

// 矩阵顶上“未覆盖”的清单在表格里看：行所在的类型的集合里第一个有表格视图的，带上“没有被指向”的条件。
// 关系指向好几个类型时清单是合在一起的，表格却是一个集合的，所以按行的类型落，不按关系的目标。
export function uncoveredHref(
  link: MatrixLink,
  rowType: TypeDef,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type' | 'views'>[],
  lang: string,
): string | undefined {
  const state = (collection: string) => uncoveredListState(link, collection);
  return tableViewHref(collections, collectionsOfType(collections, rowType.name), rowType, types, lang, state);
}

// 矩阵顶上“不满足”的清单在表格里看：持有方的集合里第一个有表格视图的，带着“判断不满足”的条件。
export function unmetHref(
  link: MatrixLink,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type' | 'views'>[],
  lang: string,
): string | undefined {
  const state = (collection: string) => unmetListState(link.holder, collection);
  return tableViewHref(collections, collectionsOfType(collections, link.holder.name), link.holder, types, lang, state);
}

// 格子的色调。none 是没有值：空心的小方块，不是一个色调。dropped 是作废的取值：它不参与判断，比中性再淡一层。
export type CellTone = BoardTone | 'none' | 'dropped' | 'unqualified';

// 格子的色调：视图配置的 colors 里写了的用它。没写时 status 里声明成 done 的取值是 ok，声明成 dropped 的取值
// 是 dropped，其余是 neutral：做完的和没做完的要一眼分得开，强调色和 ok 两个绿太近。取值表之外的是 danger
// （那些文档本来就是错的），没有值是 none。
export function toneOf(status: FieldDef | undefined, colors: Record<string, BoardTone>, value: string): CellTone {
  const configured = colors[value];
  if (configured !== undefined) return configured;
  if (value === '') return 'none';
  if (status === undefined || !(status.values ?? []).includes(value)) return 'danger';
  return status.dropped?.includes(value) === true ? 'dropped' : (status.done?.includes(value) === true ? 'ok' : 'neutral');
}

export interface LegendEntry {
  // 取值表里的一个取值；没有值；取值表之外的取值；条件的三种求值（按求值着色时）；不合格的边。
  kind: 'value' | 'none' | 'outside' | 'verdict' | 'unqualified';
  value: string;
  tone: CellTone;
}

// 图例：status 的每个取值一项。格子里出现过没有值的、或者取值表之外的取值时，再各加一项。
export function legendOf(
  status: FieldDef | undefined,
  colors: Record<string, BoardTone>,
  used: ReadonlySet<string>,
): LegendEntry[] {
  if (status === undefined) return [];
  const declared = status.values ?? [];
  const entries: LegendEntry[] = declared.map((value) => ({ kind: 'value', value, tone: toneOf(status, colors, value) }));
  if (used.has('')) entries.push({ kind: 'none', value: '', tone: 'none' });
  if ([...used].some((value) => value !== '' && !declared.includes(value))) {
    entries.push({ kind: 'outside', value: '', tone: 'danger' });
  }
  return entries;
}

// 按求值着色的格子：满足是 ok，不满足是 danger，未判沿用“没有值”的空心。不看状态。
// 读不到求值（那一行还没取到、持有方就是行）也画成空心。
export function verdictTone(verdict: Verdict | undefined): CellTone {
  return verdict === 'met' ? 'ok' : verdict === 'unmet' ? 'danger' : 'none';
}

// 按求值着色时的图例：固定三项，不列状态的取值。value 是三种求值，文字由调用方按消息表给。
// 未判那一项的色调是 none，同格子里“没有值”的：空心不是一个色调，图例的小方块要另外带上 none 这个类才画得出来。
export function verdictLegend(): LegendEntry[] {
  return [
    { kind: 'verdict', value: 'met', tone: 'ok' },
    { kind: 'verdict', value: 'unmet', tone: 'danger' },
    { kind: 'verdict', value: 'unjudged', tone: 'none' },
  ];
}
