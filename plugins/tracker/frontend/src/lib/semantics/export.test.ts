import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import { Semantics } from './evaluate';
import { csvCell, exportCsv, exportKindOf, exportMarkdown, exportRows, tableCell } from './export';
import type { Projection } from './projection';

const task: TypeDef = {
  name: 'task',
  label: 'task',
  valid: true,
  file: 'types/task.yaml',
  issues: [],
  extensions: { semantics: 'trace/v1' },
  extensionLines: {},
  fields: [
    { name: 'title', label: 'title', required: false, symmetric: false, type: 'string', extensions: {}, extensionLines: {} },
    { name: 'state', label: 'state', required: false, symmetric: false, type: 'enum', values: ['todo', 'done'], extensions: { done: ['done'] }, extensionLines: {} },
    { name: 'depends', label: 'depends', required: false, symmetric: false, type: 'refs', of: ['task'], extensions: { trace: 'depends' }, extensionLines: {} },
  ],
};
const projection: Projection = {
  docs: [
    { id: 'T-1', path: 'tasks/T-1.md', number: 'T-1', type: 'task', collection: 'tasks', fields: { title: 'x', state: 'done', depends: ['T-2', 'T-0009'] }, fieldLines: {} },
    { id: 'T-2', path: 'tasks/T-2.md', number: 'T-2', type: 'task', collection: 'tasks', fields: { title: 'x', state: 'done' }, fieldLines: {} },
    { id: 'T-3', path: 'tasks/T-3.md', number: 'T-3', type: 'task', collection: 'tasks', fields: { title: 'x', state: 'todo' }, fieldLines: {} },
  ],
  relations: [{ relation: 'task.depends', edges: [['T-1', 'T-2']] }],
};
const titles: Record<string, string> = { 'T-1': '=SUM(A1)', 'T-2': 'a,b "c"', 'T-3': 'line1\nline2|tail' };

describe('export formatting', () => {
  it('rows follow the order link, unreferenced, unset, missing and carry state and met', () => {
    const semantics = new Semantics([task], projection);
    const rows = exportRows(semantics, 'task.depends', {
      missing: [{ id: 'T-1', ref: 'T-0009' }],
      titleOf: (id) => titles[id] ?? '',
    });
    expect(rows).toEqual([
      { kind: 'link', id: 'T-2', title: titles['T-2'], other: 'T-1', state: 'done', met: '' },
      { kind: 'unreferenced', id: 'T-1', title: titles['T-1'], other: '', state: '', met: '' },
      { kind: 'unreferenced', id: 'T-3', title: titles['T-3'], other: '', state: '', met: '' },
      { kind: 'unset', id: 'T-2', title: titles['T-2'], other: '', state: 'done', met: '' },
      { kind: 'unset', id: 'T-3', title: titles['T-3'], other: '', state: 'todo', met: '' },
      { kind: 'missing', id: 'T-1', title: titles['T-1'], other: 'T-0009', state: 'done', met: '' },
    ]);
  });

  it('csv cells: formula prefixes get a quote, commas quotes and newlines get double quotes', () => {
    expect(csvCell('=SUM(A1)')).toBe("'=SUM(A1)");
    expect(csvCell('+1')).toBe("'+1");
    expect(csvCell('-x')).toBe("'-x");
    expect(csvCell('@home')).toBe("'@home");
    expect(csvCell('plain')).toBe('plain');
    expect(csvCell('a,b "c"')).toBe('"a,b ""c"""');
    expect(csvCell('line\nbreak')).toBe('"line\nbreak"');
    expect(csvCell('')).toBe('');
  });

  it('markdown cells escape pipes, turn newlines into <br> and drop carriage returns', () => {
    expect(tableCell('line1\nline2|tail')).toBe('line1<br>line2\\|tail');
    expect(tableCell('a\r\nb')).toBe('a<br>b');
    expect(tableCell('plain')).toBe('plain');
  });

  it('the csv text starts with a BOM and uses CRLF; the markdown text carries the head lines', () => {
    const semantics = new Semantics([task], projection);
    const rows = exportRows(semantics, 'task.depends', { missing: [], titleOf: (id) => titles[id] ?? '' });
    const csv = exportCsv(rows);
    expect(csv.startsWith('\uFEFFkind,id,title,other,state,met\r\n')).toBe(true);
    expect(csv.endsWith('\r\n')).toBe(true);
    expect(csv.split('\r\n')).toHaveLength(1 + rows.length + 1);
    expect(csv).toContain("\r\nlink,T-2,\"a,b \"\"c\"\"\",T-1,done,\r\n");
    expect(csv).toContain("\r\nunreferenced,T-1,'=SUM(A1),,,\r\n");
    const markdown = exportMarkdown(rows, { relation: 'task.depends', kind: 'depends', library: 'D:\\lib', exported: '2026-12-29T00:00:00Z', engine: 'tickink 0.1.0' });
    expect(markdown.startsWith('# task.depends\n\n- Library: D:\\lib\n- Exported: 2026-12-29T00:00:00Z\n- Engine: tickink 0.1.0\n- Relation: task.depends (depends)\n\n')).toBe(true);
    expect(markdown).toContain('| Kind | ID | Title | Other | State | Met |\n|---|---|---|---|---|---|\n');
    expect(markdown).toContain('| unreferenced | T-3 | line1<br>line2\\|tail |  |  |  |\n');
  });

  it('the met column says true, false or unjudged when the type has a judgment field, and stays empty otherwise', () => {
    const criterion: TypeDef = {
      ...task,
      name: 'criterion',
      fields: [
        task.fields[0]!,
        { ...task.fields[1]!, values: ['active'], extensions: {} },
        { name: 'condition', label: 'condition', required: false, symmetric: false, type: 'string', extensions: { judgment: true }, extensionLines: {} },
        { name: 'task', label: 'task', required: false, symmetric: false, type: 'ref', of: ['task'], extensions: {}, extensionLines: {} },
      ],
    };
    const library: Projection = {
      docs: [
        ...projection.docs,
        { id: 'C-1', path: 'criteria/C-1.md', number: 'C-1', type: 'criterion', collection: 'criteria', fields: { title: 'met', condition: 'any task state in done', task: 'T-1' }, fieldLines: {} },
        { id: 'C-2', path: 'criteria/C-2.md', number: 'C-2', type: 'criterion', collection: 'criteria', fields: { title: 'unmet', condition: 'all task state in done', task: 'T-1' }, fieldLines: {} },
        { id: 'C-3', path: 'criteria/C-3.md', number: 'C-3', type: 'criterion', collection: 'criteria', fields: { title: 'unjudged', condition: 'all  task', task: 'T-1' }, fieldLines: {} },
      ],
      relations: [...projection.relations, { relation: 'criterion.task', edges: [['C-1', 'T-1'], ['C-2', 'T-1'], ['C-3', 'T-1']] }],
    };
    const semantics = new Semantics([task, criterion], library);
    const rows = exportRows(semantics, 'criterion.task', { missing: [], titleOf: (id) => id });
    expect(rows.filter((row) => row.kind === 'link').map((row) => [row.id, row.other, row.met])).toEqual([
      ['T-1', 'C-1', 'true'],
      ['T-1', 'C-2', 'false'],
      ['T-1', 'C-3', 'unjudged'],
    ]);
    // 被指向的那一头是任务：类型里没有判断字段，第六格是空的。
    expect(rows.find((row) => row.kind === 'unreferenced')?.met).toBe('');
  });
});

describe('the kind written into the export head', () => {
  const peer: TypeDef = {
    ...task,
    name: 'peer',
    fields: [
      { name: 'title', label: 'title', required: false, symmetric: false, type: 'string', extensions: {}, extensionLines: {} },
      { name: 'ally', label: 'ally', required: false, symmetric: true, type: 'refs', of: ['peer'], extensions: {}, extensionLines: {} },
      { name: 'blocks', label: 'blocks', required: false, symmetric: true, type: 'refs', of: ['peer'], extensions: { trace: 'depends' }, extensionLines: {} },
    ],
  };

  it('a declared trace wins; a symmetric field without trace is symmetric; anything else is directed', () => {
    expect(exportKindOf('peer.blocks', [peer])).toBe('depends');
    expect(exportKindOf('peer.ally', [peer])).toBe('symmetric');
    expect(exportKindOf('peer.title', [peer])).toBe('directed');
    expect(exportKindOf('ghost.nonesuch', [peer])).toBe('directed');
  });
});
