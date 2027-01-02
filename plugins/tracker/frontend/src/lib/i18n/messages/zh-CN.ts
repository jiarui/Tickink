import { formatCount, formatList } from '../../format/format';
import type { CodeParams, ErrorCode, IssueCode, ViewCode } from '../codes';

export const zhCN = {
  app: {
    loading: '载入中…',
    unexpected: '出了点问题。',
    retry: '重试',
    reloadPage: '重新加载页面',
    notFound: '这个地址没有对应的页面。',
    backHome: '回首页',
    noPresentation: '还没有可用的呈现。',
  },
  common: {
    remove: (name: string) => `移除 ${name}`,
  },
  nav: {
    home: '首页',
    settings: '设置',
    settingsIssues: '问题汇总里有错误级问题，点进去查看',
    refresh: '重新读取',
    language: '语言',
    collection: '集合',
    collections: '集合',
  },
  // Ctrl/⌘+K 的命令面板：按编号或标题跳到一篇文档。
  palette: {
    placeholder: '跳到文档…',
    empty: '没有命中的文档。',
    keys: '↑↓ 选择 · Enter 打开 · Esc 关闭',
  },
  home: {
    title: '集合',
    // 首页的另一个视图：全库的表格。卡片视图叫“集合”，和首页原来的标题一样。
    tableView: '全部文档',
    empty: '这个知识库还没有集合。运行 tickink init 拷入种子，或者点“新建集合”。',
    count: (n: number) => `${formatCount(n, 'zh-CN')} 篇文档`,
    // 集合卡片上的“新建”：文字是“新建”加类型的标签，标签来自类型文件。
    create: (type: string) => `新建${type}`,
    configError: '配置错误',
    problems: '配置问题',
    openIssues: '到设置页问题汇总查看全部问题',
    missing: '知识库读不到。',
    // 集合卡片上的截止提醒：没做完、没作废的里面，已经过了截止日期的几篇、7 天内到期的几篇。点进去带的是关键字。
    dueOverdue: (n: number) => `逾期 ${formatCount(n, 'zh-CN')}`,
    dueWeek: (n: number) => `7 天内 ${formatCount(n, 'zh-CN')}`,
  },
  newCollection: {
    title: '新建集合',
    name: '名字',
    type: '类型',
    prefix: '编号前缀',
    format: '编号格式',
    formatPlain: '前缀加序号（T-0001）',
    formatFolder: '前缀加文件夹加序号（REQ-SYS-SW-SECURITY-001）',
    width: '序号位数',
    badName: '名字是知识库根目录下的一个文件夹名：不能以点开头、不能带斜杠，也不能叫 types 或 files。',
    badType: '选一个类型。',
    badPrefix: '前缀用大写字母开头，后面是大写字母、数字或连字符，最多 32 个字符。',
    badWidth: '序号位数是 1 到 12 的整数。',
    noTypes: '类型读不到，暂时不能新建集合。',
  },
  list: {
    newDoc: '新建',
    search: '搜索标题或编号',
    // 取值收进可搜索下拉的字段（或超过聚合上限的引用字段）：下拉顶上的搜索框按标题和编号找。
    searchRef: (label: string) => `搜索${label}`,
    // 可搜索下拉的触发按钮：没选时写“选择…”，选过写已选的名字；读屏念出按哪个字段筛。
    choose: '选择…',
    choiceSummary: (labels: string[]) => labels.join('、'),
    filterBy: (label: string, value: string) => (value === '' ? `按${label}筛选` : `按${label}筛选：${value}`),
    noMatch: '没有匹配的取值',
    // 聚合里没有值的字符串字段：值片出不来，给一个自由输入，回车把值加进条件。
    addFilterValue: (label: string) => `输入${label}的值，回车添加`,
    tags: '标签',
    folder: '子文件夹',
    allFolders: '全部',
    unset: '未设置',
    other: '其他',
    clear: '清除筛选',
    empty: '没有符合条件的文档',
    emptyCollection: '这个集合还没有文档',
    createFirst: '新建第一篇',
    page: (page: number, total: number) => `第 ${formatCount(page, 'zh-CN')} 页 · 共 ${formatCount(total, 'zh-CN')} 篇`,
    previous: '上一页',
    next: '下一页',
    columns: {
      id: '编号',
      // 全库的范围跨了多个类型时才有的一列：这一行是哪种类型的文档。
      type: '类型',
      folder: '文件夹',
      tags: '标签',
      created: '创建时间',
      updated: '更新时间',
    },
    errorRow: '这篇文档有问题',
    // 子项所在的文件夹以另一篇的编号命名：行上和卡片上这样标出它的上级。
    childOf: (id: string) => `${id} 的子项`,
    sort: (name: string) => `按${name}排序`,
    from: '从',
    to: '到',
    loading: '载入中…',
    total: (n: number) => `共 ${formatCount(n, 'zh-CN')} 篇`,
    // 筛选生效时的命中计数：命中的是条件留下来的，共的是整个范围。
    hits: (hits: number, whole: number) =>
      `命中 ${formatCount(hits, 'zh-CN')} / 共 ${formatCount(whole, 'zh-CN')} 篇`,
    // 表格行距的三档。跟列宽一样只记在这台浏览器里，不进知识库的文件。
    density: '密度',
    densityCompact: '紧凑',
    densityNormal: '标准',
    densityRoomy: '宽松',
    // 推出来的表格视图：配置里没有表格视图时页签上的名字。
    tableView: '表格',
    viewIssues: '视图配置有问题',
    views: '视图',
    configReadonly: '这个集合的配置有错误，暂时只读。',
    filters: '筛选',
    showFilters: '展开筛选',
    hideFilters: '收起筛选',
    // 关系上展开当筛选的片：列的是 target 沿这条关系指向的，还是沿这条关系指向 target 的。
    expansionForward: (relation: string, target: string) => `${relation}：${target} 指向的`,
    expansionReverse: (relation: string, target: string) => `${relation}：指向 ${target} 的`,
    // 全库范围的筛选条上多出来的两行：按集合收窄，按字段加一行条件。
    collections: '集合',
    pickField: '按字段筛选',
    pair: (label: string, value: string) => `${label}：${value}`,
    rangeBoth: (field: string, from: string, to: string) => `${field}：${from} 至 ${to}`,
    rangeFrom: (field: string, from: string) => `${field}：不早于 ${from}`,
    rangeTo: (field: string, to: string) => `${field}：不晚于 ${to}`,
    // 按结论的条件，片都写成“结论词：说明”，和追溯面板的徽章同一口径。“判断”只留给判断句。
    // 没有任何文档沿这条关系指向它（需求没有被任务落实）。
    unreferencedBy: (holder: string, field: string) => `未覆盖：没有被${holder}的“${field}”指向`,
    // 这个引用字段没有设置（作废的不算）：派生需求没有写来处那一类。
    // 落在集合自己这一侧的片只写字段、不写类型：片就贴在这个集合的页上，类型名不带信息。
    // 条件被贴到别的集合的地址上时，由 semanticElsewhere 说清筛的是谁。
    unsourcedBy: (field: string) => `无来源：“${field}”没有设置`,
    unreachedBy: (holder: string, field: string) => `没到：被${holder}的“${field}”指着，但没有全部满足`,
    unmet: '判断不满足',
    // 阻塞和成环看的是自己指出去的边；还没做完看的是谁指着自己，所以它要写类型。
    blockedBy: (field: string) => `阻塞：“${field}”里还有没做完的`,
    pendingBy: (holder: string, field: string) => `还没做完：${holder}的“${field}”指着它，里面有没做完的`,
    cycleBy: (field: string) => `成环：“${field}”绕了一圈回到这一篇`,
    overlapBy: (field: string) => `重合：“${field}”两头有一样的值`,
    // 筛选条展开面板里那一行的名字。
    judged: '按结论筛选',
    // 结论冲着别的类型的文档去，贴到了这个集合的地址上：列表本来就是空的，说清它筛的是谁。
    semanticElsewhere: (types: string[]) => `这条结论筛的是${types.join('、')}的文档，不在当前集合里：`,
    // 截止日期的提醒，行上、卡片上和弹窗头上：逾期和今天到期用提醒色，几天后到期中性。窗口和快捷片的“7 天内”一致。
    dueOverdue: (n: number) => `逾期 ${formatCount(n, 'zh-CN')} 天`,
    dueToday: '今天到期',
    dueSoon: (n: number) => `${formatCount(n, 'zh-CN')} 天后到期`,
    // 截止日期行上的快捷片。写在地址栏里的是关键字，按打开那天的日期展开，所以收起时的那枚片也用这几个字。
    dueOverdueChip: '逾期',
    dueTodayChip: '今天',
    dueWeekChip: '7 天内',
    dueMonthChip: '本月',
  },
  doc: {
    saved: '已保存',
    close: '关闭',
    done: '完成',
    saving: '保存中…',
    dirty: '有未保存的改动',
    failed: '保存失败',
    conflict: '文件已在别处被修改。',
    conflictHint: '选择之前不会自动保存。',
    reload: '重新载入（丢弃我的修改）',
    overwrite: '覆盖保存',
    readonly: '这篇文档在应用里只读：frontmatter 结构损坏，要到应用外修。',
    readonlyConfig: '这篇文档在应用里只读：所属集合的配置有错误，要到应用外修。',
    issues: '文档问题',
    raw: '查看原始文件',
    edit: '编辑',
    delete: '删除',
    deleteTitle: '删除这篇文档？',
    deleteBody: '删除后应用里无法撤销。删除前的内容会在 .tickink/backup/ 里留一份，其余靠你自己的备份。',
    // 这一篇还有子项（放在和它同名的文件夹里）时用这一句。
    deleteBodyWithChildren: (n: string) =>
      `它还有 ${n} 篇子项。删除后这些子项就没有上级了，树里会标成“缺上级”。删除后应用里无法撤销，删除前的内容会在 .tickink/backup/ 里留一份，其余靠你自己的备份。`,
    // 删除撞上 rev 冲突：磁盘上的内容变了。再点一次删除按它现在的样子删。
    deleteConflict: '这一篇在磁盘上被改过，没有按旧的内容删它。再点一次“删除”就按它现在的样子删；想先看看变了什么，就取消、关掉再打开。',
    // 追溯：正文下面按上游、下游、相关列出和这一篇连着的文档，每一篇都能再展开。
    trace: {
      title: '追溯',
      upstream: '上游',
      downstream: '下游',
      related: '相关',
      // 追溯页签的“全部”：三面连着画。
      all: '全部',
      // 关系的名字：组里列的文档的类型 · 关系所在的字段。
      group: (type: string, field: string) => `${type} · ${field}`,
      // 文件夹里的层级：上级和子项不落在字段上。
      parent: '上级',
      children: '子项',
      none: (type: string) => `还没有${type}指向这一篇。`,
      empty: '还没有追溯记录。',
      noneChildren: '还没有子项。',
      // 进展：列的文档的类型里每个写了 done 的枚举字段各一句，前面是字段的名字；分母是不作废的篇数。
      progress: (field: string, done: number, total: number) =>
        `${field} ${formatCount(done, 'zh-CN')}/${formatCount(total, 'zh-CN')} 完成`,
      // trace: derive 的下游是空的：没有任务落实的需求。
      uncovered: (type: string) => `未覆盖：还没有${type}落实它`,
      // trace: derive 的上游是空的：这一篇没有写它的来处。
      unsourced: '无来源',
      // 未覆盖和无来源的徽章旁边：这个集合里所有没被指向的、所有没写来处的，到表格里看。
      showAll: '在表格中查看全部',
      // trace: depends 的上游里有没到 done 的。
      blocked: (field: string, n: number) => `阻塞：${field}里还有 ${formatCount(n, 'zh-CN')} 篇没做完`,
      // trace: affects 的下游里有没到 done 的：指向这一篇的问题报告还有没关闭的。
      pending: (n: number) => `指向它的还有 ${formatCount(n, 'zh-CN')} 篇没做完`,
      // 这一组里有作废的：它们照实列在组里，只是不参与判断。
      dropped: (n: number) => `作废 ${formatCount(n, 'zh-CN')}`,
      // 字段声明了 independent：这一组里有 n 篇的 theirs 和这一篇的 mine 有一样的值（评审人也是作者）。
      overlap: (n: number, theirs: string, mine: string) =>
        `重合：${formatCount(n, 'zh-CN')} 篇的${theirs}和${mine}有一样的值`,
      // 展开路径上已经有这一篇：只列出来，不再展开。
      loopBack: '绕回',
      // trace: depends 的上游里这一篇在环上：列出环上的文档。和行上的“绕回”不是一回事，那个说的是展开路径。
      depCycle: (ids: string[]) => `依赖成环：${formatList(ids, 'zh-CN')}`,
      // 引用指向的编号找不到：断链、类型对不上、缺上级。
      missing: '找不到这篇文档',
      bodyLinks: '正文链接',
      bodyBacklinks: '正文引用',
      linkNotFound: '链接目标不存在',
      linkDeleted: '链接目标已删除',
      linkAmbiguous: '链接地址不唯一',
      create: (type: string) => `新建${type}`,
      createChild: '新建子项',
      // 集合上的追溯视图：排序菜单那一列操作的名字。
      actions: '追溯的操作',
      // 按条件取的那一组：有结论的（满足加不满足）里满足了几篇。判不了的另给一个数，不进 N/M。
      satisfied: (met: number, total: number) => `满足 ${formatCount(met, 'zh-CN')}/${formatCount(total, 'zh-CN')}`,
      unjudged: (n: number) => `未判 ${formatCount(n, 'zh-CN')}`,
      // 行上和矩阵里一枚徽章的三种文字。
      met: '满足',
      unmet: '不满足',
      noVerdict: '未判',
      // 徽章悬停时的解释：查了几篇、其中几篇不满足；要查的一篇都没有；句子和类型声明对不上（文档的问题里报了是哪里）。
      unsatisfied: (total: number, n: number) =>
        `${formatCount(total, 'zh-CN')} 篇里有 ${formatCount(n, 'zh-CN')} 篇不满足`,
      noCandidates: '要查的一篇都没有',
      unfit: '判断和类型声明对不上',
      // 到了没到，引擎按此刻的库判、不写进文件：指着这一篇的准则里不作废的全部满足、而且至少一条才是到了。
      // subject 是指着它的那一类文档的名字（组头上是列出来的类型的显示名，行上是 arrivalSubject）。指着它的始终是文档，
      // 所以量词用篇。没到时说原因：一篇都没有、几篇不满足、几篇未判。
      arrival: (subject: string, reached: boolean, none: boolean, unmet: number, unjudged: number) => {
        if (reached) return `到了：指着它的${subject}都满足`;
        if (none) return `没到：还没有${subject}指着它`;
        const parts: string[] = [];
        if (unmet > 0) parts.push(`${formatCount(unmet, 'zh-CN')} 篇${subject}不满足`);
        if (unjudged > 0) parts.push(`${formatCount(unjudged, 'zh-CN')} 篇${subject}未判`);
        return `没到：${parts.join('、')}`;
      },
      arrivalSubject: '文档',
      // 行上的徽章只写两个词，原因在悬停里。
      reachedMark: '到了',
      unreachedMark: '没到',
      // judgment 字段的文字：不写判断的那一项、级联下拉各级的名字和悬停的说明，和把一句话显示成文字的几句。
      condition: {
        none: '不设条件（由人判断）',
        hint: '查某个类型的文档，要求它们各自的取值、引用满足什么。一篇都没有时是未判。',
        quantifier: '全部还是任一',
        quantifiers: { all: '全部', any: '任一' },
        type: '查哪个类型',
        scope: '范围',
        scopeAll: '全库',
        scopeHint: '只看归属字段和这一篇的同名字段同值的文档；这一篇没有锚点的值、或者范围里一篇都没有时是未判。',
        filter: '只看',
        filterAll: '不限',
        filterHint: '只查这个字段落在所选取值里的文档，其余的不查、也不进分母；一篇都不剩时按一篇都没有算。',
        filterValues: '只看的取值',
        ifAny: '一篇都没有时算满足',
        ifAnyHint: '写了 if：要查的一篇都没有时算满足，而不是未判。',
        shape: '条件',
        shapes: { field: '字段取值', link: '有引用', incoming: '有指向它的' },
        target: '字段或关系',
        values: '取值',
        where: '附加条件',
        whereNone: '不加',
        // 把一句话显示成文字。
        all: (type: string) => `全部${type}`,
        any: (type: string) => `任一${type}`,
        scoped: (head: string, anchor: string) => `${head}（按${anchor}限定）`,
        filtered: (head: string, field: string, values: string) => `${head}（只看${field}在${values}的）`,
        ifAnyText: (head: string) => `${head}（如果有的话）`,
        fieldIn: (field: string, values: string) => `${field}在${values}`,
        hasLink: (field: string) => `有${field}`,
        hasIncoming: (type: string, field: string) => `有${type}的${field}指向`,
        whereText: (field: string, values: string) => `，且${field}在${values}`,
        list: (items: string[]) => formatList(items, 'zh-CN'),
      },
    },
    confirmDelete: '删除',
    cancel: '取消',
    noTitle: '无标题',
    properties: '属性',
    body: '正文',
    emptyBody: '正文是空的',
    saveNow: '立即保存',
    // 草稿：点“新建”先开一篇不落盘的文档，点“保存”才建文件。
    draftOf: (label: string) => `新${label}`,
    unsaved: '还没有保存',
    save: '保存',
    creating: '正在创建…',
    discardTitle: '放弃这篇还没保存的文档？',
    discardBody: '它还没有写进文件，离开之后填的内容就没了。',
    discard: '放弃',
    keepEditing: '继续编辑',
    // 已有文档保存失败（不是冲突）时的出路：离开守卫在错误状态下挡着导航，没有这一条只能刷新页面。
    discardFailedTitle: '放弃没存下去的改动？',
    discardFailedBody: '保存没有成功。放弃之后这些改动就没了，文件里还是上一次存下去的内容。',
    discardAndClose: '放弃改动并关闭',
    attach: '添加文件',
    insertDate: '插入今天的日期',
    loading: '载入中…',
    missing: '这篇文档不存在，可能已经被删除了。',
    openRaw: '原始文件',
    sectionAdd: '添加小节',
    sectionTitle: '小节标题',
    sectionMenu: '小节操作',
    sectionRename: '改名',
    sectionDelete: '删除小节',
    sectionDeleteTitle: '删除这个小节？',
    sectionDeleteBody: (title: string) =>
      `“${title}”和它的内容会从这篇文档里删掉。保存之前的内容会在 .tickink/backup/ 里留一份，其余靠你自己的备份。`,
    sectionExists: '已经有这个小节了',
  },
  board: {
    moveTo: '移到',
    menu: (title: string) => `${title} 的操作`,
    moved: (title: string, column: string) => `${title} 已移到 ${column}`,
    moveFailed: '这一步没有写入。',
    conflictOne: (title: string) => `${title} 在别处被改过，这一步没有写入。`,
    conflictMany: (titles: string[]) => `${titles.join('、')} 在别处被改过，这几步没有写入。`,
    reload: '重新读取（丢弃这几步）',
    overwrite: '用当前结果覆盖',
    otherHint: (field: string) => `没有设置“${field}”的文档，以及“${field}”的值不在可选值里的文档`,
    unsetHint: (field: string) => `没有设置“${field}”的文档`,
    hiddenLane: (title: string, n: number) =>
      `“${title}”里有 ${formatCount(n, 'zh-CN')} 篇文档，看板上不显示这一栏。`,
    orderMissing: (ids: string[]) => `order 里点名的 ${ids.join('、')} 在库里不存在，已忽略。`,
    showInTable: '在表格中查看',
    more: (n: string) => `还有 ${n} 篇`,
    empty: '这一列暂时没有卡片',
    notDraggable: '这篇文档有问题，不能拖动',
    pathId: '编号不可用，不能在应用里拖动',
    loading: '载入中…',
    retry: '重试',
    columnActions: (title: string) => `${title} 列的操作`,
    sort: '排序',
    defaultOrder: '默认顺序',
    addHere: '在这一列新建',
  },
  tree: {
    actions: '树的操作',
    collapseAll: '全部收起',
    expand: (title: string) => `展开 ${title}`,
    collapse: (title: string) => `收起 ${title}`,
    addChild: '新建子项',
    // 树里新建文件夹：问完名字开一篇放进它的草稿，保存时才建文件夹。
    newFolder: '新建文件夹',
    folderName: '文件夹名',
    folderNameEmpty: '填一个文件夹名',
    folderNameReserved: '文件夹名不能以点开头，也不能带斜杠',
    folderNamePlain: '这个集合的编号带文件夹名，文件夹只能用大写字母和数字，最多 32 个',
    // 子树里的篇数。
    children: (n: number) => `子树里有 ${formatCount(n, 'zh-CN')} 篇`,
    orphan: '缺上级',
    orphanHint: '这个文件夹以一篇文档的编号命名，旁边却没有那一篇；放在里面的文档没有上级。',
      // 带筛选时命中的太多，树里只放进了前面一部分。
      tooMany: (shown: string, total: string) => `命中的文档有 ${total} 篇，树里只放了前 ${shown} 篇。`,
    // 挪动：拖到另一行上，或者从“移到…”菜单里选。目标是另一篇时进它同名的子文件夹，也可以是一个分组文件夹或者根目录。
    moveTo: '移到',
    menu: (title: string) => `${title} 的操作`,
    rootFolder: '根目录',
    dropOn: (title: string) => `松开：移到“${title}”下面`,
    dropRoot: '松开：移到根目录',
    rootZone: '拖到这里移回顶层',
    dropNone: '拖到另一篇或者一个文件夹的行上',
    moved: (title: string, target: string) => `${title} 已移到 ${target} 下面`,
    movedRoot: (title: string) => `${title} 已移到根目录`,
    moveRetried: '已按磁盘上现在的内容重新挪过。',
    moveFailed: '没有挪成。',
    conflictOne: (title: string) => `${title} 在别处被改过，没有挪。`,
    conflictMany: (titles: string[]) => `${titles.join('、')} 在别处被改过，没有挪。`,
    reload: '重新读取',
    moveAgain: '按现在的内容再挪一次',
    clearError: '清除',
  },
  matrix: {
    // 排序菜单那一列操作的名字。
    actions: '矩阵的操作',
    // 顶部的三个数，都是全库的篇数。
    uncovered: (n: number) => `未覆盖 ${formatCount(n, 'zh-CN')}`,
    unlinked: (n: number) => `无来源 ${formatCount(n, 'zh-CN')}`,
    broken: (n: number) => `断链 ${formatCount(n, 'zh-CN')}`,
    // 关系写在带 condition 字段的类型上时才有这一个数；点开之后的清单没有“在表格中查看”。
    unmet: (n: number) => `不满足 ${formatCount(n, 'zh-CN')}`,
    unmetTitle: (holder: string) => `条件还没满足的${holder}`,
    // 点开一个数之后那份清单的标题。
    uncoveredTitle: (holder: string) => `还没有${holder}落实它们`,
    unlinkedTitle: (holder: string, field: string) => `没有设置“${field}”的${holder}`,
    brokenTitle: (holder: string, field: string) => `${holder}的“${field}”指向了找不到的编号`,
    none: '没有这样的文档。',
    // 行头上的标记，写短的不把行撑高；悬停时的说明同追溯面板。
    uncoveredMark: '未覆盖',
    unlinkedMark: '无来源',
    unlinkedHint: (field: string) => `无来源：没有设置“${field}”`,
    // 超过上限的列并成一列；格子里写这一行还有几个。
    others: (n: number) => `其余 ${formatCount(n, 'zh-CN')} 列`,
    plus: (n: number) => `+${formatCount(n, 'zh-CN')}`,
    columnCount: (n: number) => `本页 ${formatCount(n, 'zh-CN')} 个格子`,
    // 图例：没有值的格子和取值表之外的取值。
    legend: '图例',
    noValue: '没有值',
    outOfTable: '不在可选值里',
    // 格子和列头悬停时的说明。
    cell: (id: string, title: string, state: string) => (state === '' ? `${id} ${title}` : `${id} ${title} · ${state}`),
  },
  settings: {
    title: '设置',
    backHome: '回首页',
    issueSummary: {
      title: '问题汇总',
      hasErrors: '有错误',
      configTitle: '配置与视图问题',
      configEmpty: '没有配置或视图问题',
      docsTitle: '文档问题',
      docsEmpty: '没有发现文档问题',
      // 追溯规则的问题（trace/v1）：类型声明上的（没写 semantics、目标类型没启用、done/dropped 写错），和每篇判断句的。
      semanticTitle: '追溯规则的问题',
      semanticEmpty: '类型声明和判断句都没有问题',
      semanticPending: '结论还没算出来，暂时检查不了。',
      linksTitle: '正文断链',
      linksCheck: '检查正文断链',
      linksCollapse: '收起正文断链',
      linksEmpty: '正文里没有打不开的链接',
      linksCount: (n: number) => `${formatCount(n, 'zh-CN')} 条断链`,
      linksHint: '正文里的链接不算追踪关系；点开来源文档修改写坏的地址。',
      linksRetry: '重试',
    },
    language: {
      title: '语言',
      chinese: '中文',
      english: 'English',
    },
    library: {
      title: '知识库',
      path: '路径',
      documents: '文档数',
      types: '类型数',
      collections: '集合数',
      reload: '重新读取',
      layout: '文件位置：types/、<集合>/collection.yaml、.tickink/backup/。',
      missing: '知识库读不到。',
    },
    collections: {
      title: '集合',
      name: '名字',
      type: '类型',
      prefix: '编号前缀',
      documents: '文档数',
      views: '视图',
      problems: '问题',
      default: '默认',
      empty: '还没有集合，先运行 tickink init。',
      configError: '配置错误',
    },
    viewProblems: {
      title: '视图配置问题',
      empty: '没有视图配置问题。',
      typesUnavailable: '读不到类型，暂时检查不了视图配置。',
      item: (collection: string, problem: string) => `${collection}　${problem}`,
    },
    snippet: {
      missing: '缺少看板视图',
      copy: '复制看板配置片段',
      traceMissing: '缺少追溯视图',
      traceCopy: '复制追溯视图配置片段',
      copied: '已复制',
      where: '粘到 <集合>/collection.yaml 的 views: 列表末尾，缩进两个空格。',
      noEnum: '这个类型没有推得出的生命周期字段（类型文件没写 semantics: trace/v1，或者一个枚举字段都没有），看板的分组列没有可用的字段。',
      // 类型没有连着别的关系：追溯视图只能展开同名文件夹里的子项，不值得多加一个视图。
      noRelation: '这个类型没有连着别的关系，追溯视图里只能展开同名文件夹里的子项；层级看树形视图就够了。',
      failed: '复制失败，请手动选中下面的文本复制。',
    },
    presentation: {
      title: '呈现与引擎',
      engineVersion: '引擎版本',
      apiVersion: '库接口版本',
      name: '名称',
      version: '版本',
      prefix: '前缀',
      views: '视图类型',
      isDefault: '默认呈现',
      none: '没有安装呈现。',
      warnings: '跳过的呈现',
      loadFailed: '呈现清单读不到。',
    },
  },
  create: {
    title: (label: string) => `新建${label}`,
    submit: '创建',
    cancel: '取消',
    required: '请填写必填的字段',
    refOption: (label: string) => `新建${label}…`,
  },
  // 导出一条关系的追溯表（浏览器里生成文件下载，取代原命令行的 export）。
  exporting: {
    open: '导出…',
    title: '导出关系',
    hint: '按一条引用关系导出整张追溯表：谁指向谁、没有被指向的、没有来源的、不满足的和断链。内容同原来命令行导出的表格。',
    relation: '关系',
    format: '格式',
    csv: 'CSV（表格软件打开）',
    markdown: 'Markdown（贴进文档）',
    download: '下载',
    cancel: '取消',
    failed: '导出失败',
    pending: '结论还没算出来，稍等再导出。',
  },
  upload: {
    hint: '粘贴图片、拖入文件，或点这里选择',
    // 草稿还没有文件，附件没处放。
    draftHint: '保存之后才能插入附件',
    failed: '上传失败',
    tooLarge: '文件超过 20 MB',
    unsupported: '这种文件不能上传',
    uploading: '正在上传…',
  },
  errors: {
    LIBRARY_NOT_FOUND: () => '这个路径不是一个目录。',
    TYPE_NOT_FOUND: (p) => `类型不存在：${p.type ?? ''}`,
    COLLECTION_NOT_FOUND: (p) => `集合不存在：${p.collection ?? ''}`,
    DOC_NOT_FOUND: (p) => `文档不存在：${p.id ?? ''}`,
    CONFIG_INVALID: (p) => `${p.collection ?? p.type ?? '配置'}有错误，现在不能写入。`,
    COLLECTION_PREFIX_TAKEN: (p) => `编号前缀 ${p.prefix ?? ''} 已经被集合 ${p.collection ?? '另一个集合'} 用了。`,
    DOC_INVALID: () => '文档校验不通过，文件没有写入。',
    DOC_NOT_EDITABLE: () => '这篇文档在应用里只读。',
    REV_CONFLICT: () => '文件已在别处被修改。',
    WRITE_FAILED: () => '写文件失败，检查磁盘空间和权限。',
    ENCODING_ERROR: () => '文件不是合法的 UTF-8。',
    PATH_INVALID: () => '路径不合法。',
    FILE_TYPE_NOT_ALLOWED: (p) => `不能上传这种文件${p.extension ? `（.${p.extension}）` : ''}。`,
    REQUEST_REJECTED: () => '请求被拒绝。',
    PAYLOAD_TOO_LARGE: () => '内容超过大小上限。',
    RENDER_ERROR: () => '渲染失败。',
    BAD_REQUEST: () => '请求不合法。',
    NOT_FOUND: () => '找不到要访问的东西。',
    INTERNAL: () => '引擎内部错误。',
    NETWORK: () => '连不上引擎，它可能已经退出了。',
  } satisfies Record<ErrorCode, (p: CodeParams) => string>,
  issues: {
    TYPE_NAME_INVALID: (p) => `类型名不合法：${p.name ?? ''}`,
    TYPE_YAML_SYNTAX: () => 'YAML 语法错误',
    TYPE_NOT_MAPPING: () => '文件不是一个映射',
    TYPE_UNREADABLE: () => '文件读不出来',
    TYPE_ENCODING: () => '不是合法的 UTF-8，请用 UTF-8 编码重新保存',
    TYPE_FIELDS_INVALID: () => 'fields 不是映射',
    TYPE_FIELD_NAME_INVALID: (p) => `字段名不合法：${p.name ?? ''}`,
    TYPE_FIELD_INVALID: (p) => `字段定义不合法：${p.field ?? ''}`,
    TYPE_FIELD_TYPE_UNKNOWN: (p) => `字段 ${p.field ?? ''} 的类型不认识：${p.type ?? ''}`,
    TYPE_FIELD_DEFAULT_INVALID: (p) => `字段 ${p.field ?? ''} 的默认值和类型不符`,
    TYPE_FIELD_OF_INVALID: (p) =>
      `字段 ${p.field ?? ''} 的 of 不可用（${p.of ?? ''}）：它只能写在 ref 和 refs 字段上，并且要是一个存在的类型名。只影响选值时的补全。`,
    TYPE_FIELD_TRACE_INVALID: (p) =>
      `字段 ${p.field ?? ''} 的 trace 不可用：它只能写在 ref 和 refs 字段上，取值只能是 derive、depends 或 affects。不分上下游的双向关系改写 symmetric: true。只影响追溯里的结论。`,
    TYPE_FIELD_SYMMETRIC_INVALID: (p) =>
      `字段 ${p.field ?? ''} 的 symmetric 不可用：它只能写在 ref 和 refs 字段上，并且是 true 或 false。只影响追溯里的分组。`,
    TYPE_FIELD_INDEPENDENT_INVALID: (p) =>
      `字段 ${p.field ?? ''} 的 independent 不可用（${p.independent ?? ''}）：它只能写在 ref 和 refs 字段上，形如 {by: <字段>, from: <字段>}，两个都得是本类型和被指向类型里的字符串或字符串列表字段。只影响追溯里的提醒。`,
    TYPE_FIELD_JUDGMENT_MULTIPLE: (p) =>
      `类型 ${p.type ?? ''} 声明了多个 judgment 字段：一个类型至多一个，这个类型的判断整体不下结论，不按字段顺序取第一个。`,
    TYPE_SEMANTICS_MISSING: (p) =>
      p.reason === 'target'
        ? `字段 ${p.field ?? ''} 的关系指向类型 ${p.targetType ?? ''}，它没有声明 semantics: trace/v1：这条关系只列出指向的文档，不下结论。`
        : `类型 ${p.type ?? ''} 的字段上写了语义声明（${p.fields ?? ''}），但类型没有声明 semantics: trace/v1：这些声明不生效，也不会因为写了它们就把这个类型当作启用了。`,
    TYPE_FIELD_JUDGMENT_INVALID: (p) =>
      `字段 ${p.field ?? ''} 的 judgment 不可用：它只能是 true，并且只能写在 string 字段上。写错了按普通字符串处理，不作判断字段。只影响追溯里的结论。`,
    TYPE_ENUM_DONE_INVALID: (p) =>
      `字段 ${p.field ?? ''} 的 done 不可用${p.value !== undefined ? `（${p.value}）` : ''}：它只能是这个枚举字段的取值组成的列表。只影响追溯里的结论。`,
    TYPE_ENUM_DROPPED_INVALID: (p) =>
      `字段 ${p.field ?? ''} 的 dropped 不可用${p.value !== undefined ? `（${p.value}）` : ''}：它只能是这个枚举字段的取值组成的列表；两边都列了同一个取值、或者一个类型里有两个枚举字段写了它时，整份当作没写。只影响追溯里的结论。`,
    TYPE_ENUM_NO_VALUES: (p) => `枚举字段 ${p.field ?? ''} 没有取值`,
    TYPE_ENUM_VALUE_INVALID: (p) => `枚举取值不合法：${p.value ?? ''}`,
    TYPE_ENUM_VALUE_AMBIGUOUS: (p) => `枚举取值 ${p.value ?? ''} 会和布尔或空值混淆`,
    TYPE_ENUM_DUPLICATE_VALUE: (p) => `枚举取值重复：${p.value ?? ''}`,
    TYPE_ENUM_DEFAULT_NOT_IN_VALUES: (p) => `字段 ${p.field ?? ''} 的默认值不在取值里`,
    TYPE_LABEL_INVALID: () => '显示名不合法',
    TYPE_LABELS_INVALID: () => '枚举显示名不合法',
    TYPE_BODY_TEMPLATE_INVALID: () => 'bodyTemplate 不是字符串',
    TYPE_SECTIONS_INVALID: (p) =>
      `sections 里有一项不是单行的标题，已经跳过：${p.value === '' ? '（空）' : p.value ?? ''}。只影响编辑器里的空栏。`,
    TYPE_ATTACHMENTS_INVALID: (p) => `附件目录不合法：${p.path ?? ''}`,
    TYPE_MANAGED_INVALID: (p) => `managed 只能是 created 或 updated：${p.field ?? ''}`,
    TYPE_MANAGED_NOT_DATETIME: (p) => `托管字段必须是 datetime：${p.field ?? ''}`,
    TYPE_MANAGED_REQUIRED: (p) => `托管字段名不对：${p.field ?? ''}`,
    COLLECTION_YAML_SYNTAX: () => 'YAML 语法错误',
    COLLECTION_NOT_MAPPING: () => '文件不是一个映射',
    COLLECTION_UNREADABLE: () => '文件读不出来',
    COLLECTION_ENCODING: () => '不是合法的 UTF-8，请用 UTF-8 编码重新保存',
    COLLECTION_AT_ROOT: () => '知识库根目录里不能放 collection.yaml',
    COLLECTION_TYPE_MISSING: () => '没有写 type',
    COLLECTION_TYPE_NOT_FOUND: (p) => `引用的类型不存在：${p.type ?? ''}`,
    COLLECTION_TYPE_INVALID: (p) => `引用的类型自己有错误：${p.type ?? ''}`,
    COLLECTION_PREFIX_MISSING: () => '没有写 idPrefix',
    COLLECTION_PREFIX_INVALID: (p) => `编号前缀不合法：${p.prefix ?? ''}`,
    COLLECTION_PREFIX_DUPLICATE: (p) => `编号前缀和 ${p.other ?? '另一个集合'} 相同：${p.prefix ?? ''}`,
    COLLECTION_PREFIX_OVERLAP: (p) =>
      `编号前缀 ${p.prefix ?? ''} 和 ${p.other ?? '另一个集合'} 的前缀重叠：带文件夹的编号会把另一个集合的编号也认成自己的`,
    COLLECTION_FORMAT_INVALID: (p) =>
      `idFormat 不合法：${p.value ?? ''}。只能是 "{prefix}-{number}" 或 "{prefix}-{folder}-{number}"`,
    COLLECTION_WIDTH_INVALID: (p) => `idWidth 不合法：${p.value ?? ''}，要是不写，默认 4`,
    COLLECTION_STORAGE_UNKNOWN: (p) => `存储后端没有注册：${p.storage ?? ''}`,
    COLLECTION_RENDER_INVALID: () => 'render.rawHtml 不是布尔值',
    DOC_READ_FAILED: () => '文件读不出来',
    DOC_ENCODING: () => '不是合法的 UTF-8',
    DOC_FRONTMATTER_MISSING: () => '文件不是以 --- 开头',
    DOC_FRONTMATTER_UNTERMINATED: () => '找不到结束的 ---',
    DOC_FRONTMATTER_EMPTY: () => 'frontmatter 里一个键都没有',
    DOC_FRONTMATTER_BROKEN: () => 'YAML 语法错误',
    DOC_FRONTMATTER_NOT_MAPPING: () => 'frontmatter 不是一个映射',
    DOC_FRONTMATTER_NOT_BLOCK: () => 'frontmatter 不是块写法，切不出一个键一块',
    DOC_KEY_NOT_SCALAR: () => '键不是标量',
    DOC_KEY_DUPLICATE: (p) => `重复的键：${p.key ?? ''}（第一次在第 ${p.firstLine ?? ''} 行）`,
    DOC_YAML_TAG: () => '用了自定义的 YAML tag',
    DOC_TYPE_MISMATCH: (p) => `type 和集合不一致：应为 ${p.expected ?? ''}，实际是 ${p.actual ?? ''}`,
    DOC_FIELD_REQUIRED: (p) => `缺少必填字段：${p.field ?? ''}`,
    DOC_FIELD_INVALID: (p) => `字段 ${p.field ?? ''} 的值不符合类型${p.type ? `（${p.type}）` : ''}`,
    // 序号不够集合的 idWidth 位时带上 width。
    DOC_ID_INVALID: (p) =>
      p.width === undefined
        ? `文件名不是编号：${p.name ?? ''}，要到应用外改名`
        : `序号不够 ${p.width} 位：${p.name ?? ''}，要到应用外改名`,
    DOC_PREFIX_MISMATCH: (p) => `文件名的前缀不属于这个集合：应以 ${p.expected ?? ''} 开头，实际是 ${p.actual ?? ''}`,
    DOC_ID_DUPLICATE: (p) => `编号重复：${p.id ?? ''}`,
    DOC_ID_RETIRED: (p) => `这个编号已经退役：${p.id ?? ''}。文件内容不是删除时那一份，不会接管旧引用；请改名，或者恢复原文档后删掉 .tickink/tombstones/ 里它的 .tomb 文件`,
    DOC_REF_NOT_FOUND: (p) => `字段 ${p.field ?? ''} 指向的编号不存在：${p.ref ?? ''}`,
    DOC_REF_DELETED: (p) => `字段 ${p.field ?? ''} 指向的文档已经删除：${p.ref ?? ''}`,
    DOC_REF_AMBIGUOUS: (p) => `字段 ${p.field ?? ''} 指向的编号被多篇文档占用：${p.ref ?? ''}`,
    DOC_REF_INVALID: (p) => `字段 ${p.field ?? ''} 写的不是编号：${p.ref ?? ''}`,
    DOC_REF_TYPE_MISMATCH: (p) => `字段 ${p.field ?? ''} 应当指向 ${p.of ?? ''} 类型的文档，${p.ref ?? ''} 是 ${p.actual ?? ''}`,
    DOC_CONDITION_INVALID: (p) => {
      const tail = '未判，当作没有条件。';
      const head = `判断写错了（${p.value ?? ''}）：`;
      switch (p.reason) {
        case 'syntax':
          return `${head}切不出“all/any <类型> [of <锚点>] [where <字段> in <取值> and] [if] <条件>”的形状，各段之间只能有一个空格。${tail}`;
        case 'semantics':
          return p.missing === '1'
            ? `${head}类型 ${p.name ?? ''} 不在这个库里。${tail}`
            : `${head}类型 ${p.name ?? ''} 没有声明 semantics: trace/v1，不在判断的范围内。${tail}`;
        case 'target':
          return `${head}${p.name ?? ''} 不是这个库里的字段，或者字段的种类不对。${tail}`;
        case 'values':
          return `${head}取值 ${p.name ?? ''} 不在可选值里。${tail}`;
        case 'relation':
          return `${head}${p.name ?? ''} 这条引用不指向查的那个类型。${tail}`;
        case 'scope':
          return `${head}锚点 ${p.name ?? ''} 和查的那个类型的同名字段连不上，限定不了范围。${tail}`;
        default:
          return `${head}和类型声明对不上。${tail}`;
      }
    },
    DOC_KEY_UNDECLARED: (p) => `类型没有声明这个键：${p.key ?? ''}`,
    DOC_PARENT_MISSING: (p) =>
      `文件夹 ${p.folder ?? ''} 以编号 ${p.parent ?? ''} 命名，但没有这个编号的文档；放在里面的文档没有上级。`,
    LINK_UNAVAILABLE: (p) => `链接指向的东西取不到：${p.target ?? ''}`,
  } satisfies Record<IssueCode, (p: CodeParams) => string>,
  views: {
    VIEW_LIST_INVALID: () => 'views 必须是非空的列表',
    VIEW_INVALID: (p) => `第 ${p.view ?? ''} 个视图的配置不合法`,
    VIEW_UNKNOWN_TYPE: (p) => `这个呈现不提供视图类型 ${p.type ?? ''}`,
    VIEW_ID_INVALID: (p) => `视图 id 不合法：${p.id ?? ''}`,
    VIEW_ID_DUPLICATE: (p) => `视图 id 重复：${p.id ?? ''}`,
    VIEW_NAME_INVALID: (p) => `视图 ${p.id ?? ''} 的名字不合法`,
    VIEW_COLUMNS_INVALID: (p) => `视图 ${p.id ?? ''} 的 columns 必须是非空列表`,
    VIEW_COLUMN_UNKNOWN: (p) => `视图 ${p.id ?? ''} 里有未知的列：${p.column ?? ''}`,
    VIEW_SORT_INVALID: (p) => `视图 ${p.id ?? ''} 的排序不合法`,
    VIEW_GROUPBY_REQUIRED: (p) => `看板 ${p.id ?? ''} 没有写 groupBy`,
    VIEW_GROUPBY_FIELD_INVALID: (p) => `看板 ${p.id ?? ''} 的 groupBy 必须是枚举字段或单个引用字段：${p.field ?? ''}`,
    VIEW_ORDER_INVALID: (p) => `看板 ${p.id ?? ''} 的 order 必须是取值列表`,
    VIEW_ORDER_UNKNOWN: (p) => `看板 ${p.id ?? ''} 的 order 里有未知取值：${p.value ?? ''}`,
    VIEW_ORDER_DUPLICATE: (p) => `看板 ${p.id ?? ''} 的 order 里有重复：${p.value ?? ''}`,
    VIEW_SHOW_INVALID: (p) => `视图 ${p.id ?? ''} 的 show 必须是字段列表`,
    VIEW_SHOW_UNKNOWN: (p) => `视图 ${p.id ?? ''} 的 show 里有未知字段：${p.field ?? ''}`,
    VIEW_COLOR_INVALID: (p) =>
      `视图 ${p.id ?? ''} 的 colors 里有不认识的项：${p.entry ?? ''}。取值要在 groupBy（看板）或 status（矩阵）的取值表里，色调只能是 neutral、accent、ok、warn、danger。`,
    VIEW_LANE_INVALID: (p) =>
      `看板 ${p.id ?? ''} 的条目设置里有不认识的项${p.lane ? `（${p.lane}）` : ''}${p.entry ? `：${p.entry}` : ''}。lanes 的键要是 groupBy 的取值，other 是兜底条目“其他”，display 只能是 show、auto、hidden。`,
    VIEW_LINK_REQUIRED: (p) => `矩阵 ${p.id ?? ''} 没有写 link，或者它不是“类型.字段”`,
    VIEW_LINK_INVALID: (p) => `矩阵 ${p.id ?? ''} 的 link 不成立：${p.link ?? ''} 不是某个类型上的引用字段`,
    VIEW_LINK_SIDE: (p) =>
      `矩阵 ${p.id ?? ''} 对不上：这个集合的类型 ${p.type ?? ''} 得是关系 ${p.link ?? ''} 的两头之一；行是写了这个字段的类型时，关系只能指向一种类型`,
    VIEW_MATRIX_COLUMNS: (p) =>
      `矩阵 ${p.id ?? ''} 的 columns 要写关系另一头的类型 ${p.expected ?? ''}，现在写的是 ${p.columns ?? ''}`,
    VIEW_STATUS_NOT_ENUM: (p) =>
      `矩阵 ${p.id ?? ''} 的 status 必须是关系所在类型的枚举字段：${p.field ?? ''}。已回落到生命周期字段，没有就不着色`,
    VIEW_STATUS_REQUIRED: (p) =>
      `矩阵 ${p.id ?? ''} 没有写 status，关系所在类型也没有声明生命周期字段：请显式选一个枚举字段着色`,
  } satisfies Record<ViewCode, (p: CodeParams) => string>,
};

export type Messages = typeof zhCN;
