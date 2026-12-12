import { renderDoc } from '../api/queries';

// 引擎生成的 HTML 里，内部文档链接带 data-tickink-doc，锚点带 data-tickink-anchor，
// 取不到的附件带 data-tickink-unavailable（设计文档 8.6）。前端不做路径解析。
export function bindPreviewLinks(
  container: HTMLElement,
  openDoc: (id: string, anchor: string) => void,
): () => void {
  const onClick = (event: MouseEvent): void => {
    const target = event.target;
    if (!(target instanceof Element)) return;
    const link = target.closest('a');
    if (!(link instanceof HTMLAnchorElement)) return;

    const docId = link.getAttribute('data-tickink-doc');
    if (docId !== null) {
      event.preventDefault();
      openDoc(docId, link.getAttribute('data-tickink-anchor') ?? '');
      return;
    }
    if (link.hasAttribute('data-tickink-unavailable')) return;

    const href = link.getAttribute('href') ?? '';
    if (/^https?:/i.test(href) && !href.startsWith(location.origin)) {
      event.preventDefault();
      window.open(href, '_blank', 'noopener,noreferrer');
    }
  };
  container.addEventListener('click', onClick);
  return () => container.removeEventListener('click', onClick);
}

export type RenderFunction = typeof renderDoc;
