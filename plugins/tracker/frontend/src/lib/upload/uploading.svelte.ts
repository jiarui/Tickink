// 一篇文档的附件上传：检查、上传、返回要插进正文的 Markdown。上传中状态和错误留给界面显示。
// 认识 Svelte 的状态，不认识消息表：文案由调用方给。
import { uploadAttachment } from '../api/queries';
import { isUploadable, maxUploadBytes, uploadMarkdown, uploadName } from './upload';

export interface UploadMessages {
  tooLarge: string;
  unsupported: string;
}

export function createUploader() {
  let uploading = $state(false);
  let error = $state<unknown>(null);

  async function upload(docId: string, file: File, messages: UploadMessages): Promise<string | null> {
    if (file.size > maxUploadBytes) {
      error = new Error(messages.tooLarge);
      return null;
    }
    if (!isUploadable(file)) {
      error = new Error(messages.unsupported);
      return null;
    }
    uploading = true;
    error = null;
    try {
      const name = uploadName(file);
      const result = await uploadAttachment(docId, name, file);
      return uploadMarkdown(name, result.path);
    } catch (problem) {
      error = problem;
      return null;
    } finally {
      uploading = false;
    }
  }

  function clearError(): void {
    error = null;
  }

  return {
    get uploading(): boolean {
      return uploading;
    },
    get error(): unknown {
      return error;
    },
    upload,
    clearError,
  };
}
