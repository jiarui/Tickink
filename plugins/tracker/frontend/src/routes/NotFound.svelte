<script lang="ts">
  import { i18n } from '../lib/i18n/index.svelte';
  import { homeHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';

  const messages = $derived(i18n.messages);

  function back(event: MouseEvent): void {
    event.preventDefault();
    void router.navigate(homeHref());
  }
</script>

<section class="page">
  <h1>{messages.app.notFound}</h1>
  <p><a href={homeHref()} onclick={back}>{messages.app.backHome}</a></p>
</section>
