import { describe, expect, it } from 'vitest';
import { collectionHref, docHref, docOf, homeHref, parseRoute, settingsHref, withDoc } from './route';

const base = '/tracker';

describe('routes', () => {
  it('parses the entry and the home page', () => {
    expect(parseRoute('/tracker/', '', base)).toEqual({ kind: 'entry' });
    expect(parseRoute('/tracker', '', base)).toEqual({ kind: 'entry' });
    expect(parseRoute('/tracker/home', '', base)).toEqual({ kind: 'home' });
    expect(parseRoute('/tracker/settings', '', base)).toEqual({ kind: 'settings' });
  });

  it('parses a collection page with its search', () => {
    const route = parseRoute('/tracker/c', '?col=tasks&page=2', base);
    expect(route).toEqual({ kind: 'collection', collection: 'tasks', search: '?col=tasks&page=2' });
  });

  it('decodes the document id from the query string', () => {
    const route = parseRoute('/tracker/d', '?id=' + encodeURIComponent('~tasks/会议记录.md'), base);
    expect(route).toEqual({ kind: 'doc', id: '~tasks/会议记录.md', anchor: '' });
    expect(parseRoute('/tracker/d', '?id=T-0001&anchor=intro', base)).toMatchObject({ anchor: 'intro' });
  });

  it('reports missing parameters and unknown paths', () => {
    expect(parseRoute('/tracker/c', '', base).kind).toBe('notFound');
    expect(parseRoute('/tracker/d', '', base).kind).toBe('notFound');
    expect(parseRoute('/tracker/nope', '', base).kind).toBe('notFound');
    expect(parseRoute('/other', '', base).kind).toBe('notFound');
  });

  it('builds prefixed urls', () => {
    expect(homeHref(base)).toBe('/tracker/home');
    expect(settingsHref(base)).toBe('/tracker/settings');
    expect(collectionHref('?col=tasks', base)).toBe('/tracker/c?col=tasks');
    expect(docHref('T-0001', '', base)).toBe('/tracker/d?id=T-0001');
    expect(docHref('~tasks/会议记录.md', '', base)).toContain('tasks%2F');
    expect(docHref('T-0001', 'intro', base)).toBe('/tracker/d?id=T-0001&anchor=intro');
  });

  it('reads and replaces the document opened over a collection', () => {
    expect(docOf('?col=tasks&view=board')).toBeNull();
    expect(docOf('?col=tasks&doc=')).toBeNull();
    expect(docOf('?col=tasks&doc=T-0001')).toEqual({ id: 'T-0001', anchor: '' });
    expect(docOf('?col=tasks&doc=T-0001&anchor=intro')).toEqual({ id: 'T-0001', anchor: 'intro' });

    const opened = withDoc('?col=tasks&view=board', { id: 'T-0001', anchor: '' });
    expect(opened).toBe('?col=tasks&view=board&doc=T-0001');
    expect(docOf(opened)).toEqual({ id: 'T-0001', anchor: '' });

    // 换一篇不带锚点的文档时，上一篇的锚点不能留着。
    const anchored = withDoc(opened, { id: 'T-0002', anchor: 'intro' });
    expect(anchored).toBe('?col=tasks&view=board&doc=T-0002&anchor=intro');
    expect(withDoc(anchored, { id: 'T-0003', anchor: '' })).toBe('?col=tasks&view=board&doc=T-0003');

    expect(withDoc(anchored, null)).toBe('?col=tasks&view=board');
    expect(withDoc('?doc=T-0001', null)).toBe('');

    const pathId = '~tasks/会议记录.md';
    expect(docOf(withDoc('?col=tasks', { id: pathId, anchor: '' }))?.id).toBe(pathId);
  });
});
