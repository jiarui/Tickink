// 正文按顶层二级标题分栏：切分、拼回，以及加、改名、删除。纯逻辑，不认识界面和消息表。
//
// 文件还是普通的 Markdown，这里不改变它的写法：没动过的栏按原文逐字节拼回去，动过的栏只重排自己那一段。
// 哪一行是二级标题按 CommonMark 的 ATX 写法扫行判断，代码围栏里的不算。和引擎的渲染相比有几处偏差
// （列表项里缩进写的 `##`、文字下加 `---` 的写法）。

export interface Section {
  // 栏的标签：标题行里 `##` 后面的文字，去掉收尾的 # 和首尾空白。第一栏（第一个二级标题之前的内容）是 null。
  title: string | null;
  // 写回文件时原样放回的标题行，连同它的换行。第一栏和类型声明了、还没写进文件的栏是空串。
  head: string;
  // 标题行到下一个标题行（或正文末尾）之间的原文，含首尾的空行。
  raw: string;
}

// 最多缩进 3 格，`##` 后面是空白或行尾：`###` 是更深的小节，`##x` 在默认的 md4c 标志下不是标题。
const heading = /^ {0,3}##(?:[ \t]|$)/;
const fence = /^ {0,3}(`{3,}|~{3,})(.*)$/;

export function splitBody(body: string): Section[] {
  // 顶层二级标题每一行的起点。按偏移量切，不把正文拆成行再拼回去：CRLF 要留在切片里。
  const starts: number[] = [];
  let open: { char: string; length: number } | null = null;
  for (let at = 0; at < body.length; ) {
    const newline = body.indexOf('\n', at);
    const line = body.slice(at, newline < 0 ? body.length : newline).replace(/\r$/, '');
    const mark = fence.exec(line);
    if (open === null) {
      // 反引号围栏的说明文字里不能再有反引号，否则这一行不是围栏。
      if (mark !== null && !(mark[1].startsWith('`') && mark[2].includes('`'))) {
        open = { char: mark[1][0], length: mark[1].length };
      } else if (heading.test(line)) {
        starts.push(at);
      }
    } else if (mark !== null && mark[2].trim() === '' && mark[1][0] === open.char && mark[1].length >= open.length) {
      open = null;
    }
    at = newline < 0 ? body.length : newline + 1;
  }

  const out: Section[] = [];
  const bounds = [0, ...starts, body.length];
  for (let index = 0; index + 1 < bounds.length; index += 1) {
    const chunk = body.slice(bounds[index], bounds[index + 1]);
    if (index === 0) {
      out.push({ title: null, head: '', raw: chunk });
      continue;
    }
    const newline = chunk.indexOf('\n');
    const headEnd = newline < 0 ? chunk.length : newline + 1;
    const head = chunk.slice(0, headEnd);
    out.push({ title: titleOfHeading(head), head, raw: chunk.slice(headEnd) });
  }
  return out;
}

export function titleOfHeading(line: string): string {
  const rest = line.replace(/^ {0,3}##/, '').replace(/\s+$/, '');
  // 收尾的 # 前面得有空白才算收尾：`## C#` 的 # 是标题的一部分。
  const closing = /^([\s\S]*\s)#+$/.exec(rest);
  return (closing === null ? rest : closing[1]).trim();
}

// 文本框里显示的文字：LF，去掉首尾的空行。中间的缩进和空行原样保留。
export function sectionText(section: Section): string {
  return section.raw
    .replace(/\r\n?/g, '\n')
    .replace(/^(?:[ \t]*\n)+/, '')
    .replace(/(?:\n[ \t]*)+$/, '');
}

export function assemble(sections: Section[]): string {
  return sections.map((section) => section.head + section.raw).join('');
}

export function hasText(section: Section): boolean {
  return section.raw.trim() !== '';
}

// 写进文件过的栏才有标题行可删、可改名；类型声明的空栏和第一栏没有。
export function inFile(section: Section): boolean {
  return section.head !== '';
}

// 第一栏只在有内容时显示；文档一个小节都没有时也显示，否则没处落笔。
export function showsIntro(sections: Section[]): boolean {
  const first = sections[0];
  return first !== undefined && (hasText(first) || sections.length === 1);
}

export function allBlank(sections: Section[]): boolean {
  return sections.every((section) => !hasText(section));
}

// 类型声明了、文件里还没有的小节补成空栏，排在文件里已有的小节之后。
export function withDeclared(sections: Section[], declared: readonly string[]): Section[] {
  const present = new Set(sections.map((section) => section.title));
  const missing: Section[] = [];
  for (const title of declared) {
    if (title.trim() === '' || present.has(title)) continue;
    present.add(title);
    missing.push({ title, head: '', raw: '' });
  }
  return missing.length === 0 ? sections : [...sections, ...missing];
}

// 这段文字最后一次换行的写法。没有换行时退回 LF：保存时引擎会按文件的主导行尾归一。
function lineEnding(text: string): string {
  const newline = text.lastIndexOf('\n');
  if (newline < 0) return '\n';
  return newline > 0 && text[newline - 1] === '\r' ? '\r\n' : '\n';
}

// 后面还有写进文件的栏吗。决定这一栏改过之后结尾留不留换行。
function lastInFile(sections: Section[], index: number): boolean {
  for (let at = index + 1; at < sections.length; at += 1) {
    if (sections[at].head !== '' || hasText(sections[at])) return false;
  }
  return true;
}

// 动过的栏按这个规矩重排：标题后空一行，下一栏的标题前空一行；最后一栏保留原来结尾的换行。
// 标题行自己带着换行，所以“空一行”在切片的开头只是一个换行，结尾要两个。
function respaced(section: Section, text: string, last: boolean): string {
  if (text === '') return '';
  const blank = /^(?:[ \t]*\r?\n)*/.exec(section.raw);
  const lead = section.title === null ? '' : blank?.[0] || '\n';
  // 结尾的空行从换行开始算，和 sectionText 去掉尾部空行的范围一致：最后一行自己的尾随空格属于文字，要留在文字里。
  // 连它一起算进结尾的话，改完的文字后面会多出那些空格，手打时看不出来，在光标处插入东西时就露出来了。
  const ending = /(?:\r?\n[ \t]*)+$/.exec(section.raw);
  const tail = !last ? '\n\n' : ending !== null ? ending[0] : hasText(section) ? '' : '\n';
  return lead + text + tail;
}

// 刚写进正文的小节前面要隔一个空行：往回找最近一个有内容的栏，它的结尾不够就补。
function separateBefore(sections: Section[], index: number): void {
  for (let at = index - 1; at >= 0; at -= 1) {
    const previous = sections[at];
    if (previous.head === '' && !hasText(previous)) continue;
    const endings = /(?:[ \t]*\r?\n)+$/.exec(previous.raw);
    const count = endings === null ? 0 : (endings[0].match(/\n/g) ?? []).length;
    if (count < 2) {
      const eol = lineEnding(previous.head !== '' ? previous.head : previous.raw);
      sections[at] = { ...previous, raw: previous.raw + eol.repeat(2 - count) };
    }
    return;
  }
}

// 改一栏的文字。没变就返回原来的数组；类型声明的空栏第一次有字时，它就在这个位置写进正文，不挪动。
export function setSectionText(sections: Section[], index: number, text: string): Section[] {
  const current = sections[index];
  if (text === sectionText(current)) return sections;
  const next = sections.slice();
  const head = current.title !== null && current.head === '' && text !== '' ? `## ${current.title}\n` : current.head;
  next[index] = { ...current, head, raw: respaced(current, text, lastInFile(next, index)) };
  if (head !== current.head) separateBefore(next, index);
  return next;
}

export function addSection(sections: Section[], title: string): Section[] {
  const next: Section[] = [...sections, { title, head: `## ${title}\n`, raw: '' }];
  separateBefore(next, next.length - 1);
  return next;
}

export function renameSection(sections: Section[], index: number, title: string): Section[] {
  const current = sections[index];
  if (current.title === null) return sections;
  // 沿用原来标题行的行尾；标题是文件最后一行、后面没有换行时也照样不加。
  const eol = current.head.includes('\n') ? lineEnding(current.head) : '';
  const next = sections.slice();
  next[index] = { ...current, title, head: current.head === '' ? '' : `## ${title}${eol}` };
  return next;
}

// 类型声明的小节删不掉，只清掉内容，留一个空栏在原处；别的小节整栏去掉。
export function removeSection(sections: Section[], index: number, declared: readonly string[]): Section[] {
  const current = sections[index];
  if (current.title === null) return sections;
  if (!declared.includes(current.title)) return sections.filter((_, at) => at !== index);
  const next = sections.slice();
  next[index] = { title: current.title, head: '', raw: '' };
  return next;
}
