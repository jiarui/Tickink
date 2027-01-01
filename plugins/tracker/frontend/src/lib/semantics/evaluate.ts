// trace/v1 的求值：在本轮的投影（字段值加原始边）上算全部语义结论。输入只有类型声明和投影，不认识 Svelte、DOM 和接口；
// 结论都是读的时候现算、不写进文件的。作废的文档照实列在组里，但不参与任何判断；判断的范围只有启用了 trace/v1 的类型。
// 组头的统计一律按整组的边算，不能拿第一页的 items 去数，否则组里超过一页时比例就错了。

import type { FieldFacet, FieldValue, Issue, JudgmentProblem, ReachedResult, TraceGroup, TypeDef } from '../api/types';
import type { Projection, ProjectionDoc } from './projection';
import { type Declarations, type FieldDecl, type TypeDecl, isRefField, readDeclarations } from './declare';
import { type JudgmentMismatch, type JudgmentSpec, conditionProblem, parseJudgment } from './condition';

// 一篇的判断求值：met 是 true 满足、false 不满足、null 判不了（没写、切不出一句话、锚点解析不出来、或者要查的一篇
// 都没有）；total 是查了多少篇，hit 是其中满足的篇数。句子和类型声明对不上时另带 problem。
export interface JudgmentResult {
  met: boolean | null;
  total: number;
  hit: number;
  problem?: JudgmentProblem;
}

// 一组里带判断字段的文档的求值：三种结局各几篇，只数不作废的。
export interface Judged {
  met: number;
  unmet: number;
  unjudged: number;
}

export type Verdict = 'met' | 'unmet' | 'unjudged';

// 依赖成环：members 是环上的文档，沿依赖顺序、从入口那一篇起、各一次；path 是从入口出发回到入口的那条走法，
// 分量不是一条简单的环时中间的文档会重复出现。file 和 line 是入口那一篇 depends 字段的位置，报问题时用。
export interface SemanticCycle {
  members: string[];
  path: string[];
  file: string;
  line: number;
}

export function verdictOf(result: JudgmentResult | undefined): Verdict | undefined {
  if (result === undefined) return undefined;
  if (result.met === true) return 'met';
  return result.met === false ? 'unmet' : 'unjudged';
}

// 一组的关系级语义结论，给追溯组头和导出用。
export interface GroupSemantics {
  total: number;
  nonDropped: number;
  lifecycleDistribution: FieldFacet | null;
  progress: { field: string; done: number; total: number }[];
  uncovered: boolean;
  unsourced: boolean;
  blocked?: number;
  pending?: number;
  overlap?: number;
  judged?: Judged;
  reached?: ReachedResult;
  cycle?: SemanticCycle;
}

// 一条关系的整条结论。unmet 和 unreached 只在持有方的类型有唯一有效判断字段时才有。
export interface RelationSemantics {
  relation: string;
  // 没有未作废的持有方指着的目标，按投影顺序。
  unreferenced: string[];
  // 字段原始值没设置的未作废持有方。写了编号但断链的不算。
  unsourced: string[];
  unmet?: string[];
  unreached?: string[];
  cycles: SemanticCycle[];
}

// 一行上的徽章要的东西：这一篇的生命周期值、作废没有、自己的判断、到了没到。
export interface RowBadges {
  id: string;
  lifecycle: string;
  dropped: boolean;
  judgment?: JudgmentResult;
  reached?: ReachedResult;
}

export type SemanticFilter = 'unreferenced' | 'unsourced' | 'unreached' | 'unmet' | 'blocked' | 'pending' | 'cycle' | 'overlap';

// 一个字段取值里的编号：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。引用字段里它是编号；
// 独立性声明比的字符串字段里，它是每一项。
export function rawIds(value: FieldValue | undefined): string[] {
  const out: string[] = [];
  const seen = new Set<string>();
  const add = (text: string): void => {
    const trimmed = text.replace(/^[ \t]+|[ \t]+$/g, '');
    if (trimmed !== '' && !seen.has(trimmed)) {
      seen.add(trimmed);
      out.push(trimmed);
    }
  };
  if (typeof value === 'string') add(value);
  else if (Array.isArray(value)) for (const item of value) if (typeof item === 'string') add(item);
  return out;
}

interface Counts {
  total: number;
  hit: number;
}

interface Plan {
  problem?: JudgmentMismatch;
  // 按锚点分桶：同一句话挂在两个范围下的准则结果不同，各取各的桶。空串是不限范围。
  buckets: Map<string, Counts>;
}

interface Dependency {
  nodes: string[];
  indexOf: Map<string, number>;
  edges: number[][];
  parts: number[][];
}

const kNotFound = -1;
const none: Counts = { total: 0, hit: 0 };

export class Semantics {
  readonly decl: Declarations;
  private readonly docById = new Map<string, ProjectionDoc>();
  private readonly docsByType = new Map<string, ProjectionDoc[]>();
  // 一条关系的边：持有方 → 被指向方，和反过来。都是解析成功的边，作废的两端也在里面。
  private readonly targetsBy = new Map<string, Map<string, string[]>>();
  private readonly holdersBy = new Map<string, Map<string, string[]>>();
  // 准则指着哪个类型：目标类型 → [持有方类型, 字段]。只有带判断字段的类型指过来才算准则。
  private readonly criteriaByTarget = new Map<string, [string, string][]>();
  private readonly dropped = new Map<string, boolean>();
  private readonly plans = new Map<string, Plan>();
  private readonly judgments = new Map<string, JudgmentResult | undefined>();
  private readonly reached = new Map<string, ReachedResult | undefined>();
  private readonly relations = new Map<string, RelationSemantics>();
  private readonly dependencies = new Map<string, Dependency | null>();
  // 剩下四种判断的列表筛选按关系缓存：和组头的结论同一个口径，只是按文档各给一份名单。
  private readonly blockedFilters = new Map<string, string[]>();
  private readonly pendingFilters = new Map<string, string[]>();
  private readonly cycleFilters = new Map<string, string[]>();
  private readonly overlapFilters = new Map<string, string[]>();
  private readonly unmetFilters = new Map<string, string[]>();
  // 子项组按（集合，上级编号）建的索引，第一次查子项组才建：文档在构造时都齐了，不用每次过滤整个投影。
  private childrenBy: Map<string, string[]> | undefined;

  constructor(types: TypeDef[], readonly projection: Projection) {
    this.decl = readDeclarations(types);
    for (const doc of projection.docs) {
      this.docById.set(doc.id, doc);
      const list = this.docsByType.get(doc.type);
      if (list === undefined) this.docsByType.set(doc.type, [doc]);
      else list.push(doc);
    }
    for (const relation of projection.relations) {
      const targets = new Map<string, string[]>();
      const holders = new Map<string, string[]>();
      for (const [holder, target] of relation.edges) {
        push(targets, holder, target);
        push(holders, target, holder);
      }
      this.targetsBy.set(relation.relation, targets);
      this.holdersBy.set(relation.relation, holders);
    }
    for (const type of this.decl.byName.values()) {
      if (type.judgment === undefined) continue;
      for (const field of type.refFields) {
        for (const target of field.expectedTypes) {
          const list = this.criteriaByTarget.get(target);
          if (list === undefined) this.criteriaByTarget.set(target, [[type.def.name, field.field.name]]);
          else list.push([type.def.name, field.field.name]);
        }
      }
    }
  }

  doc(id: string): ProjectionDoc | undefined {
    return this.docById.get(id);
  }

  // 一条关系的反向邻接：被指向方 → 持有方，照投影边的顺序。只读，给导出列 link 行用。
  holdersOf(relation: string): ReadonlyMap<string, readonly string[]> {
    return this.holdersBy.get(relation) ?? new Map();
  }

  typeOf(id: string): TypeDecl | undefined {
    return this.decl.byName.get(this.docById.get(id)?.type ?? '');
  }

  // 作废：生命周期字段的值在 dropped 列表里。类型没启用、推不出生命周期字段、没值的都不算。
  isDropped(id: string): boolean {
    let verdict = this.dropped.get(id);
    if (verdict === undefined) {
      const lifecycle = this.typeOf(id)?.lifecycle;
      verdict = lifecycle !== undefined && this.takesValue(id, lifecycle, lifecycle.dropped ?? []);
      this.dropped.set(id, verdict);
    }
    return verdict;
  }

  // 生命周期字段的取值本身；类型没有这个字段或者没有值时是空串。
  lifecycleOf(id: string): string {
    const field = this.typeOf(id)?.lifecycle?.field;
    const value = field === undefined ? undefined : this.docById.get(id)?.fields[field.name];
    return typeof value === 'string' ? value : '';
  }

  // 一篇的判断求值。类型里有且只有一个有效判断字段时才有；没有这一项就是不下判断。
  judgmentOf(id: string): JudgmentResult | undefined {
    if (!this.judgments.has(id)) this.judgments.set(id, this.evaluate(id));
    return this.judgments.get(id);
  }

  // 一篇的到了没到：指着它的准则（不作废的）都满足而且至少一条才是到了。不是准则指着的目标、或者它作废了时没有。
  reachedOf(id: string): ReachedResult | undefined {
    if (!this.reached.has(id)) this.reached.set(id, this.reachedOfDoc(id));
    return this.reached.get(id);
  }

  // 一批行的徽章，给列表、看板、矩阵的页行用，不逐行发请求。找不到的编号不在结果里。
  rowBadges(ids: readonly string[]): RowBadges[] {
    const out: RowBadges[] = [];
    for (const id of ids) {
      if (!this.docById.has(id)) continue;
      out.push({
        id,
        lifecycle: this.lifecycleOf(id),
        dropped: this.isDropped(id),
        judgment: this.typeOf(id)?.judgment === undefined ? undefined : this.judgmentOf(id),
        reached: this.reachedOf(id),
      });
    }
    return out;
  }

  // 列表的语义筛选：八种条件各算出一个编号集，口径和追溯徽章、矩阵清单、组头的判断完全同源。前提不满足（类型
  // 不存在、没启用、字段不是引用、关系种类不对、类型没有唯一判断字段、关系目标没启用）时是空集：调用处照样发
  // ids: []，不会列出全库。
  filterSet(kind: SemanticFilter, target: string): string[] {
    const dot = target.indexOf('.');
    const holder = dot === -1 ? target : target.slice(0, dot);
    const field = dot === -1 ? '' : target.slice(dot + 1);
    const decl = this.decl.byName.get(holder);
    if (decl === undefined || !decl.enabled) return [];
    if (kind === 'unmet') {
      // 按类型算一次就留着：列表每翻一页都来要同一个集合，逐篇判一遍是白算。
      let ids = this.unmetFilters.get(holder);
      if (ids === undefined) {
        ids = (this.docsByType.get(holder) ?? []).filter((doc) => !this.isDropped(doc.id) && this.judgmentOf(doc.id)?.met === false).map((doc) => doc.id);
        this.unmetFilters.set(holder, ids);
      }
      return ids;
    }
    if (kind === 'blocked') return this.blockedFilterOf(holder, field);
    if (kind === 'pending') return this.pendingFilterOf(holder, field);
    if (kind === 'cycle') return this.cycleFilterOf(holder, field);
    if (kind === 'overlap') return this.overlapFilterOf(holder, field);
    const relation = `${holder}.${field}`;
    const semantics = this.relationOf(relation);
    if (kind === 'unreferenced') return semantics.unreferenced;
    if (kind === 'unsourced') return semantics.unsourced;
    return semantics.unreached ?? [];
  }

  // 八种语义条件各落在哪些类型的文档上：unreferenced、unreached、pending 落在关系的被指向方，其余落在持有方自己。
  // 前提不满足时是空的。列表拿它核对条件是不是冲着这个集合的类型来的：不是就本地给空页，不发查询。
  filterTargets(kind: SemanticFilter, target: string): string[] {
    const dot = target.indexOf('.');
    const holder = this.decl.byName.get(dot === -1 ? target : target.slice(0, dot));
    if (holder === undefined || !holder.enabled) return [];
    if (kind === 'unmet') return holder.judgment === undefined ? [] : [holder.def.name];
    const fieldName = dot === -1 ? '' : target.slice(dot + 1);
    const field = holder.fields.find((item) => item.field.name === fieldName);
    if (field === undefined || !isRefField(field.field)) return [];
    // 无来源只看持有方自己写了字段没有，关系另一头没启用也算。
    if (kind === 'unsourced') return [holder.def.name];
    if (!this.targetsEnabled(field)) return [];
    if (kind === 'blocked') {
      // 落在持有方：depends 只指向一种类型（混杂的组不下判断）、而且那一种写了 done，才谈得上阻塞。
      const judgeable =
        field.trace === 'depends' &&
        field.expectedTypes.length === 1 &&
        this.decl.byName.get(field.expectedTypes[0])?.lifecycle?.done !== undefined;
      return judgeable ? [holder.def.name] : [];
    }
    if (kind === 'cycle') {
      // 落在持有方：只有 depends 而且指回持有方自己的类型才可能成环。
      return field.trace === 'depends' && field.expectedTypes.includes(holder.def.name) ? [holder.def.name] : [];
    }
    if (kind === 'overlap') return field.independent === undefined ? [] : [holder.def.name];
    if (kind === 'pending') {
      // 落在被指向的那一头：关系得是 affects，持有方要有写了 done 的生命周期字段。
      const judgeable = field.trace === 'affects' && holder.lifecycle?.done !== undefined;
      return judgeable ? [...field.expectedTypes] : [];
    }
    if (kind === 'unreached' && holder.judgment === undefined) return [];
    return field.expectedTypes;
  }

  // 阻塞的持有方：depends 的边上有不作废、目标类型写了 done、而且还没到 done 的上游。作废的目标不算没做完，
  // 没写 done 的目标类型不判；前提不满足时是空集。
  private blockedFilterOf(holderName: string, fieldName: string): string[] {
    const key = `${holderName}.${fieldName}`;
    let found = this.blockedFilters.get(key);
    if (found !== undefined) return found;
    found = [];
    const holder = this.decl.byName.get(holderName);
    const field = holder?.fields.find((item) => item.field.name === fieldName);
    if (
      holder !== undefined &&
      holder.enabled &&
      field !== undefined &&
      isRefField(field.field) &&
      field.trace === 'depends' &&
      field.expectedTypes.length === 1 &&
      this.targetsEnabled(field)
    ) {
      const targets = this.targetsBy.get(key);
      for (const doc of this.docsByType.get(holderName) ?? []) {
        if (this.isDropped(doc.id)) continue;
        const blocked = (targets?.get(doc.id) ?? []).some((targetId) => {
          if (this.isDropped(targetId)) return false;
          const lifecycle = this.typeOf(targetId)?.lifecycle;
          const done = lifecycle?.done;
          return done !== undefined && !this.takesValue(targetId, lifecycle, done);
        });
        if (blocked) found.push(doc.id);
      }
    }
    this.blockedFilters.set(key, found);
    return found;
  }

  // 还没做完的被指向方：affects 的边上有不作废、还没到 done 的持有方指着它。持有方的类型要有写了 done 的生命周期字段。
  private pendingFilterOf(holderName: string, fieldName: string): string[] {
    const key = `${holderName}.${fieldName}`;
    let found = this.pendingFilters.get(key);
    if (found !== undefined) return found;
    found = [];
    const holder = this.decl.byName.get(holderName);
    const field = holder?.fields.find((item) => item.field.name === fieldName);
    const done = holder?.lifecycle?.done;
    if (
      holder !== undefined &&
      holder.enabled &&
      field !== undefined &&
      isRefField(field.field) &&
      field.trace === 'affects' &&
      done !== undefined &&
      this.targetsEnabled(field)
    ) {
      const incoming = this.holdersBy.get(key);
      for (const targetName of field.expectedTypes) {
        for (const doc of this.docsByType.get(targetName) ?? []) {
          if (this.isDropped(doc.id)) continue;
          const unfinished = (incoming?.get(doc.id) ?? []).some((holderId) => !this.isDropped(holderId) && !this.takesValue(holderId, holder.lifecycle, done));
          if (unfinished) found.push(doc.id);
        }
      }
    }
    this.pendingFilters.set(key, found);
    return found;
  }

  // 成环的文档：depends 关系里作废之后还在环上的那些（强连通分量多于一篇，或者自己指向自己）。
  private cycleFilterOf(holderName: string, fieldName: string): string[] {
    const key = `${holderName}.${fieldName}`;
    let found = this.cycleFilters.get(key);
    if (found !== undefined) return found;
    found = [];
    const holder = this.decl.byName.get(holderName);
    const field = holder?.fields.find((item) => item.field.name === fieldName);
    if (holder !== undefined && holder.enabled && field !== undefined && isRefField(field.field) && field.trace === 'depends') {
      const dependency = this.dependencyOf(key, holder, field);
      if (dependency !== null) {
        const onCycle = new Set<number>();
        for (const part of dependency.parts) for (const index of part) onCycle.add(index);
        found = dependency.nodes.filter((_, index) => onCycle.has(index));
      }
    }
    this.cycleFilters.set(key, found);
    return found;
  }

  // 重合的持有方：独立性的 by 字段和它指向的不作废文档的 from 字段有一样的值。目标类型里没有 from 字段的不比，
  // 和组头数的是同一批。
  private overlapFilterOf(holderName: string, fieldName: string): string[] {
    const key = `${holderName}.${fieldName}`;
    let found = this.overlapFilters.get(key);
    if (found !== undefined) return found;
    found = [];
    const holder = this.decl.byName.get(holderName);
    const field = holder?.fields.find((item) => item.field.name === fieldName);
    const rule = field?.independent;
    if (holder !== undefined && holder.enabled && field !== undefined && isRefField(field.field) && rule !== undefined && this.targetsEnabled(field)) {
      const targets = this.targetsBy.get(key);
      for (const doc of this.docsByType.get(holderName) ?? []) {
        if (this.isDropped(doc.id)) continue;
        const mine = rawIds(doc.fields[rule.by]);
        if (mine.length === 0) continue;
        const overlapping = (targets?.get(doc.id) ?? []).some((targetId) => {
          if (this.isDropped(targetId)) return false;
          const theirs = rawIds(this.docById.get(targetId)?.fields[rule.from]);
          return theirs.some((value) => mine.includes(value));
        });
        if (overlapping) found.push(doc.id);
      }
    }
    this.overlapFilters.set(key, found);
    return found;
  }

  // 关系两头都启用了 trace/v1，才有判断可言。
  private targetsEnabled(field: FieldDecl): boolean {
    return field.expectedTypes.every((name) => this.decl.byName.get(name)?.enabled === true);
  }

  relationOf(relation: string): RelationSemantics {
    let found = this.relations.get(relation);
    if (found === undefined) {
      found = this.relationSemantics(relation);
      this.relations.set(relation, found);
    }
    return found;
  }

  // 依赖成环：排除作废后在 depends 的边上做强连通分量。只在关系指向的类型里有持有方自己的类型时才有环可言。
  cyclesOf(relation: string): SemanticCycle[] {
    return this.relationOf(relation).cycles;
  }

  // 把全部结论算一遍：每篇的判断和到了没到、每条关系的名单和环、全部语义问题，加上启用类型的各条列表筛选
  // （unreferenced、unsourced、unreached 在 relationOf 里，其余四种和 unmet 是懒的，这里各焐一遍）。结论本来是按需
  // 现算、算过就缓存的，这里只是先焐热：设置页的问题汇总、基准计时和换轮时要整体比对的地方用。
  warm(): void {
    for (const doc of this.projection.docs) {
      this.isDropped(doc.id);
      this.judgmentOf(doc.id);
      this.reachedOf(doc.id);
    }
    for (const type of this.decl.byName.values()) {
      for (const field of type.refFields) {
        const relation = `${type.def.name}.${field.field.name}`;
        this.relationOf(relation);
        // 列表发筛选走的就是 filterSet：没写前提的关系在里面判成空集，和懒算的口径一致。
        if (type.enabled) {
          this.filterSet('blocked', relation);
          this.filterSet('pending', relation);
          this.filterSet('cycle', relation);
          this.filterSet('overlap', relation);
        }
      }
      if (type.enabled) this.filterSet('unmet', type.def.name);
    }
    this.issues();
  }

  // 全部的语义问题：类型声明上的，加上每一篇判断句的。带文件和行号，直接喂给问题列表。
  issues(): Issue[] {
    return [...this.decl.issues, ...this.docIssues()];
  }

  // 每一篇判断句的问题：文件是那一篇的路径，行号是判断字段在 frontmatter 里的行。设置页按文件找回文档，点得开。
  docIssues(): Issue[] {
    const out: Issue[] = [];
    for (const type of this.decl.byName.values()) {
      const field = type.judgment?.field;
      if (field === undefined) continue;
      for (const doc of this.docsByType.get(type.def.name) ?? []) {
        const value = doc.fields[field.name];
        // 没写值的不报：由人判，组头上算作未判。
        if (typeof value !== 'string') continue;
        const line = doc.fieldLines[field.name] ?? 0;
        const spec = parseJudgment(value);
        if (spec === null) {
          out.push(this.issue(doc, line, field.name, value, { problem: 'syntax', name: '' }));
          continue;
        }
        const mismatch = conditionProblem(this.decl, doc.type, spec);
        if (mismatch !== undefined) out.push(this.issue(doc, line, field.name, value, mismatch));
      }
    }
    return out;
  }

  // 一组的关系级结论。成员从整条关系的边上取：按编号取的是这一篇的字段指到的，按条件取的是那个集合里指着这一篇的；
  // 两头都读的相关先自己指向的、再对面指过来的，同一篇只算一次。这一篇自己作废了就不下判断，分布和篇数照给。
  // 子项那一组只有篇数、分布和进展（见 childrenOf）；上级、正文链接两组没有 trace/v1 的判断，没有结论。
  groupOf(nodeId: string, group: TraceGroup): GroupSemantics | undefined {
    if (group.kind === 'children') return this.childrenOf(nodeId, group);
    if (group.kind !== 'field') return undefined;
    const node = this.docById.get(nodeId);
    const holder = this.decl.byName.get(group.holderType);
    const relation = holder?.fields.find((item) => item.field.name === group.field);
    if (node === undefined || holder === undefined || relation === undefined) return undefined;
    const relationName = `${group.holderType}.${group.field}`;
    const found: string[] = [];
    if (group.ids !== null) found.push(...(this.targetsBy.get(relationName)?.get(nodeId) ?? []));
    const ownCount = found.length;
    for (const inbound of group.inbound) {
      for (const holderId of this.holdersBy.get(`${inbound.type}.${inbound.field}`)?.get(nodeId) ?? []) {
        if (this.docById.get(holderId)?.collection === inbound.collection) found.push(holderId);
      }
    }
    if (group.ids !== null && group.inbound.length > 0) dedupe(found);

    const nodeDropped = this.isDropped(nodeId);
    const targetType = group.targetTypes.length === 1 ? this.decl.byName.get(group.targetTypes[0]) : undefined;
    const targetEnabled = targetType?.enabled === true;
    const lifecycle = targetEnabled ? targetType?.lifecycle : undefined;
    const nonDropped = found.filter((id) => !this.isDropped(id)).length;
    const out: GroupSemantics = {
      total: found.length,
      nonDropped,
      lifecycleDistribution: lifecycle === undefined ? null : this.distribution(lifecycle, found),
      progress: [],
      uncovered: false,
      unsourced: false,
    };
    // 两头都启用了才有关系级的判断：一端没启用的关系只展示成员和断链。
    const judged = holder.enabled && relation.expectedTypes.every((name) => this.decl.byName.get(name)?.enabled === true);
    // 按条件取的组、列的是带判断字段的类型的文档时才有求值计数；列的就是指着这一篇的准则。
    if (group.ids === null && targetType?.judgment !== undefined) {
      const counts: Judged = { met: 0, unmet: 0, unjudged: 0 };
      for (const id of found) {
        if (this.isDropped(id)) continue;
        const verdict = verdictOf(this.judgmentOf(id));
        if (verdict === 'met') counts.met += 1;
        else if (verdict === 'unmet') counts.unmet += 1;
        else counts.unjudged += 1;
      }
      out.judged = counts;
      // 至少一条准则、而且都满足，才算到了。这一篇自己作废时不下这个判断。
      if (!nodeDropped && this.typeOf(nodeId)?.enabled === true) {
        const total = counts.met + counts.unmet + counts.unjudged;
        out.reached = { reached: counts.met > 0 && counts.met === total, total, met: counts.met, unjudged: counts.unjudged };
      }
    }
    // 进展：每个写了 done 的枚举字段各一份，分母是不作废的篇数。空的组没有进展可说，0/0 只是噪音。
    if (!nodeDropped && judged && found.length > 0 && targetEnabled) {
      for (const field of targetType?.progress ?? []) {
        const done = field.done ?? [];
        out.progress.push({
          field: field.field.name,
          total: nonDropped,
          done: found.filter((id) => !this.isDropped(id) && this.takesValue(id, field, done)).length,
        });
      }
    }
    if (!nodeDropped && judged) {
      // 未覆盖：derive 的下游一个不作废的持有方都没有。无来源：derive 的上游是空的；写了编号但都找不到的是断链，不算。
      if (relation.trace === 'derive') {
        out.uncovered = group.side === 'downstream' && nonDropped === 0;
        out.unsourced = group.side === 'upstream' && (group.ids?.length ?? 0) === 0 && group.missing.length === 0;
      }
      // 阻塞和还没做完：数上游的依赖、下游所影响的里面没到 done 的。列的类型的生命周期字段写了 done 才判。
      const blocks = relation.trace === 'depends' && group.side === 'upstream';
      const affects = relation.trace === 'affects' && group.side === 'downstream';
      const done = lifecycle?.done;
      if ((blocks || affects) && done !== undefined) {
        const left = nonDropped - found.filter((id) => !this.isDropped(id) && this.takesValue(id, lifecycle!, done)).length;
        if (blocks) out.blocked = left;
        else out.pending = left;
      }
      // 依赖成环：只报这一篇所在的那个环，从这一篇起。
      if (blocks) {
        const cycle = this.cycleFrom(relationName, nodeId, group.field);
        if (cycle !== undefined) out.cycle = cycle;
      }
    }
    // 独立性：自己指向的比的是这一篇的 by 和列出来那篇的 from；对面指向这一篇的反过来。
    const rule = relation.independent;
    if (rule !== undefined && !nodeDropped && judged) {
      const mine = rawIds(node.fields[rule.by]);
      const theirs = rawIds(node.fields[rule.from]);
      const seen = new Set<string>();
      let overlap = 0;
      for (let i = 0; i < found.length; i += 1) {
        const id = found[i];
        if (seen.has(id)) continue;
        seen.add(id);
        // 列出来的作废文档不比：它不参与判断，出现在组里只是照实列出。
        if (this.isDropped(id)) continue;
        const own = i < ownCount;
        const docValues = rawIds(this.docById.get(id)?.fields[own ? rule.from : rule.by]);
        if (docValues.some((value) => (own ? mine : theirs).includes(value))) overlap += 1;
      }
      out.overlap = overlap;
    }
    return out;
  }

  // 子项那一组：同一集合里、所在文件夹以这一篇的编号命名的文档，只含这一层。文件夹里的层级不在投影的边里，
  // 按投影的路径认：路径是“集合/文件夹/文件”，文件夹的最后一段是上级的编号。只有篇数、分布和进展，不下别的判断。
  private childrenOf(nodeId: string, group: TraceGroup): GroupSemantics | undefined {
    const node = this.docById.get(nodeId);
    const collection = group.inbound[0]?.collection;
    if (node === undefined || collection === undefined || node.number === '') return undefined;
    const found = this.childrenIndex().get(`${collection}\u0000${node.number}`) ?? [];
    const type = this.typeOf(nodeId);
    const lifecycle = type?.enabled === true ? type.lifecycle : undefined;
    const nonDropped = found.filter((id) => !this.isDropped(id)).length;
    const out: GroupSemantics = {
      total: found.length,
      nonDropped,
      lifecycleDistribution: lifecycle === undefined ? null : this.distribution(lifecycle, found),
      progress: [],
      uncovered: false,
      unsourced: false,
    };
    if (!this.isDropped(nodeId) && type?.enabled === true && found.length > 0) {
      for (const field of type.progress) {
        const done = field.done ?? [];
        out.progress.push({
          field: field.field.name,
          total: nonDropped,
          done: found.filter((id) => !this.isDropped(id) && this.takesValue(id, field, done)).length,
        });
      }
    }
    return out;
  }

  // 子项索引：键是“集合\u0000上级编号”，值按投影顺序。整份投影只扫一遍，之后每次查询是一眼取。
  private childrenIndex(): Map<string, string[]> {
    let index = this.childrenBy;
    if (index === undefined) {
      index = new Map();
      for (const doc of this.projection.docs) push(index, `${doc.collection}\u0000${parentNumberIn(folderOf(doc))}`, doc.id);
      this.childrenBy = index;
    }
    return index;
  }

  private issue(doc: ProjectionDoc, line: number, field: string, value: string, mismatch: JudgmentMismatch): Issue {
    const params: Record<string, string> = { field, value, reason: mismatch.problem, name: mismatch.name };
    if (mismatch.missing === true) params.missing = '1';
    return {
      severity: 'warning',
      file: doc.path,
      line,
      code: 'DOC_CONDITION_INVALID',
      params,
      detail: `the judgment does not fit the type declarations (${mismatch.problem}${mismatch.name === '' ? '' : `: ${mismatch.name}`})`,
    };
  }

  private takesValue(id: string, field: FieldDecl | undefined, allowed: readonly string[]): boolean {
    const value = field === undefined ? undefined : this.docById.get(id)?.fields[field.field.name];
    return typeof value === 'string' && allowed.includes(value);
  }

  // 枚举字段的分布：取值按声明顺序，没出现的也在；取值表之外的排在最后；没有值的算进 unset；写成了列表的不算。
  private distribution(field: FieldDecl, ids: readonly string[]): FieldFacet {
    const declared = field.field.values ?? [];
    const counts = new Map<string, number>();
    let unset = 0;
    for (const id of ids) {
      const value = this.docById.get(id)?.fields[field.field.name];
      if (value === null || value === undefined) unset += 1;
      else if (typeof value === 'string') counts.set(value, (counts.get(value) ?? 0) + 1);
    }
    const values = declared.map((value) => ({ value, count: counts.get(value) ?? 0 }));
    for (const value of [...counts.keys()].filter((item) => !declared.includes(item)).sort()) {
      values.push({ value, count: counts.get(value) ?? 0 });
    }
    return { field: field.field.name, values, unset };
  }

  private evaluate(id: string): JudgmentResult | undefined {
    const doc = this.docById.get(id);
    const field = this.typeOf(id)?.judgment?.field;
    if (doc === undefined || field === undefined) return undefined;
    const value = doc.fields[field.name];
    // 没写值、写成了列表，都是判不了：候选一篇都没有。
    if (typeof value !== 'string') return { met: null, total: 0, hit: 0 };
    const target = parseJudgment(value);
    // 切不出一句话也是判不了，但是句子本身的问题。
    if (target === null) return { met: null, total: 0, hit: 0, problem: 'syntax' };
    const plan = this.planFor(doc.type, target);
    if (plan.problem !== undefined) return { met: null, total: 0, hit: 0, problem: plan.problem.problem };
    // 作用域随锚点变；锚点解析不出来也是判不了，不说成满足。
    const anchor = target.scope === '' ? '' : this.anchorOf(doc, target);
    if (anchor === undefined) return { met: null, total: 0, hit: 0 };
    const bucket = plan.buckets.get(anchor) ?? none;
    if (bucket.total === 0) {
      // 空集：all 判不了、any 不满足（说了“至少一篇”却一篇都没有）；写了 if 的都算满足。
      if (target.ifAny) return { met: true, total: 0, hit: 0 };
      return { met: target.quantifier === 'any' ? false : null, total: 0, hit: 0 };
    }
    const met = target.quantifier === 'all' ? bucket.hit === bucket.total : bucket.hit > 0;
    return { met, total: bucket.total, hit: bucket.hit };
  }

  // 一句话的求值计划：对不对得上类型声明，和按锚点分好的桶。计划只读句子的结构——量词和 if 不在内，它们只改桶
  // 怎么解读——键就按结构拼：结构相同的话共用一次扫描，写出来的文字无所谓。名字和取值都是标识符，分隔符不会撞。
  private planFor(holder: string, target: JudgmentSpec): Plan {
    const key = [holder, target.type, target.scope, target.filter, target.filterValues.join('\u0001'), target.shape, target.target, target.values.join('\u0001'), target.where, target.whereValues.join('\u0001')].join('\u0000');
    let plan = this.plans.get(key);
    if (plan === undefined) {
      plan = { buckets: new Map() };
      // 句子对不对得上跟着持有方的类型走：锚点字段在它上面。
      plan.problem = conditionProblem(this.decl, holder, target);
      if (plan.problem === undefined) this.scan(target, plan);
      this.plans.set(key, plan);
    }
    return plan;
  }

  // 把查的那个类型的全部文档扫一遍，按锚点分桶计数。整条关系只扫一遍，各句共用。
  private scan(target: JudgmentSpec, plan: Plan): void {
    const type = this.decl.byName.get(target.type);
    if (type === undefined) return;
    // 归属字段是引用时按解析到的文档分桶，是枚举时按取值。
    const scope = target.scope === '' ? undefined : type.fields.find((item) => item.field.name === target.scope);
    const byDoc = scope !== undefined && isRefField(scope.field);
    const scopeEdges = byDoc ? this.targetsBy.get(`${target.type}.${target.scope}`) : undefined;
    const link = target.shape === 'link' ? type.fields.find((item) => item.field.name === target.target) : undefined;
    const linkEdges = link === undefined ? undefined : this.targetsBy.get(`${target.type}.${link.field.name}`);
    const incoming = target.shape === 'incoming' ? this.holdersBy.get(target.target) : undefined;
    // 按名字找字段放在循环外面：一句话要扫这个类型的每一篇，逐篇去找是把几十次比较乘上一万。
    const filterField = target.filter === '' ? undefined : type.fields.find((item) => item.field.name === target.filter);
    const targetField = target.shape === 'field' ? type.fields.find((item) => item.field.name === target.target) : undefined;
    for (const candidate of this.docsByType.get(target.type) ?? []) {
      // 作废的文档不参与判断：不需要满足，也不进分母。
      if (this.isDropped(candidate.id)) continue;
      // 主语筛选：字段没落在所选取值里的文档（没值的也一样）不查，也不进分母。一篇都不剩时按空集算。
      if (target.filter !== '' && !this.takesValue(candidate.id, filterField, target.filterValues)) continue;
      // 这一篇落在哪些范围里。归属是列表时落在几个范围里就各算一次；归属是断链的文档哪个范围都不属于：
      // 它是那一篇自己的问题，由它自己的引用警告去报，这里不替它猜归属。
      const keys: string[] = [];
      if (scope === undefined) keys.push('');
      else if (!byDoc) {
        const value = candidate.fields[target.scope];
        if (typeof value === 'string') keys.push(value);
      } else {
        keys.push(...(scopeEdges?.get(candidate.id) ?? []));
      }
      if (keys.length === 0) continue;
      let hit = false;
      if (target.shape === 'field') {
        hit = this.takesValue(candidate.id, targetField, target.values);
      } else if (target.shape === 'link') {
        // 有效链接：解析得到，对面不作废，而且对面在判断的范围里（启用了 trace/v1 的类型）。断链、撞号、类型不符都不算。
        for (const other of linkEdges?.get(candidate.id) ?? []) {
          const otherType = this.typeOf(other);
          if (otherType?.enabled !== true || this.isDropped(other)) continue;
          if (target.where === '' || this.takesValue(other, otherType.fields.find((item) => item.field.name === target.where), target.whereValues)) {
            hit = true;
            break;
          }
        }
      } else {
        for (const holder of incoming?.get(candidate.id) ?? []) {
          const holderType = this.typeOf(holder);
          if (holderType === undefined || this.isDropped(holder)) continue;
          if (target.where === '' || this.takesValue(holder, holderType.fields.find((item) => item.field.name === target.where), target.whereValues)) {
            hit = true;
            break;
          }
        }
      }
      for (const key of keys) {
        const counts = plan.buckets.get(key);
        if (counts === undefined) plan.buckets.set(key, { total: 1, hit: hit ? 1 : 0 });
        else {
          counts.total += 1;
          if (hit) counts.hit += 1;
        }
      }
    }
  }

  // 这一篇的锚点：枚举的按取值；引用的要恰好一个编号而且解析得到有效的文档，否则判不了。
  private anchorOf(doc: ProjectionDoc, target: JudgmentSpec): string | undefined {
    const field = this.typeOf(doc.id)?.fields.find((item) => item.field.name === target.scope);
    if (field === undefined) return undefined;
    if (field.field.type === 'enum') {
      const value = doc.fields[target.scope];
      return typeof value === 'string' ? value : undefined;
    }
    if (rawIds(doc.fields[target.scope]).length !== 1) return undefined;
    const resolved = this.targetsBy.get(`${doc.type}.${target.scope}`)?.get(doc.id) ?? [];
    return resolved.length === 0 ? undefined : resolved[0];
  }

  private reachedOfDoc(id: string): ReachedResult | undefined {
    const type = this.typeOf(id);
    // 作废的目标不下判断；目标类型没启用时它不在判断的范围里，也不下。
    if (type === undefined || !type.enabled || this.isDropped(id)) return undefined;
    const relations = this.criteriaByTarget.get(type.def.name);
    // 没有哪种准则指着这个类型：不下判断，也不扫。
    if (relations === undefined || relations.length === 0) return undefined;
    // 几种准则同时指着这一篇时合起来算：每一条都得满足。
    const out: ReachedResult = { reached: false, total: 0, met: 0, unjudged: 0 };
    for (const [holder, field] of relations) {
      const holders = this.holdersBy.get(`${holder}.${field}`)?.get(id) ?? [];
      for (const holderId of holders) {
        // 作废的准则留档，不替被指着的那一篇说话。
        if (this.isDropped(holderId)) continue;
        out.total += 1;
        const verdict = verdictOf(this.judgmentOf(holderId));
        if (verdict === 'met') out.met += 1;
        else if (verdict === 'unjudged') out.unjudged += 1;
      }
    }
    out.reached = out.total > 0 && out.met === out.total;
    return out;
  }

  private relationSemantics(relation: string): RelationSemantics {
    const out: RelationSemantics = { relation, unreferenced: [], unsourced: [], cycles: [] };
    const [holderName, fieldName] = splitRelation(relation);
    const holder = this.decl.byName.get(holderName);
    const field = holder?.fields.find((item) => item.field.name === fieldName);
    if (holder === undefined || !holder.enabled || field === undefined || !isRefField(field.field)) return out;
    const holders = this.docsByType.get(holderName) ?? [];
    // 无来源：字段原始值未设置（键缺失、空值、空列表）而且持有方不作废。写了不存在的编号是断链，不算。
    out.unsourced = holders.filter((doc) => !this.isDropped(doc.id) && rawIds(doc.fields[fieldName]).length === 0).map((doc) => doc.id);
    // 目标类型都得启用，作废的概念才在两头都成立；不然只有成员可看，名单是空的。
    const targetsEnabled = field.expectedTypes.every((name) => this.decl.byName.get(name)?.enabled === true);
    const incoming = this.holdersBy.get(relation);
    if (targetsEnabled) {
      for (const targetName of field.expectedTypes) {
        for (const doc of this.docsByType.get(targetName) ?? []) {
          if (this.isDropped(doc.id)) continue;
          const pointed = incoming?.get(doc.id) ?? [];
          // 指着它的全都作废了，等于没有被指向：作废的不替谁补上覆盖。
          if (pointed.some((id) => !this.isDropped(id))) continue;
          out.unreferenced.push(doc.id);
        }
      }
    }
    if (holder.judgment !== undefined) {
      out.unmet = holders.filter((doc) => !this.isDropped(doc.id) && this.judgmentOf(doc.id)?.met === false).map((doc) => doc.id);
      if (targetsEnabled) {
        out.unreached = [];
        for (const targetName of field.expectedTypes) {
          for (const doc of this.docsByType.get(targetName) ?? []) {
            if (this.isDropped(doc.id)) continue;
            // 指着它的准则没有全部满足、或者一条都没有，都算没到；判不了的也算没到，不说成到了。
            const pointed = incoming?.get(doc.id) ?? [];
            if (pointed.length > 0 && this.reachedOf(doc.id)?.reached === true) continue;
            out.unreached.push(doc.id);
          }
        }
      }
    }
    // 环只在 depends 上找：别的有向关系走不回来，也不报。
    if (field.trace === 'depends') out.cycles = this.cyclesIn(relation, holder, field);
    return out;
  }

  // 一条 depends 关系的图：节点是未作废的持有方文档，边是字段里指向同一个类型的有效引用。关系不指向持有方自己的
  // 类型时走不回来，成不了环，不建图。
  private dependencyOf(relation: string, holder: TypeDecl, field: FieldDecl): Dependency | null {
    let dependency = this.dependencies.get(relation);
    if (dependency === undefined) {
      dependency = null;
      if (field.expectedTypes.includes(holder.def.name) && holder.enabled && field.expectedTypes.every((name) => this.decl.byName.get(name)?.enabled === true)) {
        const nodes = (this.docsByType.get(holder.def.name) ?? []).filter((doc) => !this.isDropped(doc.id)).map((doc) => doc.id);
        const indexOf = new Map(nodes.map((id, index) => [id, index]));
        const edges: number[][] = nodes.map(() => []);
        for (const holderId of nodes) {
          for (const target of this.targetsBy.get(relation)?.get(holderId) ?? []) {
            // 只有有效边算边，目标还得是图上的节点（同类型、未作废）。
            const at = indexOf.get(target);
            if (at !== undefined) edges[indexOf.get(holderId)!].push(at);
          }
        }
        dependency = { nodes, indexOf, edges, parts: components(edges) };
      }
      this.dependencies.set(relation, dependency);
    }
    return dependency;
  }

  // 整条关系里的环，按入口排：每个分量一条，入口是分量里排在最前的那一篇。
  private cyclesIn(relation: string, holder: TypeDecl, field: FieldDecl): SemanticCycle[] {
    const dependency = this.dependencyOf(relation, holder, field);
    if (dependency === null) return [];
    const found: [number, SemanticCycle][] = [];
    for (const part of dependency.parts) {
      const entry = Math.min(...part);
      found.push([entry, this.cycleOf(dependency, part, entry, field.field.name)]);
    }
    return found.sort((a, b) => a[0] - b[0]).map(([, cycle]) => cycle);
  }

  // 这个节点所在的那个环，从它起。不在环上时没有。
  private cycleFrom(relation: string, nodeId: string, fieldName: string): SemanticCycle | undefined {
    const holder = this.decl.byName.get(splitRelation(relation)[0]);
    const field = holder?.fields.find((item) => item.field.name === fieldName);
    if (holder === undefined || field === undefined) return undefined;
    const dependency = this.dependencyOf(relation, holder, field);
    const at = dependency?.indexOf.get(nodeId);
    if (dependency === null || dependency === undefined || at === undefined) return undefined;
    for (const part of dependency.parts) {
      if (part.includes(at)) return this.cycleOf(dependency, part, at, fieldName);
    }
    return undefined;
  }

  private cycleOf(dependency: Dependency, part: number[], entry: number, fieldName: string): SemanticCycle {
    const path = walk(dependency.edges, part, entry);
    const doc = this.docById.get(dependency.nodes[entry]);
    const cycle: SemanticCycle = { file: doc?.path ?? '', line: doc?.fieldLines[fieldName] ?? 0, members: [], path: [] };
    const seen = new Set<number>();
    for (const k of path) {
      cycle.path.push(dependency.nodes[k]);
      if (!seen.has(k)) {
        seen.add(k);
        cycle.members.push(dependency.nodes[k]);
      }
    }
    return cycle;
  }
}

function push(into: Map<string, string[]>, key: string, value: string): void {
  const list = into.get(key);
  if (list === undefined) into.set(key, [value]);
  else list.push(value);
}

// 投影里的路径是“集合/文件夹/文件”：去掉集合那一段和文件名，剩下的是文档所在的文件夹（相对集合根）。
function folderOf(doc: ProjectionDoc): string {
  const head = doc.collection + '/';
  const rest = doc.path.startsWith(head) ? doc.path.slice(head.length) : doc.path;
  const slash = rest.lastIndexOf('/');
  return slash === -1 ? '' : rest.slice(0, slash);
}

// 这一篇的上级：所在文件夹的最后一段。它是不是某一篇的编号由调用处拿编号去比；编号够不够集合要求的位数，
// 由被比的那一篇自己保证（它的编号就是引擎按那个集合的规矩认下来的）。
function parentNumberIn(folder: string): string {
  const slash = folder.lastIndexOf('/');
  return slash === -1 ? folder : folder.slice(slash + 1);
}

function dedupe(list: string[]): void {
  const seen = new Set<string>();
  let at = 0;
  for (const item of list) {
    if (seen.has(item)) continue;
    seen.add(item);
    list[at] = item;
    at += 1;
  }
  list.length = at;
}

// 关系写作“类型.字段”。没有点的串不是关系，切不出两段就给空的对：调用处按类型查不到、字段找不到收场。
function splitRelation(relation: string): [string, string] {
  const dot = relation.indexOf('.');
  return dot === -1 ? ['', ''] : [relation.slice(0, dot), relation.slice(dot + 1)];
}

// 强连通分量，迭代写法：一万篇排成一条链也不爆栈。只要非平凡的分量：多于一篇的，和自己指向自己的。
// 分量按完成顺序出，调用处按入口排。
function components(edges: number[][]): number[][] {
  const size = edges.length;
  const index = new Uint32Array(size); // 0 表示还没到过
  const low = new Uint32Array(size);
  const onStack = new Uint8Array(size);
  const stack: number[] = [];
  const frames: [number, number][] = [];
  let counter = 0;
  const out: number[][] = [];
  for (let root = 0; root < size; root += 1) {
    if (index[root] !== 0) continue;
    frames.push([root, 0]);
    while (frames.length > 0) {
      const [v, child] = frames[frames.length - 1];
      if (child === 0) {
        counter += 1;
        index[v] = low[v] = counter;
        stack.push(v);
        onStack[v] = 1;
      }
      if (child < edges[v].length) {
        const w = edges[v][child];
        frames[frames.length - 1][1] = child + 1;
        if (index[w] === 0) frames.push([w, 0]);
        else if (onStack[w] === 1) low[v] = Math.min(low[v], index[w]);
        continue;
      }
      // 出边都走完了：回到上一层，把能回到的最早祖先带上去。
      frames.pop();
      if (frames.length > 0) {
        const parent = frames[frames.length - 1][0];
        low[parent] = Math.min(low[parent], low[v]);
      }
      if (low[v] !== index[v]) continue;
      // v 是这个分量里最早到的那一篇：栈上它上面的都是同一个分量。
      const part: number[] = [];
      for (;;) {
        const w = stack.pop()!;
        onStack[w] = 0;
        part.push(w);
        if (w === v) break;
      }
      const itself = edges[v].includes(v);
      if (part.length > 1 || itself) out.push(part);
    }
  }
  return out;
}

// 从 from 出发、只在分量的成员里走，到第一个让 isTarget 成立的节点为止的最短路，两头都在。
function pathIn(edges: number[][], member: Uint8Array, from: number, isTarget: (v: number) => boolean): number[] {
  const previous = new Int32Array(edges.length).fill(kNotFound);
  const seen = new Uint8Array(edges.length);
  const queue = [from];
  seen[from] = 1;
  for (let head = 0; head < queue.length; head += 1) {
    for (const w of edges[queue[head]]) {
      if (member[w] !== 1 || seen[w] === 1) continue;
      seen[w] = 1;
      previous[w] = queue[head];
      if (!isTarget(w)) {
        queue.push(w);
        continue;
      }
      const path: number[] = [];
      for (let at = w; at !== kNotFound; at = previous[at]) path.push(at);
      return path.reverse();
    }
  }
  return [];
}

// 分量的闭合走法：从 entry 出发，每次去最近的还没到过的成员，都到过了之后回到 entry。
function walk(edges: number[][], part: number[], entry: number): number[] {
  const member = new Uint8Array(edges.length);
  const visited = new Uint8Array(edges.length);
  let remaining = 0;
  for (const v of part) {
    member[v] = 1;
    remaining += 1;
  }
  visited[entry] = 1;
  remaining -= 1;
  const path = [entry];
  let current = entry;
  // 下一段先看出边的那一头：简单的环上下一个成员就在隔壁，不必搜。
  const nextStep = (target: number): number[] => {
    for (const w of edges[current]) {
      if (member[w] === 1 && (target === kNotFound ? visited[w] === 0 : w === target)) return [current, w];
    }
    return pathIn(edges, member, current, (v) => (target === kNotFound ? visited[v] === 0 : v === target));
  };
  while (remaining > 0) {
    const leg = nextStep(kNotFound);
    if (leg.length === 0) break;
    for (let at = 1; at < leg.length; at += 1) {
      path.push(leg[at]);
      if (visited[leg[at]] === 0) {
        visited[leg[at]] = 1;
        remaining -= 1;
      }
    }
    current = leg[leg.length - 1];
  }
  const back = nextStep(entry);
  for (let at = 1; at < back.length; at += 1) path.push(back[at]);
  return path;
}
