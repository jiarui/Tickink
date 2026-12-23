import { describe, expect, it } from 'vitest';
import YAML from 'yaml';
import manifest from '../../../../manifest.json';
import type { FieldType, TypeDef } from '../api/types';
import { implementedViews, parseViews } from './config';

// 种子的视图配置归呈现管，tickink check 查不到它：库只保证它是合法的 YAML。这里读种子的原文，
// 用集合页同一个解析器过一遍，默认视图写坏了 npm test 就过不了，不用等打开界面才发现。
// 文件按路径找，新增种子集合或类型时不用改这里。
const collectionFiles = import.meta.glob<string>('../../../../seed/*/collection.yaml', {
  query: '?raw',
  import: 'default',
  eager: true,
});
const typeFiles = import.meta.glob<string>('../../../../seed/types/*.yaml', {
  query: '?raw',
  import: 'default',
  eager: true,
});

interface SeedField {
  type: string;
  values?: string[];
  // 文件里写一个类型名也行，引擎读成一项；这里照引擎的做法包成列表。
  of?: string | string[];
}

interface SeedType {
  fields?: Record<string, SeedField>;
}

// parseViews 只看字段的名称、类型、枚举的取值和引用指向的类型，这里只投影这几样。
function typeNamed(name: string): TypeDef {
  const raw = typeFiles[`../../../../seed/types/${name}.yaml`];
  if (raw === undefined) throw new Error(`the seed has no type '${name}'`);
  const parsed = YAML.parse(raw) as SeedType;
  return {
    name,
    label: name,
    valid: true,
    issues: [],
    fields: Object.entries(parsed.fields ?? {}).map(([field, definition]) => ({
      name: field,
      type: definition.type as FieldType,
      required: false,
      label: field,
      values: definition.values ?? [],
      of: definition.of === undefined ? undefined : typeof definition.of === 'string' ? [definition.of] : definition.of,
    })),
  };
}

const seedTypeNames = Object.keys(typeFiles).map((path) => path.slice(path.lastIndexOf('/') + 1, -'.yaml'.length));
// 矩阵视图的 link 写在别的类型上：解析时要全部的类型。
const seedTypes = seedTypeNames.map(typeNamed);

const languages = ['zh-CN', 'en'] as const;

describe('the seed that tickink init copies into a library', () => {
  it('declares exactly the view types this presentation implements', () => {
    expect([...manifest.views].sort()).toEqual([...implementedViews].sort());
  });

  it('is found: at least one collection and one type', () => {
    expect(Object.keys(collectionFiles).length).toBeGreaterThan(0);
    expect(Object.keys(typeFiles).length).toBeGreaterThan(0);
  });

  it.each(Object.entries(collectionFiles))('%s parses into usable views', (_path, raw) => {
    const config = YAML.parse(raw) as { type: string; defaultView?: string; views: { id: string }[] };
    const type = typeNamed(config.type);
    const ids = config.views.map((view) => view.id);
    for (const lang of languages) {
      const parsed = parseViews(config.views, type, implementedViews, lang, seedTypes);
      expect(parsed.issues, lang).toEqual([]);
      expect(parsed.views.map((view) => view.id), lang).toEqual(ids);
    }
    // 默认视图得是配置里真有的那一个，不然每次打开都落到第一个视图上。
    if (config.defaultView !== undefined) expect(ids).toContain(config.defaultView);
  });
});
