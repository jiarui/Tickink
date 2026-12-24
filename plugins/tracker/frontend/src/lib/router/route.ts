export type Route =
  | { kind: 'entry' }
  | { kind: 'home' }
  | { kind: 'settings' }
  | { kind: 'collection'; collection: string; search: string }
  | { kind: 'doc'; id: string; anchor: string }
  | { kind: 'notFound'; path: string };

// 前缀来自构建时的 base（/tracker/）。宿主把整个 web/ 挂在它下面，路由都在前缀之内。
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

// 文档弹窗开在集合页上。doc 和 anchor 是路由层的参数：不进列表状态，也不进接口查询。
export interface OpenDoc {
  id: string;
  anchor: string;
}

// 草稿是界面状态，不是文档句柄：地址上用独立的 draft=1 参数，不占用 id 文法（lib/state/draft.ts）。
export function draftOpen(search: string): boolean {
  return new URLSearchParams(search).get('draft') === '1';
}

export function docOf(search: string): OpenDoc | null {
  const params = new URLSearchParams(search);
  const id = params.get('doc');
  if (id === null || id === '') return null;
  return { id, anchor: params.get('anchor') ?? '' };
}

// 把集合页地址里的文档换成一篇，传 null 就是不开文档。其余参数原样留着；开文档时去掉草稿标记。
export function withDoc(search: string, doc: OpenDoc | null): string {
  const params = new URLSearchParams(search);
  if (doc === null) {
    params.delete('doc');
    params.delete('anchor');
  } else {
    params.set('doc', doc.id);
    params.delete('draft');
    if (doc.anchor !== '') params.set('anchor', doc.anchor);
    else params.delete('anchor');
  }
  const text = params.toString();
  return text === '' ? '' : '?' + text;
}

// 开关草稿：开草稿时去掉 doc 和 anchor，关掉只去掉 draft。其余参数原样留着。
export function withDraft(search: string, open: boolean): string {
  const params = new URLSearchParams(search);
  if (open) {
    params.delete('doc');
    params.delete('anchor');
    params.set('draft', '1');
  } else {
    params.delete('draft');
  }
  const text = params.toString();
  return text === '' ? '' : '?' + text;
}
