import { describe, expect, it } from 'vitest';
import YAML from 'yaml';
import manifest from '../../../../manifest.json';
import type { FieldType, TypeDef } from '../api/types';
import { implementedViews, parseViews } from './config';

// 种子的视图配置归呈现管，tickink check 查不到它：库只保证它是合法的 YAML。这里读每一套种子的原文，
// 用集合页同一个解析器过一遍，默认视图写坏了 npm test 就过不了，不用等打开界面才发现。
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
  values?: string[];
  done?: string[];
  dropped?: string[];
  // 文件里写一个类型名也行，引擎读成一项；这里照引擎的做法包成列表。
  of?: string | string[];
}

interface SeedType {
  fields?: Record<string, SeedField>;
}

// 一个文件属于哪套种子：路径上插件目录之后、下一个斜杠之前的那一段目录。
function seedOf(path: string): string {
  return path.slice(0, path.indexOf('/', pluginRoot.length) + 1);
}

const seedDirs = [...new Set([...Object.keys(collectionFiles), ...Object.keys(typeFiles)].map(seedOf))].sort();

function typeNamed(seed: string, name: string): TypeDef {
  const raw = typeFiles[`${seed}types/${name}.yaml`];
  if (raw === undefined) throw new Error(`the seed ${seed} has no type '${name}'`);
  const parsed = YAML.parse(raw) as SeedType;
  const definitions = Object.entries(parsed.fields ?? {});
  // 生命周期字段照引擎的规矩推：写了 dropped 的那个枚举字段，没人写 dropped 时唯一写了 done 的那个，
  // 都没写时仅有的那个枚举字段。
  const enums = definitions.filter(([, definition]) => definition.type === 'enum');
  const lifecycle =
    enums.find(([, definition]) => definition.dropped !== undefined) ??
    (enums.filter(([, definition]) => definition.done !== undefined).length === 1
      ? enums.find(([, definition]) => definition.done !== undefined)
      : enums.length === 1
        ? enums[0]
        : undefined);
  return {
    name,
    label: name,
    valid: true,
    issues: [],
    fields: definitions.map(([field, definition]) => ({
      name: field,
      type: definition.type as FieldType,
      required: false,
      label: field,
      role: lifecycle !== undefined && lifecycle[0] === field ? ('lifecycle' as const) : undefined,
      values: definition.values ?? [],
      done: definition.done,
      dropped: definition.dropped,
      of: definition.of === undefined ? undefined : typeof definition.of === 'string' ? [definition.of] : definition.of,
    })),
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
