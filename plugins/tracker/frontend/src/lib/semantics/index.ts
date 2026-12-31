// lib/semantics 对外的出口：语义层只有这一份，界面各处从这里取。不认识 Svelte、DOM 和接口。

export {
  kTraceV1,
  isEnabled,
  isRefField,
  readDeclarations,
  typeDeclOf,
  lifecycleFieldOf,
  judgmentFieldOf,
  traceKindOf,
  doneValuesOf,
  droppedValuesOf,
  independenceOf,
  expectedTypesOf,
  type TraceKind,
  type Independence,
  type FieldDecl,
  type TypeDecl,
  type Declarations,
} from './declare';
export {
  quantifiers,
  shapes,
  parseJudgment,
  formatJudgment,
  shapesOf,
  targetsOf,
  defaultValues,
  settle,
  judgmentLabel,
  conditionProblem,
  scopeProblem,
  judgmentOptionsOf,
  type JudgmentSpec,
  type JudgmentMismatch,
} from './condition';
export {
  Semantics,
  rawIds,
  verdictOf,
  type JudgmentResult,
  type Judged,
  type Verdict,
  type GroupSemantics,
  type RelationSemantics,
  type RowBadges,
  type SemanticFilter,
  type SemanticCycle,
} from './evaluate';
export {
  exportRows,
  exportCsv,
  exportMarkdown,
  exportText,
  exportableRelations,
  exportKindOf,
  csvCell,
  tableCell,
  type ExportRow,
  type ExportInput,
  type ExportFormat,
  type ExportChoice,
  type MarkdownHead,
} from './export';
export { projectionRequestOf } from './request';
export { judgedFiltersOf } from './filters';
export { semanticQuery, type SemanticQuery, type ElsewhereCondition } from './query';
export {
  SemanticSession,
  sameProjection,
  type SemanticLoad,
  type SemanticSource,
  type SemanticRound,
  type SemanticSessionOptions,
} from './session';
export type { Projection, ProjectionDoc, ProjectionRelation, ProjectionRequest } from './projection';
