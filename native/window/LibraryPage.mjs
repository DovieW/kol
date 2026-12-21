// Ask each source for 50, consume at most 40. Advance a source only by
// the number actually shown so tied timestamps remain stable across pages.
export function offsets() {
    return {history:0, file:0, youtube:0, shared:0}
}
export function sources(settings) {
    const result = [{id:"history", label:"Dictations"}]
    if (settings.featureFiles) result.push({id:"file", label:"Files"})
    if (settings.featureYouTube) result.push({id:"youtube", label:"YouTube"})
    if (settings.featureShared) result.push({id:"shared", label:"Meetings & shared"})
    return result
}
export function mergePage(start, results) {
    const rows = []
    for (const source of ["shared","history","file","youtube"]) {
        for (const item of results[source] || []) {
            if (source === "history") {
                rows.push({id:item.id, source, workflow:"Dictation", started:item.created, status:item.status,
                           keepAudio:item.keepAudio, keepText:item.keepText, preview:item.preview,
                           title:item.preview?.trim() || item.error || (item.status==="completed" ? "Audio only" : item.status)})
            } else {
                rows.push(Object.assign({},item,{source, workflow:source==="shared" ? item.workflow :
                                                 source==="file" ? "File" : "YouTube"}))
            }
        }
    }
    rows.sort((a,b) => b.started - a.started)
    const page = rows.slice(0,40)
    const next = Object.assign({},start)
    for (const item of page) next[item.source]++
    return {rows:page, next:rows.length>page.length ? next : null}
}
