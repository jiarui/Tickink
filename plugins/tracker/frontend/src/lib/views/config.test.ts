import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import { parseViews, pickView, tableViewOf, type ViewConfig } from './config';

// 启用了 trace/v1 的类型：生命周期字段是语义层推出来的（仅有的那个枚举字段），不是声明。
const type: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  extensions: { semantics: 'trace/v1' },
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'done'], extensions: { done: ['done'] } },
    { name: 'due', type: 'date', required: false, label: 'Due' },
    { name: 'depends', type: 'refs', required: false, label: 'Depends' },
    { name: 'assignee', type: 'strings', required: false, label: 'Assignee' },
  ],
};

const implemented = new Set(['table']);

describe('view configuration', () => {
  it('accepts a table view with localized names and a sort', () => {
    const parsed = parseViews(
      [
        {
          view: 'table',
          id: 'list',
          name: { 'zh-CN': '列表', en: 'List' },
          columns: ['id', 'title', 'due'],
          sort: { by: 'due', dir: 'desc' },
        },
      ],
      type,
      implemented,
      'zh-CN',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({
      id: 'list',
      type: 'table',
      name: '列表',
      columns: ['id', 'title', 'due'],
      sort: [{ field: 'due', descending: true }],
    });
  });

  it('parses the same configuration once: the trace view asks every group head for the table view', () => {
    const raw = [{ view: 'table', id: 'list', columns: ['id', 'title'] }];
    // 其余参数按身份比：库信息里的类型数组、启用的视图种类都是同一个对象，各处传的是它。
    const types = [type];
    const first = parseViews(raw, type, implemented, 'en', types);
    expect(parseViews(raw, type, implemented, 'en', types)).toBe(first);
    // 换了语言、类型、启用的视图种类、类型清单或者配置本身，就是另一份。
    expect(parseViews(raw, type, implemented, 'zh-CN', types)).not.toBe(first);
    expect(parseViews(raw, { ...type }, implemented, 'en', types)).not.toBe(first);
    expect(parseViews(raw, type, new Set(['table']), 'en', types)).not.toBe(first);
    expect(parseViews(raw, type, implemented, 'en', [type])).not.toBe(first);
    expect(parseViews([{ ...raw[0] }], type, implemented, 'en', types)).not.toBe(first);
    // 结果照样是解析对了的。
    expect(first.views[0]?.id).toBe('list');
    // 不是对象的配置（空、写错类型的）走不到缓存，也照样给问题。
    expect(parseViews(null, type, implemented, 'en', types).issues).toHaveLength(1);
  });

  it('rejects an empty or non-list views value', () => {
    expect(parseViews(undefined, type, implemented, 'en').issues[0].code).toBe('VIEW_LIST_INVALID');
    expect(parseViews([], type, implemented, 'en').issues[0].code).toBe('VIEW_LIST_INVALID');
  });

  it('rejects a view type this presentation does not provide', () => {
    const parsed = parseViews([{ view: 'calendar', id: 'cal' }], type, implemented, 'en');
    expect(parsed.views).toHaveLength(0);
    expect(parsed.issues[0]).toEqual({ code: 'VIEW_UNKNOWN_TYPE', params: { type: 'calendar' } });
  });

  it('rejects invalid and duplicate ids', () => {
    const parsed = parseViews(
      [
        { view: 'table', id: 'List', columns: ['id'] },
        { view: 'table', id: 'list', columns: ['id'] },
        { view: 'table', id: 'list', columns: ['id'] },
      ],
      type,
      implemented,
      'en',
    );
    expect(parsed.views).toHaveLength(1);
    expect(parsed.issues.map((issue) => issue.code)).toEqual(['VIEW_ID_INVALID', 'VIEW_ID_DUPLICATE']);
  });

  it('drops unknown columns but keeps the view', () => {
    const parsed = parseViews(
      [{ view: 'table', id: 'list', columns: ['id', 'nope', 'title'] }],
      type,
      implemented,
      'en',
    );
    expect(parsed.views[0]).toMatchObject({ columns: ['id', 'title'] });
    expect(parsed.issues[0]).toEqual({ code: 'VIEW_COLUMN_UNKNOWN', params: { id: 'list', column: 'nope' } });
  });

  it('rejects sorting by a list field', () => {
    const parsed = parseViews(
      [{ view: 'table', id: 'list', columns: ['id'], sort: { by: 'depends', dir: 'asc' } }],
      type,
      implemented,
      'en',
    );
    expect(parsed.views[0].sort).toEqual([]);
    expect(parsed.issues[0].code).toBe('VIEW_SORT_INVALID');

    // 字符串列表也是列表。
    const strings = parseViews(
      [{ view: 'table', id: 'list', columns: ['id'], sort: { by: 'assignee', dir: 'asc' } }],
      type,
      implemented,
      'en',
    );
    expect(strings.views[0].sort).toEqual([]);
    expect(strings.issues[0].code).toBe('VIEW_SORT_INVALID');
  });

  it('still sorts by an ordinary string field', () => {
    const parsed = parseViews(
      [{ view: 'table', id: 'list', columns: ['id'], sort: { by: 'title', dir: 'desc' } }],
      type,
      implemented,
      'en',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0].sort).toEqual([{ field: 'title', descending: true }]);
  });

  it('accepts a tree view with nothing but an id, and shares the show rules with the board', () => {
    const withTree = new Set([...implemented, 'tree']);
    const bare = parseViews([{ view: 'tree', id: 'tree' }], type, withTree, 'en');
    expect(bare.issues).toEqual([]);
    expect(bare.views[0]).toEqual({ type: 'tree', id: 'tree', name: 'tree', sort: [], show: [] });

    const parsed = parseViews(
      [{ view: 'tree', id: 'tree', name: { 'zh-CN': '树', en: 'Tree' }, show: ['state', 'nope', 'state'], sort: { by: 'id', dir: 'asc' } }],
      type,
      withTree,
      'zh-CN',
    );
    // 认得的留下，认不得的只报不丢视图。
    expect(parsed.views[0]).toEqual({
      type: 'tree',
      id: 'tree',
      name: '树',
      sort: [{ field: 'id', descending: false }],
      show: ['state'],
    });
    expect(parsed.issues).toEqual([{ code: 'VIEW_SHOW_UNKNOWN', params: { id: 'tree', field: 'nope' } }]);

    expect(parseViews([{ view: 'tree', id: 'tree', show: 'state' }], type, withTree, 'en').issues[0].code).toBe(
      'VIEW_SHOW_INVALID',
    );
    // 没有实现树形视图的呈现不认它。
    expect(parseViews([{ view: 'tree', id: 'tree' }], type, implemented, 'en').issues[0].code).toBe('VIEW_UNKNOWN_TYPE');
  });

  it('reads a trace view like a tree view: show and sort, unknown show fields only reported', () => {
    const withTrace = new Set([...implemented, 'trace']);
    const bare = parseViews([{ view: 'trace', id: 'trace' }], type, withTrace, 'en');
    expect(bare.issues).toEqual([]);
    expect(bare.views[0]).toEqual({ type: 'trace', id: 'trace', name: 'trace', sort: [], show: [] });

    const parsed = parseViews(
      [
        {
          view: 'trace',
          id: 'trace',
          name: { 'zh-CN': '追溯', en: 'Trace' },
          show: ['state', 'nope', 'state'],
          sort: { by: 'id', dir: 'asc' },
        },
      ],
      type,
      withTrace,
      'zh-CN',
    );
    expect(parsed.views[0]).toEqual({
      type: 'trace',
      id: 'trace',
      name: '追溯',
      sort: [{ field: 'id', descending: false }],
      show: ['state'],
    });
    expect(parsed.issues).toEqual([{ code: 'VIEW_SHOW_UNKNOWN', params: { id: 'trace', field: 'nope' } }]);
    // 没有实现追溯视图的呈现不认它，也不会把它当成表格。
    expect(parseViews([{ view: 'trace', id: 'trace' }], type, new Set(['table']), 'en').issues[0].code).toBe(
      'VIEW_UNKNOWN_TYPE',
    );
    // 排序的规则同别的视图：引用列表不让排。
    expect(
      parseViews([{ view: 'trace', id: 'trace', sort: { by: 'depends' } }], type, withTrace, 'en').issues[0]?.code,
    ).toBe('VIEW_SORT_INVALID');
  });

  describe('a matrix view', () => {
    const withMatrix = new Set([...implemented, 'matrix']);
    // 行是需求、列是任务：关系写在任务的 requirement 字段上。任务另有一个枚举字段，给 status 换着用；
    // 两个枚举字段里只有 state 写了 done，生命周期字段还是它。
    const holder: TypeDef = {
      ...type,
      fields: [
        ...type.fields,
        { name: 'priority', type: 'enum', required: false, label: 'Priority', values: ['low', 'high'] },
        { name: 'requirement', type: 'ref', required: false, label: 'Requirement', of: ['requirement'], extensions: { trace: 'derive' } },
      ],
    };
    const target: TypeDef = {
      name: 'requirement',
      label: 'Requirement',
      valid: true,
      issues: [],
      extensions: { semantics: 'trace/v1' },
      fields: [
        { name: 'title', type: 'string', required: true, label: 'Title' },
        { name: 'state', type: 'enum', required: false, label: 'State', values: ['draft', 'released'], extensions: { done: ['released'] } },
      ],
    };
    const other: TypeDef = { ...target, name: 'note', label: 'Note' };
    const types = [holder, target, other];
    const matrix = { view: 'matrix', id: 'coverage', name: { 'zh-CN': '覆盖', en: 'Coverage' } };

    it('takes the rows for the pointed-at side: columns is the holder type, status the holder’s first enum', () => {
      const parsed = parseViews(
        [{ ...matrix, columns: 'task', link: 'task.requirement', show: ['state', 'nope'], sort: { by: 'id', dir: 'desc' } }],
        target,
        withMatrix,
        'en',
        types,
      );
      expect(parsed.views[0]).toEqual({
        type: 'matrix',
        id: 'coverage',
        name: 'Coverage',
        sort: [{ field: 'id', descending: true }],
        columns: 'task',
        link: { holder: 'task', field: 'requirement' },
        status: 'state',
        colors: {},
        show: ['state'],
      });
      expect(parsed.issues).toEqual([{ code: 'VIEW_SHOW_UNKNOWN', params: { id: 'coverage', field: 'nope' } }]);
    });

    it('takes the rows for the holder side, and for a relation a type points at itself', () => {
      const asHolder = parseViews(
        [{ ...matrix, columns: 'requirement', link: 'task.requirement' }],
        holder,
        withMatrix,
        'en',
        types,
      );
      expect(asHolder.issues).toEqual([]);
      expect(asHolder.views[0]).toMatchObject({ columns: 'requirement', link: { holder: 'task', field: 'requirement' } });
      // 任务的 depends 没写 of，指向自己所在的类型：两头都是任务，columns 就是任务。
      const itself = parseViews([{ ...matrix, columns: 'task', link: 'task.depends' }], holder, withMatrix, 'en', types);
      expect(itself.issues).toEqual([]);
      expect(itself.views[0]).toMatchObject({ columns: 'task' });
    });

    it('takes status as any enum field of the holder type, and falls back to the first one when it is not', () => {
      const parsed = parseViews(
        [{ ...matrix, columns: 'requirement', link: 'task.requirement', status: 'priority' }],
        holder,
        withMatrix,
        'en',
        types,
      );
      expect(parsed.issues).toEqual([]);
      expect(parsed.views[0]).toMatchObject({ status: 'priority' });
      // 不是枚举字段只报不丢视图。
      const wrong = parseViews(
        [{ ...matrix, columns: 'requirement', link: 'task.requirement', status: 'title' }],
        holder,
        withMatrix,
        'en',
        types,
      );
      expect(wrong.views[0]).toMatchObject({ status: 'state' });
      expect(wrong.issues).toEqual([{ code: 'VIEW_STATUS_NOT_ENUM', params: { id: 'coverage', field: 'title' } }]);
      // 持有方的类型没有生命周期字段也没写 status 时是空串并报配置问题，格子不上色，不回落到别的枚举。
      const bare: TypeDef = { ...holder, fields: [holder.fields[6]!] };
      const none = parseViews([{ ...matrix, columns: 'task', link: 'task.requirement' }], target, withMatrix, 'en', [
        bare,
        target,
      ]);
      expect(none.issues).toEqual([{ code: 'VIEW_STATUS_REQUIRED', params: { id: 'coverage' } }]);
      expect(none.views[0]).toMatchObject({ status: '' });
    });

    it('is unusable without a link written as <type>.<field> onto a reference field', () => {
      const base = { ...matrix, columns: 'requirement' };
      expect(parseViews([base], holder, withMatrix, 'en', types).issues).toEqual([
        { code: 'VIEW_LINK_REQUIRED', params: { id: 'coverage' } },
      ]);
      for (const link of ['task', '.depends', 'task.', 3]) {
        const parsed = parseViews([{ ...base, link }], holder, withMatrix, 'en', types);
        expect(parsed.views).toHaveLength(0);
        expect(parsed.issues[0].code).toBe('VIEW_LINK_REQUIRED');
      }
      for (const link of ['nope.requirement', 'task.nope', 'task.title', 'task.@children']) {
        expect(parseViews([{ ...base, link }], holder, withMatrix, 'en', types).issues).toEqual([
          { code: 'VIEW_LINK_INVALID', params: { id: 'coverage', link } },
        ]);
      }
    });

    it('is unusable when the collection’s type is not one of the two ends, or columns is not the other end', () => {
      const beside = parseViews(
        [{ ...matrix, columns: 'task', link: 'task.requirement' }],
        other,
        withMatrix,
        'en',
        types,
      );
      expect(beside.views).toHaveLength(0);
      expect(beside.issues).toEqual([
        { code: 'VIEW_LINK_SIDE', params: { id: 'coverage', link: 'task.requirement', type: 'note' } },
      ]);
      // 行是持有方时列是被指向的类型；写反了、写错了、没写都对不上。
      for (const columns of ['task', 'note', undefined]) {
        const parsed = parseViews([{ ...matrix, columns, link: 'task.requirement' }], holder, withMatrix, 'en', types);
        expect(parsed.views).toHaveLength(0);
        expect(parsed.issues).toEqual([
          {
            code: 'VIEW_MATRIX_COLUMNS',
            params: { id: 'coverage', columns: String(columns ?? ''), expected: 'requirement' },
          },
        ]);
      }
    });

    it('takes the rows for any type a relation points at, but not the holder side when it points at several', () => {
      // 关系指向需求和备注两个类型：行是被指向的那一头时列是持有方，两个类型的集合都画得出来。
      const subject = { name: 'subject', type: 'ref' as const, required: false, label: 'Subject', of: ['requirement', 'note'] };
      const wide: TypeDef = { ...holder, fields: [...holder.fields, subject] };
      const wideTypes = [wide, target, other];
      for (const rowType of [target, other]) {
        const parsed = parseViews([{ ...matrix, columns: 'task', link: 'task.subject' }], rowType, withMatrix, 'en', wideTypes);
        expect(parsed.issues).toEqual([]);
        expect(parsed.views[0]).toMatchObject({ columns: 'task', link: { holder: 'task', field: 'subject' } });
      }
      // 行是持有方时列的类型混杂，画不成矩阵：对不上两头。
      const asHolder = parseViews([{ ...matrix, columns: 'requirement', link: 'task.subject' }], wide, withMatrix, 'en', wideTypes);
      expect(asHolder.views).toHaveLength(0);
      expect(asHolder.issues).toEqual([{ code: 'VIEW_LINK_SIDE', params: { id: 'coverage', link: 'task.subject', type: 'task' } }]);
    });

    it('reads colors like a board, over the values of status', () => {
      const parsed = parseViews(
        [
          {
            view: 'matrix',
            id: 'coverage',
            columns: 'task',
            link: 'task.requirement',
            status: 'priority',
            colors: { low: 'neutral', high: 'danger', nope: 'ok', todo: 'warn' },
          },
        ],
        target,
        withMatrix,
        'en',
        types,
      );
      expect(parsed.views[0]).toMatchObject({ colors: { low: 'neutral', high: 'danger' } });
      // 取值得在 status 的取值表里：state 的 todo 不在 priority 里，和编出来的 nope 一样只报不丢视图。
      expect(parsed.issues).toEqual([
        { code: 'VIEW_COLOR_INVALID', params: { id: 'coverage', entry: 'nope: ok' } },
        { code: 'VIEW_COLOR_INVALID', params: { id: 'coverage', entry: 'todo: warn' } },
      ]);
    });

    it('is not known to a presentation that does not provide it', () => {
      const parsed = parseViews(
        [{ view: 'matrix', id: 'm', link: 'task.requirement', columns: 'task' }],
        target,
        new Set(['table']),
        'en',
        types,
      );
      expect(parsed.issues[0].code).toBe('VIEW_UNKNOWN_TYPE');
    });
  });

  it('falls back to the first view when defaultView is missing', () => {
    const views: ViewConfig[] = [
      { id: 'list', type: 'table', name: 'List', columns: ['id'], sort: [] },
      { id: 'other', type: 'table', name: 'Other', columns: ['id'], sort: [] },
    ];
    expect(pickView(views, 'nope')?.id).toBe('list');
    expect(pickView(views, 'other')?.id).toBe('other');
    expect(pickView(views, 'other', 'list')?.id).toBe('list');
  });

  it('links the board to the first table view, whatever its id', () => {
    const table = (id: string): ViewConfig => ({ id, type: 'table', name: id, columns: ['id'], sort: [] });
    const board: ViewConfig = {
      id: 'board',
      type: 'kanban',
      name: 'Board',
      groupBy: 'state',
      groupKind: 'enum',
      order: [null],
      show: [],
      colors: {},
      lanes: {},
      other: {},
      sort: [],
    };

    // 表格视图不叫 list 时，写死的 view=list 会落到默认视图或者第一个视图，那可能还是看板。
    expect(tableViewOf([board, table('grid'), table('list')])?.id).toBe('grid');
    expect(tableViewOf([board])).toBeUndefined();
    expect(tableViewOf([])).toBeUndefined();
  });
});

const kanbanType: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'doing', 'done'] },
    { name: 'due', type: 'date', required: false, label: 'Due' },
    { name: 'milestone', type: 'ref', required: false, label: 'Milestone', of: ['milestone'] },
    { name: 'depends', type: 'refs', required: false, label: 'Depends on', of: ['task'] },
  ],
};

const bothViews = new Set(['table', 'kanban']);

describe('kanban view configuration', () => {
  const base = { view: 'kanban', id: 'board', groupBy: 'state' };

  it('parses groupBy, a full order and the fields shown on cards', () => {
    const parsed = parseViews(
      [{ ...base, order: ['done', null, 'todo', 'doing'], show: ['due'], sort: { by: 'due', dir: 'asc' } }],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0]).toMatchObject({
      type: 'kanban',
      id: 'board',
      groupBy: 'state',
      groupKind: 'enum',
      order: ['done', null, 'todo', 'doing'],
      show: ['due'],
      sort: [{ field: 'due', descending: false }],
    });
  });

  it('appends values missing from order, then the unset column', () => {
    const parsed = parseViews([{ ...base, order: ['doing'] }], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ order: ['doing', 'todo', 'done', null] });
  });

  it('keeps unset where order puts it', () => {
    const parsed = parseViews([{ ...base, order: [null, 'done'] }], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ order: [null, 'done', 'todo', 'doing'] });
  });

  it('defaults to the value list and unset last', () => {
    const parsed = parseViews([base], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ order: ['todo', 'doing', 'done', null], show: [] });
  });

  it('drops the view when groupBy is missing, unknown, or neither an enum nor a single ref field', () => {
    const missing = parseViews([{ view: 'kanban', id: 'board' }], kanbanType, bothViews, 'en');
    expect(missing.views).toHaveLength(0);
    expect(missing.issues.map((issue) => issue.code)).toEqual(['VIEW_GROUPBY_REQUIRED']);

    const notEnum = parseViews([{ ...base, groupBy: 'due' }], kanbanType, bothViews, 'en');
    expect(notEnum.views).toHaveLength(0);
    expect(notEnum.issues[0]).toEqual({ code: 'VIEW_GROUPBY_FIELD_INVALID', params: { id: 'board', field: 'due' } });

    const unknown = parseViews([{ ...base, groupBy: 'nope' }], kanbanType, bothViews, 'en');
    expect(unknown.views).toHaveLength(0);
    expect(unknown.issues[0].code).toBe('VIEW_GROUPBY_FIELD_INVALID');

    // 引用列表做不成一栏一个值。
    const list = parseViews([{ ...base, groupBy: 'depends' }], kanbanType, bothViews, 'en');
    expect(list.views).toHaveLength(0);
    expect(list.issues[0]).toEqual({ code: 'VIEW_GROUPBY_FIELD_INVALID', params: { id: 'board', field: 'depends' } });
  });

  it('groups by a single ref field and keeps only the order entries that were written', () => {
    const named = parseViews([{ ...base, groupBy: 'milestone', order: ['M-0002', null, 'M-0001'] }], kanbanType, bothViews, 'en');
    expect(named.issues).toEqual([]);
    expect(named.views[0]).toMatchObject({ groupBy: 'milestone', groupKind: 'ref', order: ['M-0002', null, 'M-0001'] });

    // 其余条目跟着被引用的文档走，画的时候才拼进来：解析时不补任何编号，只把兜底的 null 补在末尾。
    const bare = parseViews([{ ...base, groupBy: 'milestone' }], kanbanType, bothViews, 'en');
    expect(bare.issues).toEqual([]);
    expect(bare.views[0]).toMatchObject({ groupKind: 'ref', order: [null] });
  });

  it('does not check a ref board against a value list, but still wants a list without repeats', () => {
    // 编号存不存在要对着文档才知道；在这里查，删一个文档就能让整个看板消失。
    const anyId = parseViews([{ ...base, groupBy: 'milestone', order: ['whatever'] }], kanbanType, bothViews, 'en');
    expect(anyId.issues).toEqual([]);
    expect(anyId.views[0]).toMatchObject({ order: ['whatever', null] });

    expect(parseViews([{ ...base, groupBy: 'milestone', order: 'M-0001' }], kanbanType, bothViews, 'en').issues[0].code).toBe(
      'VIEW_ORDER_INVALID',
    );
    const repeated = parseViews([{ ...base, groupBy: 'milestone', order: ['M-0001', 'M-0001'] }], kanbanType, bothViews, 'en');
    expect(repeated.views).toHaveLength(0);
    expect(repeated.issues[0]).toEqual({ code: 'VIEW_ORDER_DUPLICATE', params: { id: 'board', value: 'M-0001' } });
  });

  it('takes any lane or color key on a ref board, and still checks the tone and the lane shape', () => {
    const parsed = parseViews(
      [{ ...base, groupBy: 'milestone', lanes: { 'M-0001': { display: 'hidden' } }, colors: { 'M-0001': 'ok' } }],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0]).toMatchObject({ lanes: { 'M-0001': { display: 'hidden' } }, colors: { 'M-0001': 'ok' } });

    const bad = parseViews(
      [{ ...base, groupBy: 'milestone', lanes: { 'M-0001': { width: 3 } }, colors: { 'M-0001': 'nope' } }],
      kanbanType,
      bothViews,
      'en',
    );
    expect(bad.views).toHaveLength(1);
    expect(bad.issues).toEqual([
      { code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: 'M-0001: nope' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'M-0001', entry: 'width' } },
    ]);
  });

  it('drops the view when order is not a list, has an unknown value or repeats one', () => {
    expect(parseViews([{ ...base, order: 'todo' }], kanbanType, bothViews, 'en').issues[0].code).toBe(
      'VIEW_ORDER_INVALID',
    );
    expect(parseViews([{ ...base, order: ['todo', 3] }], kanbanType, bothViews, 'en').issues[0].code).toBe(
      'VIEW_ORDER_INVALID',
    );

    const unknown = parseViews([{ ...base, order: ['todo', 'blocked'] }], kanbanType, bothViews, 'en');
    expect(unknown.views).toHaveLength(0);
    expect(unknown.issues[0]).toEqual({ code: 'VIEW_ORDER_UNKNOWN', params: { id: 'board', value: 'blocked' } });

    const repeated = parseViews([{ ...base, order: ['todo', null, null] }], kanbanType, bothViews, 'en');
    expect(repeated.views).toHaveLength(0);
    expect(repeated.issues[0]).toEqual({ code: 'VIEW_ORDER_DUPLICATE', params: { id: 'board', value: 'null' } });
  });

  it('keeps the view and drops unknown fields from show', () => {
    const parsed = parseViews([{ ...base, show: ['due', 'nope'] }], kanbanType, bothViews, 'en');
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({ show: ['due'] });
    expect(parsed.issues[0]).toEqual({ code: 'VIEW_SHOW_UNKNOWN', params: { id: 'board', field: 'nope' } });

    const broken = parseViews([{ ...base, show: 'due' }], kanbanType, bothViews, 'en');
    expect(broken.views).toHaveLength(1);
    expect(broken.views[0]).toMatchObject({ show: [] });
    expect(broken.issues[0].code).toBe('VIEW_SHOW_INVALID');
  });

  it('ignores columns on a board and does not require them', () => {
    const parsed = parseViews([{ ...base, columns: ['id', 'nope'] }], kanbanType, bothViews, 'en');
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0]).toMatchObject({ type: 'kanban' });
  });

  it('keeps the colors it recognises and reports the rest without dropping the view', () => {
    const parsed = parseViews(
      [{ ...base, colors: { todo: 'neutral', doing: 'warn', done: 'nope', blocked: 'ok', extra: 'danger' } }],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({ colors: { todo: 'neutral', doing: 'warn' } });
    expect(parsed.issues).toEqual([
      { code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: 'done: nope' } },
      { code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: 'blocked: ok' } },
      { code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: 'extra: danger' } },
    ]);

    const notMapping = parseViews([{ ...base, colors: 'warn' }], kanbanType, bothViews, 'en');
    expect(notMapping.views[0]).toMatchObject({ colors: {} });
    expect(notMapping.issues).toEqual([{ code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: '' } }]);
  });

  it('reads the lane settings and localizes their labels', () => {
    const parsed = parseViews(
      [
        {
          ...base,
          lanes: { done: { display: 'hidden' }, doing: { label: { 'zh-CN': '在做', en: 'In progress' } } },
          other: { display: 'show', label: '剩下' },
        },
      ],
      kanbanType,
      bothViews,
      'zh-CN',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0]).toMatchObject({
      lanes: { done: { display: 'hidden' }, doing: { label: '在做' } },
      other: { display: 'show', label: '剩下' },
    });
  });

  it('leaves lanes and other empty when they are not written', () => {
    const parsed = parseViews([base], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ lanes: {}, other: {} });
  });

  it('reports lane settings it cannot use and keeps the rest of the view', () => {
    const parsed = parseViews(
      [
        {
          ...base,
          lanes: { done: { display: 'nope', width: 3 }, blocked: { display: 'hidden' }, todo: 'narrow' },
          other: { display: 'sometimes', label: 5 },
        },
      ],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({ lanes: { done: {} }, other: {} });
    expect(parsed.issues).toEqual([
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'done', entry: 'display: nope' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'done', entry: 'width' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'blocked', entry: '' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'todo', entry: 'narrow' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'other', entry: 'display: sometimes' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'other', entry: 'label: 5' } },
    ]);

    const notMapping = parseViews([{ ...base, lanes: 'done' }], kanbanType, bothViews, 'en');
    expect(notMapping.views[0]).toMatchObject({ lanes: {} });
    expect(notMapping.issues).toEqual([{ code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: '', entry: 'done' } }]);
  });

  it('parses a collection with both views', () => {
    const parsed = parseViews(
      [
        { view: 'table', id: 'list', columns: ['id', 'title'] },
        { ...base, order: ['todo', 'doing', 'done'] },
      ],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views.map((view) => view.type)).toEqual(['table', 'kanban']);
  });
});
