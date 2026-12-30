import { describe, expect, it } from 'vitest';
import type { ExtensionValue, FieldDef, FieldType, TypeDef } from '../api/types';
import { declaredSections } from './declared';
import { removeSection, splitBody, withDeclared } from './sections';

const common = ['目的与范围', '工具与环境'];

function fieldOf(name: string, type: FieldType): FieldDef {
  return { name, type, required: false, label: name, extensions: {} };
}

function typeOf(sectionsBy: unknown, fields: FieldDef[] = [fieldOf('kind', 'enum'), fieldOf('note', 'string')]): TypeDef {
  return {
    name: 'plan',
    label: '计划',
    valid: true,
    issues: [],
    fields,
    sections: common,
    extensions: sectionsBy === undefined ? {} : { sectionsBy: sectionsBy as ExtensionValue },
  };
}

const byKind = { field: 'kind', values: { psac: ['系统概述', '审定考虑'], sdp: ['标准', '开发环境'] } };

describe('declaredSections', () => {
  it('gives the common sections when the type does not vary them', () => {
    expect(declaredSections(typeOf(undefined), { kind: 'psac' })).toEqual(common);
    expect(declaredSections(null, {})).toEqual([]);
  });

  it('gives the list written for the document’s own value, in place of the common ones', () => {
    const type = typeOf(byKind);
    expect(declaredSections(type, { kind: 'psac' })).toEqual(['系统概述', '审定考虑']);
    expect(declaredSections(type, { kind: 'sdp' })).toEqual(['标准', '开发环境']);
  });

  it('falls back to the common sections while the document has no value to go by', () => {
    const type = typeOf(byKind);
    expect(declaredSections(type, {})).toEqual(common);
    expect(declaredSections(type, { kind: null })).toEqual(common);
    expect(declaredSections(type, { kind: '' })).toEqual(common);
    expect(declaredSections(type, { kind: ['psac'] })).toEqual(common);
    expect(declaredSections(type, { note: 'psac' })).toEqual(common);
  });

  it('falls back when the value has no list of its own', () => {
    expect(declaredSections(typeOf(byKind), { kind: 'svp' })).toEqual(common);
    expect(declaredSections(typeOf({ field: 'kind', values: { psac: '系统概述' } }), { kind: 'psac' })).toEqual(common);
    expect(declaredSections(typeOf({ field: 'kind' }), { kind: 'psac' })).toEqual(common);
  });

  it('is inert when the declaration is written wrong', () => {
    const field = { kind: 'psac' };
    expect(declaredSections(typeOf('kind', [fieldOf('kind', 'enum')]), field)).toEqual(common);
    expect(declaredSections(typeOf({ field: 1, values: byKind.values }), field)).toEqual(common);
    expect(declaredSections(typeOf({ field: 'missing', values: byKind.values }), field)).toEqual(common);
    expect(declaredSections(typeOf({ field: 'note', values: byKind.values }), { note: 'psac' })).toEqual(common);
    expect(declaredSections(typeOf({ values: byKind.values }), field)).toEqual(common);
    expect(declaredSections(typeOf({ field: 'kind', values: 'psac' }), field)).toEqual(common);
  });

  it('keeps only the string items of the list it picked', () => {
    const type = typeOf({ field: 'kind', values: { psac: ['系统概述', 3, null, ['x'], '审定考虑'] } });
    expect(declaredSections(type, { kind: 'psac' })).toEqual(['系统概述', '审定考虑']);
  });

  it('drives the empty sections and the protection from removal with one list', () => {
    const declared = declaredSections(typeOf(byKind), { kind: 'sdp' });
    const body = '## 标的\n\n写了一些。\n\n## 目的与范围\n\n通用小节里写了字。\n';
    const sections = withDeclared(splitBody(body), declared);
    expect(sections.map((section) => section.title)).toEqual([null, '标的', '目的与范围', '标准', '开发环境']);
    // 挑出来的那一份是声明的：删掉只清空；通用那一份不再是声明的，整栏删得掉。
    const kept = removeSection(sections, 3, declared);
    expect(kept.length).toBe(sections.length);
    expect(kept[3]).toMatchObject({ title: '标准', head: '', raw: '' });
    expect(removeSection(sections, 2, declared).map((section) => section.title)).toEqual([null, '标的', '标准', '开发环境']);
  });
});
