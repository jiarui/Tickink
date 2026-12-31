import { ApiError } from '../api/client';
import type { FieldValue } from '../api/types';
import type { SaveRequest, SaveResponse } from '../api/queries';

export type SaveStatus = 'idle' | 'dirty' | 'saving' | 'saved' | 'error' | 'conflict';

export interface SaveDetail {
  error?: unknown;
  fields?: Record<string, FieldValue>;
}

export interface SaveOptions {
  keepalive?: boolean;
}

export interface SaveControllerOptions {
  rev: string;
  send: (request: SaveRequest, options?: SaveOptions) => Promise<SaveResponse>;
  onChange: (status: SaveStatus, detail: SaveDetail) => void;
  debounceMs?: number;
}

const defaultDebounce = 800;
const keepaliveLimit = 60 * 1024;

// 自动保存的状态机。纯逻辑，时钟和发送函数都从外面注入，测试用假时钟驱动。
export class SaveController {
  private rev: string;
  private status: SaveStatus = 'idle';
  private pendingBody: string | null = null;
  private pendingFields: Record<string, FieldValue> = {};
  private timer: ReturnType<typeof setTimeout> | null = null;
  private inflight: Promise<void> | null = null;
  private queued = false;
  private conflictRev: string | null = null;
  private keepaliveSent = false;
  private disposed = false;
  private readonly debounceMs: number;

  constructor(private readonly options: SaveControllerOptions) {
    this.rev = options.rev;
    this.debounceMs = options.debounceMs ?? defaultDebounce;
  }

  get state(): SaveStatus {
    return this.status;
  }

  get hasPending(): boolean {
    return this.pendingBody !== null || Object.keys(this.pendingFields).length > 0;
  }

  get currentRev(): string {
    return this.rev;
  }

  // 正文停止输入 800 ms 后保存。
  bodyChanged(text: string): void {
    if (this.disposed) return;
    this.pendingBody = text;
    // 冲突时用户还能继续改，改动留着，等他在“重新载入”和“覆盖保存”之间选。
    if (this.status !== 'conflict') this.setStatus('dirty');
    this.schedule();
  }

  // 属性面板改了字段。选完就定的（下拉、日期）改完立即保存。键入的文字（标题、数字、手输的编号）加 debounce：
  // 每敲一个字就保存一次的话，引擎那边跟着一次强制重扫和落盘，输入法组字的中间状态也会落盘。
  // 它和正文共用一个计时器，停输之后一起写。
  fieldsChanged(fields: Record<string, FieldValue>, options: { debounce?: boolean } = {}): void {
    if (this.disposed) return;
    Object.assign(this.pendingFields, fields);
    if (this.status !== 'conflict') this.setStatus('dirty');
    if (options.debounce) this.schedule();
    else void this.flush();
  }

  // 返回的 promise 在这一次以及排队的改动都写完之后才落定。
  flush(): Promise<void> {
    if (this.disposed || this.status === 'conflict') return Promise.resolve();
    this.clearTimer();
    if (this.inflight) {
      this.queued = true;
      // 等到在途的这次和它后面排队的改动都落定，再交给调用处判断成败。
      return this.inflight.then(() => this.flush());
    }
    if (!this.hasPending) {
      if (this.status === 'dirty') this.setStatus('saved');
      return Promise.resolve();
    }

    this.inflight = this.drain().finally(() => {
      this.inflight = null;
      if (this.queued && !this.disposed) {
        this.queued = false;
        void this.flush();
      }
    });
    return this.inflight;
  }

  // 冲突时用户选择“覆盖保存”：用服务器给的 rev 把本地内容再发一次。
  async overwrite(): Promise<void> {
    const rev = this.conflictRev;
    if (this.disposed || rev === null) return;
    if (!this.hasPending) {
      this.conflictRev = null;
      this.setStatus('idle');
      return;
    }
    const payload = this.takeSnapshot();
    payload.rev = rev;
    this.setStatus('saving');
    try {
      const result = await this.options.send(payload);
      this.rev = result.rev;
      this.conflictRev = null;
      this.setStatus(this.hasPending ? 'dirty' : 'saved', { fields: result.fields });
      if (this.hasPending) void this.flush();
    } catch (error) {
      this.restore(payload);
      if (error instanceof ApiError && error.code === 'REV_CONFLICT') {
        this.conflictRev = error.params.rev ? error.params.rev : null;
        this.setStatus('conflict');
      } else {
        this.setStatus('error', { error });
      }
    }
  }

  // 冲突时选择“重新载入”：丢掉本地改动，页面自己重新取文档。
  discard(): void {
    this.clearTimer();
    this.pendingBody = null;
    this.pendingFields = {};
    this.conflictRev = null;
    this.setStatus('idle');
  }

  // 离开页面时的尽力而为：正文或字段超过 60 KB 就不发，交给 800 ms 的自动保存。
  // 已有一笔保存在路上时也不发：再发只会带着同一个 rev，多半换来 409，把最后的改动丢掉。
  // 发出去了就撤掉等着的定时器：页面要是从往返缓存里原样回来，那个定时器会把同一份内容带着旧 rev 再发一次，
  // 换来一个假的冲突。回来之后怎么办由调用处按 sentKeepalive 决定。
  flushKeepalive(): void {
    if (this.disposed || this.inflight !== null || !this.hasPending || this.status === 'conflict') return;
    const payload: SaveRequest = { rev: this.rev };
    if (this.pendingBody !== null) payload.body = this.pendingBody;
    if (Object.keys(this.pendingFields).length > 0) payload.fields = { ...this.pendingFields };
    const size = new TextEncoder().encode(JSON.stringify(payload)).length;
    if (size > keepaliveLimit) return;
    this.clearTimer();
    this.keepaliveSent = true;
    void this.options.send(payload, { keepalive: true }).catch(() => {
      // 页面已经不在了，没有人能处理这个失败。
    });
  }

  // 离开页面时是不是真的用 keepalive 发出去了什么。
  get sentKeepalive(): boolean {
    return this.keepaliveSent;
  }

  dispose(): void {
    this.disposed = true;
    this.clearTimer();
  }

  private async drain(): Promise<void> {
    while (this.hasPending && this.status !== 'conflict' && !this.disposed) {
      const payload = this.takeSnapshot();
      this.setStatus('saving');
      try {
        const result = await this.options.send(payload);
        this.rev = result.rev;
        this.setStatus(this.hasPending ? 'dirty' : 'saved', { fields: result.fields });
      } catch (error) {
        this.restore(payload);
        if (error instanceof ApiError && error.code === 'REV_CONFLICT') {
          this.conflictRev = error.params.rev ? error.params.rev : null;
          this.setStatus('conflict');
        } else {
          this.setStatus('error', { error });
        }
        return;
      }
    }
  }

  private takeSnapshot(): SaveRequest {
    const payload: SaveRequest = { rev: this.rev };
    if (this.pendingBody !== null) payload.body = this.pendingBody;
    if (Object.keys(this.pendingFields).length > 0) payload.fields = { ...this.pendingFields };
    this.pendingBody = null;
    this.pendingFields = {};
    return payload;
  }

  // 失败时把快照放回去。在途期间又改过的，以新的为准。
  private restore(payload: SaveRequest): void {
    if (payload.body !== undefined && this.pendingBody === null) this.pendingBody = payload.body;
    for (const [key, value] of Object.entries(payload.fields ?? {})) {
      if (!(key in this.pendingFields)) this.pendingFields[key] = value;
    }
  }

  private setStatus(status: SaveStatus, detail: SaveDetail = {}): void {
    this.status = status;
    // 组件已经卸载时不再回调，避免往一个不存在的页面写状态。
    if (!this.disposed) this.options.onChange(status, detail);
  }

  // 停止输入这么久之后保存。正文和键入的属性共用这一个计时器。
  private schedule(): void {
    this.clearTimer();
    this.timer = setTimeout(() => {
      this.timer = null;
      void this.flush();
    }, this.debounceMs);
  }

  private clearTimer(): void {
    if (this.timer !== null) {
      clearTimeout(this.timer);
      this.timer = null;
    }
  }
}
