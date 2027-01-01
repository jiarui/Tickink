// 全局的语义结论：一份 SemanticSession 接在真的接口上，界面各处从这里读。启动和顶栏的“重新读取”换轮（App 里接），
// 保存、新建、删除、看板上移动之后由写入的那一处调 saved()/removed()。认识 Svelte 的状态，不认识消息表。
// 结论没到之前 semantics 是 null：各视图照旧画结构（成员、断链），判断留空；带语义条件的列表等它到了再查。

import { fetchProjection, fetchTypes } from '../api/queries';
import { i18n } from '../i18n/index.svelte';
import { projectionRequestOf } from './request';
import { type Semantics } from './evaluate';
import { SemanticSession, type SemanticRound } from './session';

// 这一次取要不要让引擎从头重扫，由调用的人定。保存后的重取不用：写入已经进了引擎的快照。
let forced = false;

const session = new SemanticSession(async (signal, since) => {
  const force = forced;
  forced = false;
  // 类型按界面语言取：语义本身不看显示名，但各处直接拿这一份类型排文字，省一次请求。
  const types = await fetchTypes(i18n.lang, force, signal);
  // 清单由类型算出来：带着 since 时类型要和上一轮一样才对得上，这一点由会话在拿到之后核对。
  const projection = await fetchProjection(projectionRequestOf(types), force, signal, since);
  return { types, projection };
});

let round = $state<SemanticRound>(session.current);
session.subscribe((next) => {
  round = next;
});

export const semanticStore = {
  get round(): SemanticRound {
    return round;
  },
  // 本轮的语义结论；从来没有过时是 null。
  get semantics(): Semantics | null {
    return round.semantics;
  },
  // 启动、顶栏的“重新读取”：立刻取。force 带强制重扫。
  load(force: boolean): Promise<SemanticRound> {
    forced = force;
    return session.load();
  },
  // 保存、新建、就地新建、看板上移动之后：换轮，合并去抖后重取投影。
  saved(): Promise<SemanticRound> {
    return session.saved();
  },
  // 删除之后：立刻重取。
  removed(): Promise<SemanticRound> {
    return session.invalidate('now');
  },
};
