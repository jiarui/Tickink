import { describe, expect, it } from 'vitest';
import YAML from 'yaml';
import manifest from '../../../../manifest.json';
import type { ExtensionValue, FieldDef, FieldType, TypeDef } from '../api/types';
import { readDeclarations } from '../semantics/declare';
import { implementedViews, parseViews } from './config';

// 种子的视图配置归呈现管，库只保证它是合法的 YAML：这里读每一套种子的原文，用集合页同一个解析器过一遍，
// 默认视图写坏了 npm test 就过不了，不用等打开界面才发现。追溯语义（trace/v1）同理：声明都在类型文件里，
// 用 lib/semantics 读一遍，漏了 semantics 或者写错了声明也在这里报。
// 文件按路径找，新增一套种子、一个集合或类型时不用改这里。插件可以带好几套种子，各在一个目录里，
// 比如 seed 和 seed-do178c；矩阵视图的 link 写在别的类型上，解析时要同一套种子里的全部类型。
const pluginRoot = '../../../../';
const collectionFiles = import.meta.glob<string>('../../../../seed*/*/collection.yaml', {
  query: '?raw',
  import: 'default',
  eager: true,
});
const typeFiles = import.meta.glob<string>('../../../../seed*/types/*.yaml', {
  query: '?raw',
  import: 'default',
  eager: true,
});

interface SeedField {
  type: string;
  required?: boolean;
  label?: unknown;
  values?: string[];
  [key: string]: unknown;
}

interface SeedType {
  label?: unknown;
  fields?: Record<string, SeedField>;
  [key: string]: unknown;
}

// 引擎自己解释的键，照 type_loader 的核心键表；其余的键原样进 extensions 透传，接口下发的形状也是这样。
const coreFieldKeys = new Set(['type', 'required', 'default', 'values', 'labels', 'label', 'of', 'managed', 'symmetric']);
const coreTypeKeys = new Set(['label', 'sections', 'attachments', 'bodyTemplate', 'fields']);

function extensionsOf(record: Record<string, unknown>, core: Set<string>): Record<string, ExtensionValue> {
  return Object.fromEntries(Object.entries(record).filter(([key]) => !core.has(key))) as Record<string, ExtensionValue>;
}

// 显示名在文件里是一个“语言 → 文本”的表，接口按语言解析成一个字符串；这里取中文那一项。
function labelOf(value: unknown, fallback: string): string {
  if (typeof value === 'string') return value;
  if (typeof value === 'object' && value !== null && typeof (value as Record<string, unknown>)['zh-CN'] === 'string') {
    return (value as Record<string, string>)['zh-CN'];
  }
  return fallback;
}

// 一个文件属于哪套种子：路径上插件目录之后、下一个斜杠之前的那一段目录。
function seedOf(path: string): string {
  return path.slice(0, path.indexOf('/', pluginRoot.length) + 1);
}

const seedDirs = [...new Set([...Object.keys(collectionFiles), ...Object.keys(typeFiles)].map(seedOf))].sort();

// 照引擎读类型文件的样子拼一个 TypeDef：核心键各归各位，其余的进 extensions。
function typeNamed(seed: string, name: string): TypeDef {
  const raw = typeFiles[`${seed}types/${name}.yaml`];
  if (raw === undefined) throw new Error(`the seed ${seed} has no type '${name}'`);
  const parsed = YAML.parse(raw) as SeedType;
  const fields: FieldDef[] = Object.entries(parsed.fields ?? {}).map(([field, definition]) => {
    const def: FieldDef = {
      name: field,
      type: definition.type as FieldType,
      required: definition.required === true,
      label: labelOf(definition.label, field),
      extensions: extensionsOf(definition as Record<string, unknown>, coreFieldKeys),
    };
    if (definition.values !== undefined) def.values = definition.values;
    // 文件里写一个类型名也行，引擎读成一项；这里照引擎的做法包成列表。
    if (definition.of !== undefined) def.of = typeof definition.of === 'string' ? [definition.of] : (definition.of as string[]);
    if (definition.default !== undefined) def.default = definition.default;
    if (definition.labels !== undefined) def.labels = definition.labels as Record<string, string>;
    if (definition.managed !== undefined) def.managed = definition.managed as 'created' | 'updated';
    if (definition.symmetric !== undefined) def.symmetric = definition.symmetric === true;
    return def;
  });
  return {
    name,
    label: labelOf(parsed.label, name),
    valid: true,
    issues: [],
    fields,
    file: `${seed}types/${name}.yaml`,
    extensions: extensionsOf(parsed as Record<string, unknown>, coreTypeKeys),
  };
}

function typesOf(seed: string): TypeDef[] {
  const prefix = `${seed}types/`;
  return Object.keys(typeFiles)
    .filter((path) => path.startsWith(prefix))
    .map((path) => path.slice(prefix.length, -'.yaml'.length))
    .map((name) => typeNamed(seed, name));
}

// 清单是暂存和 init 的唯一出处：磁盘上的每一套都得在清单里，清单里的每一套都得有目录。
const seedSpec = (manifest as { seed: string | Record<string, string> }).seed;
const namedSeeds: Record<string, string> = typeof seedSpec === 'string' ? { default: seedSpec } : seedSpec;

const languages = ['zh-CN', 'en'] as const;

describe('the seeds that tickink init copies into a library', () => {
  it('declares exactly the view types this presentation implements', () => {
    expect([...manifest.views].sort()).toEqual([...implementedViews].sort());
  });

  it('lists a directory for every seed set in the manifest, and no directory without one', () => {
    const onDisk = seedDirs.map((dir) => dir.slice(pluginRoot.length, -1)).sort();
    expect(Object.values(namedSeeds).sort()).toEqual(onDisk);
    expect(Object.keys(namedSeeds)).toContain('default');
  });

  describe.each(seedDirs)('%s', (seed) => {
    const types = typesOf(seed);
    const collections = Object.entries(collectionFiles).filter(([path]) => path.startsWith(seed));

    it('is found: at least one collection and one type', () => {
      expect(collections.length).toBeGreaterThan(0);
      expect(types.length).toBeGreaterThan(0);
    });

    // 种子一改，这里就是漏掉 semantics: trace/v1 的地方：没启用的类型上写了 done、dropped、trace 都会被提醒，
    // 关系的另一头没启用也会。一条警告都不许有。
    it('enables trace/v1 on every type and declares the semantics without a single issue', () => {
      for (const type of types) expect(type.extensions?.semantics, `${seed}${type.name}`).toBe('trace/v1');
      const declarations = readDeclarations(types);
      expect(declarations.issues).toEqual([]);
      for (const type of types) expect(declarations.byName.get(type.name)?.enabled, `${seed}${type.name}`).toBe(true);
    });

    it.each(collections)('%s parses into usable views', (_path, raw) => {
      const config = YAML.parse(raw) as { type: string; defaultView?: string; views: { id: string }[] };
      const type = typeNamed(seed, config.type);
      const ids = config.views.map((view) => view.id);
      for (const lang of languages) {
        const parsed = parseViews(config.views, type, implementedViews, lang, types);
        expect(parsed.issues, lang).toEqual([]);
        expect(parsed.views.map((view) => view.id), lang).toEqual(ids);
      }
      // 默认视图得是配置里真有的那一个，不然每次打开都落到第一个视图上。
      if (config.defaultView !== undefined) expect(ids).toContain(config.defaultView);
    });
  });
});
