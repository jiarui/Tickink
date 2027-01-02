<script lang="ts">
  import type { LibraryInfo } from '../lib/api/types';
  import ListPage from '../components/ListPage.svelte';

  // 集合页是列表页带了集合的样子：范围、筛选、视图和弹窗都在列表页里，这里只把路由上的两样东西递进去。
  let {
    library,
    collection,
    search,
  }: { library: LibraryInfo | null; collection: string; search: string } = $props();
</script>

<ListPage {library} {collection} {search} />
