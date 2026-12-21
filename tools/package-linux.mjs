// Run from the checkout after the native and terminal builds. Requires a
// Debian-family x86_64 build host. No sudo or writes to the installed system.
import { execFileSync } from "node:child_process"
import { createHash } from "node:crypto"
import { chmodSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, rmSync, writeFileSync } from "node:fs"
import { basename, dirname, join, relative, resolve } from "node:path"
import { tmpdir } from "node:os"
import assert from "node:assert/strict"

const run = (program, args, opts={}) => execFileSync(program, args, {encoding:"utf8", maxBuffer:8*1024*1024, ...opts}).trim()
const build = resolve(process.argv[2] || "build-release")
const target = resolve("dist")
const version = JSON.parse(readFileSync("package.json","utf8")).version
assert.match(version,/^\d+\.\d+\.\d+$/)
assert.equal(run(join(build,"kol"),["--version"]),"kol "+version)
assert.equal(run(join(target,"transcribe"),["version"]),"transcribe "+version)
assert.equal(run("dpkg",["--print-architecture"]),"amd64")
const temp = mkdtempSync(join(tmpdir(),"kol-package-"))
const app = join(temp,"AppDir")
const prefix = join(app,"usr")
const binaries = ["kol","kol-window"].map(name=>join(prefix,"bin",name))
const appId = "app.kol.dictation"
const desktop = "packaging/linux/"+appId+".desktop"
const label = "kol-"+version+"-linux-x86_64"
const hash = (file) => createHash("sha256").update(readFileSync(file)).digest("hex")
function copy(from,to) {
    mkdirSync(dirname(to),{recursive:true})
    copyFileSync(from,to)
}
function deb() {
    const file = join(target,label+".deb")
    mkdirSync(join(temp,"debian"))
    const control = "Package: kol\nVersion: "+version+"\nSection: sound\nPriority: optional\nArchitecture: amd64\nMaintainer: Kol maintainers <noreply@github.com>\n"
    writeFileSync(join(temp,"debian/control"),"Source: kol\n\n"+control)
    const depends = run("dpkg-shlibdeps",["-O",...binaries],{cwd:temp}).split("shlibs:Depends=")[1]
    assert.ok(depends && depends.includes("libqt6"))
    const modules = ["qtqml","qtqml-models","qtqml-workerscript","qtcore","qtquick","qtquick-controls","qtquick-layouts","qtquick-templates","qtquick-window","qtquick-shapes","qtquick-dialogs","qtmultimedia"]
    const deps = [depends,"libqt6sql6-sqlite","qt6-svg-plugins","qt6-qpa-plugins","qt6-wayland","qml6-module-qtnetwork","ca-certificates",...modules.map(q=>"qml6-module-"+q)]
    const info = join(app,"DEBIAN")
    mkdirSync(info)
    writeFileSync(join(info,"control"),control+"Depends: "+deps.join(", ")+"\nRecommends: libsecret-tools, ffmpeg, yt-dlp, layer-shell-qt, pulseaudio-utils\nDescription: Native dictation and transcription workbench\n Includes the kol desktop app and the compatible transcribe command.\n")
    run("dpkg-deb",["--root-owner-group","-Zzstd","-z9","--build",app,file])
    rmSync(info,{recursive:true})
    console.log(file,hash(file))
}
// AppImage is an alternative relocatable build for the same Linux baseline.
// Bundle Qt, its imports, and KDE adapters, not the host GPU or codec stack.
// No global LD_LIBRARY_PATH: external programs must use their own libraries.
function appImage() {
    const runtime = process.env.APPIMAGE_RUNTIME || join(temp,"runtime-x86_64")
    if(!process.env.APPIMAGE_RUNTIME) run("curl",["--fail","--silent","--show-error","-L","--proto","=https","https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64","-o",runtime])
    assert.equal(hash(runtime),"2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d")
    const qt = key => run("qtpaths6",["--query","QT_INSTALL_"+key])
    const qml = qt("QML"), plugins = qt("PLUGINS")
    copy("packaging/linux/AppRun",join(app,"AppRun"))
    chmodSync(join(app,"AppRun"),0o755)
    copy("packaging/linux/qt.conf",join(prefix,"bin/qt.conf"))
    copy("packaging/kol.svg",join(app,appId+".svg"))
    copy(desktop,join(app,appId+".desktop"))
    const shared = []
    const origins = []
    function add(source,dest){
        copy(source,dest)
        origins.push(source)
        if(dest.endsWith(".so")) shared.push(dest)
    }
    for(const name of ["QtQml","QtQml/Models","QtQml/WorkerScript","QtCore","QtQuick","QtQuick/Controls",
        "QtQuick/Controls/Basic","QtQuick/Controls/Basic/impl","QtQuick/Controls/impl",
        "QtQuick/Dialogs","QtQuick/Dialogs/quickimpl","QtQuick/Shapes","QtQuick/Templates","QtQuick/Window",
        "QtQuick/Layouts","QtMultimedia","QtNetwork"]){
        const from=join(qml,name)
        for(const file of readdirSync(from,{withFileTypes:true})){
            if(file.isFile() && (file.name==="qmldir" || /\.(so|qml|js)$/.test(file.name)))
                add(join(from,file.name),join(prefix,"qml",name,file.name))
        }
    }
    for(const dir of ["platforms","imageformats","multimedia","networkinformation","tls","sqldrivers",
        "wayland-decoration-client","wayland-graphics-integration-client","wayland-shell-integration","xcbglintegrations"]){
        for(const file of readdirSync(join(plugins,dir)).filter(file=>file.endsWith(".so"))){
            if(dir==="platforms" && !["libqxcb.so","libqwayland.so","libqoffscreen.so"].includes(file)) continue
            if(dir==="sqldrivers" && file!=="libqsqlite.so") continue
            if(dir==="imageformats" && !["libqgif.so","libqsvg.so","libqjpeg.so","libqico.so"].includes(file)) continue
            add(join(plugins,dir,file),join(prefix,"plugins",dir,file))
        }
    }
    const libs = join(prefix,"lib")
    const paths = new Map()
    for(const path of [...binaries,...shared]){
        const report=run("ldd",[path])
        if(report.includes("not found")) throw new Error("Missing build dependency for "+path)
        for(const [,soname,real] of report.matchAll(/(lib(?:Qt6|LayerShellQt|KWayland|KF6)\S+) => (\/\S+)/g))
            paths.set(soname,realpathSync(real))
    }
    for(const [soname,source] of paths){
        const lib=join(libs,soname)
        add(source,lib)
        run("patchelf",["--set-rpath","$ORIGIN",lib])
    }
    for(const path of [...shared,...binaries])
        run("patchelf",["--set-rpath","$ORIGIN/"+relative(dirname(path),libs),path])
    const packages = new Set(run("dpkg-query",["-S",...origins]).split("\n").map(line=>line.split(":")[0]))
    for(const pkg of packages){
        const copyright = join("/usr/share/doc",pkg,"copyright")
        if(existsSync(copyright)) copy(copyright,join(prefix,"share/doc",pkg,"copyright"))
    }
    for(const license of ["LGPL-2.1","LGPL-3","GPL-3"])
        copy("/usr/share/common-licenses/"+license,join(prefix,"share/doc/kol",license))
    const file = join(target,label+".AppImage")
    const squashed = join(temp,"data.squashfs")
    run("mksquashfs",[app,squashed,"-noappend","-all-root","-comp","zstd","-Xcompression-level","9","-processors","3","-no-progress"])
    writeFileSync(file,Buffer.concat([readFileSync(runtime),readFileSync(squashed)]))
    chmodSync(file,0o755)
    console.log(file,hash(file))
}

try{
    run("desktop-file-validate",[desktop])
    run("cmake",["--install",build,"--prefix","/usr","--strip"],{env:{...process.env,DESTDIR:app}})
    const installed = join(prefix,"share/applications",appId+".desktop")
    run("desktop-file-validate",[installed])
    assert.match(readFileSync(installed,"utf8"),/^Exec="\/usr\/bin\/kol" desktop$/m)
    run(process.execPath,["tools/notices.mjs",join(prefix,"share/doc/kol/notices")])
    deb()
    if(!process.argv.includes("--deb-only")) appImage()
} finally {
    rmSync(temp,{recursive:true,force:true})
}
