#!/usr/bin/env node
import { readFileSync } from "node:fs"
const req = JSON.parse(readFileSync(0,"utf8"))
if (req.v !== 1 || req.client !== "kol" || process.env.OPENAI_API_KEY ||
    process.argv.slice(2).join(" ") !== "provider-bridge --stdio") process.exit(2)
const answer = data => console.log(JSON.stringify({v:1, ok:true, data}))
const deny = () => console.log(JSON.stringify({v:1, ok:false, code:"access_denied", message:"untrusted provider response"}))
if (req.op === "status") {
  answer({defaults:{transcribe:{provider:"openai", model:"gpt-transcribe"},image:{provider:"openai",model:"gpt-image-2"}},
    providers:{openai:{configured:true, granted:true, models:{transcribe:["gpt-transcribe"],image:["gpt-image-2"]},token:"sensitive"}}, internal:"sensitive"})
} else if (req.data.prompt === "deny" || req.data.input === "deny") {
  deny()
} else if (req.data.prompt === "fail") {
  console.log("untrusted provider output")
} else if (req.op === "transcribe" && req.provider === "openai" && req.model === "gpt-transcribe" &&
           req.data.language === "auto" && req.data.format === "mp3" && req.data.prompt === "sample" &&
           Buffer.from(req.data.audio,"base64").length === 1048576) {
  answer({text:" שלום ", segments:[{text:"שלום",start:0,end:2}], usage:{seconds:2}})
} else if (req.op === "text" && req.provider === "openai" && req.data.instructions && req.data.input) {
  answer({text:req.data.instructions.includes("comparing") ? "Compared" : "Edited"})
} else deny()
