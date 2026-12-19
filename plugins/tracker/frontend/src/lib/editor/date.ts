// 编辑器的“插入今天的日期”：两块纯逻辑，日期怎么写、快捷键怎么认。插到哪一栏由编辑器决定。

// 当天的日期按本机时区算，写成 YYYY-MM-DD，和日期字段、正文里记事的习惯一个写法。
export function localDate(date = new Date()): string {
  const pad = (value: number) => String(value).padStart(2, '0');
  return `${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())}`;
}

// 快捷键是 Ctrl+; （Mac 上是 ⌘+;），表格软件插入当天日期用的也是它。输入法组字时不响应。
export function isInsertDateKey(event: {
  key: string;
  ctrlKey: boolean;
  metaKey: boolean;
  isComposing: boolean;
}): boolean {
  return !event.isComposing && (event.ctrlKey || event.metaKey) && event.key === ';';
}
