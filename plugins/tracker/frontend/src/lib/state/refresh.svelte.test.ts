import { describe, expect, it } from 'vitest';
import { refresh } from './refresh.svelte';

// 一个模块一份状态，用例按顺序接着走：起点 → 开一轮 → 落定 → 再开一轮。
describe('the refresh round', () => {
  it('starts with the first round already settled', () => {
    expect(refresh.token).toBe(0);
    expect(refresh.settled).toBe(0);
  });

  it('bump opens an unsettled round and settle closes it', () => {
    refresh.bump();
    expect(refresh.token).toBe(1);
    // 锚点还没做完：落定的仍是上一轮，其余的取数不能抢先去读。
    expect(refresh.settled).toBe(0);
    refresh.settle();
    expect(refresh.settled).toBe(1);
  });

  it('settling twice in one round changes nothing', () => {
    refresh.settle();
    expect(refresh.settled).toBe(1);
  });

  it('a newer round stays unsettled until its own settle', () => {
    refresh.bump();
    // 旧一轮的收尾不动它：没落定就是没落定。
    expect(refresh.settled).toBe(1);
    refresh.settle();
    expect(refresh.settled).toBe(2);
  });
});
