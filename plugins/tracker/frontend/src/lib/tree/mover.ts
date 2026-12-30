import { ApiError } from '../api/client';
import type { DocSummary } from '../api/types';
import { childFolderOf, type TreeRow } from './tree';

// 树里挪动一篇文档：拖到另一行上，或者从“移到…”菜单里选一个地方，都走这里。
// 纯逻辑：发送函数注入，状态用不可变对象往外抛，组件只负责把它们画出来。
// 和看板的拖动不一样，这里不做乐观覆盖：挪一下要重排各层、改子树的篇数和“还有 N 篇”，本地算不值，
// 在途时把那一行变暗，成功之后各层重新取一遍。

// 一行对应的目标文件夹：文档行是它同名的子文件夹（没有可用编号的没有），文件夹行是它自己。
// “还有 N 篇”那行不是目标。
export function targetFolderOf(row: Pick<TreeRow, 'kind' | 'doc' | 'folder'>): string | undefined {
  if (row.kind === 'doc') {
    return row.doc !== undefined && row.doc.canHaveChildren ? childFolderOf(row.doc) : undefined;
  }
  return row.kind === 'folder' ? row.folder : undefined;
}

// 这一篇能不能挪到这个文件夹：已经在那里，或者要放进自己的子项文件夹、它的子树里，都不行。
export function canMoveTo(doc: Pick<DocSummary, 'folder' | 'childFolder'>, target: string): boolean {
  if (target === doc.folder) return false;
  const own = doc.childFolder;
  return own === '' || (target !== own && !target.startsWith(own + '/'));
}

export interface TreeMoveConflict {
  id: string;
  title: string;
  target: string;
  rev: string;
}

export interface TreeMoverState {
  busy: ReadonlySet<string>;
  conflicts: readonly TreeMoveConflict[];
  error: unknown;
}

export type SendTreeMove = (id: string, rev: string, folder: string) => Promise<DocSummary>;

export interface TreeMoverOptions {
  send: SendTreeMove;
  onChange: (state: TreeMoverState) => void;
}

export class TreeMover {
  private busy = new Set<string>();
  private conflicts: TreeMoveConflict[] = [];
  private problem: unknown = null;
  private generation = 0;
  private disposed = false;

  constructor(private readonly options: TreeMoverOptions) {}

  get state(): TreeMoverState {
    return { busy: this.busy, conflicts: this.conflicts, error: this.problem };
  }

  // 挪成功了返回 true，调用方据此让各层重取；没挪（这一篇正忙、目标不行）或者失败了返回 false，
  // 冲突和别的原因在 state 里。同一篇同时只允许一次在途写：第二次会带着旧 rev 出发，换回一个假的 409。
  async move(doc: DocSummary, target: string): Promise<boolean> {
    if (this.disposed || this.busy.has(doc.id) || !canMoveTo(doc, target)) return false;
    const generation = this.generation;
    this.busy = new Set(this.busy).add(doc.id);
    this.problem = null;
    this.emit();

    try {
      await this.options.send(doc.id, doc.rev, target);
      // 途中重新取过数也照样算成功：服务端已经挪了，各层要再取一次才看得到。
      return !this.disposed;
    } catch (problem) {
      if (generation === this.generation) this.failed(doc, target, problem);
      return false;
    } finally {
      if (generation === this.generation) {
        const busy = new Set(this.busy);
        busy.delete(doc.id);
        this.busy = busy;
        this.emit();
      }
    }
  }

  // 冲突清单里每一条用服务端给的 rev 重发同一个挪动。再冲突就留在清单里，用新的 rev。
  // 至少挪成了一篇返回 true。
  async retry(): Promise<boolean> {
    if (this.disposed) return false;
    const generation = this.generation;
    const pending = this.conflicts;
    if (pending.length === 0) return false;
    this.conflicts = [];
    this.problem = null;
    this.emit();

    let moved = false;
    for (const conflict of pending) {
      if (generation !== this.generation) return moved;
      if (await this.retryOne(conflict, generation)) moved = true;
    }
    return moved;
  }

  dismiss(): void {
    if (this.disposed) return;
    this.conflicts = [];
    this.problem = null;
    this.emit();
  }

  clearError(): void {
    if (this.disposed || this.problem === null) return;
    this.problem = null;
    this.emit();
  }

  // 重新取数之前调用：服务端快照要换了，在途的和冲突的都跟着作废。
  reset(): void {
    if (this.disposed) return;
    this.generation += 1;
    this.busy = new Set<string>();
    this.conflicts = [];
    this.problem = null;
    this.emit();
  }

  dispose(): void {
    this.disposed = true;
  }

  private failed(doc: DocSummary, target: string, problem: unknown): void {
    if (problem instanceof ApiError && problem.code === 'REV_CONFLICT') {
      const rev = problem.params.rev || doc.rev;
      this.conflicts = [
        ...this.conflicts.filter((item) => item.id !== doc.id),
        { id: doc.id, title: doc.title, target, rev },
      ];
    } else {
      this.problem = problem;
    }
  }

  private async retryOne(conflict: TreeMoveConflict, generation: number): Promise<boolean> {
    this.busy = new Set(this.busy).add(conflict.id);
    this.emit();

    try {
      await this.options.send(conflict.id, conflict.rev, conflict.target);
      return !this.disposed;
    } catch (problem) {
      if (generation !== this.generation) return false;
      if (problem instanceof ApiError && problem.code === 'REV_CONFLICT') {
        this.conflicts = [
          ...this.conflicts.filter((item) => item.id !== conflict.id),
          { ...conflict, rev: problem.params.rev || conflict.rev },
        ];
      } else {
        this.problem = problem;
        this.conflicts = [...this.conflicts.filter((item) => item.id !== conflict.id), conflict];
      }
      return false;
    } finally {
      if (generation === this.generation) {
        const busy = new Set(this.busy);
        busy.delete(conflict.id);
        this.busy = busy;
        this.emit();
      }
    }
  }

  private emit(): void {
    if (this.disposed) return;
    this.options.onChange(this.state);
  }
}
