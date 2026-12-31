// 界面偏好：表格的密度和列宽这些只属于这台浏览器的东西，存 localStorage，不进知识库的文件——
// 配置仍然归文件，这里记的是“我在这个浏览器里怎么看”。
// 按库路径分命名空间：换一个库，表格长什么样是各库自己的事。读坏了、写不进去（隐私模式）都退回默认，
// 和 lastCollection 一个做法。

export type Density = 'compact' | 'normal' | 'roomy';

export const densities: readonly Density[] = ['compact', 'normal', 'roomy'];

interface Stored {
  version: 1;
  density?: Density;
  // 集合 → 视图 → 列 → 像素。集合名带斜杠、视图 id 由呈现定，都不拼进键名，用嵌套的对象。
  widths?: Record<string, Record<string, Record<string, number>>>;
  // 文档弹窗的属性面板收起没有，全局一个布尔。开着是默认。
  propsOpen?: boolean;
}

const prefix = 'tickink.prefs.';

let path = '';
let stored = $state<Stored>({ version: 1 });

function isDensity(value: unknown): value is Density {
  return value === 'compact' || value === 'normal' || value === 'roomy';
}

// 只认带对版本号的对象，别的形状当没有：以后加字段升版本号，旧的一批全部退回默认。
function isStored(value: unknown): value is Stored {
  if (typeof value !== 'object' || value === null || Array.isArray(value)) return false;
  const record = value as Record<string, unknown>;
  if (record.version !== 1) return false;
  if (record.density !== undefined && !isDensity(record.density)) return false;
  if (record.propsOpen !== undefined && typeof record.propsOpen !== 'boolean') return false;
  return true;
}

function load(): void {
  try {
    const raw = localStorage.getItem(prefix + path);
    const parsed: unknown = raw === null ? null : JSON.parse(raw);
    stored = isStored(parsed) ? parsed : { version: 1 };
  } catch {
    stored = { version: 1 };
  }
}

function save(): void {
  try {
    localStorage.setItem(prefix + path, JSON.stringify(stored));
  } catch {
    // 写不进去就算了：偏好是锦上添花，隐私模式里照常用默认值。
  }
}

// 列宽要有下限和上限：太窄看不见字，太宽把别的列挤出屏幕。
export function clampWidth(width: number): number {
  return Math.max(60, Math.min(1200, Math.round(width)));
}

function validWidth(value: unknown): value is number {
  return typeof value === 'number' && Number.isFinite(value) && value >= 60 && value <= 1200;
}

export const viewPrefs = {
  // 库路径变了（换库、首次拿到库信息）就换一份。路径相同不重读：重新读取不该把偏好抹掉。
  setLibrary(value: string): void {
    if (value === path) return;
    path = value;
    load();
  },
  get density(): Density {
    return stored.density ?? 'normal';
  },
  setDensity(density: Density): void {
    stored = { ...stored, density };
    save();
  },
  widthsOf(collection: string, view: string): Record<string, number> {
    const raw = stored.widths?.[collection]?.[view];
    if (raw === undefined) return {};
    // 形状不对、数字离谱的都当没存过：读坏了退回自动宽度，而不是画出一个奇怪的画面。
    const out: Record<string, number> = {};
    for (const [column, width] of Object.entries(raw)) {
      if (validWidth(width)) out[column] = width;
    }
    return out;
  },
  // 一个视图的全部列宽。拖第一下列时把各列的实测宽度一起记下，固定布局才不会把别的列重新分一遍。
  setWidths(collection: string, view: string, widths: Record<string, number>): void {
    const columns: Record<string, number> = {};
    for (const [column, width] of Object.entries(widths)) {
      if (Number.isFinite(width)) columns[column] = clampWidth(width);
    }
    setViewWidths(collection, view, columns);
  },
  // 一列的宽度。width 是 undefined 表示这一列回到自动宽度。
  setColumnWidth(collection: string, view: string, column: string, width: number | undefined): void {
    const columns: Record<string, number> = { ...(stored.widths?.[collection]?.[view] ?? {}) };
    if (width === undefined) delete columns[column];
    else columns[column] = clampWidth(width);
    setViewWidths(collection, view, columns);
  },
  // 文档弹窗的属性面板收起没有，全局一个布尔。开着是默认，收起的才落条目。
  get propsOpen(): boolean {
    return stored.propsOpen ?? true;
  },
  setPropsOpen(open: boolean): void {
    stored = { ...stored, propsOpen: open ? undefined : false };
    save();
  },
};

function setViewWidths(collection: string, view: string, columns: Record<string, number>): void {
  const byCollection: Record<string, Record<string, Record<string, number>>> = { ...(stored.widths ?? {}) };
  const byView: Record<string, Record<string, number>> = { ...(byCollection[collection] ?? {}) };
  if (Object.keys(columns).length === 0) delete byView[view];
  else byView[view] = columns;
  if (Object.keys(byView).length === 0) delete byCollection[collection];
  else byCollection[collection] = byView;
  stored = { ...stored, widths: byCollection };
  save();
}
