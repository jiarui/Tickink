// 要开哪一篇草稿。地址上只有一个记号（route.ts 的 draftId），初值和目标文件夹靠这里带过去：
// 发起的地方（集合页、看板、树、“被引用”面板）和弹窗之间不共用组件状态，跨集合开草稿时页面还会整个换掉。
// 用一次就取走。刷新页面之后地址上还留着草稿的记号，这时取不到，就开一篇空的。
// 没人盯着它变，取一次就没有了，不用响应式。
import type { FieldValue } from '../api/types';

export interface DraftRequest {
  // 新文档属于哪个集合、放进哪个子文件夹（相对集合根，空是集合根）。
  collection: string;
  folder: string;
  // 一打开就带着的字段值。
  initial: Record<string, FieldValue>;
  // 文件夹还不存在（给一篇文档新建子项）：保存时先建它。
  mkdir: boolean;
  // 草稿打开之后把焦点放到哪个字段上。从别的页面带来的请求用它（首页卡片上的“新建”）：
  // 集合页自己发起的新建走它手里的那个焦点请求，不写这一项。
  focus?: string | null;
}

let pending: DraftRequest | null = null;

export function requestDraft(request: DraftRequest): void {
  pending = request;
}

// 取走给这个集合的草稿。等着的不是它的（页面正从别的集合转过来）就返回 null，什么都不动。
export function takeDraft(collection: string): DraftRequest | null {
  if (pending === null || pending.collection !== collection) return null;
  const found = pending;
  pending = null;
  return found;
}

// 有没有在等别的集合的草稿：页面还没换到那个集合，这时不能先开一篇。
export function waitingForAnother(collection: string): boolean {
  return pending !== null && pending.collection !== collection;
}
