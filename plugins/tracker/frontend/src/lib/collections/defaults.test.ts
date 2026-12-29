import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import {
  collectionDefaults,
  collectionFields,
  collectionSpec,
  defaultViewOf,
  defaultViews,
  type CollectionFormText,
} from './defaults';

const field = (name: string, extra: Partial<FieldDef> = {}): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});

// 启用了 trace/v1 的类型：生命周期字段由 done 推出来（两个枚举字段里写了 done 的那个）。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  extensions: { semantics: 'trace/v1' },
  fields: [
    field('title', { required: true }),
    field('state', { type: 'enum', values: ['todo', 'done'], extensions: { done: ['done'] } }),
    field('priority', { type: 'enum', values: ['low', 'high'] }),
    field('due', { type: 'date' }),
    field('milestone', { type: 'ref', of: ['milestone'] }),
    field('assignee', { type: 'strings' }),
    field('created', { type: 'datetime', managed: 'created' }),
  ],
};

const note: TypeDef = { ...task, name: 'note', label: 'Note', fields: [field('title', { required: true })] };

const text: CollectionFormText = {
  name: 'Name',
  type: 'Type',
  prefix: 'Prefix',
  format: 'Format',
  formatPlain: 'plain',
  formatFolder: 'folder',
  width: 'Digits',
};

describe('the form for a new collection', () => {
  it('asks for the name, a type, a prefix, the format and the width', () => {
    const fields = collectionFields([task, note], text);
    expect(fields.map((item) => item.name)).toEqual(['name', 'type', 'idPrefix', 'idFormat', 'idWidth']);
    // 类型那一项的取值是类型的名字，显示名是类型的标签。
    expect(fields[1].values).toEqual(['task', 'note']);
    expect(fields[1].labels).toEqual({ task: 'Task', note: 'Note' });
    expect(fields[3].values).toEqual(['plain', 'folder']);
  });

  it('starts from plain numbers and four digits, leaving the type to the user', () => {
    expect(collectionDefaults()).toEqual({ idFormat: 'plain', idWidth: 4 });
  });
});

describe('the default views of a new collection', () => {
  it('list every enum, date and ref field, add a board when there is a lifecycle field, and a tree', () => {
    const views = defaultViews(task);
    expect(views.length).toBe(3);
    expect(views[0]).toMatchObject({
      view: 'table',
      id: 'list',
      columns: ['id', 'title', 'state', 'priority', 'due', 'milestone', 'tags'],
    });
    expect(views[1]).toMatchObject({ view: 'kanban', id: 'board', groupBy: 'state', order: ['todo', 'done'] });
    expect(views[2]).toMatchObject({ view: 'tree', id: 'tree', show: ['state', 'priority'] });
    // 视图的名字是写进配置文件的本地化文本。
    expect(views[0]).toMatchObject({ name: { 'zh-CN': '列表', en: 'List' } });
  });

  it('leaves the board out when the type has no lifecycle field', () => {
    expect(defaultViews(note).map((view) => (view as { view: string }).view)).toEqual(['table', 'tree']);
    expect(defaultViews(note)[0]).toMatchObject({ columns: ['id', 'title', 'tags'] });
  });

  it('opens on the tree when numbers include the folder', () => {
    expect(defaultViewOf('folder')).toBe('tree');
    expect(defaultViewOf('plain')).toBe('list');
  });
});

describe('turning the form into a request', () => {
  const values = { name: 'requirements', type: 'task', idPrefix: 'REQ', idFormat: 'folder', idWidth: 3 };

  it('builds the request the engine takes', () => {
    const spec = collectionSpec(values, [task, note]);
    expect(typeof spec === 'object' && { ...spec, views: spec.views.length }).toEqual({
      name: 'requirements',
      type: 'task',
      idPrefix: 'REQ',
      idFormat: ['prefix', 'folder', 'number'],
      idWidth: 3,
      defaultView: 'tree',
      views: 3,
    });
    const plain = collectionSpec({ ...values, idFormat: 'plain', idWidth: 4 }, [task, note]);
    expect(typeof plain === 'object' && plain.idFormat).toEqual(['prefix', 'number']);
    expect(typeof plain === 'object' && plain.defaultView).toBe('list');
  });

  it('stops what is obviously wrong before asking the engine', () => {
    expect(collectionSpec({ ...values, name: '' }, [task])).toBe('badName');
    expect(collectionSpec({ ...values, name: ' .hidden' }, [task])).toBe('badName');
    expect(collectionSpec({ ...values, name: 'a/b' }, [task])).toBe('badName');
    expect(collectionSpec({ ...values, name: 'types' }, [task])).toBe('badName');
    expect(collectionSpec({ ...values, type: 'ghost' }, [task])).toBe('badType');
    expect(collectionSpec({ ...values, idPrefix: 'req' }, [task])).toBe('badPrefix');
    expect(collectionSpec({ ...values, idPrefix: 'REQ-' }, [task])).toBe('badPrefix');
    expect(collectionSpec({ ...values, idPrefix: 'A'.repeat(33) }, [task])).toBe('badPrefix');
    expect(collectionSpec({ ...values, idWidth: 0 }, [task])).toBe('badWidth');
    expect(collectionSpec({ ...values, idWidth: 13 }, [task])).toBe('badWidth');
    expect(collectionSpec({ ...values, idWidth: 3.5 }, [task])).toBe('badWidth');
    // 引擎收得下的写法：连字符分段，后面的一段可以从数字开始。
    expect(typeof collectionSpec({ ...values, idPrefix: 'REQ-2026' }, [task])).toBe('object');
  });
});
