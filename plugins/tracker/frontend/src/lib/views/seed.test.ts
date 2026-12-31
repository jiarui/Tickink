import { describe, expect, it } from 'vitest';
import YAML from 'yaml';
import manifest from '../../../../manifest.json';
import type { ExtensionValue, FieldDef, FieldType, TypeDef } from '../api/types';
import { readDeclarations } from '../semantics/declare';
import { conditionProblem, parseJudgment } from '../semantics/condition';
import { implementedViews, parseViews } from './config';

// 种子的视图配置归呈现管，库只保证它是合法的 YAML：这里读每一套种子的原文，用集合页同一个解析器过一遍，
// 默认视图写坏了 npm test 就过不了，不用等打开界面才发现。追溯语义（trace/v1）同理：声明都在类型文件里，
// 用 lib/semantics 读一遍，漏了 semantics 或者写错了声明也在这里报。示例准则的判断句和按取值变的小节一样在这里核。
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
const criterionFiles = import.meta.glob<string>('../../../../seed*/criteria/*.md', {
  query: '?raw',
  import: 'default',
  eager: true,
});
const milestoneFiles = import.meta.glob<string>('../../../../seed*/milestones/*.md', {
  query: '?raw',
  import: 'default',
  eager: true,
});
const objectiveFiles = import.meta.glob<string>('../../../../seed*/objectives/*.md', {
  query: '?raw',
  import: 'default',
  eager: true,
});
// 每一套种子各个集合下的示例文档。
const sampleFiles = import.meta.glob<string>('../../../../seed*/*/*.md', {
  query: '?raw',
  import: 'default',
  eager: true,
});

// 示例文档正文的第一行：说明它是起点，按本项目的情况增删、改写。
const sampleMarker = '> 这是种子给的起点，按本项目的情况增删、改写。';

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

// 种子文档只取文件开头的 frontmatter：正文用不着。
function frontmatterOf(raw: string): Record<string, unknown> {
  const match = /^---\r?\n([\s\S]*?)\r?\n---/.exec(raw);
  if (match === null) throw new Error('the seed document has no frontmatter');
  return YAML.parse(match[1]) as Record<string, unknown>;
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

    // filter 是界面提示，写错了引擎不报：非整数或者小于 -1 的值当作没写，这里把种子里的值先核一遍。
    it('writes filter thresholds as integers of at least -1', () => {
      for (const type of types) {
        for (const field of type.fields) {
          const raw = field.extensions?.filter;
          if (raw === undefined) continue;
          const where = `${seed}${type.name}.${field.name}`;
          expect(typeof raw, where).toBe('number');
          expect(Number.isInteger(raw), where).toBe(true);
          expect(raw as number, where).toBeGreaterThanOrEqual(-1);
        }
      }
    });

    // deadline 也是界面提示，写错了引擎不报：写在非 date 字段上或者值不是 true，界面就当没写，那个字段悄悄没有逾期提醒。
    it('declares deadline only on date fields, as true', () => {
      for (const type of types) {
        for (const field of type.fields) {
          const raw = field.extensions?.deadline;
          if (raw === undefined) continue;
          const where = `${seed}${type.name}.${field.name}`;
          expect(field.type, where).toBe('date');
          expect(raw, where).toBe(true);
        }
      }
    });

    // 小节按取值变是引擎不认识的键，写错了引擎不报、界面只是回到通用的小节：那种文档打开就少了几栏，没人提醒。这里对着类型声明核一遍。
    it('varies sections only by an enum field of the same type, with a list for each value it names', () => {
      for (const type of types) {
        const spec = type.extensions?.sectionsBy;
        if (spec === undefined) continue;
        const named = `${seed}${type.name}: sectionsBy`;
        const { field, values } = spec as { field?: unknown; values?: unknown };
        expect(typeof field, `${named}.field`).toBe('string');
        const enumField = type.fields.find((item) => item.name === field);
        expect(enumField?.type, `${named}.field`).toBe('enum');
        expect(values, `${named}.values`).toBeTypeOf('object');
        for (const [value, list] of Object.entries(values as Record<string, unknown>)) {
          expect(enumField?.values, `${named}.values.${value}`).toContain(value);
          expect(Array.isArray(list), `${named}.values.${value}`).toBe(true);
          for (const title of list as unknown[]) expect(typeof title, `${named}.values.${value}`).toBe('string');
        }
      }
    });

    // 示例准则写错了同样要到打开界面才看得出（设置页报 DOC_CONDITION_INVALID、这一条算未判）：拿语义层的解析器和
    // 这一套种子自己的类型对一遍，一句都不许对不上；指着的里程碑也得是种子里真有的那一篇。
    it('states a judgment that the seed’s own types can resolve, for every sample criterion', () => {
      const declarations = readDeclarations(types);
      for (const [path, raw] of Object.entries(criterionFiles).filter(([path]) => path.startsWith(seed))) {
        const front = frontmatterOf(raw);
        const spec = parseJudgment(String(front.condition ?? ''));
        expect(spec, path).not.toBeNull();
        expect(conditionProblem(declarations, 'criterion', spec!), path).toBeUndefined();
        expect(Object.keys(milestoneFiles), `${path}: milestone`).toContain(`${seed}milestones/${String(front.milestone)}.md`);
      }
    });

    // 每篇示例文档正文的第一行是那句标记：说明它是起点，按本项目的情况增删、改写。按路径找文件，新加一篇不用改这里。
    // 种子文件按检出的行尾可能是 CRLF，比之前先归一。
    it('starts every sample document with the marker line', () => {
      for (const [path, raw] of Object.entries(sampleFiles).filter(([path]) => path.startsWith(seed))) {
        const body = raw.replace(/^---\r?\n[\s\S]*?\r?\n---\r?\n/, '').replace(/\r\n/g, '\n');
        expect(body.trimStart().split('\n')[0], path).toBe(sampleMarker);
      }
    });

    // 占位的目标只填表里的事实，取值得都在类型文件的取值表里：写错了引擎不报，界面上那一格是空的，按它筛也筛不出来，
    // 准则的范围也会漏掉它。独立验证可以不写（不要求独立），写了只能是 A 级或 A、B 两级。
    it('keeps every sample objective within the value lists of its type', () => {
      const files = Object.entries(objectiveFiles).filter(([path]) => path.startsWith(seed));
      // 这一套种子没有目标目录时没什么可核的。
      if (files.length === 0) return;
      const objective = typeNamed(seed, 'objective');
      const valuesOf = (name: string): string[] => objective.fields.find((field) => field.name === name)?.values ?? [];
      for (const [path, raw] of files) {
        const front = frontmatterOf(raw);
        expect(front.type, path).toBe('objective');
        for (const name of ['process', 'level', 'evidence', 'reference']) {
          expect(front[name], `${path}: ${name}`).toBeTypeOf('string');
        }
        for (const name of ['process', 'level', 'evidence']) {
          expect(valuesOf(name), `${path}: ${name}`).toContain(front[name]);
        }
        if (front.independent !== undefined) expect(valuesOf('independent'), `${path}: independent`).toContain(front.independent);
      }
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
