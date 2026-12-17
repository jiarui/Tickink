// 每个知识库记一个“上次访问的集合”。集合被移动或改名后这条记录失效，回落到首页。
const prefix = 'tickink.lastCollection.';

export function lastCollection(libraryPath: string): string | null {
  try {
    return localStorage.getItem(prefix + libraryPath);
  } catch {
    return null;
  }
}

export function rememberCollection(libraryPath: string, collection: string): void {
  try {
    localStorage.setItem(prefix + libraryPath, collection);
  } catch {
    // 隐私模式里写不进去，不影响使用。
  }
}
