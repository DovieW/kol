import { test, expect } from "bun:test"
import { mergePage, requests, sources, criteria } from "../native/window/LibraryPage.mjs"

test("Library pages maintain each source's order without dropping tied or interleaved results",()=>{
  const shared=Array.from({length:126},(_,i)=>({id:"shared"+i,started:400-i*2}))
  const history=Array.from({length:90},(_,i)=>({id:"dictation"+i,created:190-i,status:"done"}))
  const files=Array.from({length:73},(_,i)=>({id:"file"+i,started:290-i*4}))
  const video=Array.from({length:99},(_,i)=>({id:"video"+i,started:220-i*2}))
  const store={shared,history,file:files,youtube:video}
  let state={}
  const all=[]
  for(let i=0;state && i<20;i++){
    const fetched={}
    for(const {id} of requests(sources({featureFiles:true,featureYouTube:true,featureShared:true}),state)){
      const before=state[id]?.before
      const start=before?store[id].findIndex(row=>row.id===before.id)+1:0
      fetched[id]=store[id].slice(start,start+50)
    }
    const {rows,next}=mergePage(state,fetched)
    all.push(...rows)
    state=next
  }
  expect(state).toBeNull()
  expect(all.map(row=>row.id)).toEqual([...shared,...history,...files,...video]
    .sort((a,b)=>(b.created??b.started)-(a.created??a.started)).map(row=>row.id))
})

test("Feature switches scope the source list independently",()=>{
  expect(sources({}).map(x=>x.id)).toEqual(["history"])
  expect(sources({featureYouTube:true}).map(x=>x.id)).toEqual(["history","youtube"])
  expect(sources({featureFiles:true,featureShared:true}).map(x=>x.id)).toEqual(["history","file","shared"])
})

test("Keyset pagination is stable when a new recording arrives during a scroll",()=>{
  const first=Array.from({length:50},(_,i)=>({id:String(i),created:100-i,title:"sample"}))
  const {next}=mergePage({},{history:first})
  expect(next.history.before).toEqual({id:"49",started:51,scope:""})
  const second=mergePage(next,{history:[{id:"50",created:50}]})
  expect(second.rows.map(x=>x.id)).toEqual(Array.from({length:11},(_,n)=>String(n+40)))
  expect(second.next).toBeNull()
})

test("Filter fields accept inclusive local minutes and reject impossible ranges",()=>{
  const values=criteria({start:"2024-02-29",end:"2024-02-29",endTime:"15:22",bytesMax:"0.5",wordsMin:"42",hasAudio:false,model:" qwen "}).values
  expect(values).toEqual({from:new Date(2024,1,29).getTime(),until:new Date(2024,1,29,15,23).getTime(),bytesMax:524288,wordsMin:42,hasAudio:false,model:"qwen"})
  expect(criteria({end:"2025-11-09"}).values.until).toBe(new Date(2025,10,10).getTime())
  for(const bad of [{start:"2023-02-29"},{start:"2025-11-01",startTime:"24:00"},{startTime:"00:00"},{wordsMin:"4.1"},{secondsMin:"6",secondsMax:"5"},{bytesMin:"-5"},{start:"2025-02-01",end:"2025-01-31"}])
    expect(criteria(bad).error).toBeTruthy()
})
