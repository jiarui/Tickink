// 顶栏的“重新读取”：App 里取库信息的那一次听到计数变化，带 refresh=1 重扫一遍；落定之后其余的取数
// 听到 settled 变了，不带 refresh=1 地跟上来，读刚扫出来的那份快照。
let token = $state(0);
// 锚点已经做完的那一轮。一轮只有锚点做完（成败都算）才算落定：带 refresh=1 的请求一次就够了。
let settled = $state(0);

export const refresh = {
  get token(): number {
    return token;
  },
  get settled(): number {
    return settled;
  },
  bump(): void {
    token += 1;
  },
  // 只有 App 里的锚点调它，而且只在它自己那一轮没被更新的顶掉时调：旧一轮的收尾不能替新一轮宣布落定。
  settle(): void {
    if (settled !== token) settled = token;
  },
};
