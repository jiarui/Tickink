import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import { focusFieldOf, formFields, lacksValue, placeholderFields, placeholderTextOf } from './create';

const field = (name: string, extra: Partial<FieldDef> = {}): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});

const localizedTitle = { 'zh-CN': '无标题', en: 'Untitled' };

// 种子里的任务：标题有占位值，新建的草稿打开之后焦点落在标题上。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    field('title', { required: true, extensions: { placeholder: localizedTitle, focus: true } }),
    field('state', { type: 'enum', values: ['todo', 'done'], default: 'todo' }),
    field('due', { type: 'date' }),
    field('assignee', { type: 'strings' }),
    field('milestone', { type: 'ref', of: ['milestone'] }),
    field('created', { type: 'datetime', managed: 'created' }),
  ],
};

// 种子里的里程碑：多半是在任务里就地新建的，标题和目标日期都要问。
const milestone: TypeDef = {
  ...task,
  name: 'milestone',
  label: 'Milestone',
  fields: [
    field('title', { required: true, extensions: { placeholder: localizedTitle, focus: true, ask: true } }),
    field('due', { type: 'date', extensions: { ask: true } }),
    field('created', { type: 'datetime', managed: 'created' }),
  ],
};

const names = (fields: FieldDef[]) => fields.map((item) => item.name);

describe('placeholderTextOf', () => {
  it('resolves a localized mapping by exact language first and then English', () => {
    const title = field('title', { required: true, extensions: { placeholder: localizedTitle } });
    expect(placeholderTextOf(title, 'zh-CN')).toBe('无标题');
    expect(placeholderTextOf(title, 'en')).toBe('Untitled');
    // 只精确匹配键：zh 不会落到 zh-CN，而是退回 en。
    expect(placeholderTextOf(title, 'zh')).toBe('Untitled');
    expect(placeholderTextOf(title, 'fr')).toBe('Untitled');
  });

  it('skips empty or non-string entries in the mapping', () => {
    const title = field('title', {
      required: true,
      extensions: { placeholder: { 'zh-CN': '', fr: 42, en: 'Untitled' } },
    });
    expect(placeholderTextOf(title, 'zh-CN')).toBe('Untitled');
    expect(placeholderTextOf(title, 'fr')).toBe('Untitled');
    expect(placeholderTextOf({ ...title, extensions: { placeholder: { fr: 42, en: '' } } }, 'fr')).toBeUndefined();
  });

  it('uses a non-empty string directly and rejects empty or invalid values', () => {
    expect(placeholderTextOf(field('title', { required: true, extensions: { placeholder: '草稿' } }), 'en')).toBe('草稿');
    for (const value of ['', 7, true, null, ['草稿']]) {
      expect(placeholderTextOf(field('title', { required: true, extensions: { placeholder: value } }), 'en')).toBeUndefined();
    }
    expect(placeholderTextOf(field('title', { required: true, extensions: {} }), 'en')).toBeUndefined();
  });

  it('ignores placeholder on non-string or non-required fields', () => {
    expect(placeholderTextOf(field('title', { required: false, extensions: { placeholder: '草稿' } }), 'zh-CN')).toBeUndefined();
    expect(
      placeholderTextOf(field('kind', { type: 'enum', required: true, extensions: { placeholder: '草稿' } }), 'zh-CN'),
    ).toBeUndefined();
  });
});

describe('values filled without asking', () => {
  it('fills the declared placeholder of a required field the form does not ask', () => {
    expect(placeholderFields(task, {}, 'zh-CN')).toEqual({ title: '无标题' });
    expect(placeholderFields(task, {}, 'en')).toEqual({ title: 'Untitled' });
  });

  it('leaves values it was given alone', () => {
    expect(placeholderFields(task, { state: 'doing' }, 'zh-CN')).toEqual({ title: '无标题' });
    expect(placeholderFields(task, { title: '写好了' }, 'zh-CN')).toEqual({});
  });

  it('never invents a placeholder', () => {
    const bare: TypeDef = { ...task, fields: [field('title', { required: true })] };
    expect(placeholderFields(bare, {}, 'zh-CN')).toEqual({});
    expect(names(formFields(bare, {}, 'zh-CN'))).toEqual(['title']);
    expect(lacksValue(bare.fields[0], {}, 'zh-CN')).toBe(true);
  });

  it('treats a placeholder resolved for the requested language as filling the required value', () => {
    const localized = bareField();
    expect(lacksValue(localized, {}, 'zh-CN')).toBe(false);
    expect(lacksValue(localized, { title: '' }, 'zh-CN')).toBe(false);
    const withoutEnglish = field('title', {
      required: true,
      extensions: { placeholder: { fr: 'Sans titre' } },
    });
    expect(lacksValue(withoutEnglish, {}, 'zh-CN')).toBe(true);
    expect(lacksValue(withoutEnglish, {}, 'fr')).toBe(false);
  });

  it('ignores defaults and managed fields', () => {
    const defaulted: TypeDef = {
      ...task,
      fields: [field('size', { type: 'enum', values: ['s', 'l'], required: true, default: 's' })],
    };
    expect(formFields(defaulted, {}, 'zh-CN')).toEqual([]);

    const managed: TypeDef = {
      ...task,
      fields: [{ ...task.fields[5], required: true, extensions: { ask: true, placeholder: '自动生成' } }],
    };
    expect(formFields(managed, {}, 'zh-CN')).toEqual([]);
    expect(placeholderFields(managed, {}, 'zh-CN')).toEqual({});
  });

  it('does nothing when the type is unknown', () => {
    expect(placeholderFields(null, {}, 'zh-CN')).toEqual({});
    expect(formFields(null, {}, 'zh-CN')).toEqual([]);
    expect(focusFieldOf(null)).toBeNull();
  });
});

function bareField(): FieldDef {
  return field('title', { required: true, extensions: { placeholder: localizedTitle } });
}

describe('the form for new documents', () => {
  it('asks the declared ask fields, plus the required fields that still lack a value', () => {
    expect(names(formFields(milestone, {}, 'zh-CN'))).toEqual(['title', 'due']);

    const picky: TypeDef = { ...milestone, fields: [...milestone.fields, field('owner', { type: 'ref', required: true })] };
    expect(names(formFields(picky, {}, 'zh-CN'))).toEqual(['title', 'due', 'owner']);
    expect(names(formFields(picky, { owner: 'T-0001' }, 'zh-CN'))).toEqual(['title', 'due']);
  });

  it('keeps asking an ask field even when a value was given, so the form shows it pre-filled', () => {
    expect(names(formFields(milestone, { due: '2026-12-20' }, 'zh-CN'))).toEqual(['title', 'due']);
  });

  it('asks nothing when ask is false or not a boolean', () => {
    const quiet: TypeDef = {
      ...milestone,
      fields: [
        field('a', { extensions: { ask: false } }),
        field('b', { extensions: { ask: 'yes' } }),
        field('c', { extensions: { ask: 1 } }),
      ],
    };
    expect(formFields(quiet, {}, 'zh-CN')).toEqual([]);
  });

  it('asks nothing that the type did not declare', () => {
    expect(formFields(task, {}, 'zh-CN')).toEqual([]);
  });
});

describe('the focus when a draft opens', () => {
  it('goes to the one field that declared focus', () => {
    expect(focusFieldOf(task)).toBe('title');
    expect(focusFieldOf(milestone)).toBe('title');
  });

  it('takes the first non-managed focus declaration when several declare it', () => {
    const several: TypeDef = {
      ...task,
      fields: [
        field('managed', { extensions: { focus: true }, managed: 'created' }),
        field('notBool', { extensions: { focus: 'yes' } }),
        field('first', { extensions: { focus: true } }),
        field('second', { extensions: { focus: true } }),
      ],
    };
    expect(focusFieldOf(several)).toBe('first');
  });

  it('stays put when no field declared it', () => {
    expect(focusFieldOf({ ...task, fields: [field('title', { required: true })] })).toBeNull();
  });
});
