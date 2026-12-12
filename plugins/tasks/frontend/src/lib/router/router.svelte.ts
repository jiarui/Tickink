import { parseRoute, type Route } from './route';

type Guard = () => Promise<boolean>;

let pathname = $state(typeof location === 'undefined' ? '/' : location.pathname);
let search = $state(typeof location === 'undefined' ? '' : location.search);
let guard: Guard | null = null;
let started = false;

// 文档页有未保存内容时注册一个守卫：解决冲突或保存成功之前不离开这一页。
export function setNavigationGuard(next: Guard | null): void {
  guard = next;
}

async function go(url: string, replace: boolean): Promise<boolean> {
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
      pathname = location.pathname;
      search = location.search;
    });
  },
};
