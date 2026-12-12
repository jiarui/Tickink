// 和引擎的上传白名单一致（设计文档 13）。最终以引擎的判定为准，前端这份只是少一次往返。
const uploadable = new Set([
  'png',
  'jpg',
  'jpeg',
  'gif',
  'webp',
  'avif',
  'mp3',
  'wav',
  'ogg',
  'm4a',
  'opus',
  'flac',
  'mp4',
  'webm',
  'mov',
  'ogv',
  'pdf',
]);

export const maxUploadBytes = 20 * 1024 * 1024;

export function extensionOf(name: string): string {
  const dot = name.lastIndexOf('.');
  return dot < 0 ? '' : name.slice(dot + 1).toLowerCase();
}

export function isUploadable(file: File): boolean {
  return uploadable.has(extensionOf(file.name));
}

// 剪贴板图片没有文件名，按时间戳命名。
export function uploadName(file: File, now = new Date()): string {
  if (file.name.trim() !== '') return file.name;
  const pad = (value: number) => String(value).padStart(2, '0');
  const stamp =
    String(now.getFullYear()) +
    pad(now.getMonth() + 1) +
    pad(now.getDate()) +
    '-' +
    pad(now.getHours()) +
    pad(now.getMinutes()) +
    pad(now.getSeconds());
  return `image-${stamp}.png`;
}

// 把一段 Markdown 插到光标处，前后各补一个换行（除非已经在行首行尾）。
export function insertAtCursor(
  value: string,
  start: number,
  end: number,
  snippet: string,
): { value: string; caret: number } {
  const before = value.slice(0, start);
  const after = value.slice(end);
  const lead = before === '' || before.endsWith('\n') ? '' : '\n';
  const tail = after === '' || after.startsWith('\n') ? '' : '\n';
  const inserted = lead + snippet + tail;
  return { value: before + inserted + after, caret: before.length + inserted.length };
}
