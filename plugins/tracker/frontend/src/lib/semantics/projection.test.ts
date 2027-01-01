import { describe, expect, it } from 'vitest';
import { applyDelta, type Projection, type ProjectionDoc } from './projection';

function doc(id: string, state: string | null): ProjectionDoc {
  return { id, path: `tasks/${id}.md`, number: id, type: 'task', collection: 'tasks', fields: { state }, fieldLines: { state: 3 } };
}

const whole: Projection = {
  docs: [doc('T-1', 'todo'), doc('T-2', 'todo'), doc('T-3', 'todo'), doc('T-4', 'done')],
  relations: [
    { relation: 'task.depends', edges: [['T-1', 'T-2'], ['T-3', 'T-2'], ['T-4', 'T-1']] },
    { relation: 'task.blocks', edges: [['T-2', 'T-4']] },
  ],
  version: 'epoch:3',
};

describe('applyDelta', () => {
  it('replaces the changed documents where they were and keeps every other one as the same object', () => {
    const delta: Projection = { docs: [doc('T-3', 'done')], relations: [{ relation: 'task.depends', edges: [] }, { relation: 'task.blocks', edges: [] }], version: 'epoch:4', delta: true };
    const merged = applyDelta(whole, delta);
    expect(merged).not.toBeNull();
    const { projection } = merged!;
    expect(projection.docs.map((item) => item.id)).toEqual(['T-1', 'T-2', 'T-3', 'T-4']);
    expect(projection.docs[2].fields.state).toBe('done');
    expect(projection.docs[0]).toBe(whole.docs[0]);
    expect(projection.docs[3]).toBe(whole.docs[3]);
    expect(projection.version).toBe('epoch:4');
    expect(projection.delta).toBeUndefined();
    expect(merged!.changed).toBe(true);
  });

  it('drops the old edges of changed holders and puts the new ones back in the whole projection order', () => {
    // T-3 和 T-1 都改了：T-1 不再依赖 T-2、改成依赖 T-4；T-3 改成依赖 T-1。新边按持有方的位置落回去，
    // 中间夹着的 T-2 → T-4 留在原处。
    const delta: Projection = {
      docs: [doc('T-1', 'todo'), doc('T-3', 'done')],
      relations: [
        { relation: 'task.depends', edges: [['T-1', 'T-4'], ['T-3', 'T-1']] },
        { relation: 'task.blocks', edges: [['T-1', 'T-3']] },
      ],
      version: 'epoch:4',
      delta: true,
    };
    const merged = applyDelta(whole, delta)!;
    expect(merged.projection.relations[0].edges).toEqual([['T-1', 'T-4'], ['T-3', 'T-1'], ['T-4', 'T-1']]);
    expect(merged.projection.relations[1].edges).toEqual([['T-1', 'T-3'], ['T-2', 'T-4']]);
    expect(merged.changed).toBe(true);
    // 手里那份不动。
    expect(whole.relations[0].edges).toEqual([['T-1', 'T-2'], ['T-3', 'T-2'], ['T-4', 'T-1']]);
  });

  it('an empty delta, or one whose content is what is held already, changes nothing', () => {
    const empty: Projection = { docs: [], relations: [{ relation: 'task.depends', edges: [] }, { relation: 'task.blocks', edges: [] }], version: 'epoch:4', delta: true };
    expect(applyDelta(whole, empty)).toEqual({ projection: { ...whole, version: 'epoch:4' }, changed: false });
    // 只改了正文：文档内容一样，边也一样。
    const same: Projection = {
      docs: [doc('T-3', 'todo')],
      relations: [{ relation: 'task.depends', edges: [['T-3', 'T-2']] }, { relation: 'task.blocks', edges: [] }],
      version: 'epoch:5',
      delta: true,
    };
    expect(applyDelta(whole, same)!.changed).toBe(false);
  });

  it('the same two ends written in the other order counts as a change, and the merged edges keep the order the delta gave', () => {
    const twoWays: Projection = {
      docs: whole.docs,
      relations: [
        { relation: 'task.depends', edges: [['T-1', 'T-2'], ['T-1', 'T-4'], ['T-3', 'T-2'], ['T-4', 'T-1']] },
        { relation: 'task.blocks', edges: [['T-2', 'T-4']] },
      ],
      version: 'epoch:3',
    };
    const flipped: Projection = {
      docs: [doc('T-1', 'todo')],
      relations: [
        { relation: 'task.depends', edges: [['T-1', 'T-4'], ['T-1', 'T-2']] },
        { relation: 'task.blocks', edges: [] },
      ],
      version: 'epoch:4',
      delta: true,
    };
    const merged = applyDelta(twoWays, flipped)!;
    expect(merged.changed).toBe(true);
    expect(merged.projection.relations[0].edges).toEqual([['T-1', 'T-4'], ['T-1', 'T-2'], ['T-3', 'T-2'], ['T-4', 'T-1']]);
  });

  it('refuses a delta that does not fit: an unknown document, a missing or extra relation', () => {
    const unknownDoc: Projection = { docs: [doc('T-9', 'todo')], relations: [{ relation: 'task.depends', edges: [] }, { relation: 'task.blocks', edges: [] }], version: 'epoch:4', delta: true };
    expect(applyDelta(whole, unknownDoc)).toBeNull();
    const missingRelation: Projection = { docs: [], relations: [{ relation: 'task.depends', edges: [] }], version: 'epoch:4', delta: true };
    expect(applyDelta(whole, missingRelation)).toBeNull();
    const otherRelation: Projection = { docs: [], relations: [{ relation: 'task.depends', edges: [] }, { relation: 'task.other', edges: [] }], version: 'epoch:4', delta: true };
    expect(applyDelta(whole, otherRelation)).toBeNull();
  });

  it('refuses a delta whose edges belong to a holder that the delta did not bring', () => {
    // 只换了 T-3，却给了 T-1 的边：并进去会和手里那条 T-1 → T-2 重复，回退整份。
    const stray: Projection = { docs: [doc('T-3', 'done')], relations: [{ relation: 'task.depends', edges: [['T-1', 'T-4']] }, { relation: 'task.blocks', edges: [] }], version: 'epoch:4', delta: true };
    expect(applyDelta(whole, stray)).toBeNull();
  });
});
