// 矩阵视图这次挂载期间的状态：取到的每条整条关系、取到的行，哪些在途。保存过、点了“重新读取”就换一轮，
// 之前取到的都算旧了，旧数据留到新的回来为止。取数的函数由调用方注入，测试里换成假的。
// 认识 Svelte 的状态，不认识消息表。
import type { RelationTrace, TraceRow } from '../api/types';
import { indexRelation, type RelationIndex, type RelationRequest } from './graph';

// 一条关系一个请求。request 是要不要分布、要不要环；refresh 是不是强制重扫；signal 作废了就不再等结果。
export type RelationLoader = (
  key: string,
  request: RelationRequest,
  refresh: boolean,
  signal: AbortSignal,
) => Promise<RelationTrace>;
export type RowsLoader = (ids: string[], refresh: boolean, signal: AbortSignal) => Promise<TraceRow[]>;

interface Entry {
  // 这份数据是第几轮取的。换一轮之后它就是旧的，要重取；重取回来之前照旧读得到。
  generation: number;
  // 没取到时是 null，问题在 error 里。
  index: RelationIndex | null;
  error: unknown;
}

// 一次最多要这么多行的编号，同接口的上限。
const rowsBatch = 500;

export function createTraceGraph(loadRelation: RelationLoader, loadRows: RowsLoader) {
  let relations = $state<Record<string, Entry>>({});
  let rows = $state<Record<string, TraceRow>>({});
  let rowsError = $state<unknown>(null);
  // 这一轮里取到的行的编号，和这一轮里要过、还没有回来的编号。换一轮时两个都清掉：旧行留着画，但都要重取。
  // 请求回来发现它不在（那一篇已经删了），也不再要第二遍。
  let fresh = new Set<string>();
  let asked = new Set<string>();
  // 在途的关系请求，按关系。同一条还在取的时候不重复发。行同一时间只发一个请求。
  const loading = new Map<string, AbortController>();
  let rowsLoading: AbortController | null = null;
  let generation = 0;

  // 在途的都作废。换一轮、视图关掉的时候用。
  const cancel = (): void => {
    for (const controller of loading.values()) controller.abort();
    loading.clear();
    rowsLoading?.abort();
    rowsLoading = null;
  };

  async function fetchRelation(key: string, request: RelationRequest, force: boolean): Promise<void> {
    const mine = generation;
    const controller = new AbortController();
    loading.set(key, controller);
    try {
      const relation = await loadRelation(key, request, force, controller.signal);
      // 作废了的请求结果不要：它的那一轮已经过去了。
      if (controller.signal.aborted) return;
      relations = { ...relations, [key]: { generation: mine, index: indexRelation(relation), error: null } };
    } catch (problem) {
      if (controller.signal.aborted) return;
      relations = { ...relations, [key]: { generation: mine, index: null, error: problem } };
    } finally {
      if (loading.get(key) === controller) loading.delete(key);
    }
  }

  async function fetchRows(ids: string[], force: boolean): Promise<void> {
    const controller = new AbortController();
    rowsLoading = controller;
    try {
      for (let at = 0; at < ids.length; at += rowsBatch) {
        // 强制重扫只要第一批：之后沿用刚扫出来的那份快照。
        const loaded = await loadRows(ids.slice(at, at + rowsBatch), force && at === 0, controller.signal);
        if (controller.signal.aborted) return;
        const next = { ...rows };
        for (const row of loaded) {
          next[row.id] = row;
          fresh.add(row.id);
        }
        rows = next;
      }
      if (!controller.signal.aborted) rowsError = null;
    } catch (problem) {
      if (!controller.signal.aborted) rowsError = problem;
    } finally {
      if (rowsLoading === controller) rowsLoading = null;
    }
  }

  // 让这些关系都有这一轮的数据。reload 是文档改过、点了“重新读取”：轮数加一，之前取到的都算旧了，
  // 旧行也不再算在手里。在途的请求不跨轮：上一轮取回来也是旧的。
  function sync(keys: readonly { key: string; request: RelationRequest }[], force: boolean, reload: boolean): void {
    if (reload) {
      cancel();
      generation += 1;
      fresh = new Set();
      asked = new Set();
      rowsError = null;
    }
    for (const { key, request } of keys) {
      const have = relations[key];
      if (have !== undefined && have.generation === generation) continue;
      if (loading.has(key)) continue;
      void fetchRelation(key, request, force);
    }
  }

  // 行：这一轮还没有的编号一起要。在途的那一次不重复发，它回来之后还缺的下一次再要。
  function wantRows(ids: readonly string[], force: boolean): void {
    const missing = ids.filter((id) => !fresh.has(id) && !asked.has(id));
    if (missing.length === 0 || rowsLoading !== null) return;
    for (const id of missing) asked.add(id);
    void fetchRows(missing, force);
  }

  // 视图关掉：在途的请求都不要了。
  function close(): void {
    cancel();
  }

  return {
    get rows(): Readonly<Record<string, TraceRow>> {
      return rows;
    },
    get rowsError(): unknown {
      return rowsError;
    },
    // 取到的关系，上一轮的也在：旧数据留到新的回来为止，不闪一下“载入中”。没有的是 undefined。
    relation(key: string): RelationIndex | undefined {
      const have = relations[key];
      return have !== undefined && have.index !== null ? have.index : undefined;
    },
    // 没取到的那条关系的问题；取到了、还没取的是 null。
    failure(key: string): unknown | null {
      const have = relations[key];
      return have !== undefined && have.index === null ? have.error : null;
    },
    row(id: string): TraceRow | undefined {
      return rows[id];
    },
    // 这一轮在手里，或者已经要过了。
    hasRow(id: string): boolean {
      return fresh.has(id) || asked.has(id);
    },
    sync,
    wantRows,
    close,
  };
}
