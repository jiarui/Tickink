// 导出一条关系：把整条关系的结论写成一张表。数据全部来自语义层在本轮投影上的结果，读一遍就写出来：之后库再怎么变，
// 这份文件不变，它才可以被评审引用。生成的是文本，下载是界面的事。
// CSV 的规则和原来命令行导出的一样：开头的 BOM 让表格软件认出 UTF-8，行尾 CRLF，以 = + - @ 开头的单元格前加一个
// 单引号（表格软件会把它们当公式执行，而标题是用户写的）。

import type { TypeDef } from '../api/types';
import { traceKindOf } from './declare';
import type { Semantics } from './evaluate';

// 一行：一条关系的一端。kind 是 link（被指向的 ← 持有方）、unreferenced、unreached、unset（持有方没写来源）、missing 之一。
export interface ExportRow {
  kind: 'link' | 'unreferenced' | 'unreached' | 'unset' | 'missing';
  // 这一行的主角：link、unreferenced、unreached 是被指向的那一篇，其余是持有方。
  id: string;
  title: string;
  // link 是持有方的编号，missing 是它指向的、找不到的编号。
  other: string;
  // 持有方的生命周期字段取值；被指向的那一头没有。
  state: string;
  // 第六格：主角的类型里没有判断字段时是空的；有则是 true、false、unjudged。
  met: string;
}

export interface ExportInput {
  // 这条关系里指向了找不到的编号的引用：哪一篇、写的什么。断链不在投影的边里，由接口的 missing 给。
  missing: readonly { id: string; ref: string }[];
  // 标题不在投影里（语义不算它），由调用处按编号给。
  titleOf: (id: string) => string;
}

// 表格的行。顺序照原命令行：link（按被指向的那一篇、持有方的顺序）、unreferenced、unreached、unset、missing。
export function exportRows(sem: Semantics, relation: string, input: ExportInput): ExportRow[] {
  const semantics = sem.relationOf(relation);
  const rows: ExportRow[] = [];
  const state = (id: string): string => sem.lifecycleOf(id);
  // 判断的求值：类型里没有判断字段、或者编号找不到时是空的。
  const verdict = (id: string): string => {
    const judgment = sem.judgmentOf(id);
    if (judgment === undefined) return '';
    if (judgment.met === null) return 'unjudged';
    return judgment.met ? 'true' : 'false';
  };
  const holders = sem.holdersOf(relation);
  const listed = new Set<string>();
  for (const doc of sem.projection.docs) {
    const pointing = holders.get(doc.id);
    if (pointing === undefined) continue;
    listed.add(doc.id);
    for (const holder of pointing) {
      rows.push({ kind: 'link', id: doc.id, title: input.titleOf(doc.id), other: holder, state: state(holder), met: verdict(holder) });
    }
  }
  // 投影没覆盖的类型里的目标（关系指向了没启用的类型）排在后面，照边里出现的顺序。
  for (const [target, pointing] of holders) {
    if (listed.has(target)) continue;
    for (const holder of pointing) {
      rows.push({ kind: 'link', id: target, title: input.titleOf(target), other: holder, state: state(holder), met: verdict(holder) });
    }
  }
  // 没有未作废的文档指着它的：没有任务落实的需求。覆盖只有这一个意思，不看 trace。
  for (const id of semantics.unreferenced) rows.push({ kind: 'unreferenced', id, title: input.titleOf(id), other: '', state: '', met: verdict(id) });
  // 关系写在带判断字段的类型上时，被指向的那一头里没到的：准则没有全部满足，或者一条都没有。
  for (const id of semantics.unreached ?? []) rows.push({ kind: 'unreached', id, title: input.titleOf(id), other: '', state: '', met: verdict(id) });
  for (const id of semantics.unsourced) rows.push({ kind: 'unset', id, title: input.titleOf(id), other: '', state: state(id), met: verdict(id) });
  for (const missing of input.missing) {
    rows.push({ kind: 'missing', id: missing.id, title: input.titleOf(missing.id), other: missing.ref, state: state(missing.id), met: verdict(missing.id) });
  }
  return rows;
}

// CSV 的一个单元格。带逗号、引号或换行的用双引号包起来，里面的双引号写成两个。
// 以 = + - @ 开头的先加一个单引号：表格软件会把它们当公式执行，而标题是用户写的。
export function csvCell(text: string): string {
  let out = text;
  if (text !== '' && (text[0] === '=' || text[0] === '+' || text[0] === '-' || text[0] === '@')) out = `'${text}`;
  if (!/[,"\r\n]/.test(out)) return out;
  return `"${out.replace(/"/g, '""')}"`;
}

// Markdown 表格的一个单元格：竖线转义，换行写成 <br>。
export function tableCell(text: string): string {
  let out = '';
  for (const c of text) {
    if (c === '|') out += '\\|';
    else if (c === '\n') out += '<br>';
    else if (c !== '\r') out += c;
  }
  return out;
}

export function exportCsv(rows: readonly ExportRow[]): string {
  // 开头的 BOM：表格软件靠它认出 UTF-8，不然中文标题是乱码。行尾按 RFC 4180 用 CRLF。
  // 一行一项、最后一次接起来：两万条的表逐行往一个字符串上接，每接一次都可能把前面整段复制一遍。
  const lines: string[] = ['\uFEFFkind,id,title,other,state,met'];
  for (const row of rows) {
    lines.push([row.kind, row.id, row.title, row.other, row.state, row.met].map(csvCell).join(','));
  }
  return `${lines.join('\r\n')}\r\n`;
}

export interface MarkdownHead {
  relation: string;
  // 关系算哪一种：derive、depends、affects，没写是 directed。
  kind: string;
  library: string;
  exported: string;
  engine: string;
}

export function exportMarkdown(rows: readonly ExportRow[], head: MarkdownHead): string {
  let out = `# ${tableCell(head.relation)}\n\n`;
  out += `- Library: ${tableCell(head.library)}\n`;
  out += `- Exported: ${head.exported}\n`;
  out += `- Engine: ${tableCell(head.engine)}\n`;
  out += `- Relation: ${tableCell(head.relation)} (${head.kind})\n\n`;
  out += '| Kind | ID | Title | Other | State | Met |\n|---|---|---|---|---|---|\n';
  for (const row of rows) {
    out += `| ${tableCell(row.kind)} | ${tableCell(row.id)} | ${tableCell(row.title)} | ${tableCell(row.other)} | ${tableCell(row.state)} | ${tableCell(row.met)} |\n`;
  }
  return out;
}

export type ExportFormat = 'csv' | 'markdown';

// 一条关系能导出成什么样子：导出对话框按它选。
export interface ExportChoice {
  key: string;
  label: string;
}

// 库里每一条引用字段的关系，“类型.字段”：导出的入口从这里挑，不写死任何一条。
export function exportableRelations(types: readonly TypeDef[]): ExportChoice[] {
  const out: ExportChoice[] = [];
  for (const type of types) {
    for (const field of type.fields) {
      if (field.type !== 'ref' && field.type !== 'refs') continue;
      out.push({ key: `${type.name}.${field.name}`, label: `${type.label} · ${field.label}` });
    }
  }
  return out;
}

// 关系算哪一种，写进 Markdown 的抬头：derive、depends、affects，没写是 directed；两头互相看得见的是 symmetric。
export function exportKindOf(relation: string, types: readonly TypeDef[]): string {
  const dot = relation.indexOf('.');
  const type = types.find((item) => item.name === relation.slice(0, dot));
  const declaration = type?.fields.find((item) => item.name === relation.slice(dot + 1));
  if (declaration === undefined) return 'directed';
  return (type !== undefined && traceKindOf(type, declaration)) || (declaration.symmetric === true ? 'symmetric' : 'directed');
}

// 一条关系的整份导出文本。断链和标题由调用处取来（投影里没有），其余全在本轮的语义结论里。
export function exportText(
  semantics: Semantics,
  relation: string,
  format: ExportFormat,
  input: ExportInput,
  head: MarkdownHead,
): string {
  const rows = exportRows(semantics, relation, input);
  return format === 'csv' ? exportCsv(rows) : exportMarkdown(rows, head);
}
