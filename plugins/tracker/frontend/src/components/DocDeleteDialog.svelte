<script lang="ts">
  import { deleteDoc, fetchCollection } from '../lib/api/queries';
  import type { Doc } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { childFolderOf, findFolder, subtreeDocCount } from '../lib/tree/tree';
  import ConfirmDialog from './ConfirmDialog.svelte';

  let {
    open,
    doc,
    onBeforeDelete,
    onDeleted,
    onClose,
  }: {
    open: boolean;
    doc: Doc | null;
    onBeforeDelete: () => void;
    onDeleted: () => void;
    onClose: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
  let deleting = $state(false);
  let error = $state<unknown>(null);
  // 这篇文档的子项有几篇：子项放在和它同名的文件夹里。打开删除确认时现取，null 表示还不知道。
  let childCount = $state<number | null>(null);

  // 打开删除确认之前看一眼它还有没有子项。现取一次集合信息，不用首页那一份可能过期的。
  // 取不到就不提子项，确认框是原来的样子。
  $effect(() => {
    if (!open) return;
    error = null;
    childCount = null;
    const current = doc;
    if (current === null) return;
    let active = true;
    fetchCollection(current.collection, false)
      .then((info) => {
        if (!active) return;
        const childFolder = childFolderOf(current);
        const folder = childFolder === '' ? undefined : findFolder(info.folders, childFolder);
        childCount = folder === undefined ? 0 : subtreeDocCount(folder);
      })
      .catch(() => {
        if (active) childCount = null;
      });
    return () => {
      active = false;
    };
  });

  async function remove(): Promise<void> {
    if (doc === null || deleting) return;
    deleting = true;
    error = null;
    onBeforeDelete();
    try {
      await deleteDoc(doc.id, doc.rev);
      onDeleted();
    } catch (problem) {
      error = problem;
    } finally {
      deleting = false;
    }
  }
</script>

<ConfirmDialog
  {open}
  title={messages.doc.deleteTitle}
  // 还有子项时换一句：删掉这一篇，放在同名文件夹里的子项就没有上级了。
  body={childCount !== null && childCount > 0
    ? messages.doc.deleteBodyWithChildren(formatCount(childCount, i18n.lang))
    : messages.doc.deleteBody}
  confirmLabel={messages.doc.confirmDelete}
  cancelLabel={messages.doc.cancel}
  danger={true}
  busy={deleting}
  {error}
  onConfirm={() => void remove()}
  onCancel={onClose}
/>
