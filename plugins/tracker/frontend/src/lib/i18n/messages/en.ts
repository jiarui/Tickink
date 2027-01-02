import { formatCount, formatList } from '../../format/format';
import { counted } from '../plural';
import type { Messages } from './zh-CN';

export const en: Messages = {
  app: {
    loading: 'Loading…',
    unexpected: 'Something went wrong.',
    retry: 'Try again',
    reloadPage: 'Reload the page',
    notFound: 'There is no page at this address.',
    backHome: 'Back to home',
    noPresentation: 'No presentation is available.',
  },
  common: {
    remove: (name: string) => `Remove ${name}`,
  },
  nav: {
    home: 'Home',
    settings: 'Settings',
    settingsIssues: 'Issue summary has error-level issues; click to review',
    refresh: 'Reload from disk',
    language: 'Language',
    collection: 'Collection',
    collections: 'Collections',
  },
  palette: {
    placeholder: 'Jump to a document…',
    empty: 'No matching document.',
    keys: '↑↓ to move · Enter to open · Esc to close',
  },
  home: {
    title: 'Collections',
    // The home page's other view: a table over the whole library. The cards view keeps the home page's old title.
    tableView: 'All documents',
    empty: 'This library has no collections yet. Run tickink init to copy the seed files, or click "New collection".',
    count: (n: number) => counted(n, 'en', '# document', '# documents'),
    // 集合卡片上的“新建”：文字是“新建”加类型的标签，标签来自类型文件。
    create: (type: string) => `New ${type}`,
    configError: 'Configuration error',
    problems: 'Configuration problems',
    openIssues: 'View all issues on the Settings page',
    missing: 'The library cannot be read.',
    dueOverdue: (n: number) => `Overdue ${formatCount(n, 'en')}`,
    dueWeek: (n: number) => `Due within 7 days ${formatCount(n, 'en')}`,
  },
  newCollection: {
    title: 'New collection',
    name: 'Name',
    type: 'Type',
    prefix: 'ID prefix',
    format: 'ID format',
    formatPlain: 'Prefix and number (T-0001)',
    formatFolder: 'Prefix, folder and number (REQ-SYS-SW-SECURITY-001)',
    width: 'ID digits',
    badName: 'The name is one folder under the library root: it cannot start with a dot, contain slashes, or be called types or files.',
    badType: 'Pick a type.',
    badPrefix: 'The prefix starts with an uppercase letter and continues with uppercase letters, digits or hyphens, up to 32 characters.',
    badWidth: 'The ID has 1 to 12 digits.',
    noTypes: 'The types cannot be read, so no collection can be created right now.',
  },
  list: {
    newDoc: 'New',
    search: 'Search titles and IDs',
    searchRef: (label: string) => `Search ${label}`,
    choose: 'Select…',
    choiceSummary: (labels: string[]) => labels.join(', '),
    filterBy: (label: string, value: string) => (value === '' ? `Filter by ${label}` : `Filter by ${label}: ${value}`),
    noMatch: 'No matching values',
    addFilterValue: (label: string) => `Type a ${label} value and press Enter`,
    tags: 'Tags',
    folder: 'Folder',
    allFolders: 'All',
    unset: 'Not set',
    other: 'Other',
    clear: 'Clear filters',
    empty: 'No documents match these filters',
    emptyCollection: 'This collection is empty',
    createFirst: 'Create the first one',
    page: (page: number, total: number) =>
      `Page ${formatCount(page, 'en')} · ${counted(total, 'en', '# document', '# documents')}`,
    previous: 'Previous',
    next: 'Next',
    columns: {
      id: 'ID',
      folder: 'Folder',
      tags: 'Tags',
      created: 'Created',
      updated: 'Updated',
      // Only on a library-wide table spanning several types: which type of document this row is.
      type: 'Type',
    },
    errorRow: 'This document has problems',
    childOf: (id: string) => `Sub-item of ${id}`,
    sort: (name: string) => `Sort by ${name}`,
    from: 'From',
    to: 'To',
    loading: 'Loading…',
    total: (n: number) => counted(n, 'en', '# document', '# documents'),
    hits: (hits: number, whole: number) =>
      `${counted(hits, 'en', '# match', '# matches')} of ${counted(whole, 'en', '# document', '# documents')}`,
    density: 'Density',
    densityCompact: 'Compact',
    densityNormal: 'Normal',
    densityRoomy: 'Roomy',
    // The derived table view: the tab and header name when the configuration has no table view.
    tableView: 'Table',
    views: 'Views',
    viewIssues: 'The view configuration has problems',
    configReadonly: 'This collection has configuration errors and is read-only.',
    filters: 'Filters',
    showFilters: 'Show filters',
    hideFilters: 'Hide filters',
    pair: (label: string, value: string) => `${label}: ${value}`,
    rangeBoth: (field: string, from: string, to: string) => `${field}: ${from} to ${to}`,
    rangeFrom: (field: string, from: string) => `${field}: from ${from}`,
    rangeTo: (field: string, to: string) => `${field}: until ${to}`,
    // Chips for an expansion used as a filter: what target points to along the relation, or what points at target.
    expansionForward: (relation: string, target: string) => `${relation}: what ${target} points to`,
    expansionReverse: (relation: string, target: string) => `${relation}: pointing at ${target}`,
    // Two rows the filter bar gains on a library-wide list: narrow by collection, add a row for a field.
    collections: 'Collections',
    pickField: 'Filter by field',
    // 按结论的条件，片写成“结论词: 说明”，和追溯面板的徽章同一口径。
    // 类型的 label 是单数而且大写，所以只放在 any / some / every / no 后面：那里的单数是合语法的。其余的位置用 documents 加 counted。
    // 没有任何文档沿这条关系指向它（需求没有被任务落实）。
    unreferencedBy: (holder: string, field: string) => `Not covered: not pointed at by any ${holder} through “${field}”`,
    // The reference field itself is unset (dropped documents do not count): derived requirements with no source.
    // 落在集合自己这一侧的片只写字段、不写类型：片就贴在这个集合的页上，类型名不带信息。
    // 条件被贴到别的集合的地址上时，由 semanticElsewhere 说清筛的是谁。
    unsourcedBy: (field: string) => `No source: “${field}” is not set`,
    unreachedBy: (holder: string, field: string) => `Not reached: pointed at by some ${holder} through “${field}”, but not all met`,
    unmet: 'Judgment not met',
    // 阻塞和成环看的是自己指出去的边；还没做完看的是谁指着自己，所以它要写类型。
    blockedBy: (field: string) => `Blocked: some documents in “${field}” are not done yet`,
    pendingBy: (holder: string, field: string) => `Not done: some ${holder} pointing at it through “${field}” is not done yet`,
    cycleBy: (field: string) => `In a cycle: “${field}” leads back to this document`,
    overlapBy: (field: string) => `Overlap: both sides of “${field}” share a value`,
    // The name of that row in the expanded filter panel.
    judged: 'By findings',
    // 结论冲着别的类型的文档去，贴到了这个集合的地址上：列表本来就是空的，说清它筛的是谁。
    semanticElsewhere: (types: string[]) => `This finding is about ${types.join(', ')} documents, which are not in this collection: `,
    // Deadline reminders on rows, cards and the dialog header: overdue and due today use the warning colours, due soon is neutral.
    dueOverdue: (n: number) => counted(n, 'en', '# day overdue', '# days overdue'),
    dueToday: 'Due today',
    dueSoon: (n: number) => counted(n, 'en', 'due in # day', 'due in # days'),
    // Quick chips on a deadline row. The address bar carries the keyword, expanded against the day it is opened,
    // so the chip in the collapsed bar uses the same words.
    dueOverdueChip: 'Overdue',
    dueTodayChip: 'Today',
    dueWeekChip: 'Within 7 days',
    dueMonthChip: 'This month',
  },
  doc: {
    saved: 'Saved',
    close: 'Close',
    done: 'Done',
    saving: 'Saving…',
    dirty: 'Unsaved changes',
    failed: 'Save failed',
    conflict: 'The file was changed somewhere else.',
    conflictHint: 'Nothing is saved automatically until you choose.',
    reload: 'Reload (discard my changes)',
    overwrite: 'Overwrite with my version',
    readonly: 'This document is read-only in the app: its frontmatter is broken and has to be fixed outside.',
    readonlyConfig: 'This document is read-only in the app: its collection has configuration errors that have to be fixed outside.',
    issues: 'Document problems',
    raw: 'Show the raw file',
    edit: 'Edit',
    delete: 'Delete',
    deleteTitle: 'Delete this document?',
    deleteBody:
      'This cannot be undone in the app. A copy of the previous content is kept under .tickink/backup/; everything else relies on your own backups.',
    deleteBodyWithChildren: (n: string) =>
      `It still has ${n} ${n === '1' ? 'child' : 'children'}. After the delete they have no parent and are marked "No parent" in the tree. This cannot be undone in the app. A copy of the previous content is kept under .tickink/backup/; everything else relies on your own backups.`,
    // The delete hit a rev conflict: the file changed on disk. Clicking Delete again deletes it as it is now.
    deleteConflict:
      'This document changed on disk, so it was not deleted with the old content. Click "Delete" again to delete it as it is now; to see what changed first, cancel and reopen it.',
    trace: {
      title: 'Trace',
      upstream: 'Upstream',
      downstream: 'Downstream',
      related: 'Related',
      all: 'All',
      group: (type: string, field: string) => `${type} · ${field}`,
      parent: 'Parent',
      children: 'Sub-items',
      none: (type: string) => `No ${type} points at this document yet.`,
      empty: 'No trace entries yet.',
      noneChildren: 'No sub-items yet.',
      progress: (field: string, done: number, total: number) => `${field} ${formatCount(done, 'en')}/${formatCount(total, 'en')} done`,
      uncovered: (type: string) => `Not covered: no ${type} implements it yet`,
      // trace: derive 的上游是空的：这一篇没有写它的来处。
      unsourced: 'No source',
      // 未覆盖和无来源的徽章旁边：这个集合里所有没被指向的、所有没写来处的，到表格里看。
      showAll: 'See all in the table',
      blocked: (field: string, n: number) =>
        `Blocked: ${counted(n, 'en', '# document', '# documents')} in “${field}” ${n === 1 ? 'is' : 'are'} not done yet`,
      // trace: affects 的下游里有没到 done 的：指向这一篇的问题报告还有没关闭的。
      pending: (n: number) =>
        `${counted(n, 'en', '# document', '# documents')} pointing here ${n === 1 ? 'is' : 'are'} not done yet`,
      // 这一组里有作废的：它们照实列在组里，只是不参与判断。
      dropped: (n: number) => `Dropped ${formatCount(n, 'en')}`,
      // Progress: one line for every enum field of the listed type that declares done, named after the field;
      // the denominator is the documents that are not dropped.
      // 字段声明了 independent：这一组里有 n 篇的 theirs 和这一篇的 mine 有一样的值（评审人也是作者）。
      overlap: (n: number, theirs: string, mine: string) =>
        `Overlap: ${counted(n, 'en', '# document', '# documents')} ${n === 1 ? 'shares' : 'share'} a “${theirs}” with the “${mine}” here`,
      // 展开路径上已经有这一篇：只列出来，不再展开。
      loopBack: 'Looped',
      // This document sits on a dependency cycle: the documents of the cycle. Not the same as the
      // row's "Looped", which is about the expansion path.
      depCycle: (ids: string[]) => `Dependency cycle: ${formatList(ids, 'en')}`,
      missing: 'Document not found',
      bodyLinks: 'Body links',
      bodyBacklinks: 'Body backlinks',
      linkNotFound: 'Link target does not exist',
      linkDeleted: 'Link target was deleted',
      linkAmbiguous: 'Link address is ambiguous',
      create: (type: string) => `New ${type}`,
      createChild: 'New sub-item',
      // The trace view on a collection: the name of the sort menu's column of actions.
      actions: 'Trace actions',
      satisfied: (met: number, total: number) => `Satisfied ${formatCount(met, 'en')}/${formatCount(total, 'en')}`,
      unjudged: (n: number) => `Not judged ${formatCount(n, 'en')}`,
      met: 'Met',
      unmet: 'Not met',
      noVerdict: 'Not judged',
      // The tooltip of a badge: how many were checked and how many of them do not hold; nothing to check;
      // the sentence does not fit the type declarations (the document's issue says where).
      unsatisfied: (total: number, n: number) =>
        `${counted(n, 'en', '# of', '# of')} ${formatCount(total, 'en')} ${n === 1 ? 'does' : 'do'} not hold`,
      noCandidates: 'There is nothing to check',
      unfit: 'The judgment does not fit the type declarations',
      // Reached or not, judged by the engine on the library as it is now and never written to a file: every
      // document pointing here has to be met, and there has to be at least one. subject is what points here (the
      // label of the listed type on a group head, arrivalSubject on a row). When it is not reached, say why:
      // none point at it, some are not met, some cannot be judged.
      // 指着它的始终是文档，数数的那两句用 documents 作主语，类型 label 只出现在 every / no 后面。
      arrival: (subject: string, reached: boolean, none: boolean, unmet: number, unjudged: number) => {
        if (reached) return `Reached: every ${subject} pointing at it meets its judgment`;
        if (none) return `Not reached: no ${subject} points at it yet`;
        const parts: string[] = [];
        if (unmet > 0) parts.push(counted(unmet, 'en', '# document pointing at it is not met', '# documents pointing at it are not met'));
        if (unjudged > 0) parts.push(counted(unjudged, 'en', '# document pointing at it cannot be judged', '# documents pointing at it cannot be judged'));
        return `Not reached: ${parts.join(', ')}`;
      },
      arrivalSubject: 'document',
      // A row's badge is two words; the reason is in its tooltip.
      reachedMark: 'Reached',
      unreachedMark: 'Not reached',
      condition: {
        none: 'No condition (left to people)',
        hint: 'Which documents are checked, and what each of them must satisfy. With no document it is not judged.',
        quantifier: 'All or any',
        quantifiers: { all: 'All', any: 'Any' },
        type: 'Documents of type',
        scope: 'Scope',
        scopeAll: 'Whole library',
        scopeHint:
          'Only documents whose field of the same name has the same value as this document are checked; it is not judged while this document has no such value or the scope is empty.',
        filter: 'Only',
        filterAll: 'All',
        filterHint:
          'Only documents whose field takes one of the chosen values are checked; the others are neither checked nor counted, and none left counts as none at all.',
        filterValues: 'Only these values',
        ifAny: 'Met when there is none',
        ifAnyHint: 'With if: met, rather than not judged, when there is no document to check.',
        shape: 'Condition',
        shapes: { field: 'Field value', link: 'Has a reference', incoming: 'Is pointed at' },
        target: 'Field or relation',
        values: 'Values',
        where: 'Extra condition',
        whereNone: 'None',
        // One sentence shown as words.
        all: (type: string) => `Every ${type}`,
        any: (type: string) => `Any ${type}`,
        scoped: (head: string, anchor: string) => `${head} (limited by ${anchor})`,
        filtered: (head: string, field: string, values: string) => `${head} (only ${field} is ${values})`,
        ifAnyText: (head: string) => `${head}, if any`,
        fieldIn: (field: string, values: string) => `${field} is ${values}`,
        hasLink: (field: string) => `has ${field}`,
        hasIncoming: (type: string, field: string) => `is pointed at by ${type} · ${field}`,
        whereText: (field: string, values: string) => `, where ${field} is ${values}`,
        list: (items: string[]) => formatList(items, 'en'),
      },
    },
    confirmDelete: 'Delete',
    cancel: 'Cancel',
    noTitle: 'Untitled',
    properties: 'Properties',
    body: 'Body',
    emptyBody: 'The body is empty',
    saveNow: 'Save now',
    // A draft: "New" opens a document that is not on disk yet; "Save" creates the file.
    draftOf: (label: string) => `New ${label}`,
    unsaved: 'Not saved yet',
    save: 'Save',
    creating: 'Creating…',
    discardTitle: 'Discard this unsaved document?',
    discardBody: 'Nothing has been written to a file yet; what you typed is lost when you leave.',
    discard: 'Discard',
    keepEditing: 'Keep editing',
    // The way out when saving an existing document fails for a reason other than a conflict.
    discardFailedTitle: 'Discard the changes that could not be saved?',
    discardFailedBody:
      'The save did not succeed. If you discard them, these changes are gone and the file keeps the content that was last saved.',
    discardAndClose: 'Discard changes and close',
    attach: 'Attach a file',
    insertDate: 'Insert today\'s date',
    loading: 'Loading…',
    missing: 'This document does not exist; it may have been deleted.',
    openRaw: 'Raw file',
    sectionAdd: 'Add section',
    sectionTitle: 'Section title',
    sectionMenu: 'Section actions',
    sectionRename: 'Rename',
    sectionDelete: 'Delete section',
    sectionDeleteTitle: 'Delete this section?',
    sectionDeleteBody: (title: string) =>
      `“${title}” and its text will be removed from this document. A copy of the content before the save is kept under .tickink/backup/; everything else relies on your own backups.`,
    sectionExists: 'The document already has a section with this title',
  },
  board: {
    moveTo: 'Move to',
    menu: (title: string) => `Actions for ${title}`,
    moved: (title: string, column: string) => `${title} moved to ${column}`,
    moveFailed: 'This move was not saved.',
    conflictOne: (title: string) => `${title} was changed elsewhere; this move was not saved.`,
    conflictMany: (titles: string[]) => `${titles.join(', ')} were changed elsewhere; these moves were not saved.`,
    reload: 'Reload (discard these moves)',
    overwrite: 'Overwrite with these moves',
    otherHint: (field: string) =>
      `Documents with no "${field}" set, and those whose "${field}" is not in the value list`,
    unsetHint: (field: string) => `Documents with no "${field}" set`,
    hiddenLane: (title: string, n: number) =>
      counted(n, 'en', `“${title}” holds # document and is hidden on this board.`, `“${title}” holds # documents and is hidden on this board.`),
    orderMissing: (ids: string[]) => `order names ${ids.join(', ')}, which no longer exist; ignored.`,
    showInTable: 'Show in the table',
    more: (n: string) => `${n} more`,
    empty: 'No cards in this column yet',
    notDraggable: 'This document has problems and cannot be dragged',
    pathId: 'This document has no usable id and cannot be dragged in the app',
    loading: 'Loading…',
    retry: 'Retry',
    columnActions: (title: string) => `Actions for the ${title} column`,
    sort: 'Sort by',
    defaultOrder: 'Default order',
    addHere: 'New in this column',
  },
  tree: {
    actions: 'Actions for the tree',
    collapseAll: 'Collapse all',
    expand: (title: string) => `Expand ${title}`,
    collapse: (title: string) => `Collapse ${title}`,
    addChild: 'New child',
    // New folder in the tree: asking the name opens a draft placed in it; the folder is created on save.
    newFolder: 'New folder',
    folderName: 'Folder name',
    folderNameEmpty: 'Give the folder a name',
    folderNameReserved: 'A folder name cannot start with a dot or contain slashes',
    folderNamePlain:
      'Numbers in this collection include the folder name, so it may only use uppercase letters and digits, up to 32',
    children: (n: number) => counted(n, 'en', '# document in the subtree', '# documents in the subtree'),
    orphan: 'No parent',
    orphanHint:
      'This folder is named after a document that is not beside it; the documents inside it have no parent.',
    tooMany: (shown: string, total: string) =>
      `${total} documents match; only the first ${shown} are placed in the tree.`,
    // Moving: drop on another row, or pick a place from the "Move to" menu. Another document means its same-named
    // sub-folder; a group folder and the collection root work too.
    moveTo: 'Move to',
    menu: (title: string) => `Actions for ${title}`,
    rootFolder: 'Collection root',
    dropOn: (title: string) => `Drop to move under “${title}”`,
    dropRoot: 'Drop to move to the root',
    rootZone: 'Drop here to move back to the top level',
    dropNone: 'Drop on another document or on a folder',
    moved: (title: string, target: string) => `${title} moved under ${target}`,
    movedRoot: (title: string) => `${title} moved to the root`,
    moveRetried: 'Moved again with what is on disk now.',
    moveFailed: 'The move did not go through.',
    conflictOne: (title: string) => `${title} changed elsewhere and was not moved.`,
    conflictMany: (titles: string[]) => `${titles.join(', ')} changed elsewhere and were not moved.`,
    reload: 'Reload',
    moveAgain: 'Move again with what is on disk',
    clearError: 'Clear',
  },
  matrix: {
    actions: 'Matrix actions',
    // The three numbers on top count the whole library.
    uncovered: (n: number) => `Uncovered ${formatCount(n, 'en')}`,
    unlinked: (n: number) => `No source ${formatCount(n, 'en')}`,
    broken: (n: number) => `Broken links ${formatCount(n, 'en')}`,
    unmet: (n: number) => `Not met ${formatCount(n, 'en')}`,
    unmetTitle: (holder: string) => `${holder} whose condition is not met`,
    // The title of the list that opens under a number.
    uncoveredTitle: (holder: string) => `No ${holder} implements them yet`,
    unlinkedTitle: (holder: string, field: string) => `${holder} without “${field}”`,
    brokenTitle: (holder: string, field: string) =>
      `${holder} whose “${field}” points at a document that cannot be found`,
    none: 'There are none.',
    // The marks on a row are short so the row is not stretched; the tooltip explains.
    uncoveredMark: 'Uncovered',
    unlinkedMark: 'No source',
    unlinkedHint: (field: string) => `No source: “${field}” is not set`,
    // Columns beyond the limit are merged into one; a cell says how many of its row are in there.
    others: (n: number) => counted(n, 'en', '# other column', '# other columns'),
    plus: (n: number) => `+${formatCount(n, 'en')}`,
    columnCount: (n: number) => counted(n, 'en', '# cell on this page', '# cells on this page'),
    // The legend: cells without a value, and values outside the value list.
    legend: 'Legend',
    noValue: 'No value',
    outOfTable: 'Not in the value list',
    // Tooltips of cells and column heads.
    cell: (id: string, title: string, state: string) => (state === '' ? `${id} ${title}` : `${id} ${title} · ${state}`),
  },
  settings: {
    title: 'Settings',
    backHome: 'Back to home',
    issueSummary: {
      title: 'Issue summary',
      hasErrors: 'Has errors',
      configTitle: 'Configuration and view issues',
      configEmpty: 'No configuration or view issues',
      docsTitle: 'Document issues',
      docsEmpty: 'No document issues found',
      // Issues of the trace rules (trace/v1): type declarations (no semantics, target not enabled, bad done/dropped) and every judgment sentence.
      semanticTitle: 'Trace rule issues',
      semanticEmpty: 'No issues in type declarations or judgment sentences',
      semanticPending: 'Results are not ready yet; cannot check for now.',
      linksTitle: 'Broken body links',
      linksCheck: 'Check body links',
      linksCollapse: 'Collapse body links',
      linksEmpty: 'No broken links in document bodies',
      linksCount: (n: number) => counted(n, 'en', '# broken link', '# broken links'),
      linksHint: 'Body links do not create tracking relations. Open a source document to fix broken addresses.',
      linksRetry: 'Retry',
    },
    language: {
      title: 'Language',
      chinese: '中文',
      english: 'English',
    },
    library: {
      title: 'Library',
      path: 'Path',
      documents: 'Documents',
      types: 'Types',
      collections: 'Collections',
      reload: 'Reload from disk',
      layout: 'Files live under types/, <collection>/collection.yaml and .tickink/backup/.',
      missing: 'The library cannot be read.',
    },
    collections: {
      title: 'Collections',
      name: 'Name',
      type: 'Type',
      prefix: 'ID prefix',
      documents: 'Documents',
      views: 'Views',
      problems: 'Problems',
      default: 'default',
      empty: 'No collections yet. Run tickink init first.',
      configError: 'Configuration error',
    },
    viewProblems: {
      title: 'View configuration problems',
      empty: 'No view configuration problems.',
      typesUnavailable: 'Types cannot be read, so view configuration cannot be checked right now.',
      item: (collection: string, problem: string) => `${collection} — ${problem}`,
    },
    snippet: {
      missing: 'No kanban view',
      copy: 'Copy kanban configuration',
      traceMissing: 'No trace view',
      traceCopy: 'Copy trace configuration',
      copied: 'Copied',
      where: 'Paste it at the end of the views: list in <collection>/collection.yaml, indented two spaces.',
      noEnum: 'This type has no derivable lifecycle field (its type file has no semantics: trace/v1, or no enum field at all), so there is no field to group the kanban by.',
      // 类型没有连着别的关系：追溯视图只能展开同名文件夹里的子项，不值得多加一个视图。
      noRelation:
        'This type is not linked to any other, so the trace view could only expand children in same-named folders. The tree view covers that.',
      failed: 'Copy failed. Select the text below and copy it manually.',
    },
    presentation: {
      title: 'Presentations and engine',
      engineVersion: 'Engine version',
      apiVersion: 'Library API version',
      name: 'Name',
      version: 'Version',
      prefix: 'Prefix',
      views: 'View types',
      isDefault: 'Default',
      none: 'No presentation is installed.',
      warnings: 'Skipped presentations',
      loadFailed: 'The presentation list cannot be read.',
    },
  },
  create: {
    title: (label: string) => `New ${label}`,
    submit: 'Create',
    cancel: 'Cancel',
    required: 'Fill in the required fields',
    refOption: (label: string) => `New ${label}…`,
  },
  // Exporting one relation's trace table (generated in the browser and downloaded; replaces the old CLI export).
  exporting: {
    open: 'Export…',
    title: 'Export a relation',
    hint: 'Exports the whole trace table of one reference relation: who points at whom, the unpointed, the unsourced, the unmet and the broken links. Same table as the old command-line export.',
    relation: 'Relation',
    format: 'Format',
    csv: 'CSV (for spreadsheets)',
    markdown: 'Markdown (for documents)',
    download: 'Download',
    cancel: 'Cancel',
    failed: 'Export failed',
    pending: 'Results are not ready yet; try again in a moment.',
  },
  upload: {
    hint: 'Paste an image, drop a file, or click to choose',
    // A draft has no file yet, so there is nowhere to put an attachment.
    draftHint: 'Save the document before attaching files',
    failed: 'Upload failed',
    tooLarge: 'The file is larger than 20 MB',
    unsupported: 'This file type cannot be uploaded',
    uploading: 'Uploading…',
  },
  errors: {
    LIBRARY_NOT_FOUND: () => 'That path is not a directory.',
    TYPE_NOT_FOUND: (p) => `No such type: ${p.type ?? ''}`,
    COLLECTION_NOT_FOUND: (p) => `No such collection: ${p.collection ?? ''}`,
    DOC_NOT_FOUND: (p) => `No such document: ${p.id ?? ''}`,
    CONFIG_INVALID: (p) => `${p.collection ?? p.type ?? 'The configuration'} has errors, so nothing can be written.`,
    COLLECTION_PREFIX_TAKEN: (p) => `The ID prefix ${p.prefix ?? ''} is already used by collection ${p.collection ?? 'another collection'}.`,
    DOC_INVALID: () => 'The document did not validate, so nothing was written.',
    DOC_NOT_EDITABLE: () => 'This document is read-only in the app.',
    REV_CONFLICT: () => 'The file was changed somewhere else.',
    WRITE_FAILED: () => 'Could not write the file. Check disk space and permissions.',
    ENCODING_ERROR: () => 'The file is not valid UTF-8.',
    PATH_INVALID: () => 'The path is not allowed.',
    FILE_TYPE_NOT_ALLOWED: (p) => `This file type cannot be uploaded${p.extension ? ` (.${p.extension})` : ''}.`,
    REQUEST_REJECTED: () => 'The request was rejected.',
    PAYLOAD_TOO_LARGE: () => 'The content is larger than the limit.',
    RENDER_ERROR: () => 'Rendering failed.',
    BAD_REQUEST: () => 'The request is not valid.',
    NOT_FOUND: () => 'There is nothing at that address.',
    INTERNAL: () => 'Internal engine error.',
    NETWORK: () => 'Cannot reach the engine; it may have exited.',
  },
  issues: {
    TYPE_NAME_INVALID: (p) => `Invalid type name: ${p.name ?? ''}`,
    TYPE_YAML_SYNTAX: () => 'YAML syntax error',
    TYPE_NOT_MAPPING: () => 'The file is not a mapping',
    TYPE_UNREADABLE: () => 'The file cannot be read',
    TYPE_ENCODING: () => 'Not valid UTF-8; save the file as UTF-8',
    TYPE_FIELDS_INVALID: () => 'fields is not a mapping',
    TYPE_FIELD_NAME_INVALID: (p) => `Invalid field name: ${p.name ?? ''}`,
    TYPE_FIELD_INVALID: (p) => `Invalid field definition: ${p.field ?? ''}`,
    TYPE_FIELD_TYPE_UNKNOWN: (p) => `Unknown type for field ${p.field ?? ''}: ${p.type ?? ''}`,
    TYPE_FIELD_DEFAULT_INVALID: (p) => `The default of ${p.field ?? ''} does not match its type`,
    TYPE_FIELD_OF_INVALID: (p) =>
      `The 'of' of ${p.field ?? ''} cannot be used (${p.of ?? ''}): it only belongs on ref and refs fields and must name an existing type. Only suggestions are affected.`,
    TYPE_FIELD_TRACE_INVALID: (p) =>
      `The 'trace' of ${p.field ?? ''} cannot be used: it only belongs on ref and refs fields and must be derive, depends or affects. A two-way relation with no direction is written as symmetric: true. Only the findings in the trace are affected.`,
    TYPE_FIELD_SYMMETRIC_INVALID: (p) =>
      `The 'symmetric' of ${p.field ?? ''} cannot be used: it only belongs on ref and refs fields and must be true or false. Only the grouping in the trace is affected.`,
    TYPE_FIELD_INDEPENDENT_INVALID: (p) =>
      `The 'independent' of ${p.field ?? ''} cannot be used (${p.independent ?? ''}): it only belongs on ref and refs fields, is written {by: <field>, from: <field>}, and both must be string or string-list fields of this type and of the pointed-to type. Only the reminder in the trace is affected.`,
    TYPE_FIELD_JUDGMENT_MULTIPLE: (p) =>
      `Type ${p.type ?? ''} declares more than one judgment field: a type may declare at most one, and the whole class produces no judgment instead of picking the first field.`,
    TYPE_SEMANTICS_MISSING: (p) =>
      p.reason === 'target'
        ? `The relation of ${p.field ?? ''} points at type ${p.targetType ?? ''}, which does not declare semantics: trace/v1: the relation only lists the documents that point along it and gets no finding.`
        : `Type ${p.type ?? ''} has semantic declarations on its fields (${p.fields ?? ''}) but does not declare semantics: trace/v1: they have no effect, and the type is not treated as enabled just because they are written.`,
    TYPE_FIELD_JUDGMENT_INVALID: (p) =>
      `The 'judgment' of ${p.field ?? ''} cannot be used: it must be true and only belongs on string fields. A wrong one is treated as a plain string field, not a judgment field. Only the findings in the trace are affected.`,
    TYPE_ENUM_DONE_INVALID: (p) =>
      `The 'done' of ${p.field ?? ''} cannot be used${p.value !== undefined ? ` (${p.value})` : ''}: it must be a list of this enum field's values. Only the findings in the trace are affected.`,
    TYPE_ENUM_DROPPED_INVALID: (p) =>
      `The 'dropped' of ${p.field ?? ''} cannot be used${p.value !== undefined ? ` (${p.value})` : ''}: it must be a list of this enum field's values; a value listed on both sides, or a second enum field declaring it, makes the whole 'dropped' declaration ignored. Only the findings in the trace are affected.`,
    TYPE_ENUM_NO_VALUES: (p) => `Enum field ${p.field ?? ''} has no values`,
    TYPE_ENUM_VALUE_INVALID: (p) => `Invalid enum value: ${p.value ?? ''}`,
    TYPE_ENUM_VALUE_AMBIGUOUS: (p) => `Enum value ${p.value ?? ''} is ambiguous with booleans or null`,
    TYPE_ENUM_DUPLICATE_VALUE: (p) => `Duplicate enum value: ${p.value ?? ''}`,
    TYPE_ENUM_DEFAULT_NOT_IN_VALUES: (p) => `The default of ${p.field ?? ''} is not one of its values`,
    TYPE_LABEL_INVALID: () => 'The label is not valid',
    TYPE_LABELS_INVALID: () => 'The value labels are not valid',
    TYPE_BODY_TEMPLATE_INVALID: () => 'bodyTemplate is not a string',
    TYPE_SECTIONS_INVALID: (p) =>
      `An item of sections is not a single-line title and was skipped: ${p.value === '' ? '(empty)' : p.value ?? ''}. Only the empty boxes in the editor are affected.`,
    TYPE_ATTACHMENTS_INVALID: (p) => `Invalid attachment directory: ${p.path ?? ''}`,
    TYPE_MANAGED_INVALID: (p) => `managed must be created or updated: ${p.field ?? ''}`,
    TYPE_MANAGED_NOT_DATETIME: (p) => `A managed field must be a datetime: ${p.field ?? ''}`,
    TYPE_MANAGED_REQUIRED: (p) => `A managed field has the wrong name: ${p.field ?? ''}`,
    COLLECTION_YAML_SYNTAX: () => 'YAML syntax error',
    COLLECTION_NOT_MAPPING: () => 'The file is not a mapping',
    COLLECTION_UNREADABLE: () => 'The file cannot be read',
    COLLECTION_ENCODING: () => 'Not valid UTF-8; save the file as UTF-8',
    COLLECTION_AT_ROOT: () => 'collection.yaml cannot sit at the library root',
    COLLECTION_TYPE_MISSING: () => 'type is missing',
    COLLECTION_TYPE_NOT_FOUND: (p) => `The referenced type does not exist: ${p.type ?? ''}`,
    COLLECTION_TYPE_INVALID: (p) => `The referenced type has errors: ${p.type ?? ''}`,
    COLLECTION_PREFIX_MISSING: () => 'idPrefix is missing',
    COLLECTION_PREFIX_INVALID: (p) => `Invalid ID prefix: ${p.prefix ?? ''}`,
    COLLECTION_PREFIX_DUPLICATE: (p) => `The ID prefix is already used by ${p.other ?? 'another collection'}: ${p.prefix ?? ''}`,
    COLLECTION_PREFIX_OVERLAP: (p) =>
      `The ID prefix ${p.prefix ?? ''} overlaps the prefix of ${p.other ?? 'another collection'}: numbers that include the folder would claim that collection's numbers too`,
    COLLECTION_FORMAT_INVALID: (p) =>
      `idFormat is not valid: ${p.value ?? ''}. It must be "{prefix}-{number}" or "{prefix}-{folder}-{number}"`,
    COLLECTION_WIDTH_INVALID: (p) => `idWidth is not valid: ${p.value ?? ''}; leave it out for 4`,
    COLLECTION_STORAGE_UNKNOWN: (p) => `No such storage backend: ${p.storage ?? ''}`,
    COLLECTION_RENDER_INVALID: () => 'render.rawHtml is not a boolean',
    DOC_READ_FAILED: () => 'The file cannot be read',
    DOC_ENCODING: () => 'Not valid UTF-8',
    DOC_FRONTMATTER_MISSING: () => 'The file does not start with ---',
    DOC_FRONTMATTER_UNTERMINATED: () => 'The closing --- is missing',
    DOC_FRONTMATTER_EMPTY: () => 'The frontmatter has no keys',
    DOC_FRONTMATTER_BROKEN: () => 'YAML syntax error',
    DOC_FRONTMATTER_NOT_MAPPING: () => 'The frontmatter is not a mapping',
    DOC_FRONTMATTER_NOT_BLOCK: () => 'The frontmatter is not block style, so keys cannot be split',
    DOC_KEY_NOT_SCALAR: () => 'A key is not a scalar',
    DOC_KEY_DUPLICATE: (p) => `Duplicate key: ${p.key ?? ''} (first seen on line ${p.firstLine ?? ''})`,
    DOC_YAML_TAG: () => 'A custom YAML tag is used',
    DOC_TYPE_MISMATCH: (p) => `type does not match the collection: expected ${p.expected ?? ''}, found ${p.actual ?? ''}`,
    DOC_FIELD_REQUIRED: (p) => `Missing required field: ${p.field ?? ''}`,
    DOC_FIELD_INVALID: (p) => `Field ${p.field ?? ''} does not match its type${p.type ? ` (${p.type})` : ''}`,
    // width is set when the number is shorter than the collection's idWidth.
    DOC_ID_INVALID: (p) =>
      p.width === undefined
        ? `The file name is not a document ID: ${p.name ?? ''}; rename it outside the app`
        : `The number part is shorter than ${p.width} digits: ${p.name ?? ''}; rename it outside the app`,
    DOC_PREFIX_MISMATCH: (p) => `The file prefix is not one of the collection's: it should start with ${p.expected ?? ''}, found ${p.actual ?? ''}`,
    DOC_ID_DUPLICATE: (p) => `Duplicate number: ${p.id ?? ''}`,
    DOC_ID_RETIRED: (p) => `This number was retired: ${p.id ?? ''}. The file does not match the deleted document and will not take over its references; rename it, or restore the original document and remove its .tomb file under .tickink/tombstones/`,
    DOC_REF_NOT_FOUND: (p) => `Field ${p.field ?? ''} points at a missing number: ${p.ref ?? ''}`,
    DOC_REF_DELETED: (p) => `Field ${p.field ?? ''} points at a deleted document: ${p.ref ?? ''}`,
    DOC_REF_AMBIGUOUS: (p) => `Field ${p.field ?? ''} points at a number used by more than one document: ${p.ref ?? ''}`,
    DOC_REF_INVALID: (p) => `Field ${p.field ?? ''} is not a document number: ${p.ref ?? ''}`,
    DOC_REF_TYPE_MISMATCH: (p) => `Field ${p.field ?? ''} must point at a ${p.of ?? ''}; ${p.ref ?? ''} is a ${p.actual ?? ''}`,
    DOC_CONDITION_INVALID: (p) => {
      const tail = 'It cannot be judged and counts as no condition.';
      const head = `The judgment (${p.value ?? ''}) is wrong: `;
      switch (p.reason) {
        case 'syntax':
          return `${head}it does not fit the shape "all/any <type> [of <anchor>] [where <field> in <values> and] [if] <condition>", with exactly one space between the parts. ${tail}`;
        case 'semantics':
          return p.missing === '1'
            ? `${head}type ${p.name ?? ''} is not in this library. ${tail}`
            : `${head}type ${p.name ?? ''} does not declare semantics: trace/v1 and is outside the judgment. ${tail}`;
        case 'target':
          return `${head}${p.name ?? ''} is not a field of this library, or the field has the wrong kind. ${tail}`;
        case 'values':
          return `${head}the value ${p.name ?? ''} is not in the enum. ${tail}`;
        case 'relation':
          return `${head}${p.name ?? ''} does not point at the type being checked. ${tail}`;
        case 'scope':
          return `${head}the anchor ${p.name ?? ''} does not connect to a field of that name on the type being checked, so the scope cannot be limited. ${tail}`;
        default:
          return `${head}it does not fit the type declarations. ${tail}`;
      }
    },
    DOC_KEY_UNDECLARED: (p) => `The type does not declare this key: ${p.key ?? ''}`,
    DOC_PARENT_MISSING: (p) =>
      `Folder ${p.folder ?? ''} is named after document ${p.parent ?? ''}, which does not exist; the documents inside it have no parent.`,
    LINK_UNAVAILABLE: (p) => `The link target is not available: ${p.target ?? ''}`,
  },
  views: {
    VIEW_LIST_INVALID: () => 'views must be a non-empty list',
    VIEW_INVALID: (p) => `View ${p.view ?? ''} is not valid`,
    VIEW_UNKNOWN_TYPE: (p) => `This presentation does not provide the view type ${p.type ?? ''}`,
    VIEW_ID_INVALID: (p) => `Invalid view id: ${p.id ?? ''}`,
    VIEW_ID_DUPLICATE: (p) => `Duplicate view id: ${p.id ?? ''}`,
    VIEW_NAME_INVALID: (p) => `The name of view ${p.id ?? ''} is not valid`,
    VIEW_COLUMNS_INVALID: (p) => `The columns of view ${p.id ?? ''} must be a non-empty list`,
    VIEW_COLUMN_UNKNOWN: (p) => `View ${p.id ?? ''} has an unknown column: ${p.column ?? ''}`,
    VIEW_SORT_INVALID: (p) => `The sort of view ${p.id ?? ''} is not valid`,
    VIEW_GROUPBY_REQUIRED: (p) => `Board ${p.id ?? ''} does not set groupBy`,
    VIEW_GROUPBY_FIELD_INVALID: (p) => `The groupBy of board ${p.id ?? ''} must be an enum field or a single ref field: ${p.field ?? ''}`,
    VIEW_ORDER_INVALID: (p) => `The order of board ${p.id ?? ''} must be a list of values`,
    VIEW_ORDER_UNKNOWN: (p) => `The order of board ${p.id ?? ''} has an unknown value: ${p.value ?? ''}`,
    VIEW_ORDER_DUPLICATE: (p) => `The order of board ${p.id ?? ''} repeats ${p.value ?? ''}`,
    VIEW_SHOW_INVALID: (p) => `The show of view ${p.id ?? ''} must be a list of fields`,
    VIEW_SHOW_UNKNOWN: (p) => `The show of view ${p.id ?? ''} has an unknown field: ${p.field ?? ''}`,
    VIEW_COLOR_INVALID: (p) =>
      `The colors of view ${p.id ?? ''} have an unknown entry: ${p.entry ?? ''}. Use a value from groupBy (board) or status (matrix) and one of neutral, accent, ok, warn, danger.`,
    VIEW_LANE_INVALID: (p) =>
      `The lane settings of board ${p.id ?? ''} have an unknown entry${p.lane ? ` in "${p.lane}"` : ''}${p.entry ? `: ${p.entry}` : ''}. Keys of lanes must be values of groupBy, other is the catch-all lane, and display is one of show, auto, hidden.`,
    VIEW_LINK_REQUIRED: (p) => `Matrix ${p.id ?? ''} does not set link, or it is not written as <type>.<field>`,
    VIEW_LINK_INVALID: (p) =>
      `The link of matrix ${p.id ?? ''} does not hold: ${p.link ?? ''} is not a reference field of a type`,
    VIEW_LINK_SIDE: (p) =>
      `Matrix ${p.id ?? ''} does not fit: this collection's type ${p.type ?? ''} must be one of the two ends of ${p.link ?? ''}; when the rows are the type that declares the relation, it must point at a single type`,
    VIEW_MATRIX_COLUMNS: (p) =>
      `The columns of matrix ${p.id ?? ''} must be the type at the other end of the relation, ${p.expected ?? ''}; it is ${p.columns ?? ''}`,
    VIEW_STATUS_NOT_ENUM: (p) =>
      `The status of matrix ${p.id ?? ''} must be an enum field of the type the relation is written on: ${p.field ?? ''}. Fell back to the lifecycle field, or none when there is none`,
    VIEW_STATUS_REQUIRED: (p) =>
      `Matrix ${p.id ?? ''} sets no status and the type the relation is written on has no lifecycle field: pick an enum field to colour cells`,
  },
};
