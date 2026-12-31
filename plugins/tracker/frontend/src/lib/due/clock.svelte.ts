// 浏览器本地的当天日期，写成 YYYY-MM-DD，和日期字段一个写法。徽章和相对日期条件都对着它算。
// 页面开着过午夜、或者从别的标签页回到这里时重算：不然“今天到期”过了午夜还写着今天，相对条件也按昨天的日期展开。
import { localDate } from '../editor/date';

let current = $state(localDate());
let timer: ReturnType<typeof setTimeout> | null = null;

function roll(): void {
  const now = localDate();
  if (now !== current) current = now;
  schedule();
}

// 定到本地刚过午夜的时候：这一天里不再有多余的唤醒。
function schedule(): void {
  if (typeof document === 'undefined') return;
  if (timer !== null) clearTimeout(timer);
  const now = new Date();
  const midnight = new Date(now.getFullYear(), now.getMonth(), now.getDate() + 1, 0, 0, 1).getTime();
  timer = setTimeout(roll, midnight - now.getTime());
}

if (typeof document !== 'undefined') {
  // 回到这个标签页：离开多久不知道，先看一眼今天是不是换了。
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'visible') roll();
  });
  schedule();
}

export const today = {
  get value(): string {
    return current;
  },
};
