import type { Issue } from './types';

export type QueryValue = string | number | boolean | null | undefined;

export class ApiError extends Error {
  constructor(
    readonly status: number,
    readonly code: string,
    message: string,
    readonly params: Record<string, string> = {},
    readonly details: Issue[] = [],
  ) {
    super(message);
    this.name = 'ApiError';
  }
}

export function isAbort(error: unknown): boolean {
  return error instanceof DOMException && error.name === 'AbortError';
}

export function buildQuery(params: Record<string, QueryValue | QueryValue[]>): string {
  const search = new URLSearchParams();
  for (const [key, value] of Object.entries(params)) {
    const items = Array.isArray(value) ? value : [value];
    for (const item of items) {
      if (item === null || item === undefined) continue;
      const text = String(item);
      if (text === '') continue;
      search.append(key, text);
    }
  }
  const out = search.toString();
  return out === '' ? '' : '?' + out;
}

interface RequestOptions {
  signal?: AbortSignal;
  keepalive?: boolean;
}

async function decode<T>(response: Response): Promise<T> {
  if (response.status === 204) return undefined as T;
  const text = await response.text();
  let body: unknown = null;
  if (text !== '') {
    try {
      body = JSON.parse(text);
    } catch {
      body = null;
    }
  }
  if (!response.ok) {
    const problem = body as { code?: unknown; message?: unknown; params?: unknown; details?: unknown } | null;
    throw new ApiError(
      response.status,
      typeof problem?.code === 'string' ? problem.code : 'INTERNAL',
      typeof problem?.message === 'string' ? problem.message : response.statusText,
      (problem?.params ?? {}) as Record<string, string>,
      (problem?.details ?? []) as Issue[],
    );
  }
  return body as T;
}

async function send(method: string, path: string, body: BodyInit | undefined, options: RequestOptions): Promise<Response> {
  try {
    return await fetch(path, {
      method,
      body,
      signal: options.signal,
      keepalive: options.keepalive,
      headers: body !== undefined ? { 'Content-Type': 'application/json' } : undefined,
    });
  } catch (error) {
    if (isAbort(error)) throw error;
    throw new ApiError(0, 'NETWORK', error instanceof Error ? error.message : 'network error');
  }
}

export async function getJson<T>(path: string, options: RequestOptions = {}): Promise<T> {
  return decode<T>(await send('GET', path, undefined, options));
}

export async function postJson<T>(path: string, body: unknown, options: RequestOptions = {}): Promise<T> {
  return decode<T>(await send('POST', path, JSON.stringify(body), options));
}

export async function patchJson<T>(path: string, body: unknown, options: RequestOptions = {}): Promise<T> {
  return decode<T>(await send('PATCH', path, JSON.stringify(body), options));
}

export async function deleteJson(path: string, options: RequestOptions = {}): Promise<void> {
  await decode<void>(await send('DELETE', path, undefined, options));
}

export async function postBinary<T>(path: string, body: Blob, options: RequestOptions = {}): Promise<T> {
  try {
    const response = await fetch(path, {
      method: 'POST',
      body,
      signal: options.signal,
      headers: { 'Content-Type': 'application/octet-stream' },
    });
    return await decode<T>(response);
  } catch (error) {
    if (isAbort(error)) throw error;
    if (error instanceof ApiError) throw error;
    throw new ApiError(0, 'NETWORK', error instanceof Error ? error.message : 'network error');
  }
}
