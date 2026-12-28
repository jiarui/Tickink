// 全局共享的“有问题文档”快照：顶栏角标、首页横幅和设置页文档问题区读同一份，离开设置页再回来不重拉。
import type { DocSummary } from '../api/types';

let docs = $state<DocSummary[]>([]);
let loading = $state(false);
let error = $state<unknown>(null);

export const documentIssues = {
  get docs(): DocSummary[] {
    return docs;
  },
  get loading(): boolean {
    return loading;
  },
  get error(): unknown {
    return error;
  },
  setDocs(value: DocSummary[]): void {
    docs = value;
    error = null;
  },
  setLoading(value: boolean): void {
    loading = value;
  },
  setError(value: unknown): void {
    error = value;
  },
};
