import { describe, expect, it, vi } from 'vitest';
import { ApiError } from '../api/client';
import type { DocSummary, FieldValue } from '../api/types';
import { CardMover, type MoverState, type SendMove } from './mover';
import { otherKey } from './board';

function doc(id: string, rev = 'r1', state: string | null = 'todo'): DocSummary {
  return {
    id,
    number: id,
    canHaveChildren: true,
    childFolder: id,
    parentNumber: '',
    rev,
    collection: 'tasks',
    folder: '',
    path: 'tasks/' + id + '.md',
    type: 'task',
    title: id,
    tags: [],
    fields: state === null ? {} : { state },
  editability: 'editable',
    hasErrors: false,
    issues: [],
  };
}

function deferred<T>() {
  let resolve!: (value: T) => void;
  let reject!: (problem: unknown) => void;
  const promise = new Promise<T>((yes, no) => {
    resolve = yes;
    reject = no;
  });
  return { promise, resolve, reject };
}

function setup(send: (id: string, rev: string, fields: Record<string, FieldValue>) => Promise<DocSummary>) {
  const states: MoverState[] = [];
  const mover = new CardMover({ groupBy: () => 'state', send, onChange: (state) => states.push(state) });
  return { mover, states, last: () => states[states.length - 1] };
}

describe('moving a card', () => {
  it('places the card before the request resolves and keeps the saved rev', async () => {
    const pending = deferred<DocSummary>();
    const { mover, last } = setup(() => pending.promise);

    const moving = mover.move(doc('T-1'), 'todo', 'doing', 'doing');
    expect(last().busy.has('T-1')).toBe(true);
    expect(last().moved['T-1']).toMatchObject({ from: 'todo', to: 'doing' });

    pending.resolve({ ...doc('T-1', 'r2', 'doing'), fields: { state: 'doing' } });
    await moving;
    expect(last().busy.has('T-1')).toBe(false);
    expect(last().moved['T-1']).toMatchObject({ from: 'todo', to: 'doing', doc: { rev: 'r2' } });
  });

  it('sends the field value, or null for the unset column', async () => {
    const send = vi.fn<SendMove>(async (id, _rev, fields) => ({ ...doc(id, 'r2'), fields }));
    const { mover } = setup(send);

    await mover.move(doc('T-1'), 'todo', 'doing', 'doing');
    await mover.move(doc('T-1', 'r2', 'doing'), 'todo', otherKey, null);

    expect(send.mock.calls[0]).toEqual(['T-1', 'r1', { state: 'doing' }]);
    expect(send.mock.calls[1]).toEqual(['T-1', 'r2', { state: null }]);
  });

  it('ignores a second move while the first one is in flight', async () => {
    const pending = deferred<DocSummary>();
    const send = vi.fn<SendMove>(() => pending.promise);
    const { mover } = setup(send);

    const first = mover.move(doc('T-1'), 'todo', 'doing', 'doing');
    await mover.move(doc('T-1'), 'todo', otherKey, null);
    pending.resolve(doc('T-1', 'r2', 'doing'));
    await first;

    expect(send).toHaveBeenCalledTimes(1);
    expect(mover.state.moved['T-1'].to).toBe('doing');
  });

  it('reverts and records a conflict when the rev is stale', async () => {
    const { mover, last } = setup(async () => {
      throw new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' });
    });

    await mover.move(doc('T-1'), 'todo', 'doing', 'doing');

    expect(last().moved['T-1']).toBeUndefined();
    expect(last().conflicts).toEqual([
      { id: 'T-1', title: 'T-1', from: 'todo', target: 'doing', value: 'doing', rev: 'r9' },
    ]);
    expect(last().busy.has('T-1')).toBe(false);
  });

  it('reverts and reports other failures without a conflict', async () => {
    const { mover, last } = setup(async () => {
      throw new ApiError(400, 'BAD_REQUEST', 'nope');
    });

    await mover.move(doc('T-1'), 'todo', 'doing', 'doing');

    expect(last().moved['T-1']).toBeUndefined();
    expect(last().conflicts).toEqual([]);
    expect(last().error).toBeInstanceOf(ApiError);
  });

  it('restores the previous placement when a second move conflicts', async () => {
    let call = 0;
    const { mover } = setup(async (id, _rev, fields) => {
      call += 1;
      if (call === 2) throw new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' });
      return { ...doc(id, 'r2', 'doing'), fields };
    });

    await mover.move(doc('T-1'), 'todo', 'doing', 'doing');
    await mover.move(doc('T-1', 'r2', 'doing'), 'doing', otherKey, null);

    expect(mover.state.moved['T-1']).toMatchObject({ from: 'todo', to: 'doing', doc: { rev: 'r2' } });
    expect(mover.state.conflicts).toHaveLength(1);
    expect(mover.state.conflicts[0]).toMatchObject({ from: 'todo', target: otherKey, value: null });
  });
});

describe('conflicts', () => {
  it('retries with the revision the server reported', async () => {
    const send = vi
      .fn<SendMove>()
      .mockRejectedValueOnce(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' }))
      .mockImplementationOnce(async (id, _rev, fields) => ({ ...doc(id, 'r10', 'doing'), fields }));

    const { mover } = setup(send);
    await mover.move(doc('T-1'), 'todo', 'doing', 'doing');
    expect(mover.state.conflicts).toHaveLength(1);

    await mover.retry();
    expect(send.mock.calls[1]).toEqual(['T-1', 'r9', { state: 'doing' }]);
    expect(mover.state.conflicts).toEqual([]);
    expect(mover.state.moved['T-1']).toMatchObject({ to: 'doing', doc: { rev: 'r10' } });
  });

  it('keeps a conflict that conflicts again and updates its revision', async () => {
    const send = vi
      .fn<SendMove>()
      .mockRejectedValueOnce(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' }))
      .mockRejectedValueOnce(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r11' }));

    const { mover } = setup(send);
    await mover.move(doc('T-1'), 'todo', 'doing', 'doing');
    await mover.retry();

    expect(mover.state.conflicts).toEqual([
      { id: 'T-1', title: 'T-1', from: 'todo', target: 'doing', value: 'doing', rev: 'r11' },
    ]);
    expect(mover.state.moved['T-1']).toBeUndefined();
  });

  it('drops the list and the overlay on reset', async () => {
    const { mover } = setup(async () => {
      throw new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' });
    });

    await mover.move(doc('T-1'), 'todo', 'doing', 'doing');
    mover.reset();

    expect(mover.state).toMatchObject({ moved: {}, conflicts: [], error: null });
    expect(mover.state.busy.size).toBe(0);
  });
});
