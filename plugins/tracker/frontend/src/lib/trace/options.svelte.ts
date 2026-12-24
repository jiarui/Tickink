// 引擎下发的判断候选。控件和字段显示都读这一份，前端不自己推规则；
// 语言或顶栏的“重新读取”变了就重取一次，取不到时保留上一次的候选。
import { fetchJudgmentOptions } from '../api/queries';
import type { JudgmentOption } from '../api/types';
import { i18n } from '../i18n/index.svelte';
import { refresh } from '../state/refresh.svelte';

let items = $state<JudgmentOption[]>([]);
let loadedKey = '';
let pending: Promise<JudgmentOption[]> | null = null;

export function judgmentOptionList(): JudgmentOption[] {
  return items;
}

export function ensureJudgmentOptions(): Promise<JudgmentOption[]> {
  const key = `${i18n.lang}:${refresh.token}`;
  if (key === loadedKey) return pending ?? Promise.resolve(items);
  loadedKey = key;
  pending = fetchJudgmentOptions(i18n.lang, refresh.token > 0)
    .then((options) => {
      items = options;
      pending = null;
      return options;
    })
    .catch(() => {
      pending = null;
      return items;
    });
  return pending;
}
