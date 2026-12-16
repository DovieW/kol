import { test, expect } from "bun:test"
import { mergePage } from "../native/window/LibraryPage.mjs"

test("Library pages maintain each source's order without dropping tied or interleaved results",()=>{
  const shared=Array.from({length:126},(_,i)=>({id:"shared"+i,started:400-i*2}))
  const history=Array.from({length:90},(_,i)=>({id:"dictation"+i,created:190-i,status:"done"}))
  const files=Array.from({length:73},(_,i)=>({id:"file"+i,started:290-i*4}))
  let offsets={history:0,shared:0,transcribe:0}
  const all=[]
  for(let i=0;offsets && i<20;i++){
    const {rows,next}=mergePage(offsets,shared.slice(offsets.shared,offsets.shared+50),
      history.slice(offsets.history,offsets.history+50),files.slice(offsets.transcribe,offsets.transcribe+50))
    all.push(...rows)
    offsets=next
  }
  expect(offsets).toBeNull()
  expect(all.map(row=>row.id)).toEqual([...shared,...history,...files]
    .sort((a,b)=>(b.created??b.started)-(a.created??a.started)).map(row=>row.id))
})
