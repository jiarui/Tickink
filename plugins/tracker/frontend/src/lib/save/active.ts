// 当前正在编辑的文档注册一个 flush，切换语言这类不经过路由的变化先把它落盘。
// 返回 false 表示保存失败或冲突：调用方不该在这时刷新页面或切换语言，
// 否则重新取到的文档会盖掉还没保存的内容。
let active: (() => Promise<boolean>) | null = null;

export function setActiveFlush(flush: (() => Promise<boolean>) | null): void {
  active = flush;
}

export async function flushActive(): Promise<boolean> {
  return active === null ? true : active();
}
