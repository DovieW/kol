// Fetch in batches of 50 and consume the newest 40 across all collections.
// Keep surplus rows, including every tied timestamp, in their source order.
export const batch = 40

export function confirmDictationDelete(entry) {
    const seconds = Math.max((entry.bytes || 0) / 32000, entry.importedSeconds || 0)
    return seconds >= 30
}

export function sources(settings) {
    const result = [{id:"history", label:"Dictations", icon:"mic"}]
    if (settings.featureMeetings) result.push({id:"meeting", label:"Meetings", icon:"meeting"})
    if (settings.featureFiles) result.push({id:"file", label:"Files", icon:"file"})
    if (settings.featureYouTube) result.push({id:"youtube", label:"YouTube", icon:"brand-youtube"})
    if (settings.featureShared) result.push({id:"shared", label:"Shared", icon:"shared"})
    return result
}

export function cursor(row) {
    return {id:row.id,started:row.started ?? row.created,scope:row.scope || ""}
}

export function requests(sources,state) {
    return sources.filter(({id})=>!state[id]?.end && (state[id]?.buffer?.length || 0)<batch)
}

export function mergePage(state, results) {
    const all = []
    const next = {}
    for (const source of ["shared","meeting","history","file","youtube"]) {
        const old = state[source]
        const fresh = results[source]
        if (!old && !fresh) continue
        const buffer = old ? old.buffer.slice() : []
        for (const item of fresh || []) {
            const row=Object.assign({},item,{source})
            if (source === "history") {
                row.started=item.created
                row.workflow="Dictation"
                row.title=item.preview?.trim() || item.error || (item.status==="completed" ? "Audio only" : item.status)
                if (!row.seconds && item.bytes) row.seconds=item.bytes/32000
            } else if (source !== "shared")
                row.workflow=source==="meeting" ? "Meeting" : source==="file" ? "File" : "YouTube"
            buffer.push(row)
        }
        next[source]={buffer,end:fresh ? fresh.length<50 : old.end,
                      before:fresh?.length ? cursor(fresh[fresh.length-1]) : old?.before}
        all.push(...buffer)
    }
    all.sort((a,b)=>b.started-a.started)
    const rows=all.slice(0,batch)
    for (const row of rows) next[row.source].buffer.shift()
    return {rows,next:Object.values(next).some(s=>s.buffer.length || !s.end) ? next : null}
}

export function dateAt(day,time,upper) {
    if (!day && !time) return undefined
    const date = /^(\d{4})-(\d{2})-(\d{2})$/.exec(day)
    const clock = /^(\d\d?):(\d\d)$/.exec(time || "00:00")
    if (!date || !clock) return NaN
    const [y,m,d,h,min]=[+date[1],+date[2]-1,+date[3],+clock[1],+clock[2]]
    const value=new Date(y,m,d,h,min)
    if (value.getFullYear()!==y || value.getMonth()!==m || value.getDate()!==d ||
        value.getHours()!==h || value.getMinutes()!==min) return NaN
    if (upper) {
        if (time) return value.getTime()+60000
        value.setDate(d+1)
    }
    return value.getTime()
}

export function criteria(draft) {
    const values={}
    const from=dateAt(draft.start,draft.startTime,false)
    const until=dateAt(draft.end,draft.endTime,true)
    if (Number.isNaN(from) || Number.isNaN(until))
        return {error:"Use a real date (YYYY-MM-DD) and a local time (HH:MM). Include a date for each time."}
    if (from>=until) return {error:"The start must be before the end."}
    if (from!==undefined) values.from=from
    if (until!==undefined) values.until=until
    if (draft.showArchived===true) values.showArchived=true
    if (draft.sources?.length) values.sources=draft.sources
    for (const name of ["status","model","provider","app","profile"])
        if(draft[name]?.trim()) values[name]=draft[name].trim()
    if (typeof draft.hasAudio==="boolean") values.hasAudio=draft.hasAudio
    if (typeof draft.imported==="boolean") values.imported=draft.imported
    for (const name of ["seconds","bytes","words"]) {
        for (const side of ["Min","Max"]) {
            const key=name+side
            const text=draft[key]?.trim()
            if (!text) continue
            const number=Number(text)*(name==="bytes" ? 1048576 : 1)
            if (!/^\d*\.?\d+$/.test(text) || !Number.isFinite(number) || (name==="words" && !Number.isInteger(number)))
                return {error:"Enter a positive number or zero. Use whole numbers for words."}
            values[key]=number
        }
        if (values[name+"Min"]>values[name+"Max"]) return {error:"Each minimum must be at or below the maximum."}
    }
    return {values}
}
