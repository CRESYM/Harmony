// Small SVG line chart with log/linear axes, legend and a hover crosshair.
// Colours follow the fixed categorical order (never cycled past 8 series).
import { useEffect, useMemo, useRef, useState } from 'react'

// Same order as harmony.plotting.COLORS (paper figures); series 4+ also get a dash pattern.
export const SERIES_COLORS = ['#2a78d6', '#eb6834', '#1baf7a', '#6250d6', '#e34948', '#008300', '#eda100', '#e87ba4']
const SERIES_DASHES = [null, null, null, '7 3 2 3', '4 2', '2 2', '9 3', '1 3']

/** Axis label typeset like the paper figures: quantity symbols italic with subscripts
 *  (Y11, Ydq, λ1, Re λ), units upright, serif font. */
export function MathLabel({ text }) {
  const parts = String(text).split(/(\([^)]*\)|\s+)/).filter((x) => x !== '')
  return parts.map((tok, i) => {
    if (/^\(.*\)$/.test(tok) || /^\s+$/.test(tok)) return <tspan key={i}>{tok}</tspan>
    // quantity symbols only: Y, Z, H, G, λ with an index (11, dq, pn, ...); Re, Im, units stay upright
    const mm = tok.match(/^([|∠]?)([YZHGλζω])([0-9]{1,2}|dq|qd|dd|qq|pp|pn|np|nn|eq|in)?([|]?)$/)
    if (mm) {
      return (
        <tspan key={i}>{mm[1]}<tspan fontStyle="italic">{mm[2]}</tspan>
          {mm[3] && <tspan baselineShift="sub" fontSize="78%">{mm[3]}</tspan>}{mm[4]}</tspan>)
    }
    if (/^[ftλ]$/.test(tok)) return <tspan key={i} fontStyle="italic">{tok}</tspan>
    const lam = tok.match(/^λ(\/2π)?$/)
    if (lam) return <tspan key={i}><tspan fontStyle="italic">λ</tspan>{lam[1] || ''}</tspan>
    return <tspan key={i}>{tok}</tspan>
  })
}

/** Ordered values (sweeps): one hue, light to dark (#8fbbef -> #0b2f63). */
export function sequentialColors(n) {
  const a = [0x8f, 0xbb, 0xef]
  const b = [0x0b, 0x2f, 0x63]
  return Array.from({ length: n }, (_, i) => {
    const t = n <= 1 ? 1 : i / (n - 1)
    return `#${a.map((v, k) => Math.round(v + (b[k] - v) * t).toString(16).padStart(2, '0')).join('')}`
  })
}

function niceTicks(min, max, count = 5) {
  if (!Number.isFinite(min) || !Number.isFinite(max)) return []
  if (min === max) { min -= 1; max += 1 }
  const span = max - min
  const step0 = span / count
  const mag = 10 ** Math.floor(Math.log10(step0))
  const norm = step0 / mag
  const step = (norm >= 7.5 ? 10 : norm >= 3.5 ? 5 : norm >= 1.5 ? 2 : 1) * mag
  const ticks = []
  for (let v = Math.ceil(min / step) * step; v <= max + step * 1e-9; v += step) ticks.push(Math.abs(v) < step * 1e-9 ? 0 : v)
  return ticks
}

function logTicks(min, max, maxTicks = 12) {
  // decades, every k-th one when they would not fit (labels such as 0.0001 need ~45 px)
  const e0 = Math.floor(Math.log10(min)), e1 = Math.ceil(Math.log10(max))
  const step = Math.max(1, Math.ceil((e1 - e0 + 1) / Math.max(2, maxTicks)))
  const ticks = []
  for (let e = e0; e <= e1; e++) {
    const v = 10 ** e
    if (v >= min * 0.999 && v <= max * 1.001 && (e - e0) % step === 0) ticks.push(v)
  }
  return ticks
}

export function fmt(v) {
  if (!Number.isFinite(v)) return '–'
  const a = Math.abs(v)
  if (a !== 0 && (a >= 1e5 || a < 1e-3)) return v.toExponential(2)
  if (a >= 100) return v.toFixed(0)
  if (a >= 10) return v.toFixed(1)
  return v.toFixed(a >= 1 ? 2 : 3)
}

function fmtTick(v, log, step) {
  if (log) {
    if (v >= 1e6) return `${v / 1e6}M`
    if (v >= 1000) return `${v / 1000}k`
    return String(v)
  }
  if (v === 0) return '0'
  const a = Math.abs(v)
  if (a >= 1e5 || a < 1e-3) return v.toExponential(1)
  const decimals = step ? Math.max(0, Math.min(4, -Math.floor(Math.log10(step) + 1e-9))) : 2
  return v.toFixed(decimals)
}

export function useWidth(ref) {
  const [w, setW] = useState(360)
  useEffect(() => {
    if (!ref.current) return undefined
    const ro = new ResizeObserver((entries) => setW(Math.max(220, entries[0].contentRect.width)))
    ro.observe(ref.current)
    return () => ro.disconnect()
  }, [ref])
  return w
}

/**
 * series: [{ name, x: number[], y: number[], color? }]
 * mode 'xy': x shared, crosshair by x;  mode 'points': nearest point (Nyquist).
 */
export function LineChart({ initialView = null, series, xLog = false, xLabel = '', yLabel = '', height = 170, mode = 'xy', equalAspect = false, unitX = '', unitY = '', guides = [], marks = [], title = '', pointLabel = null, onPointClick = null, xRange = undefined, onXRange = undefined, vline = null, onPickX = null }) {
  const box = useRef(null)
  const width = useWidth(box)
  const [hover, setHover] = useState(null)
  // Zoom: wheel = zoom about the cursor (x; Shift = y; Ctrl = both), drag = box zoom,
  // double-click or the reset button = full view. xRange/onXRange share the x zoom between charts.
  // initialView {x: [a, b], y: [c, d]}: first view (e.g. around -1 for loci); reset shows everything
  const [localX, setLocalX] = useState(initialView?.x || null)
  const [viewY, setViewY] = useState(initialView?.y || null)
  const [drag, setDrag] = useState(null)
  const viewX = onXRange ? (xRange || null) : localX
  const clipId = useMemo(() => Math.random().toString(36).slice(2, 9), [])
  // Non-passive native wheel listener (React's onWheel is passive, so it cannot stop page zoom).
  const svgRef = useRef(null)
  const wheelRef = useRef(null)
  useEffect(() => {
    const el = svgRef.current
    if (!el) return undefined
    const h = (ev) => wheelRef.current && wheelRef.current(ev)
    el.addEventListener('wheel', h, { passive: false })
    return () => el.removeEventListener('wheel', h)
  })
  const setViewX = onXRange || setLocalX
  const m = { l: 52, r: 12, t: 10, b: 32 }
  const iw = width - m.l - m.r
  const ih = height - m.t - m.b

  const dom = useMemo(() => {
    let xmin = Infinity; let xmax = -Infinity; let ymin = Infinity; let ymax = -Infinity
    for (const g of marks) {
      if (Number.isFinite(g.x) && Number.isFinite(g.y)) {
        xmin = Math.min(xmin, g.x); xmax = Math.max(xmax, g.x); ymin = Math.min(ymin, g.y); ymax = Math.max(ymax, g.y)
      }
    }
    for (const s of series) {
      for (let i = 0; i < s.x.length; i++) {
        const x = s.x[i]; const y = s.y[i]
        if (!Number.isFinite(x) || !Number.isFinite(y) || (xLog && x <= 0)) continue
        if (x < xmin) xmin = x; if (x > xmax) xmax = x
        if (y < ymin) ymin = y; if (y > ymax) ymax = y
      }
    }
    if (!Number.isFinite(xmin)) return null
    if (viewX) {
      // y range of the visible x window (auto-scale), unless y is zoomed separately
      let a = Infinity; let b = -Infinity
      for (const sr of series) for (let i = 0; i < sr.x.length; i++) {
        const x = sr.x[i]; const y = sr.y[i]
        if (x >= viewX[0] && x <= viewX[1] && Number.isFinite(y)) { if (y < a) a = y; if (y > b) b = y }
      }
      xmin = viewX[0]; xmax = viewX[1]
      if (Number.isFinite(a) && mode === 'xy') { ymin = a; ymax = b }
    }
    if (ymin === ymax) { ymin -= 1; ymax += 1 }
    const pad = (ymax - ymin) * 0.06
    ymin -= pad; ymax += pad
    if (viewY) { ymin = viewY[0]; ymax = viewY[1] }
    if (equalAspect && !viewX && !viewY) {
      const sx = (xmax - xmin) / iw; const sy = (ymax - ymin) / ih
      if (sx > sy) { const c = (ymin + ymax) / 2; const h = sx * ih / 2; ymin = c - h; ymax = c + h }
      else { const c = (xmin + xmax) / 2; const h = sy * iw / 2; xmin = c - h; xmax = c + h }
    }
    return { xmin, xmax, ymin, ymax }
  }, [series, xLog, equalAspect, iw, ih, marks, viewX, viewY, mode])

  if (!dom) return <div className="chart-empty">No data</div>
  const sx = (x) => xLog
    ? m.l + ((Math.log10(x) - Math.log10(dom.xmin)) / (Math.log10(dom.xmax) - Math.log10(dom.xmin) || 1)) * iw
    : m.l + ((x - dom.xmin) / (dom.xmax - dom.xmin || 1)) * iw
  const sy = (y) => m.t + (1 - (y - dom.ymin) / (dom.ymax - dom.ymin)) * ih
  const ix = (px) => {
    const u = (px - m.l) / iw
    return xLog ? 10 ** (Math.log10(dom.xmin) + u * (Math.log10(dom.xmax) - Math.log10(dom.xmin))) : dom.xmin + u * (dom.xmax - dom.xmin)
  }
  const iy = (py) => dom.ymin + (1 - (py - m.t) / ih) * (dom.ymax - dom.ymin)
  const zoomed = !!(viewX || viewY)
  const resetZoom = () => { setViewX(null); setViewY(null) }
  const zoomBy = (factor, px, py, axes) => {
    if (axes.x) {
      const c = xLog ? Math.log10(ix(px)) : ix(px)
      const lo = xLog ? Math.log10(dom.xmin) : dom.xmin
      const hi = xLog ? Math.log10(dom.xmax) : dom.xmax
      const nlo = c - (c - lo) * factor; const nhi = c + (hi - c) * factor
      setViewX(xLog ? [10 ** nlo, 10 ** nhi] : [nlo, nhi])
    }
    if (axes.y) {
      const c = iy(py)
      setViewY([c - (c - dom.ymin) * factor, c + (dom.ymax - c) * factor])
    }
  }
  const onWheel = (ev) => {
    // Plain wheel scrolls the results panel; Ctrl/⌘ (+ wheel) zooms, Shift zooms y only.
    if (!ev.shiftKey && !ev.ctrlKey && !ev.metaKey && !ev.altKey) return
    ev.preventDefault()
    const rect = ev.currentTarget.getBoundingClientRect()
    const f = ev.deltaY > 0 ? 1.25 : 0.8
    const both = mode !== 'xy' && !ev.shiftKey
    zoomBy(f, ev.clientX - rect.left, ev.clientY - rect.top, { x: !ev.shiftKey || both, y: ev.shiftKey || both })
  }
  wheelRef.current = onWheel
  const onDown = (ev) => {
    if (ev.button !== 0) return
    ev.preventDefault()   // no text selection while box-zooming
    const rect = ev.currentTarget.getBoundingClientRect()
    setDrag({ x0: ev.clientX - rect.left, y0: ev.clientY - rect.top, x1: ev.clientX - rect.left, y1: ev.clientY - rect.top })
  }
  const onUp = () => {
    if (!drag) return
    const dx = Math.abs(drag.x1 - drag.x0); const dy = Math.abs(drag.y1 - drag.y0)
    if (dx > 6) {
      const a = ix(Math.min(drag.x0, drag.x1)); const b = ix(Math.max(drag.x0, drag.x1))
      setViewX([a, b])
      if (dy > 6 && mode !== 'xy') setViewY([iy(Math.max(drag.y0, drag.y1)), iy(Math.min(drag.y0, drag.y1))])
    }
    else if (onPickX) onPickX(ix(drag.x0))
    setDrag(null)
  }
  const xt = xLog ? logTicks(dom.xmin, dom.xmax, Math.floor(iw / 48)) : niceTicks(dom.xmin, dom.xmax, Math.max(3, Math.floor(iw / 80)))
  const yt = niceTicks(dom.ymin, dom.ymax, 4)

  const paths = series.map((s, k) => {
    let d = ''
    for (let i = 0; i < s.x.length; i++) {
      const x = s.x[i]; const y = s.y[i]
      if (!Number.isFinite(x) || !Number.isFinite(y) || (xLog && x <= 0)) { d += ' '; continue }
      d += `${d && !d.endsWith(' ') ? 'L' : 'M'}${sx(x).toFixed(1)},${sy(y).toFixed(1)}`
    }
    return { d: d.replace(/ +/g, ''), color: s.color || SERIES_COLORS[k % SERIES_COLORS.length], name: s.name, dash: s.dash, markers: s.markers, s }
  })

  function onMove(ev) {
    const rect = ev.currentTarget.getBoundingClientRect()
    const px = ev.clientX - rect.left
    const py = ev.clientY - rect.top
    if (drag) setDrag((d) => d && { ...d, x1: px, y1: py })
    const s0 = series[0]
    if (!s0) return
    let best = -1; let bestD = Infinity
    for (let i = 0; i < s0.x.length; i++) {
      if (!Number.isFinite(s0.x[i]) || (xLog && s0.x[i] <= 0)) continue
      const dx = sx(s0.x[i]) - px
      const dist = mode === 'xy' ? Math.abs(dx) : Math.hypot(dx, sy(s0.y[i]) - py)
      if (dist < bestD) { bestD = dist; best = i }
    }
    setHover(best >= 0 ? { i: best, px, py } : null)
  }

  const hi = hover?.i
  const tipLeft = hover && hover.px > width / 2
  return (
    <div className="chart" ref={box}>
      <svg className="chart-svg" width={width} height={height} onMouseMove={onMove} onMouseLeave={() => { setHover(null); setDrag(null) }} role="img"
        ref={svgRef} onMouseDown={onDown} onMouseUp={onUp} onDoubleClick={resetZoom}
        onClick={() => { if (onPointClick && hover) onPointClick(hover.i) }} style={{ cursor: onPointClick || onPickX ? 'pointer' : 'crosshair' }}
        aria-label={`${title ? `${title}: ` : ''}${yLabel} versus ${xLabel}`} data-title={title}>
        <defs><clipPath id={`clip-${clipId}`}><rect x={m.l} y={m.t} width={Math.max(0, iw)} height={Math.max(0, ih)} /></clipPath></defs>
        {yt.map((v) => <line key={`gy${v}`} className="grid" x1={m.l} x2={m.l + iw} y1={sy(v)} y2={sy(v)} />)}
        {xt.map((v) => <line key={`gx${v}`} className="grid" x1={sx(v)} x2={sx(v)} y1={m.t} y2={m.t + ih} />)}
        <line className="axis" x1={m.l} x2={m.l + iw} y1={m.t + ih} y2={m.t + ih} />
        {yt.map((v) => <text key={`ty${v}`} className="tick" x={m.l - 6} y={sy(v) + 3.5} textAnchor="end">{fmtTick(v, false, yt[1] - yt[0])}</text>)}
        {xt.map((v) => <text key={`tx${v}`} className="tick" x={sx(v)} y={m.t + ih + 14} textAnchor="middle">{fmtTick(v, xLog, xt[1] - xt[0])}</text>)}
        <text className="axis-label" x={m.l + iw / 2} y={height - 3} textAnchor="middle"><MathLabel text={xLabel} /></text>
        <text className="axis-label" transform={`translate(11 ${m.t + ih / 2}) rotate(-90)`} textAnchor="middle"><MathLabel text={yLabel} /></text>
        {guides.map((g, i) => {
          const clip = (v, lo, hi) => Math.min(Math.max(v, lo), hi)
          return <line key={`g${i}`} className="guide" x1={clip(sx(g.x1), m.l, m.l + iw)} y1={clip(sy(g.y1), m.t, m.t + ih)} x2={clip(sx(g.x2), m.l, m.l + iw)} y2={clip(sy(g.y2), m.t, m.t + ih)} />
        })}
        <g clipPath={`url(#clip-${clipId})`}>{paths.map((p) => p.markers
          ? <g key={p.name}>{p.s.x.map((x, i) => Number.isFinite(x) && Number.isFinite(p.s.y[i]) && (
              <circle key={i} cx={sx(x)} cy={sy(p.s.y[i])} r="4.5" fill={(p.s.pointColors && p.s.pointColors[i]) || p.color} stroke="var(--surface)" strokeWidth="1.5" />))}</g>
          : <path key={p.name} d={p.d} fill="none" stroke={p.color} strokeWidth={p.s.width ?? 2} strokeOpacity={p.s.opacity ?? 1} strokeLinejoin="round" strokeDasharray={p.s.solid ? undefined : (p.dash || SERIES_DASHES[paths.indexOf(p) % SERIES_DASHES.length] || undefined)} />)}</g>
        {marks.map((g, i) => (
          <g key={`m${i}`}>
            <path className="mark" d={`M${sx(g.x) - 5},${sy(g.y)}h10M${sx(g.x)},${sy(g.y) - 5}v10`} />
            {g.label && <text className="tick" x={sx(g.x) + 6} y={sy(g.y) - 6}>{g.label}</text>}
          </g>
        ))}
        {vline != null && Number.isFinite(vline) && vline >= dom.xmin && vline <= dom.xmax && (
          <g><line className="tstar" x1={sx(vline)} x2={sx(vline)} y1={m.t} y2={m.t + ih} />
            <text className="tick tstar-label" x={sx(vline) + 4} y={m.t + 10}>t* = {fmt(vline)}</text></g>)}
        {drag && Math.abs(drag.x1 - drag.x0) > 6 && (
          <rect className="zoom-box" x={Math.min(drag.x0, drag.x1)} width={Math.abs(drag.x1 - drag.x0)}
            y={mode === 'xy' ? m.t : Math.min(drag.y0, drag.y1)} height={mode === 'xy' ? ih : Math.abs(drag.y1 - drag.y0)} />)}
        {hi != null && mode === 'xy' && <line className="crosshair" x1={sx(series[0].x[hi])} x2={sx(series[0].x[hi])} y1={m.t} y2={m.t + ih} />}
        {hi != null && series.map((s, k) => !s.noLegend && Number.isFinite(s.y[hi]) && Number.isFinite(s.x[hi]) && (
          <circle key={s.name} cx={sx(s.x[hi])} cy={sy(s.y[hi])} r="4" fill={paths[k].color} stroke="var(--surface)" strokeWidth="2" />
        ))}
      </svg>
      {hi != null && (
        <div className="tooltip" style={{ left: tipLeft ? undefined : hover.px + 14, right: tipLeft ? width - hover.px + 14 : undefined, top: 6 }}>
          {mode === 'xy' && <div className="tip-head">{fmt(series[0].x[hi])} {unitX}</div>}
          {pointLabel ? pointLabel(hi) : series.map((s, k) => (
            <div key={s.name} className="tip-row">
              <span className="swatch" style={{ background: paths[k].color }} />
              <span className="tip-name">{s.name}</span>
              <span className="tip-val">{mode === 'xy' ? `${fmt(s.y[hi])} ${unitY}` : `${fmt(s.x[hi])} ${s.y[hi] >= 0 ? '+' : '−'} j${fmt(Math.abs(s.y[hi]))}`}</span>
            </div>
          ))}
        </div>
      )}
      {zoomed && <button className="zoom-reset" onClick={resetZoom} title="Show everything (or double-click the chart)">Reset zoom</button>}
      {series.filter((s) => !s.noLegend).length > 1 && (
        <div className="legend">
          {paths.filter((p) => !p.s.noLegend).map((p) => <span key={p.name} className="legend-item"><span className={`swatch ${p.dash ? 'dashed' : ''}`} style={p.dash ? { borderColor: p.color } : { background: p.color }} />{p.name}</span>)}
        </div>
      )}
    </div>
  )
}

/**
 * Grouped bar chart: categories on x, one bar per series (≤ 3 series, fixed colour order).
 * bands: [{ lo, hi, label }] drawn as a shaded allowed range (e.g. voltage limits).
 */
function shortLabels(cats) {
  const strs = cats.map(String)
  if (strs.length < 2) return strs
  let pre = strs[0]
  for (const c of strs) { while (pre && !c.startsWith(pre)) pre = pre.slice(0, -1) }
  pre = pre.replace(/[0-9]+$/, '')                 // never cut into the number itself
  return pre.length >= 2 && strs.every((c) => c.length > pre.length) ? strs.map((c) => c.slice(pre.length)) : strs
}

export function BarChart({ categories, series, yLabel = '', unitY = '', height = 170, bands = [], title = '', zeroLine = true, keepLabels = false }) {
  const box = useRef(null)
  const width = useWidth(box)
  const [hover, setHover] = useState(null)
  const shorten = (c) => (keepLabels ? c.map(String) : shortLabels(c))
  const longestCat = Math.max(1, ...shorten(categories).map((c) => String(c).length))
  const m = { l: 52, r: 10, t: 10, b: 24 + Math.min(42, longestCat * 4.4) }
  const iw = Math.max(10, width - m.l - m.r)
  const ih = height - m.t - m.b
  const all = series.flatMap((s) => s.values).filter(Number.isFinite)
  const bandVals = bands.flatMap((b) => [b.lo, b.hi]).filter(Number.isFinite)
  if (!all.length) return <div className="chart-empty">No data</div>
  let ymin = Math.min(...all, ...bandVals, zeroLine ? 0 : Infinity)
  let ymax = Math.max(...all, ...bandVals, zeroLine ? 0 : -Infinity)
  if (ymin === ymax) { ymin -= 1; ymax += 1 }
  const pad = (ymax - ymin) * 0.06
  ymin -= ymin < 0 || !zeroLine ? pad : 0
  ymax += pad
  const yt = niceTicks(ymin, ymax, 4)
  const sy = (v) => m.t + ih - ((v - ymin) / (ymax - ymin)) * ih
  const n = categories.length
  const slot = iw / n
  const bw = Math.max(1.5, Math.min(22, (slot * 0.78) / series.length))
  const gap = 1.5
  // Tick labels: drop a shared non-numeric prefix (ACBUS1, ACBUS2 -> 1, 2; the tooltip keeps the full name),
  // then show every k-th label so they do not overlap; rotate when they still do not fit.
  const short = shorten(categories)
  const charW = 6.2
  const longest = Math.max(1, ...short.map((c) => String(c).length))
  const rotate = longest * charW + 6 > slot && n > 1
  const need = rotate ? 13 : longest * charW + 8
  const every = Math.max(1, Math.ceil(need / Math.max(1, slot)))
  const y0 = sy(Math.max(ymin, Math.min(0, ymax)))
  return (
    <div className="chart" ref={box}>
      <svg className="chart-svg" width={width} height={height} role="img" aria-label={title} onMouseLeave={() => setHover(null)}>
        {title && <title>{title}</title>}
        {bands.map((b, i) => (
          <rect key={`b${i}`} className="band" x={m.l} width={iw} y={sy(b.hi)} height={Math.max(0, sy(b.lo) - sy(b.hi))} />
        ))}
        {yt.map((v) => <line key={`gy${v}`} className="grid" x1={m.l} x2={m.l + iw} y1={sy(v)} y2={sy(v)} />)}
        {yt.map((v) => <text key={`ty${v}`} className="tick" x={m.l - 6} y={sy(v) + 3.5} textAnchor="end">{fmtTick(v, false, yt[1] - yt[0])}</text>)}
        <text className="axis-label" transform={`translate(11 ${m.t + ih / 2}) rotate(-90)`} textAnchor="middle"><MathLabel text={yLabel} /></text>
        {categories.map((c, i) => {
          const x0 = m.l + slot * i + (slot - (bw + gap) * series.length + gap) / 2
          return (
            <g key={c} onMouseEnter={() => setHover(i)}>
              <rect x={m.l + slot * i} y={m.t} width={slot} height={ih} fill="transparent" />
              {series.map((s, k) => {
                const v = s.values[i]
                if (!Number.isFinite(v)) return null
                const y = sy(v)
                return <rect key={s.name} x={x0 + k * (bw + gap)} y={Math.min(y, y0)} width={bw} height={Math.max(1, Math.abs(y0 - y))}
                  rx={Math.min(2, bw / 3)} fill={s.color || SERIES_COLORS[k]} opacity={hover == null || hover === i ? 1 : 0.55} />
              })}
              {i % every === 0 && (
                <text className="tick" x={m.l + slot * (i + 0.5)} y={m.t + ih + 13} textAnchor={rotate ? 'end' : 'middle'}
                  transform={rotate ? `rotate(-45 ${m.l + slot * (i + 0.5)} ${m.t + ih + 13})` : undefined}>{short[i]}</text>
              )}
            </g>
          )
        })}
        <line className="axis" x1={m.l} x2={m.l + iw} y1={y0} y2={y0} />
      </svg>
      {series.length > 1 && (
        <div className="legend">{series.map((s, k) => <span key={s.name}><span className="swatch" style={{ background: s.color || SERIES_COLORS[k] }} />{s.name}</span>)}</div>
      )}
      {hover != null && (
        <div className="tooltip" style={{ left: Math.min(width - 150, m.l + slot * (hover + 1)), top: 6 }}>
          <div className="tip-head">{categories[hover]}</div>
          {series.map((s, k) => (
            <div key={s.name} className="tip-row"><span className="swatch" style={{ background: s.color || SERIES_COLORS[k] }} />
              <span className="tip-name">{s.name}</span><span className="tip-val">{fmt(s.values[hover])} {unitY}</span></div>
          ))}
        </div>
      )}
    </div>
  )
}
