// 在浏览器里把一段文本存成文件：Blob 加一个临时的 <a download>。导出的表格从这里落地；语义层只管生成文本。

// 文件名里不能有的字符（Windows 和 POSIX 都算）：换掉。关系写成“类型.字段”，点也换掉，免得和扩展名混。
function safeName(text: string): string {
  return text.replace(/[\\/:*?"<>|\s.]+/g, '-');
}

function pad(n: number): string {
  return n < 10 ? `0${n}` : String(n);
}

// 导出文件的名字：<关系>-<日期>.<扩展名>，日期按本地日历。
export function exportFileName(relation: string, extension: string, date = new Date()): string {
  const stamp = `${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())}`;
  return `${safeName(relation)}-${stamp}.${extension}`;
}

export function downloadText(name: string, text: string, mime: string): void {
  const url = URL.createObjectURL(new Blob([text], { type: mime }));
  const anchor = document.createElement('a');
  anchor.href = url;
  anchor.download = name;
  anchor.rel = 'noopener';
  document.body.append(anchor);
  anchor.click();
  anchor.remove();
  // 点击已经把下载交给了浏览器，这份地址随后就能放掉。
  URL.revokeObjectURL(url);
}
