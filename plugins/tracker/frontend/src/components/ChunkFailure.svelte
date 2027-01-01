<script lang="ts">
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import Banner from './Banner.svelte';

  // 按需加载的分片取不到，多半是引擎升级之后这个标签页还拿着旧的入口：带旧哈希的分片已经不在了，
  // 旧的入口又不知道新分片的名字。浏览器不会重新取一个已经失败的模块，重试只能整页重载。
  let { problem }: { problem: unknown } = $props();
  const messages = $derived(i18n.messages);
</script>

<Banner tone="error" title={messages.app.unexpected}>
  <p>{errorText(problem, i18n.lang)}</p>
  <button type="button" class="button" onclick={() => window.location.reload()}>{messages.app.reloadPage}</button>
</Banner>
