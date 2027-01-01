// Keep the index independent of layout so searching never loads a page, opens
// a device or fetches account data. Anchor names refer to visible controls.
export const tabs = [
    [0,"Dictation","mic"],[1,"Cleanup","cleanup"],[7,"AI providers","provider"],
    [3,"Shortcuts","keyboard"],[6,"Rules","rules"],[4,"Appearance","appearance"],
    [2,"Features","features"],[8,"Errors & alerts","circle-alert"],[5,"Data & privacy","lock"]
]

function normalize(text) {
    return text.toLowerCase().replace(/[’']/g,"").replace(/[^\p{L}\p{N}]+/gu," ").trim()
}

export function results(text,cfg,mods,platform,portal) {
    const query=normalize(text)
    if (!query) return []
    const terms=query.split(" ")
    const rows=[]
    function add(page,name,hints="",anchor=name,expand="") {
        const tab=tabs.find(row=>row[0]===page)
        const group=expand.startsWith("overlay") ? "Recording overlay" : tab[1]
        const title=normalize(name)
        const index=title+" "+normalize(group+" "+hints)
        if (!terms.every(term=>index.includes(term))) return
        const score=title===query ? 0 : title.startsWith(query) ? 1 :
            terms.every(term=>title.includes(term)) ? 2 : 3
        rows.push({page,name,anchor,group,expand,score})
    }
    add(8,"Pause when Kol has focus","error clipboard paste retry copy")
    add(8,"Show clipboard warnings","paste unconfirmed replaced alerts")
    add(0,"Dictation provider","speech to text api","Provider")
    add(0,"Dictation model","transcribe speech","Model")
    add(0,"Microphone","input device default test mic")
    add(0,"Minimum dictation length","microphone discard short recordings duration milliseconds threshold")
    add(0,"Automatic fallback","microphone switch disconnect")
    add(0,"Microphone priority","rename names order inputs enable disable","Names & priority|Microphone","mic")
    add(0,"Keep microphone warm","startup delay latency pre roll",undefined,"startup")
    if(cfg.warmSeconds) add(0,"Include the last half second","pre roll buffer audio microphone",undefined,"startup")
    add(0,"Ready sound","microphone startup chime",undefined,"startup")
    add(0,"Native mic format","startup latency sample rate kHz audio","Use the microphone’s native format","startup")
    add(0,"Microphone startup benchmark","run compare settings speed latency",undefined,"startup")
    add(0,"Compare formats","microphone startup native sample rate kHz 16",undefined,"startup")
    add(0,"Microphone timings","startup diagnostics delay latency","Microphone startup","startup")
    add(0,"Language hint","automatic detect locale")
    add(0,"Names & spelling","dictionary vocabulary phrases replacements")
    add(0,"Record while processing","queue concurrency")
    add(0,"Race transcription requests","parallel duplicate double speed latency")
    add(0,"Retry unanswered dictations","automatic retry transcription error timeout connection provider")
    if (cfg.activeProfile) add(0,"Delivery override","copy paste save profile")
    add(0,"Settings profiles","create rename inherit cascade switch","activeProfile","header")
    if (cfg.featureCleanup) {
        add(1,"Cleanup profile","preset default")
        add(1,"Clean up after dictation","automatic rewrite")
        add(1,"Race cleanup requests","parallel duplicate double speed latency")
        add(1,"Cleanup provider","api text rewrite","Provider")
        add(1,"Cleanup model","llm rewrite")
        add(1,"Reasoning","effort thinking","Reasoning|Cleanup model")
        add(1,"Service tier","standard flex priority fast","Service tier|Cleanup model")
        add(1,"Instructions","rewrite prompt")
        if (cfg.featureScreenshots!==false) add(1,"Allow screenshot context","image screen global privacy")
        if (cfg.featureScreenshots!==false) add(1,"Profile screenshot","image screen context","Profile screenshot|Allow screenshot context")
    }
    for(const item of [{id:"openai",name:"OpenAI"},{id:"groq",name:"Groq"}].concat(cfg.customProviders || []))
        if (item.source!=="mods" || cfg.featureMods!==false)
            add(7,item.name,"access key api token test transcription credentials "+(item.id.startsWith("custom-")?"custom":""),"provider-"+item.id)
    add(7,"Custom provider","add openai compatible endpoint url api key","Add OpenAI-compatible provider")
    const work=(cfg.customProviders || []).find(p=>p.work)
    add(7,work ? "Sync organization settings" : "Connect an organization","work managed gateway config url suggested models sync defaults",work ? "provider-"+work.id : "Connect an organization")
    const budgetHints="lite llm light llm gateway customer member organization id username spending limit"
    for (const item of cfg.customProviders || [])
        if (item.source==="local")
            add(7,"LiteLLM budgets · "+item.name,budgetHints,"litellm-"+item.id)
    add(7,"LiteLLM budgets",budgetHints,"litellm-")
    if(mods && cfg.featureMods!==false) add(7,"Desktop Mods","shared keys file permissions","Desktop Mods","mods")
    add(7,"Model catalog","update refresh import json")
    add(7,"Check on launch","models metadata auto catalog")
    for(const [label,key] of [["Start dictation","start"],["Quick transcribe","quick"],["Hold to dictate","hold"],
        ["Paste last text","pasteLast"],["Stop dictation","stop"],["Stop and send","send"],["Stop using rules","ruleStop"],["Stop and reverse rule","reverseRule"],["Reverse rule","toggleEnter"],
        ["Cancel dictation","cancel"],["Open Kol","open"]])
        add(3,label,"key binding hotkey keyboard "+(key==="pasteLast"?"copy":"")+(key==="send"?" enter":""),"shortcut-"+key)
    add(3,"Shortcut hold time","hold ms milliseconds delay long press escape","hold-times|Shortcuts")
    add(3,"Choose a shortcut","keyboard picker hotkey right alt F24 numpad","choose-new|Shortcuts")
    if(portal) add(3,"System shortcuts","wayland desktop keyboard","System shortcuts|Shortcuts")
    add(0,"Allow Enter after switching apps","send other app cross destination","Auto-enter")
    add(0,"Send by default","auto-enter allow block list rules","Auto-enter")
    add(0,"Remember Enter changes","auto-enter timeout override","Auto-enter")
    add(0,"Add a space between dictations","prepend space spacing continue timeout","Dictation spacing")
    add(3,"Default after dictation","paste clipboard copy history")
    add(3,"Keep transcript on clipboard","paste copy restore manual history","Keep transcript on clipboard|Default after dictation")
    add(3,"Check focus before pasting","cursor window verify","Check focus before pasting|Default after dictation")
    if(platform==="windows") add(3,"Check clipboard availability before pasting","busy retry lock ctrl v","Check clipboard availability before pasting|Default after dictation")
    if(platform==="windows" && !cfg.protectPasteFocus) add(3,"Wait for paste before pressing Enter","auto send clipboard read","Wait for paste before pressing Enter|Default after dictation")
    if(platform==="linux") add(3,"Keyboard & clipboard","permissions paste","Keyboard & clipboard|Default after dictation")
    if(platform==="osx") add(3,"Accessibility","permissions paste","Accessibility|Default after dictation")
    for(const [name,keywords] of [["Command line","cli terminal automation"],["Files","file transcription video"],["YouTube","links videos playlists captions"],
        ["Meetings","live captions computer audio draft"],["Shared transcripts","external transcripts"],["Cleanup","enable rewrite"],["Rules","enable websites"]])
        if (cfg.managedFeatures?.["feature"+({"Command line":"Cli","Shared transcripts":"Shared"}[name] || name)]===undefined &&
            (name!=="Shared transcripts" || cfg.sharedAvailable)) add(2,name,keywords)
    if(cfg.featureMeetings) {
        add(2,"Show when minimized","meeting toolbar mini controls")
        add(2,"Meeting control position","floating window location")
    }
    if(cfg.featureRules) {
        add(6,"Rules","app rules application new match website site rules")
        for(const name of ["Settings profile","Overlay preset","Delivery","Auto-enter","Microphone","Language hint","Transcription"])
            add(6,name,"per application override"+(name==="Delivery"?" force paste pin clipboard history":""))
        if (cfg.featureCleanup) {
            add(6,"Cleanup profile","per application preset","Cleanup profile|Cleanup")
            if (cfg.featureScreenshots!==false) add(6,"Screenshot","context privacy","Screenshot|Cleanup")
        }
        if (cfg.featureBrowser!==false) add(6,"New site rule","website path chrome browser site settings profile microphone overlay delivery transcription cleanup"+(cfg.featureScreenshots!==false?" screenshot":""),"New site rule","sites")
        if (cfg.featureBrowser!==false) add(6,"Browser connection","chrome extension download zip chromium site rules","Browser connection","sites")
    }
    add(4,"Theme","system light dark")
    add(4,"Show Dictate button","record header toolbar")
    add(4,"App accent","color palette gradient")
    add(4,"Link colors","palette foreground background")
    add(4,"Foreground","text color gradient","Foreground|Link colors")
    add(4,"Background","app color gradient","Background|Link colors")
    add(4,"Recording overlay","pill floating")
    add(4,"Start Kol at login","startup automatic autostart")
    if(platform==="windows") add(4,"Launch and update method","startup native git bash login automatic updates")
    if(platform==="windows") add(4,"Automatic updates","check upgrade stable releases github")
    add(4,"Restore theme and overlay styles","reset defaults")
    add(4,"Overlay presets","style link styles settings sync animation color match loading recording pop out preview","", "overlay")
    for(const [name,hints,anchor] of [["Position","move hide off location"],["Shape","rounded square capsule pill"],
        ["Overlay size","width height scale split","Overlay size|Width"],["Recording color","gradient"],["Loading color","gradient"],
        ["Smoothness","jitter smoothing response"],["Animation speed","recording motion"],["Recording time","timer clock delay seconds"],
        ["Recording dot","indicator"],["Recording motion","microphone loop"],["Loading motion","reactive loop"],
        ["Loading spinner","indicator"],["Loading time","timer clock","Show recorded length"],
        ["Loading speed","animation processing","Animation speed"]])
        add(4,name,hints,anchor,"overlay")
    for(const [name,hints] of [["Loading animation","processing meter"],["Show status words","stages transcribing pasting loading"],
        ["Background","gradient color"],["Background opacity","transparency"],["Status text","foreground color"],
        ["Border color","gradient"],["Border width","outline"],["Border opacity","transparent"],["Shadow",""],
        ["Visual sensitivity","gain"],
        ["Audio activity","meter"],["Show controls on hover","buttons"],["Show dictated words","preview transcript"],
        ["Motion preference","reduce animations system settings"]])
        add(4,name,hints,undefined,"overlay")
    add(5,"Save text","dictation history expire days retention transcripts")
    add(5,"Save canceled recordings","cancel cancelled audio dictation history transcribe later")
    add(5,"Save audio","dictation history recordings expire days retention")
    add(5,"Send errors automatically","diagnostics reports send recent errors")
    add(5,"Export local events","diagnostics logs")
    add(5,"Import from Kolboo","migration move copy restore recordings history api keys","Import from Kolboo","import")
    return rows.sort((a,b)=>a.score-b.score)
}
