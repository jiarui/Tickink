<script lang="ts">
  import type { FieldValue, TypeDef } from '../lib/api/types';
  import { createCollection } from '../lib/api/queries';
  import { i18n } from '../lib/i18n/index.svelte';
  import { collectionDefaults, collectionFields, collectionSpec } from '../lib/collections/defaults';
  import CreateDialog from './CreateDialog.svelte';

  // 新建集合的表单。字段不来自类型文件，由 defaults.ts 给出；视图用默认的一套，之后在 collection.yaml 里改。
  let {
    types,
    onClose,
    onCreated,
  }: {
    // 库里有效的类型，新建的集合引用其中一个。
    types: TypeDef[];
    onClose: () => void;
    // 建成了：调用方刷新库信息并打开新集合。
    onCreated: (name: string) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  const fields = $derived(collectionFields(types, messages.newCollection));
  const initial = $derived(collectionDefaults());

  const problemText = $derived<Record<string, string>>({
    badName: messages.newCollection.badName,
    badType: messages.newCollection.badType,
    badPrefix: messages.newCollection.badPrefix,
    badWidth: messages.newCollection.badWidth,
  });

  // 明显不行的值在这里拦下，小窗把它当一句提示显示；引擎报的错也显示在同一个地方。
  async function create(values: Record<string, FieldValue>): Promise<void> {
    const spec = collectionSpec(values, types);
    if (typeof spec === 'string') throw new Error(problemText[spec] ?? spec);
    await createCollection(spec);
    onCreated(spec.name);
  }
</script>

<CreateDialog {fields} title={messages.newCollection.title} {initial} {onClose} onCreate={create} />
