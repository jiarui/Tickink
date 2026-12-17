import { describe, expect, it } from 'vitest';
import { collectionsOfType, searchTitles, titleOf } from './titles';

describe('reference options', () => {
  it('finds the collections that belong to a type', () => {
    const collections = [
      { name: 'tasks', type: 'task' },
      { name: 'wqar/tasks', type: 'task' },
      { name: 'milestones', type: 'milestone' },
    ];
    expect(collectionsOfType(collections, 'task')).toEqual(['tasks', 'wqar/tasks']);
    expect(collectionsOfType(collections, 'nope')).toEqual([]);
    expect(collectionsOfType(null, 'task')).toEqual([]);
    expect(collectionsOfType(undefined, 'task')).toEqual([]);
  });

  it('resolves only the numbers it has a title for', () => {
    const title = titleOf([
      { value: 'M-0001', label: 'Release 1.0' },
      { value: 'M-0002', label: 'eADL support' },
    ]);
    expect(title('M-0002')).toBe('eADL support');
    expect(title('M-9999')).toBeUndefined();
  });

  it('narrows the candidates by number or title, ignoring case and spacing', () => {
    const options = [
      { value: 'R-0001', label: '批量导出' },
      { value: 'R-0002', label: 'Export to Excel' },
      { value: 'R-0010', label: 'Excel 模板' },
      { value: 'R-0020', label: '登录页' },
    ];
    expect(searchTitles(options, ' excel ', 8).map((item) => item.value)).toEqual(['R-0002', 'R-0010']);
    expect(searchTitles(options, 'r-002', 8).map((item) => item.value)).toEqual(['R-0020']);
    // 关键字为空时给最前面几条，不超过上限。
    expect(searchTitles(options, '', 2).map((item) => item.value)).toEqual(['R-0001', 'R-0002']);
    expect(searchTitles(options, '', 8)).toHaveLength(4);
    expect(searchTitles(options, '没有这个', 8)).toEqual([]);
  });
});
