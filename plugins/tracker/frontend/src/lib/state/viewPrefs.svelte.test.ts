import { describe, expect, it } from 'vitest';
import { clampWidth, viewPrefs } from './viewPrefs.svelte';

// node 环境里没有 localStorage：读和写都退回默认。正好测纯逻辑的那一半，
// 落盘和回读在浏览器里走。
describe('view preferences', () => {
  it('starts at the normal density and keeps the last pick', () => {
    viewPrefs.setLibrary('D:/库A');
    expect(viewPrefs.density).toBe('normal');
    viewPrefs.setDensity('compact');
    expect(viewPrefs.density).toBe('compact');
  });

  it('keeps widths per collection and view, cleaning up empty scopes', () => {
    viewPrefs.setLibrary('D:/库B');
    viewPrefs.setColumnWidth('tasks', 'table', 'title', 320);
    expect(viewPrefs.widthsOf('tasks', 'table')).toEqual({ title: 320 });
    // 别的视图、别的集合不受牵连。
    expect(viewPrefs.widthsOf('tasks', 'board')).toEqual({});
    expect(viewPrefs.widthsOf('notes', 'table')).toEqual({});
    // 撤掉最后一列，这个视图的记录整个消失。
    viewPrefs.setColumnWidth('tasks', 'table', 'title', undefined);
    expect(viewPrefs.widthsOf('tasks', 'table')).toEqual({});
    expect(viewPrefs.density).toBe('normal');
  });

  it('stores a whole view at once, clamping every column', () => {
    viewPrefs.setLibrary('D:/库F');
    viewPrefs.setWidths('tasks', 'table', { title: 300, state: 10 });
    expect(viewPrefs.widthsOf('tasks', 'table')).toEqual({ title: 300, state: 60 });
  });

  it('clamps widths into a usable range', () => {
    expect(clampWidth(10)).toBe(60);
    expect(clampWidth(99999)).toBe(1200);
    expect(clampWidth(321.6)).toBe(322);
  });

  it('remembers the properties panel fold as one global switch', () => {
    viewPrefs.setLibrary('D:/库G');
    expect(viewPrefs.propsOpen).toBe(true);
    viewPrefs.setPropsOpen(false);
    expect(viewPrefs.propsOpen).toBe(false);
    // 换库也是同一个默认；开关本身不按集合记。
    viewPrefs.setLibrary('D:/库H');
    expect(viewPrefs.propsOpen).toBe(true);
  });

  it('switching libraries starts from the defaults again', () => {
    viewPrefs.setLibrary('D:/库D');
    viewPrefs.setDensity('roomy');
    viewPrefs.setColumnWidth('tasks', 'table', 'title', 400);
    viewPrefs.setLibrary('D:/库E');
    // 换了库就回到默认。换回去之后偏好由 localStorage 带回来；node 里没有它，这里只断言不串库。
    expect(viewPrefs.density).toBe('normal');
    expect(viewPrefs.widthsOf('tasks', 'table')).toEqual({});
  });
});
