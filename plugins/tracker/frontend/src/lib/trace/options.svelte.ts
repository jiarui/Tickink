// 引擎下发的判断候选。控件和字段显示都读这一份，前端不自己推规则；
// 语言或顶栏的“重新读取”变了就重取一次，取不到时保留上一次的候选。
// 作用域的锚点跟着持有方的类型走，所以按类型各取一份；字段显示只要种类和对象的名字，
// 读不带类型的那一份，应用启动时取一次。
import { fetchJudgmentOptions } from '../api/queries';
import type { JudgmentOption } from '../api/types';
import { i18n } from '../i18n/index.svelte';
import { refresh } from '../state/refresh.svelte';

// 不带类型的那一份最近取到的结果：种类和对象的显示名。
let items = $state<JudgmentOption[]>([]);
// 按持有方类型取的候选，带着各自合法的锚点。换了一份就加一，读它的地方据此重算；
// 取的过程里不动它，换语言时旧的一份留到新的回来，下拉不闪空。
const byHolder = new Map<string, JudgmentOption[]>();
let reloaded = $state(0);
// 每一份是在哪个语言、哪一轮“重新读取”下取到的：对不上就该重取。
const loadedFor = new Map<string, string>();
const pending = new Map<string, Promise<JudgmentOption[]>>();

const keyOf = (): string => `${i18n.lang}:${refresh.token}`;

// 不给 holder 是种类和对象的显示名；给了是那个持有方类型的候选，还没取到时是空的。
export function judgmentOptionList(holder?: string): JudgmentOption[] {
  if (holder === undefined) return items;
  void reloaded;
  return byHolder.get(holder) ?? [];
}

export function ensureJudgmentOptions(holder?: string): Promise<JudgmentOption[]> {
  const key = keyOf();
  const at = holder ?? '';
  const asked = pending.get(at);
  if (asked !== undefined) return asked;
  if (loadedFor.get(at) === key) return Promise.resolve(judgmentOptionList(holder));
  const request = fetchJudgmentOptions(i18n.lang, refresh.token > 0, holder)
    .then((options) => {
      pending.delete(at);
      // 取的途中语言或“重新读取”又变了：这一份已经过期，不留，按新的大再取一次。
      if (key !== keyOf()) return ensureJudgmentOptions(holder);
      if (holder === undefined) items = options;
      else {
        byHolder.set(holder, options);
        reloaded += 1;
      }
      loadedFor.set(at, key);
      return options;
    })
    .catch(() => {
      // 取不到时保留上一次的候选，也不反复重试：语言或“重新读取”变了才再取。
      pending.delete(at);
      loadedFor.set(at, key);
      return judgmentOptionList(holder);
    });
  pending.set(at, request);
  return request;
}
