// 判断句的解析、格式化、级联和显示名都只有一份，在 lib/semantics/condition.ts：语义层和控件用同一个解析器，
// 不然存着的句子会被两处读成两个样子。这里转导出，追溯这一侧的调用处不必改引用。
export {
  defaultValues,
  formatJudgment,
  judgmentLabel,
  parseJudgment,
  quantifiers,
  settle,
  shapes,
  shapesOf,
  targetsOf,
  type JudgmentSpec,
} from '../semantics/condition';
