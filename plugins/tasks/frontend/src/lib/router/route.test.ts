import { describe, expect, it } from 'vitest';
import { collectionHref, docHref, homeHref, parseRoute, settingsHref } from './route';

const base = '/tasks';

describe('routes', () => {
  it('parses the entry and the home page', () => {
    expect(parseRoute('/tasks/', '', base)).toEqual({ kind: 'entry' });
    expect(parseRoute('/tasks', '', base)).toEqual({ kind: 'entry' });
    expect(parseRoute('/tasks/home', '', base)).toEqual({ kind: 'home' });
    expect(parseRoute('/tasks/settings', '', base)).toEqual({ kind: 'settings' });
  });

  it('parses a collection page with its search', () => {
    const route = parseRoute('/tasks/c', '?col=tasks&page=2', base);
    expect(route).toEqual({ kind: 'collection', collection: 'tasks', search: '?col=tasks&page=2' });
  });

  it('decodes the document id from the query string', () => {
    const route = parseRoute('/tasks/d', '?id=' + encodeURIComponent('~tasks/会议记录.md'), base);
    expect(route).toEqual({ kind: 'doc', id: '~tasks/会议记录.md', anchor: '' });
    expect(parseRoute('/tasks/d', '?id=T-0001&anchor=intro', base)).toMatchObject({ anchor: 'intro' });
  });

  it('reports missing parameters and unknown paths', () => {
    expect(parseRoute('/tasks/c', '', base).kind).toBe('notFound');
    expect(parseRoute('/tasks/d', '', base).kind).toBe('notFound');
    expect(parseRoute('/tasks/nope', '', base).kind).toBe('notFound');
    expect(parseRoute('/other', '', base).kind).toBe('notFound');
  });

  it('builds prefixed urls', () => {
    expect(homeHref(base)).toBe('/tasks/home');
    expect(settingsHref(base)).toBe('/tasks/settings');
    expect(collectionHref('?col=tasks', base)).toBe('/tasks/c?col=tasks');
    expect(docHref('T-0001', '', base)).toBe('/tasks/d?id=T-0001');
    expect(docHref('~tasks/会议记录.md', '', base)).toContain('tasks%2F');
    expect(docHref('T-0001', 'intro', base)).toBe('/tasks/d?id=T-0001&anchor=intro');
  });
});
