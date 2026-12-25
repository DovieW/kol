// Preserve the original text, even for artifacts above the GUI preview
// limit. Never concatenate two different revisions or split a UTF-16 pair.
export function selection(text: string, revision: string | number, args: Record<string,unknown>) {
  if (args.revision !== undefined && args.revision !== revision)
    throw Error("This transcript changed. Repeat the selection.")
  const offset = Number(args.offset ?? 0)
  if (!Number.isSafeInteger(offset) || offset < 0 || offset > text.length) throw Error("Invalid text offset.")
  let end = Math.min(text.length,offset+1024*1024)
  if (end < text.length && /[\uD800-\uDBFF]/.test(text.charAt(end-1))) end--
  return {revision,text:text.slice(offset,end),more:end<text.length}
}
