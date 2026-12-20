import { test, expect } from "bun:test"
import { mergePage, offsets as start, sources } from "../native/window/LibraryPage.mjs"

test("Library pages maintain each source's order without dropping tied or interleaved results",()=>{
  const shared=Array.from({length:126},(_,i)=>({id:"shared"+i,started:400-i*2}))
  const history=Array.from({length:90},(_,i)=>({id:"dictation"+i,created:190-i,status:"done"}))
  const files=Array.from({length:73},(_,i)=>({id:"file"+i,started:290-i*4}))
  const video=Array.from({length:99},(_,i)=>({id:"video"+i,started:220-i*2}))
  let offsets=start()
  const all=[]
  for(let i=0;offsets && i<20;i++){
    const {rows,next}=mergePage(offsets,{
      shared:shared.slice(offsets.shared,offsets.shared+50),
      history:history.slice(offsets.history,offsets.history+50),
      file:files.slice(offsets.file,offsets.file+50),
      youtube:video.slice(offsets.youtube,offsets.youtube+50)
    })
    all.push(...rows)
    offsets=next
  }
  expect(offsets).toBeNull()
  expect(all.map(row=>row.id)).toEqual([...shared,...history,...files,...video]
    .sort((a,b)=>(b.created??b.started)-(a.created??a.started)).map(row=>row.id))
})

test("Feature switches scope the source list independently",()=>{
  expect(sources({}).map(x=>x.id)).toEqual(["history"])
  expect(sources({featureYouTube:true}).map(x=>x.id)).toEqual(["history","youtube"])
  expect(sources({featureFiles:true,featureShared:true}).map(x=>x.id)).toEqual(["history","file","shared"])
})
