// Plasma 6 reports Kol's layer-shell panel as a normal window in layer 9.
// The library runs as kol-window and must stay on its chosen desktop.
function pinKolOverlay(window) {
    if (window.resourceName === "kol" && window.resourceClass === "kol" &&
        window.skipTaskbar && window.layer === 9 && !window.onAllDesktops)
        window.desktops = []
}

function checkKolOverlays() {
    workspace.windowList().forEach(pinKolOverlay)
}

workspace.windowAdded.connect(pinKolOverlay)
workspace.currentDesktopChanged.connect(checkKolOverlays)
checkKolOverlays()
