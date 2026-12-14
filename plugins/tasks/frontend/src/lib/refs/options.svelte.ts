// 每个类型的候选值：这个类型的各个集合里按编号排的前 optionLimit 篇。里程碑这类目标通常只有几十篇，
// 一股脑取回来给下拉框、表格和筛选片用。超过上限的类型（比如任务）取不全，complete 为 false，
// 界面退回手输入加按关键字补全。
import { untrack } from 'svelte';
import { fetchDocs } from '../api/queries';
import type { Collection } from '../api/types';
import { i18n } from '../i18n/index.svelte';
import { refresh } from '../state/refresh.svelte';
import { collectionsOfType, type RefOption } from './titles';

export const optionLimit = 200;

interface Loaded {
  collections: string;  // 取数时用了哪些集合，拼成一个字符串
  token: number;        // 取数时的“重新读取”计数
  complete: boolean;    // 是不是全取到了
  options: RefOption[];
}

let loaded = $state<Record<string, Loaded>>({});

export const refOptions = {
  get(typeName: string): RefOption[] {
    return loaded[typeName]?.options ?? [];
  },
  complete(typeName: string): boolean {
    return loaded[typeName]?.complete ?? false;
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

// 在 $effect 里调用：集合和“重新读取”变了会重取。返回的函数用来取消在途的请求。
export function loadRefOptions(
  typeName: string,
  collections: Pick<Collection, 'name' | 'type'>[] | null | undefined,
): () => void {
  const names = collectionsOfType(collections, typeName);
  const token = refresh.token;
  const stamp = names.join('\n');
  const have = untrack(() => loaded[typeName]);
  if (have !== undefined && have.collections === stamp && have.token === token) return () => {};

  const controller = new AbortController();
  const lang = i18n.lang;
  void (async () => {
    const options: RefOption[] = [];
    let complete = true;
    for (const name of names) {
      const page = await fetchDocs(
        { collection: name, q: '', tags: [], conditions: [], sort: [{ field: 'id', descending: false }], page: 1 },
        lang,
        false,
        controller.signal,
        optionLimit,
      );
      if (controller.signal.aborted) return;
      options.push(...page.items.map((doc) => ({ value: doc.id, label: doc.title || doc.id })));
      complete = complete && page.total <= page.items.length;
    }
    loaded = { ...loaded, [typeName]: { collections: stamp, token, complete, options } };
  })().catch(() => {
    // 读不到就一直没有候选值：界面上退回手输入和显示编号。
  });
  return () => controller.abort();
}
