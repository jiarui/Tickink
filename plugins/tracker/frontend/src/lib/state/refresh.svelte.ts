// 顶栏的“重新读取”：页面监听这个计数，带 refresh=1 再取一次。
let token = $state(0);

export const refresh = {
  get token(): number {
    return token;
  },
  bump(): void {
    token += 1;
  },
};
