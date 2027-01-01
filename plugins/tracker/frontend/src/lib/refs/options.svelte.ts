// 每个类型的候选值：这个类型的各个集合里的全部文档，一次取全。接口只回编号和标题，几千篇也只有几百 KB，
// 下拉框、补全、表格、卡片和筛选片共用这一份。
import { untrack } from 'svelte';
import { fetchTitles } from '../api/queries';
import type { Collection } from '../api/types';
import { refresh } from '../state/refresh.svelte';
import { collectionsOfType, type RefOption } from './titles';

// 候选值不超过这个数时，单个引用字段画成下拉框；更多就是输入框加补全，几千项的下拉框没法用。
// 它只管控件的选择，不决定取多少：候选值总是一次取全的，标题解析和“新建…”都不受它影响。
export const dropdownLimit = 200;

interface Loaded {
  collections: string;  // 取数时用了哪些集合，拼成一个字符串
  settled: number;      // 取数时落定到哪一轮“重新读取”
  options: RefOption[];
  // 这一轮取失败时的问题。失败也记下来：按引用分组的看板要等候选值才画条目，不记的话它永远停在“载入中”。
  error: unknown;
}

let loaded = $state<Record<string, Loaded>>({});

export const refOptions = {
  get(typeName: string): RefOption[] {
    return loaded[typeName]?.options ?? [];
  },
  // 候选值到没到。get 用空数组同时表示“还没取到”和“这个类型没有文档”，要把候选值当条目的地方
  // （按引用分组的看板）得分开：没到就等，到了才能说某个编号不存在。
  loaded(typeName: string): boolean {
    return loaded[typeName] !== undefined;
  },
  // 这一轮的候选值没取到时的问题，取到了是 null。
  error(typeName: string): unknown {
    return loaded[typeName]?.error ?? null;
  },
  // 这个类型的文档变了（新建、改过、删过）：丢掉缓存，下一次用到时重取。
  invalidate(typeName: string): void {
    const rest: Record<string, Loaded> = {};
    for (const [name, entry] of Object.entries(loaded)) {
      if (name !== typeName) rest[name] = entry;
    }
    loaded = rest;
  },
};

// 在 $effect 里调用：集合和“重新读取”（等锚点落定）变了会重取。返回的函数用来取消在途的请求。
export function loadRefOptions(
  typeName: string,
  collections: Pick<Collection, 'name' | 'type'>[] | null | undefined,
): () => void {
  const names = collectionsOfType(collections, typeName);
  const settled = refresh.settled;
  const stamp = names.join('\n');
  const have = untrack(() => loaded[typeName]);
  if (have !== undefined && have.collections === stamp && have.settled === settled) return () => {};

  const controller = new AbortController();
  void (async () => {
    // 一个类型的各个集合互不依赖，一起发；按集合的顺序拼起来。
    const lists = await Promise.all(names.map((name) => fetchTitles(name, false, controller.signal)));
    if (controller.signal.aborted) return;
    const options: RefOption[] = [];
    for (const titles of lists) {
      for (const entry of titles) options.push({ value: entry.id, label: entry.title || entry.id });
    }
    loaded = { ...loaded, [typeName]: { collections: stamp, settled, options, error: null } };
  })().catch((problem: unknown) => {
    if (controller.signal.aborted) return;
    // 读不到也记下来：下拉框和补全退回手输入和显示编号，按引用分组的看板能说出来是取失败了、可以重试。
    loaded = { ...loaded, [typeName]: { collections: stamp, settled, options: [], error: problem } };
  });
  return () => controller.abort();
}
