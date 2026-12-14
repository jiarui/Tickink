// 文档弹窗关掉后要把焦点还给打开它的那张卡片或那一行。
// 改过东西时各列要重新取数，卡片是异步重建的，这一刻聚焦不到，所以先记下想聚焦哪一篇，
// 看板或表格取完数、卡片出现之后再来领（见 BoardView、TableView）。
let wanted = $state<string | null>(null);

export const cardFocus = {
  get wanted(): string | null {
    return wanted;
  },
  request(id: string): void {
    wanted = id;
  },
  clear(): void {
    wanted = null;
  },
};
