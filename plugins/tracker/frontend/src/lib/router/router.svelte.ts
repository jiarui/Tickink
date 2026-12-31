import { parseRoute, type Route } from './route';

type Guard = () => Promise<boolean>;

let pathname = $state(typeof location === 'undefined' ? '/' : location.pathname);
let search = $state(typeof location === 'undefined' ? '' : location.search);
let guard: Guard | null = null;
let started = false;
let settling = false;  // 有一轮 popstate 还在等守卫
let going = false;  // 有一次 navigate() 还在等守卫

// 文档页有未保存内容时注册一个守卫：解决冲突或保存成功之前不离开这一页。
export function setNavigationGuard(next: Guard | null): void {
  guard = next;
}

async function go(url: string, replace: boolean): Promise<boolean> {
  // 已经有一次导航在等守卫时不再起一次：守卫可能要等保存落定，这期间连点两下，两次都会过守卫、各压一条历史，
  // 守卫要是弹确认框，还会开两个。和 popstate 那边的 settling 同一个规矩，后到的这次不作数。
  if (going) return false;
  going = true;
  try {
    if (guard) {
      let allowed = false;
      try {
        allowed = await guard();
      } catch {
        allowed = false;
      }
      if (!allowed) return false;
    }
    if (replace) history.replaceState(null, '', url);
    else history.pushState(null, '', url);
    pathname = location.pathname;
    search = location.search;
    return true;
  } finally {
    going = false;
  }
}

// 前进后退和 go() 一样要过守卫：被拒绝就把当前页重新压回历史，地址栏停在原地。
// 等守卫的空当用户又按了一次的话，location 已不是刚捕获的目标，用新的目标重来一遍。
async function settlePop(): Promise<void> {
  for (;;) {
    const targetPath = location.pathname;
    const targetSearch = location.search;
    if (guard !== null) {
      let allowed = false;
      try {
        allowed = await guard();
      } catch {
        allowed = false;
      }
      if (location.pathname !== targetPath || location.search !== targetSearch) continue;
      if (!allowed) {
        history.pushState(null, '', pathname + search);
        return;
      }
    }
    pathname = targetPath;
    search = targetSearch;
    return;
  }
}

export const router = {
  get pathname(): string {
    return pathname;
  },
  get search(): string {
    return search;
  },
  get route(): Route {
    return parseRoute(pathname, search);
  },
  async navigate(url: string, options: { replace?: boolean } = {}): Promise<boolean> {
    return go(url, options.replace ?? false);
  },
  start(): void {
    if (started) return;
    started = true;
    addEventListener('popstate', () => {
      // 已经有一轮在等守卫时不再起一轮：它返回之后会按最新的地址重新判断，两轮同时跑只会把当前页压回去两次。
      if (settling) return;
      settling = true;
      void settlePop().finally(() => {
        settling = false;
      });
    });
  },
};
