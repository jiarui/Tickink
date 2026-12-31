import { describe, expect, it, vi } from 'vitest';
import { ApiError } from '../api/client';
import type { SaveRequest, SaveResponse } from '../api/queries';
import { SaveController, type SaveStatus } from './controller';

interface Deferred {
  promise: Promise<SaveResponse>;
  resolve: (value: SaveResponse) => void;
  reject: (error: unknown) => void;
}

function deferred(): Deferred {
  let resolve!: (value: SaveResponse) => void;
  let reject!: (error: unknown) => void;
  const promise = new Promise<SaveResponse>((res, rej) => {
    resolve = res;
    reject = rej;
  });
  return { promise, resolve, reject };
}

function makeController(send: (request: SaveRequest) => Promise<SaveResponse>, debounceMs = 800) {
  const statuses: SaveStatus[] = [];
  const controller = new SaveController({
    rev: 'rev-1',
    send,
    debounceMs,
    onChange: (status) => statuses.push(status),
  });
  return { controller, statuses };
}

describe('the autosave controller', () => {
  it('debounces the body and sends it once', async () => {
    vi.useFakeTimers();
    const calls: SaveRequest[] = [];
    const { controller } = makeController(async (request) => {
      calls.push(request);
      return { rev: 'rev-2', fields: {} };
    });

    controller.bodyChanged('one');
    controller.bodyChanged('two');
    expect(calls).toHaveLength(0);
    await vi.advanceTimersByTimeAsync(799);
    expect(calls).toHaveLength(0);
    await vi.advanceTimersByTimeAsync(1);
    expect(calls).toEqual([{ rev: 'rev-1', body: 'two' }]);
    vi.useRealTimers();
  });

  it('saves a field change immediately', async () => {
    const calls: SaveRequest[] = [];
    const { controller } = makeController(async (request) => {
      calls.push(request);
      return { rev: 'rev-2', fields: { state: 'done' } };
    });
    controller.fieldsChanged({ state: 'done' });
    await controller.flush();
    expect(calls).toEqual([{ rev: 'rev-1', fields: { state: 'done' } }]);
  });

  it('debounces typed field changes like the body and keeps the last value', async () => {
    vi.useFakeTimers();
    const calls: SaveRequest[] = [];
    const { controller } = makeController(async (request) => {
      calls.push(request);
      return { rev: 'rev-2', fields: {} };
    });

    controller.fieldsChanged({ title: 'm' }, { debounce: true });
    controller.fieldsChanged({ title: 'ma' }, { debounce: true });
    expect(calls).toHaveLength(0);
    await vi.advanceTimersByTimeAsync(799);
    expect(calls).toHaveLength(0);
    await vi.advanceTimersByTimeAsync(1);
    expect(calls).toEqual([{ rev: 'rev-1', fields: { title: 'ma' } }]);
    vi.useRealTimers();
  });

  it('shares one timer between the body and typed fields', async () => {
    vi.useFakeTimers();
    const calls: SaveRequest[] = [];
    const { controller } = makeController(async (request) => {
      calls.push(request);
      return { rev: 'rev-2', fields: {} };
    });

    controller.bodyChanged('body');
    await vi.advanceTimersByTimeAsync(400);
    controller.fieldsChanged({ title: 'typed' }, { debounce: true });
    await vi.advanceTimersByTimeAsync(799);
    expect(calls).toHaveLength(0); // 后一次输入重新计时
    await vi.advanceTimersByTimeAsync(1);
    expect(calls).toEqual([{ rev: 'rev-1', body: 'body', fields: { title: 'typed' } }]);
    vi.useRealTimers();
  });

  it('saves at once when a picked field changes while a typed one is still waiting', async () => {
    vi.useFakeTimers();
    const calls: SaveRequest[] = [];
    const { controller } = makeController(async (request) => {
      calls.push(request);
      return { rev: 'rev-2', fields: {} };
    });

    controller.fieldsChanged({ title: 'typed' }, { debounce: true });
    controller.fieldsChanged({ state: 'done' });
    await controller.flush();
    expect(calls).toEqual([{ rev: 'rev-1', fields: { title: 'typed', state: 'done' } }]);
    // 等着的那个计时器已经取消，不会再发第二次。
    await vi.advanceTimersByTimeAsync(2000);
    expect(calls).toHaveLength(1);
    vi.useRealTimers();
  });

  it('keeps one request in flight and merges what arrives meanwhile', async () => {
    const first = deferred();
    const second = deferred();
    const calls: SaveRequest[] = [];
    let index = 0;
    const { controller } = makeController(() => {
      const call = calls.length;
      calls.push({ rev: 'rev-' + call });
      return index++ === 0 ? first.promise : second.promise;
    });

    controller.bodyChanged('a');
    const flushing = controller.flush();
    expect(calls).toHaveLength(1);

    controller.bodyChanged('b');
    expect(calls).toHaveLength(1);  // 在途时不再发第二个

    first.resolve({ rev: 'rev-2', fields: {} });
    await vi.waitFor(() => expect(calls).toHaveLength(2));

    second.resolve({ rev: 'rev-3', fields: {} });
    await flushing;
    expect(controller.currentRev).toBe('rev-3');
    expect(controller.hasPending).toBe(false);
  });

  it('stops autosaving after a conflict and overwrites with the server rev', async () => {
    const calls: SaveRequest[] = [];
    let fail = true;
    const { controller } = makeController(async (request) => {
      calls.push(request);
      if (fail) throw new ApiError(409, 'REV_CONFLICT', 'changed', { rev: 'server-rev' });
      return { rev: 'rev-9', fields: {} };
    });

    controller.bodyChanged('mine');
    await controller.flush();
    expect(controller.state).toBe('conflict');

    // 冲突之后再改也不写盘。
    controller.bodyChanged('mine again');
    await controller.flush();
    expect(calls).toHaveLength(1);
    expect(calls[0]).toEqual({ rev: 'rev-1', body: 'mine' });

    fail = false;
    await controller.overwrite();
    expect(calls[1]).toEqual({ rev: 'server-rev', body: 'mine again' });
    expect(controller.currentRev).toBe('rev-9');
    expect(controller.state).toBe('saved');
  });

  it('keeps the local content after a validation error and retries on the next change', async () => {
    const calls: SaveRequest[] = [];
    let fail = true;
    const { controller } = makeController(async (request) => {
      calls.push(request);
      if (fail) throw new ApiError(422, 'DOC_INVALID', 'invalid', {}, []);
      return { rev: 'rev-2', fields: {} };
    });

    controller.bodyChanged('bad');
    await controller.flush();
    expect(controller.state).toBe('error');
    expect(controller.hasPending).toBe(true);

    fail = false;
    controller.bodyChanged('good');
    await controller.flush();
    expect(calls[1]).toMatchObject({ rev: 'rev-1', body: 'good' });
    expect(controller.state).toBe('saved');
  });

  it('discards local changes when the user reloads', async () => {
    const calls: SaveRequest[] = [];
    let fail = true;
    const { controller } = makeController(async (request) => {
      calls.push(request);
      if (fail) throw new ApiError(409, 'REV_CONFLICT', 'changed', { rev: 'server-rev' });
      return { rev: 'rev-2', fields: {} };
    });

    controller.bodyChanged('mine');
    await controller.flush();
    controller.discard();
    expect(controller.state).toBe('idle');
    expect(controller.hasPending).toBe(false);

    fail = false;
    await controller.flush();
    expect(calls).toHaveLength(1);
  });

  it('skips the keepalive save when the payload is too large', () => {
    const sent: SaveRequest[] = [];
    const { controller } = makeController(async (request) => {
      sent.push(request);
      return { rev: 'rev-2', fields: {} };
    });

    controller.bodyChanged('x'.repeat(61 * 1024));
    controller.flushKeepalive();
    expect(sent).toHaveLength(0);

    controller.bodyChanged('small');
    controller.flushKeepalive();
    expect(sent).toHaveLength(1);
  });

  it('skips the keepalive save while another save is in flight', async () => {
    const pending = deferred();
    const sent: SaveRequest[] = [];
    const { controller } = makeController(async (request) => {
      sent.push(request);
      return sent.length === 1 ? pending.promise : { rev: 'rev-2', fields: {} };
    });

    controller.bodyChanged('first');
    void controller.flush();
    expect(sent).toHaveLength(1);

    controller.bodyChanged('second');
    controller.flushKeepalive();
    expect(sent).toHaveLength(1); // 在途时不发第二个 PATCH，带着同一个 rev 只会换来 409

    pending.resolve({ rev: 'rev-2', fields: {} });
    await vi.waitFor(() => expect(sent).toHaveLength(2));
    expect(sent[1]).toEqual({ rev: 'rev-2', body: 'second' }); // 最后的改动改走正常的排队保存
    controller.dispose();
  });

  it('disarms the pending debounce timer once a keepalive save went out', async () => {
    vi.useFakeTimers();
    const sent: SaveRequest[] = [];
    const send = async (request: SaveRequest): Promise<SaveResponse> => {
      sent.push(request);
      return { rev: 'rev-2', fields: {} };
    };
    const { controller } = makeController(send);

    // 停输之后、定时器到点之前离开了页面：keepalive 发出去了，等着的定时器不能再发一次。
    // 页面从往返缓存里原样回来时它会带着旧 rev 再发，换来一个假的冲突。
    controller.bodyChanged('typed');
    controller.flushKeepalive();
    expect(sent).toHaveLength(1);
    expect(controller.sentKeepalive).toBe(true);
    await vi.advanceTimersByTimeAsync(1000);
    expect(sent).toHaveLength(1);

    // 太大没发出去的：定时器照常，改动还是由自动保存发出。
    const other = makeController(send);
    other.controller.bodyChanged('x'.repeat(61 * 1024));
    other.controller.flushKeepalive();
    expect(other.controller.sentKeepalive).toBe(false);
    await vi.advanceTimersByTimeAsync(801);
    expect(sent).toHaveLength(2);
    controller.dispose();
    other.controller.dispose();
    vi.useRealTimers();
  });

  it('does not call back after being disposed', async () => {
    const pending = deferred();
    const statuses: SaveStatus[] = [];
    const controller = new SaveController({
      rev: 'rev-1',
      send: () => pending.promise,
      onChange: (status) => statuses.push(status),
    });

    controller.bodyChanged('x');
    void controller.flush();
    const before = statuses.length;
    controller.dispose();
    pending.resolve({ rev: 'rev-2', fields: {} });
    await Promise.resolve();
    await Promise.resolve();
    expect(statuses.length).toBe(before);
  });
});
