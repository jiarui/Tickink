import { describe, expect, it } from 'vitest';
import type { Section } from './sections';
import {
  addSection,
  allBlank,
  assemble,
  hasText,
  inFile,
  removeSection,
  renameSection,
  sectionText,
  setSectionText,
  showsIntro,
  splitBody,
  titleOfHeading,
  withDeclared,
} from './sections';

const intro = (raw: string): Section => ({ title: null, head: '', raw });
const part = (title: string, head: string, raw: string): Section => ({ title, head, raw });
const titles = (sections: Section[]): (string | null)[] => sections.map((section) => section.title);
const texts = (sections: Section[]): string[] => sections.map(sectionText);

// 形态各异的正文：切开后原样拼回去必须逐字节相同。
const samples = [
  '',
  '\n\n\n',
  'just text\n',
  'no trailing newline',
  'intro\n\n## A\n\na\n\n## B\n\nb\n',
  'a\r\n\r\n## A\r\n\r\nb\r\n',
  '## A\n## B\n\n## C',
  '## 标题 ##  \r\n正文\r\n',
  '```md\n## in a fence\n```\n\n## B\n',
  '---\nsetext underlined\n---\n\n## B\n',
  '   ## indented three\n\n- item\n  ## in a list item\n',
];

describe('splitting a body at level-2 headings', () => {
  it('is one untitled section when there is no heading', () => {
    expect(splitBody('')).toEqual([intro('')]);
    expect(splitBody('just text\nmore\n')).toEqual([intro('just text\nmore\n')]);
  });

  it('splits at top-level headings and keeps each heading line verbatim', () => {
    const body = 'intro\n\n## 描述\n\n内容一\n\n## 验收标准 ##\n- [ ] 一\n';
    expect(splitBody(body)).toEqual([
      intro('intro\n\n'),
      part('描述', '## 描述\n', '\n内容一\n\n'),
      part('验收标准', '## 验收标准 ##\n', '- [ ] 一\n'),
    ]);
  });

  it('gives an empty first section when the body starts with a heading', () => {
    expect(splitBody('## A\n\nx')).toEqual([intro(''), part('A', '## A\n', '\nx')]);
  });

  it('handles headings that touch each other or end the file without a newline', () => {
    expect(splitBody('## A\n## B\n\n## C')).toEqual([
      intro(''),
      part('A', '## A\n', ''),
      part('B', '## B\n', '\n'),
      part('C', '## C', ''),
    ]);
  });

  it('keeps CRLF inside the slices', () => {
    expect(splitBody('a\r\n\r\n## A\r\n\r\nb\r\n')).toEqual([intro('a\r\n\r\n'), part('A', '## A\r\n', '\r\nb\r\n')]);
  });

  it('leaves fenced code, deeper headings and non-headings alone', () => {
    const body = [
      '## A',
      '',
      '```md',
      '## in a fence',
      '```js is not a closing fence',
      '```',
      '',
      '### deeper',
      '',
      '##x',
      '',
      '~~~',
      '## in tildes',
      '```',
      '~~~',
      '',
      '   ## B',
      'x',
    ].join('\n');
    const sections = splitBody(body);
    expect(titles(sections)).toEqual([null, 'A', 'B']);
    expect(sections[2].raw).toBe('x');
  });

  it('reads the title without the hashes and the surrounding space', () => {
    expect(titleOfHeading('## C#\n')).toBe('C#');
    expect(titleOfHeading('##  标题  ##  \r\n')).toBe('标题');
    expect(titleOfHeading('##\n')).toBe('');
    expect(titleOfHeading('## ##\n')).toBe('');
    expect(titleOfHeading('## ##x\n')).toBe('##x');
  });
});

describe('assembling the body back', () => {
  it('reproduces the body byte for byte when nothing was touched', () => {
    for (const sample of samples) {
      expect(assemble(splitBody(sample))).toBe(sample);
    }
  });

  it('leaves the other slices untouched and respaces only the edited one', () => {
    const sections = splitBody('intro\n\n## A\nx\n## B\n\ny\n');
    const next = setSectionText(sections, 1, 'z');
    expect(next[0]).toBe(sections[0]);
    expect(next[2]).toBe(sections[2]);
    expect(next[1].head).toBe('## A\n');
    expect(assemble(next)).toBe('intro\n\n## A\n\nz\n\n## B\n\ny\n');
  });

  it('keeps the ending of the last section', () => {
    expect(assemble(setSectionText(splitBody('## A\nx'), 1, 'x2'))).toBe('## A\n\nx2');
    expect(assemble(setSectionText(splitBody('## A\n\nx\r\n'), 1, 'y'))).toBe('## A\n\ny\r\n');
    expect(assemble(setSectionText(splitBody('text\n\n'), 0, ''))).toBe('');
    expect(assemble(setSectionText(splitBody('## A\n\nx\n'), 1, ''))).toBe('## A\n');
    // 最后一行自己的尾随空格属于文字，不跟着结尾的换行走：设成什么文字，读出来就是什么文字。
    expect(assemble(setSectionText(splitBody('## A\n\nx \n'), 1, 'x2'))).toBe('## A\n\nx2\n');
    expect(assemble(setSectionText(splitBody('## A\n\nx \r\n'), 1, 'x2'))).toBe('## A\n\nx2\r\n');
    expect(texts(setSectionText(splitBody('## A\n\n- \n'), 1, '- 2026-12-19'))).toEqual(['', '- 2026-12-19']);
  });

  it('returns the same array when the text did not change', () => {
    const sections = splitBody('intro\n\n## A\n\nx\n');
    expect(setSectionText(sections, 1, 'x')).toBe(sections);
    expect(setSectionText(sections, 0, 'intro')).toBe(sections);
  });

  it('shows text without the blank edges and with LF endings', () => {
    expect(texts(splitBody('a\r\n\r\n## A\r\n\r\n  code\r\n\r\n'))).toEqual(['a', '  code']);
  });
});

describe('sections the type declares', () => {
  it('adds the missing ones as empty boxes after the ones in the file', () => {
    const sections = withDeclared(splitBody('intro\n\n## 验收标准\n\n- a\n'), ['描述', '验收标准', '讨论', '讨论', ' ']);
    expect(titles(sections)).toEqual([null, '验收标准', '描述', '讨论']);
    expect(assemble(sections)).toBe('intro\n\n## 验收标准\n\n- a\n');
  });

  it('writes a declared box into the body where it stands, the first time it gets text', () => {
    let sections = withDeclared(splitBody(''), ['描述', '验收标准']);
    sections = setSectionText(sections, 2, '- [ ] 一');
    expect(assemble(sections)).toBe('## 验收标准\n\n- [ ] 一\n');

    // 先写验收标准、再写描述：描述仍在它原来的位置，文件里的顺序和界面上的一样。
    sections = setSectionText(sections, 1, '描述文字');
    expect(titles(sections)).toEqual([null, '描述', '验收标准']);
    expect(assemble(sections)).toBe('## 描述\n\n描述文字\n\n## 验收标准\n\n- [ ] 一\n');
  });

  it('separates a newly written box from the text before it', () => {
    let sections = withDeclared(splitBody(''), ['描述', '验收标准']);
    sections = setSectionText(sections, 1, '描述文字');
    sections = setSectionText(sections, 2, '- [ ] 一');
    expect(assemble(sections)).toBe('## 描述\n\n描述文字\n\n## 验收标准\n\n- [ ] 一\n');
  });

  it('keeps a declared box empty in place when its section is removed', () => {
    const sections = splitBody('## 描述\n\nd\n\n## 备注\n\nn\n');
    const next = removeSection(sections, 1, ['描述', '验收标准']);
    expect(titles(next)).toEqual([null, '描述', '备注']);
    expect(assemble(next)).toBe('## 备注\n\nn\n');
  });

  it('drops an undeclared section entirely', () => {
    const next = removeSection(splitBody('## A\n\na\n\n## B\n\nb\n'), 1, []);
    expect(titles(next)).toEqual([null, 'B']);
    expect(assemble(next)).toBe('## B\n\nb\n');
  });
});

describe('adding and renaming sections', () => {
  it('adds a section at the end with a blank line before its heading', () => {
    expect(assemble(addSection(splitBody('text'), '备注'))).toBe('text\n\n## 备注\n');
    expect(assemble(addSection(splitBody(''), '备注'))).toBe('## 备注\n');
    expect(assemble(addSection(splitBody('a\n\n'), '备注'))).toBe('a\n\n## 备注\n');
  });

  it('renames a section and keeps the line ending of its heading', () => {
    const sections = splitBody('a\r\n\r\n## 旧名\r\n\r\nx\r\n');
    expect(assemble(renameSection(sections, 1, '新名'))).toBe('a\r\n\r\n## 新名\r\n\r\nx\r\n');
    expect(assemble(renameSection(splitBody('## 旧名'), 1, '新名'))).toBe('## 新名');
  });

  it('leaves the first section alone for rename and removal', () => {
    const sections = splitBody('intro\n\n## A\n');
    expect(renameSection(sections, 0, 'x')).toBe(sections);
    expect(removeSection(sections, 0, [])).toBe(sections);
  });
});

describe('boxes the editor shows', () => {
  it('shows the first section only when it has text or nothing else exists', () => {
    expect(showsIntro(splitBody(''))).toBe(true);
    expect(showsIntro(splitBody('text\n\n## A\n'))).toBe(true);
    expect(showsIntro(splitBody('## A\n'))).toBe(false);
    expect(showsIntro(withDeclared(splitBody('## A\n'), ['B']))).toBe(false);
  });

  it('knows which boxes are in the file and whether anything is written', () => {
    const sections = withDeclared(splitBody('## A\n\nx\n'), ['B']);
    expect(sections.map(inFile)).toEqual([false, true, false]);
    expect(hasText(sections[1])).toBe(true);
    expect(allBlank(sections)).toBe(false);
    expect(allBlank(withDeclared(splitBody('## A\n\n## B\n'), ['C']))).toBe(true);
  });
});
