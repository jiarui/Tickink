import { ApiError } from '../api/client';
import type { Issue } from '../api/types';
import type { CodeParams, ErrorCode, IssueCode, ViewCode } from './codes';
import { en } from './messages/en';
import { zhCN, type Messages } from './messages/zh-CN';

export type Lang = 'zh-CN' | 'en';

const tables: Record<Lang, Messages> = { 'zh-CN': zhCN, en };
const storageKey = 'tickink.lang';

export function normalizeLanguage(tag: string): Lang {
  return tag.toLowerCase().startsWith('zh') ? 'zh-CN' : 'en';
}

function initialLanguage(): Lang {
  try {
    const saved = localStorage.getItem(storageKey);
    if (saved === 'zh-CN' || saved === 'en') return saved;
  } catch {
    // 隐私模式里读不到，跟随浏览器。
  }
  const tags = typeof navigator === 'undefined' ? [] : (navigator.languages ?? [navigator.language]);
  for (const tag of tags) {
    if (tag) return normalizeLanguage(tag);
  }
  return 'zh-CN';
}

let current = $state<Lang>(initialLanguage());

export const i18n = {
  get lang(): Lang {
    return current;
  },
  get messages(): Messages {
    return tables[current];
  },
  set(lang: Lang): void {
    current = lang;
    try {
      localStorage.setItem(storageKey, lang);
    } catch {
      // 写不进去不影响使用。
    }
    if (typeof document !== 'undefined') document.documentElement.lang = lang;
  },
};

export function errorText(error: unknown, lang: string): string {
  const messages = tables[normalizeLanguage(lang)].errors;
  if (error instanceof ApiError) {
    const translate = messages[error.code as ErrorCode] as ((p: CodeParams) => string) | undefined;
    if (translate) return translate(error.params);
    return error.message;
  }
  return error instanceof Error ? error.message : String(error);
}

export function issueText(issue: Issue, lang: string): string {
  const messages = tables[normalizeLanguage(lang)].issues;
  const translate = messages[issue.code as IssueCode] as ((p: CodeParams) => string) | undefined;
  return translate ? translate(issue.params) : issue.detail || issue.code;
}

export function viewIssueText(code: string, params: Record<string, string>, lang: string): string {
  const messages = tables[normalizeLanguage(lang)].views;
  const translate = messages[code as ViewCode] as ((p: CodeParams) => string) | undefined;
  return translate ? translate(params) : code;
}
