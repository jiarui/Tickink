import { beforeEach, describe, expect, it, vi } from 'vitest';
import { router, setNavigationGuard } from './router.svelte';

// node 测试环境没有 location 和 history，手工立起最小的一套：
// pushState / replaceState 真的去改地址，popstate 监听抓在手里手动触发。
// vitest 里 BASE_URL 是 /，路由地址不带 /tracker 前缀。
let fakeLocation = { pathname: '/', search: '' };
let pushState: ReturnType<typeof vi.fn>;
let popHandlers: (() => void)[] = [];
let onPop: (() => void) | undefined;

function at(pathname: string, search: string): void {
  fakeLocation.pathname = pathname;
  fakeLocation.search = search;
}

function pop(): void {
  if (onPop === undefined) throw new Error('popstate 监听没有注册上');
  onPop();
}

beforeEach(async () => {
  popHandlers = [];
  fakeLocation = { pathname: '/', search: '' };
  const move = (url: string): void => {
    const atSign = url.indexOf('?');
    fakeLocation.pathname = atSign < 0 ? url : url.slice(0, atSign);
    fakeLocation.search = atSign < 0 ? '' : url.slice(atSign);
  };
  pushState = vi.fn((_state: unknown, _title: unknown, url: string) => move(url));
  const replaceState = vi.fn((_state: unknown, _title: unknown, url: string) => move(url));
  vi.stubGlobal('location', fakeLocation);
  vi.stubGlobal('history', { pushState, replaceState });
  vi.stubGlobal('addEventListener', (type: string, handler: () => void) => {
    if (type === 'popstate') popHandlers.push(handler);
  });
  vi.stubGlobal('removeEventListener', vi.fn());
  router.start(); // 只有第一次真的注册；之后都是空操作
  onPop ??= popHandlers[0];
  setNavigationGuard(null);
  pop(); // 把模块里的 pathname / search 归位到入口，测试之间互不影响
  await Promise.resolve(); // 那一轮的收尾是个微任务：等它跑完，下一次 pop 才不会被“同一时刻只跑一轮”挡掉
});

describe('the popstate navigation guard', () => {
  it('switches the route when no guard is registered', () => {
    at('/d', '?id=a');
    pop();
    expect(router.pathname).toBe('/d');
    expect(router.search).toBe('?id=a');
    expect(router.route).toEqual({ kind: 'doc', id: 'a', anchor: '' });
  });

  it('stays on the page and pushes it back when the guard refuses', async () => {
    setNavigationGuard(async () => false);
    at('/home', '');
    pop();
    await vi.waitFor(() => expect(router.pathname).toBe('/'));
    expect(pushState).toHaveBeenCalledTimes(1);
    expect(pushState).toHaveBeenCalledWith(null, '', '/');
    expect(router.route).toEqual({ kind: 'entry' });
  });

  it('switches the route when the guard allows', async () => {
    setNavigationGuard(async () => true);
    at('/home', '');
    pop();
    await vi.waitFor(() => expect(router.pathname).toBe('/home'));
    expect(pushState).not.toHaveBeenCalled();
    expect(router.route).toEqual({ kind: 'home', search: '' });
  });

  it('treats a throwing guard as a refusal', async () => {
    setNavigationGuard(async () => {
      throw new Error('save failed');
    });
    at('/home', '');
    pop();
    await vi.waitFor(() => expect(router.pathname).toBe('/'));
    expect(pushState).toHaveBeenCalledWith(null, '', '/');
  });

  it('re-runs with the newer target when the location changes while the guard is pending', async () => {
    let calls = 0;
    let release: (allowed: boolean) => void = () => {};
    setNavigationGuard(
      () =>
        new Promise<boolean>((resolve) => {
          calls += 1;
          if (calls > 1) resolve(true);
          else release = resolve;
        }),
    );
    at('/c', '?col=tasks');
    pop();
    expect(calls).toBe(1); // 守卫在 await 里挂住
    at('/home', ''); // 等待期间用户又按了一次前进后退
    release(true);
    await vi.waitFor(() => expect(router.pathname).toBe('/home'));
    expect(calls).toBe(2); // 新目标重新过了一次守卫
    expect(pushState).not.toHaveBeenCalled();
    expect(router.route).toEqual({ kind: 'home', search: '' });
  });

  it('does not start a second round while one is still waiting for the guard', async () => {
    let calls = 0;
    let release: (allowed: boolean) => void = () => {};
    setNavigationGuard(
      () =>
        new Promise<boolean>((resolve) => {
          calls += 1;
          release = resolve;
        }),
    );
    at('/home', '');
    pop();
    at('/settings', '');
    pop(); // 守卫还没返回，用户又按了一次
    expect(calls).toBe(1);
    release(false);
    await vi.waitFor(() => expect(calls).toBe(2));
    release(true);
    await vi.waitFor(() => expect(router.pathname).toBe('/settings'));
    // 被拒绝的那一轮没有把当前页压回去：它的目标已经被后一次按键取代了。
    expect(pushState).not.toHaveBeenCalled();
  });
});

describe('go() keeps consulting the guard', () => {
  it('refuses and leaves the route untouched', async () => {
    setNavigationGuard(async () => false);
    const moved = await router.navigate('/home');
    expect(moved).toBe(false);
    expect(router.pathname).toBe('/');
    expect(pushState).not.toHaveBeenCalled();
  });

  it('navigates when the guard allows', async () => {
    setNavigationGuard(async () => true);
    const moved = await router.navigate('/home');
    expect(moved).toBe(true);
    expect(router.pathname).toBe('/home');
  });

  it('ignores a second navigate() while the first is still waiting for the guard', async () => {
    let calls = 0;
    let release: (allowed: boolean) => void = () => {};
    setNavigationGuard(
      () =>
        new Promise<boolean>((resolve) => {
          calls += 1;
          release = resolve;
        }),
    );
    const first = router.navigate('/home');
    const second = router.navigate('/settings'); // 守卫还没返回（比如在等保存落定）又点了一下
    await vi.waitFor(() => expect(calls).toBe(1));
    release(true);
    expect(await first).toBe(true);
    expect(await second).toBe(false); // 后到的这次不作数：不压第二条历史，也不把守卫再问一遍
    expect(router.pathname).toBe('/home');
    expect(pushState).toHaveBeenCalledTimes(1);
    setNavigationGuard(async () => true);
    expect(await router.navigate('/settings')).toBe(true); // 上一轮落定之后的导航照常
  });
});
