export type Route =
  | { kind: 'entry' }
  | { kind: 'home' }
  | { kind: 'settings' }
  | { kind: 'collection'; collection: string; search: string }
  | { kind: 'doc'; id: string; anchor: string }
  | { kind: 'notFound'; path: string };

// 前缀来自构建时的 base（/tasks/）。宿主把整个 web/ 挂在它下面，路由都在前缀之内。
export function basePath(): string {
  const base = import.meta.env.BASE_URL;
  return base.endsWith('/') ? base.slice(0, -1) : base;
}

export function parseRoute(pathname: string, search: string, base = basePath()): Route {
  let path = pathname;
  if (base !== '' && path.startsWith(base)) path = path.slice(base.length);
  if (path === '' || path === '/') return { kind: 'entry' };
  if (path === '/home') return { kind: 'home' };
  if (path === '/settings') return { kind: 'settings' };
  if (path === '/c') {
    const collection = new URLSearchParams(search).get('col');
    if (!collection) return { kind: 'notFound', path: pathname + search };
    return { kind: 'collection', collection, search };
  }
  if (path === '/d') {
    const params = new URLSearchParams(search);
    const id = params.get('id');
    if (!id) return { kind: 'notFound', path: pathname + search };
    return { kind: 'doc', id, anchor: params.get('anchor') ?? '' };
  }
  return { kind: 'notFound', path: pathname + search };
}

// base 只在测试里显式传：运行时用构建时的前缀。
export function homeHref(base = basePath()): string {
  return base + '/home';
}

export function settingsHref(base = basePath()): string {
  return base + '/settings';
}

// search 形如 "?col=…"，原样拼在前缀后面。
export function collectionHref(search: string, base = basePath()): string {
  return base + '/c' + search;
}

export function docHref(id: string, anchor = '', base = basePath()): string {
  const params = new URLSearchParams({ id });
  if (anchor !== '') params.set('anchor', anchor);
  return base + '/d?' + params.toString();
}
