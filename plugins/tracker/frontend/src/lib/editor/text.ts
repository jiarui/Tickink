// 编辑区的按键和文本变换：只作用于栏内的文字，不碰小节的结构。纯逻辑，不认识界面和消息表。
// 变换都吃“整段文字加光标区间”，返回新的文字和新的光标；没什么可做就返回 null，调用方不拦按键。

export interface TextEdit {
  value: string;
  caret: number;
  // 选区的另一端。变换没有动选区时可以不写，和 caret 一样。
  caretEnd?: number;
}

// 修饰键加一个字母的按键：Ctrl/⌘ 都认，Alt 组合不抢（那是界面层的快捷键），输入法组字时不响应。
function isModifierLetter(event: { key: string; ctrlKey: boolean; metaKey: boolean; altKey: boolean; isComposing: boolean }, letter: string): boolean {
  return !event.isComposing && (event.ctrlKey || event.metaKey) && !event.altKey && event.key.toLowerCase() === letter;
}

export function isBoldKey(event: Parameters<typeof isModifierLetter>[0]): boolean {
  return isModifierLetter(event, 'b');
}

export function isItalicKey(event: Parameters<typeof isModifierLetter>[0]): boolean {
  return isModifierLetter(event, 'i');
}

// 用成对的记号包住选中的一段：加粗、倾斜。没有选中就在光标处放一对，光标落在中间。
// 选中段的两头已经是这个记号，或者紧挨着的外面已经包了一层，就不再包：再按一次是往里去，不是加双层。
export function wrapWith(text: string, start: number, end: number, marker: string): TextEdit {
  const selected = text.slice(start, end);
  const before = text.slice(0, start);
  const after = text.slice(end);
  if (selected.length >= marker.length * 2 && selected.startsWith(marker) && selected.endsWith(marker)) {
    const inner = selected.slice(marker.length, selected.length - marker.length);
    return { value: before + inner + after, caret: start, caretEnd: start + inner.length };
  }
  if (before.endsWith(marker) && after.startsWith(marker)) {
    return { value: text, caret: start, caretEnd: end };
  }
  return {
    value: before + marker + selected + marker + after,
    caret: start + marker.length,
    caretEnd: start + marker.length + selected.length,
  };
}

// 回车续列表：光标所在行是列表项，新行带着同样的记号。有序的续下一个号，任务项续成没勾的。
// 一行只剩记号时回车是退出列表：把记号删掉，光标落在行首。不是列表项就返回 null，回车照常换行。
export function continueList(text: string, caret: number): TextEdit | null {
  const lineStart = text.lastIndexOf('\n', caret - 1) + 1;
  const line = text.slice(lineStart, caret);

  const ordered = /^([ \t]*)(\d+)([.)]) (.*)$/.exec(line);
  if (ordered !== null) {
    const [, indent, number, dot, rest] = ordered;
    if (rest === '') return { value: text.slice(0, lineStart) + text.slice(caret), caret: lineStart };
    const next = `${indent}${Number(number) + 1}${dot} `;
    return { value: text.slice(0, caret) + '\n' + next + text.slice(caret), caret: caret + 1 + next.length };
  }

  const bullet = /^([ \t]*)([-*+]) (?:\[([ xX])\] )?(.*)$/.exec(line);
  if (bullet !== null) {
    const [, indent, mark, task, rest] = bullet;
    if (rest === '') return { value: text.slice(0, lineStart) + text.slice(caret), caret: lineStart };
    // 任务项续成没勾的：新的一项还没做。
    const next = task !== undefined ? `${indent}${mark} [ ] ` : `${indent}${mark} `;
    return { value: text.slice(0, caret) + '\n' + next + text.slice(caret), caret: caret + 1 + next.length };
  }
  return null;
}

// 粘进来的是不是一个光秃秃的外站地址：http(s) 开头，中间没有空白。
export function isPlainUrl(text: string): boolean {
  return /^https?:\/\/\S+$/.test(text.trim());
}

// 选中了文字又粘进来一个地址：把选中包成链接。链接文字里带方括号会把链接截断，这种情况不动，
// 让粘贴照常进行。返回 null 时调用方不拦粘贴。
export function linkSelection(text: string, start: number, end: number, url: string): TextEdit | null {
  if (start === end) return null;
  const selected = text.slice(start, end);
  if (selected.includes('[') || selected.includes(']')) return null;
  const value = text.slice(0, start) + `[${selected}](${url})` + text.slice(end);
  return { value, caret: start + selected.length + url.length + 4 };
}
