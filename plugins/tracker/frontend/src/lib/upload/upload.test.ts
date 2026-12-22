import { describe, expect, it } from 'vitest';
import { insertAtCursor, isUploadable, uploadMarkdown, uploadName } from './upload';

describe('upload helpers', () => {
  it('inserts a snippet on its own lines', () => {
    expect(insertAtCursor('abc', 3, 3, '![x](y)')).toEqual({ value: 'abc\n![x](y)', caret: 11 });
    expect(insertAtCursor('abc\n', 4, 4, '![x](y)')).toEqual({ value: 'abc\n![x](y)', caret: 11 });
    expect(insertAtCursor('abc\nxyz', 4, 4, '![x](y)')).toEqual({ value: 'abc\n![x](y)\nxyz', caret: 12 });
  });

  it('replaces the selection', () => {
    expect(insertAtCursor('hello world', 6, 11, 'there')).toEqual({ value: 'hello \nthere', caret: 12 });
  });

  it('names a pasted image by its timestamp', () => {
    const file = new File([new Uint8Array(1)], '');
    expect(uploadName(file, new Date(2026, 11, 5, 9, 8, 7))).toBe('image-20261205-090807.png');
  });

  it('checks the upload whitelist', () => {
    expect(isUploadable(new File([], 'a.png'))).toBe(true);
    expect(isUploadable(new File([], 'a.PDF'))).toBe(true);
    expect(isUploadable(new File([], 'a.exe'))).toBe(false);
    expect(isUploadable(new File([], 'a.svg'))).toBe(false);
  });

  it('turns an uploaded path into an image reference without brackets in the alt', () => {
    expect(uploadMarkdown('截图[1].png', '/files/截图[1].png')).toBe('![截图1.png](/files/截图[1].png)');
  });
});
