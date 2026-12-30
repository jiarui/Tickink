import { describe, expect, it, vi } from 'vitest';
import { ApiError } from '../api/client';
import type { DocSummary } from '../api/types';
import { TreeMover, canMoveTo, targetFolderOf, type SendTreeMove, type TreeMoverState } from './mover';

// 一篇在 T-0001 文件夹里的文档，自己的子项文件夹是 T-0001/T-0002。
function doc(id: string, folder: string, rev = 'r1'): DocSummary {
  const number = id;
  return {
    id,
    number,
    canHaveChildren: true,
    childFolder: folder === '' ? number : folder + '/' + number,
    parentNumber: '',
    rev,
    collection: 'tasks',
    folder,
    path: 'tasks/' + (folder === '' ? '' : folder + '/') + id + '.md',
    type: 'task',
    title: id,
    tags: [],
    fields: {},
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

function setup(send: SendTreeMove) {
  const states: TreeMoverState[] = [];
  const mover = new TreeMover({ send, onChange: (state) => states.push(state) });
  return { mover, states, last: () => states[states.length - 1] };
}

describe('where a row can receive a document', () => {
  it('is the same-named folder of a document row, the folder of a folder row, nothing for the rest', () => {
    expect(targetFolderOf({ kind: 'doc', doc: doc('T-0002', 'T-0001') })).toBe('T-0001/T-0002');
    expect(targetFolderOf({ kind: 'doc', doc: { ...doc('T-0003', ''), canHaveChildren: false } })).toBeUndefined();
    expect(targetFolderOf({ kind: 'doc', doc: undefined })).toBeUndefined();
    expect(targetFolderOf({ kind: 'folder', folder: '归档' })).toBe('归档');
    expect(targetFolderOf({ kind: 'more', folder: '归档' })).toBeUndefined();
  });

  it('refuses the current folder, the own sub-folder and anything inside it', () => {
    const moving = doc('T-0002', 'T-0001');
    expect(canMoveTo(moving, 'T-0001')).toBe(false);
    expect(canMoveTo(moving, 'T-0001/T-0002')).toBe(false);
    expect(canMoveTo(moving, 'T-0001/T-0002/T-0003')).toBe(false);
    expect(canMoveTo(moving, 'T-0001/T-0002-001')).toBe(true);
    expect(canMoveTo(moving, 'T-0001/T-0009')).toBe(true);
    expect(canMoveTo(moving, '')).toBe(true);

    // 没有可用编号的文档没有子项文件夹，只有“已经在那里”一条。
    const numbered = { ...doc('T-0003', ''), canHaveChildren: false, childFolder: '' };
    expect(canMoveTo(numbered, '')).toBe(false);
    expect(canMoveTo(numbered, 'T-0003')).toBe(true);
  });
});

describe('moving a document in the tree', () => {
  it('marks the row busy, sends the target folder and reports success', async () => {
    const pending = deferred<DocSummary>();
    const send = vi.fn<SendTreeMove>(() => pending.promise);
    const { mover, last } = setup(send);

    const moving = mover.move(doc('T-0005', ''), 'T-0006');
    expect(last().busy.has('T-0005')).toBe(true);
    expect(last().conflicts).toEqual([]);

    pending.resolve(doc('T-0005', 'T-0006', 'r1'));
    expect(await moving).toBe(true);
    expect(send.mock.calls[0]).toEqual(['T-0005', 'r1', 'T-0006']);
    expect(last().busy.has('T-0005')).toBe(false);
  });

  it('does nothing for the current folder, for the own sub-folder, or while one move is in flight', async () => {
    const pending = deferred<DocSummary>();
    const send = vi.fn<SendTreeMove>(() => pending.promise);
    const { mover } = setup(send);

    expect(await mover.move(doc('T-0002', 'T-0001'), 'T-0001')).toBe(false);
    expect(await mover.move(doc('T-0002', 'T-0001'), 'T-0001/T-0002')).toBe(false);
    expect(send).not.toHaveBeenCalled();

    const first = mover.move(doc('T-0002', 'T-0001'), 'T-0007');
    expect(await mover.move(doc('T-0002', 'T-0001'), '')).toBe(false);
    pending.resolve(doc('T-0002', 'T-0007'));
    expect(await first).toBe(true);
    expect(send).toHaveBeenCalledTimes(1);
  });

  it('records a conflict with the revision the server reported', async () => {
    const { mover, last } = setup(async () => {
      throw new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' });
    });

    expect(await mover.move(doc('T-0005', ''), 'T-0006')).toBe(false);
    expect(last().conflicts).toEqual([{ id: 'T-0005', title: 'T-0005', target: 'T-0006', rev: 'r9' }]);
    expect(last().error).toBeNull();
    expect(last().busy.has('T-0005')).toBe(false);
  });

  it('reports other failures without a conflict', async () => {
    const { mover, last } = setup(async () => {
      throw new ApiError(400, 'PATH_INVALID', 'nope');
    });

    expect(await mover.move(doc('T-0005', ''), 'T-0006')).toBe(false);
    expect(last().conflicts).toEqual([]);
    expect(last().error).toBeInstanceOf(ApiError);
  });

  it('still counts as moved when the data was refetched while the request was in flight', async () => {
    const pending = deferred<DocSummary>();
    const { mover } = setup(() => pending.promise);

    const moving = mover.move(doc('T-0005', ''), 'T-0006');
    mover.reset();
    pending.resolve(doc('T-0005', 'T-0006'));
    expect(await moving).toBe(true);
  });
});

describe('conflicts', () => {
  it('retries with the revision the server reported and reports the move', async () => {
    const send = vi
      .fn<SendTreeMove>()
      .mockRejectedValueOnce(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' }))
      .mockImplementationOnce(async (id, _rev, folder) => doc(id, folder, 'r10'));

    const { mover } = setup(send);
    await mover.move(doc('T-0005', ''), 'T-0006');
    expect(mover.state.conflicts).toHaveLength(1);

    expect(await mover.retry()).toBe(true);
    expect(send.mock.calls[1]).toEqual(['T-0005', 'r9', 'T-0006']);
    expect(mover.state.conflicts).toEqual([]);
  });

  it('keeps a conflict that conflicts again and updates its revision', async () => {
    const send = vi
      .fn<SendTreeMove>()
      .mockRejectedValueOnce(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' }))
      .mockRejectedValueOnce(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r11' }));

    const { mover } = setup(send);
    await mover.move(doc('T-0005', ''), 'T-0006');
    expect(await mover.retry()).toBe(false);
    expect(mover.state.conflicts).toEqual([{ id: 'T-0005', title: 'T-0005', target: 'T-0006', rev: 'r11' }]);
  });

  it('reports a failing retry as an error and keeps the conflict for another try', async () => {
    const send = vi
      .fn<SendTreeMove>()
      .mockRejectedValueOnce(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' }))
      .mockRejectedValueOnce(new ApiError(500, 'WRITE_FAILED', 'locked'));

    const { mover } = setup(send);
    await mover.move(doc('T-0005', ''), 'T-0006');
    expect(await mover.retry()).toBe(false);
    // 服务端给的 rev 还是当前的那一个，修好盘上的问题之后还能再试一次。
    expect(mover.state.conflicts).toEqual([{ id: 'T-0005', title: 'T-0005', target: 'T-0006', rev: 'r9' }]);
    expect(mover.state.error).toBeInstanceOf(ApiError);
    mover.clearError();
    expect(mover.state.error).toBeNull();
    mover.dismiss();
    expect(mover.state.conflicts).toEqual([]);
  });

  it('drops the list and the busy rows on reset, and ignores a late answer', async () => {
    const pending = deferred<DocSummary>();
    const { mover, last } = setup(() => pending.promise);

    const moving = mover.move(doc('T-0005', ''), 'T-0006');
    mover.reset();
    expect(last()).toMatchObject({ conflicts: [], error: null });
    expect(last().busy.size).toBe(0);

    pending.reject(new ApiError(409, 'REV_CONFLICT', 'conflict', { rev: 'r9' }));
    expect(await moving).toBe(false);
    expect(mover.state.conflicts).toEqual([]);
    expect(mover.state.busy.size).toBe(0);
  });

  it('stops reporting once disposed', async () => {
    const send = vi.fn<SendTreeMove>(async (id, folder) => doc(id, folder));
    const { mover, states } = setup(send);
    await mover.move(doc('T-0005', ''), 'T-0006');
    const before = states.length;
    mover.dispose();
    expect(await mover.move(doc('T-0005', 'T-0006'), '')).toBe(false);
    mover.reset();
    expect(states.length).toBe(before);
    expect(send).toHaveBeenCalledTimes(1);
  });
});
