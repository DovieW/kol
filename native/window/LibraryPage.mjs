// Each source returns up to 50 records. Advance by the consumed rows only.
// Preserving source order on ties keeps pagination stable across queries.
export function mergePage(offsets, shared, dictations, files) {
    const rows = shared.map(item => Object.assign({},item,{source: "shared"}))
    for (const item of dictations) {
        rows.push({id: item.id, source: "history", workflow: "Dictation",
                   title: item.preview?.trim() || item.status, started: item.created})
    }
    for (const item of files) rows.push(Object.assign({},item,{source: "transcribe", workflow: "Files & YouTube"}))
    rows.sort((a,b) => b.started - a.started)
    const page = rows.slice(0,40)
    const next = Object.assign({},offsets)
    for (const item of page) next[item.source]++
    return {rows: page, next: rows.length > page.length ? next : null}
}
