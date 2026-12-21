// Apply the last desktop palette before first paint. The helper only sends
// appearance settings. No tab data or rule content is stored here.
;(() => {
  const cacheKey = "kol-palette"
  const stops = (text) =>
    typeof text === "string" && /^#[\da-f]{6}(,#[\da-f]{6}){0,2}$/i.test(text)
      ? text.split(",").map((stop) => stop.slice(1).match(/../g).map((v) => parseInt(v, 16)))
      : []
  const rgb = (color) => "rgb(" + color.map(Math.round).join(" ") + ")"
  const mix = (c, tint, ratio) => c.map((v, i) => (1 - ratio) * v + ratio * tint[i])
  const white = [255, 255, 255], black = [0, 0, 0]
  function luminance(color) {
    const [r, g, b] = color.map((channel) => {
      const v = channel / 255
      return v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4
    })
    return 0.2126 * r + 0.7152 * g + 0.0722 * b
  }
  // Keep the same contrast limits as Theme.qml for custom desktop colors.
  function readable(color, onDark, low = 0.36, high = 0.15) {
    for (let i = 0; i < 48; i++) {
      if (onDark ? luminance(color) >= low : luminance(color) <= high) break
      color = mix(color, onDark ? white : black, 0.065)
    }
    return color
  }
  function apply(theme) {
    const accent = stops(theme.accentColor)
    if (!accent.length) accent.push([72, 188, 120])
    const linked = theme.colorsLinked !== false
    const background = linked ? [] : stops(theme.backgroundColor)
    const foreground = linked ? [] : stops(theme.foregroundColor)
    const dark = background.length
      ? luminance(background[0]) < 0.24
      : theme.theme === "system" ? matchMedia("(prefers-color-scheme: dark)").matches : theme.theme !== "light"
    const base = dark ? [13, 17, 23] : [246, 246, 250]
    const canvas = background.length
      ? background.map((c) => readable(c, !dark, 0.68, 0.075))
      : linked ? [mix(base, accent[0], 0.033), mix(base, accent.at(-1), 0.068)] : [base]
    const paper = background.length
      ? mix(canvas[0], white, dark ? 0.048 : 0.55)
      : mix(dark ? [22, 27, 34] : white, accent[0], linked ? (dark ? 0.034 : 0.017) : 0)
    const lum = luminance(paper) + 0.05
    const legible = (c) => readable(c, dark, Math.max(0.36, 4.55 * lum - 0.05), Math.min(0.15, lum / 4.55 - 0.05))
    const ink = legible(foreground[0] || mix(dark ? [230, 237, 243] : [28, 27, 41], accent[0], linked ? 0.066 : 0))
    const gradient = (colors, angle) => colors.length === 1
      ? rgb(colors[0]) : "linear-gradient(" + angle + "deg," + colors.map(rgb).join(",") + ")"
    const style = document.documentElement.style
    style.colorScheme = dark ? "dark" : "light"
    style.setProperty("--canvas", gradient(canvas, 180))
    style.setProperty("--paper", rgb(paper))
    style.setProperty("--ink", rgb(ink))
    style.setProperty("--muted", rgb(legible(mix(paper, foreground[2] || ink, 0.62))))
    style.setProperty("--accent", rgb(legible(accent[0])))
    style.setProperty("--primary", gradient(accent.map((c) => readable(c, false)), 100))
    style.setProperty("--danger", dark ? "#ff968e" : "#aa2c46")
  }
  window.syncKolTheme = (theme) => {
    apply(theme)
    try { localStorage.setItem(cacheKey, JSON.stringify(theme)) } catch {}
  }
  try { apply(JSON.parse(localStorage.getItem(cacheKey)) || {}) } catch { apply({}) }
})()
