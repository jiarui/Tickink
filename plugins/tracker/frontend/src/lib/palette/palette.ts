// 命令面板的条目和匹配：纯逻辑，不认识 Svelte、DOM 和接口。
// 面板只列文档，这里管怎么从候选里挑出命中的、按什么顺序。

export interface PaletteItem {
  // 稳定的键：列表用它做 each 的键，也用来分辨条目是哪一类（前缀就是类名）。
  key: string;
  // 主文字和右侧的小字。
  label: string;
  detail?: string;
  // 额外参与匹配的文字：文档的编号不在标题里，靠它才搜得到。
  alias?: string;
  // 执行这一项。跳转的走导航，动作的自己收尾。
  run: () => void | Promise<void>;
}

// 匹配按整词包含：全小写比。排序把“打头就命中”的排前面，其余保持登记的顺序。
// 空查询不筛，只截前 limit 个；面板只把打了字之后的文档候选交给它。
export function matchItems(items: readonly PaletteItem[], query: string, limit = 12): PaletteItem[] {
  const text = query.trim().toLowerCase();
  if (text === '') return items.slice(0, limit);
  const scored: { item: PaletteItem; at: number }[] = [];
  for (const item of items) {
    const inLabel = item.label.toLowerCase().indexOf(text);
    const inAlias = item.alias === undefined ? -1 : item.alias.toLowerCase().indexOf(text);
    const at = inLabel >= 0 ? inLabel : inAlias;
    if (at < 0) continue;
    scored.push({ item, at });
  }
  scored.sort((a, b) => a.at - b.at);
  return scored.slice(0, limit).map((entry) => entry.item);
}

// Ctrl/⌘+K 打开面板。Shift 和 Alt 的组合是别的用途的，不抢。
export function isPaletteKey(event: {
  key: string;
  ctrlKey: boolean;
  metaKey: boolean;
  altKey: boolean;
  shiftKey: boolean;
}): boolean {
  return (event.ctrlKey || event.metaKey) && !event.altKey && !event.shiftKey && event.key.toLowerCase() === 'k';
}
