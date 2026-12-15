// Result cards for the right-hand panel.
import { useMemo, useRef, useState } from 'react'
import { BarChart, LineChart, SERIES_COLORS, fmt, sequentialColors } from './charts.jsx'
import { exportCharts, WIDTHS } from './export.js'
import { exportPaperFigure } from './api.js'
import { OpfNetwork } from './opfnetwork.jsx'
import { alignReference, errorMetrics, parseReferenceCsv, toSequence } from './refs.js'

const MAX_SERIES = SERIES_COLORS.length
const STATUS = {
  stable: { cls: 'ok', icon: '✓', text: 'stable' },
  marginal: { cls: 'warn', icon: '!', text: 'marginal' },
  unstable: { cls: 'bad', icon: '✕', text: 'unstable' },
}

export function quantityLetter(name) {
  if (/_Zin$/i.test(name) || /_Zeq$/i.test(name)) return 'Z'
  if (/_Yeq$/i.test(name)) return 'Y'
  if (/_(AC|DC)\d*(_yeff)?$/i.test(name) || /_yeff$/i.test(name)) return 'H'
  return 'Y'
}

export function VerdictBadge({ verdict, small = false, title }) {
  const st = STATUS[verdict]
  if (!st) return null
  return <span className={`verdict ${st.cls} ${small ? 'small' : ''}`} title={title}><b>{st.icon}</b> {st.text}</span>
}

// ------------------------------------------------------------------ export
export function ExportMenu({ cardRef, filename, title, figure = null }) {
  const [open, setOpen] = useState(false)
  const [opts, setOpts] = useState({ format: 'png', width: 'single', custom: 5, dpi: 300, serif: true, withTitle: false, paper: !!figure })
  const [busy, setBusy] = useState(false)
  const run = async () => {
    const svgs = [...(cardRef.current?.querySelectorAll('svg.chart-svg') || [])]
    const w = opts.width === 'custom' ? Number(opts.custom) || 5 : WIDTHS.find((x) => x.key === opts.width).inches
    setBusy(true)
    try {
      if (figure && opts.paper) {
        const fig = { ...figure(), width: w }
        if (opts.withTitle) fig.title = title
        else delete fig.title
        await exportPaperFigure(fig, opts.format, filename)
      } else await exportCharts(svgs, { format: opts.format, widthIn: w, dpi: Number(opts.dpi), serif: opts.serif,
        title: opts.withTitle ? title : '', filename })
      setOpen(false)
    } catch (e) {
      alert(`Export failed: ${e.message}`)
    } finally {
      setBusy(false)
    }
  }
  const set = (k, v) => setOpts({ ...opts, [k]: v })
  return (
    <span className="export">
      <button className="icon" title="Export figure (PNG / SVG / PDF)" onClick={() => setOpen(!open)}>⤓</button>
      {open && (
        <div className="export-pop">
          {figure && <label>Style
            <select value={opts.paper ? 'paper' : 'shown'} onChange={(e) => set('paper', e.target.value === 'paper')}>
              <option value="paper">Paper (matplotlib, as in benchmarking/)</option><option value="shown">As shown</option>
            </select></label>}
          <label>Format
            <select value={opts.format} onChange={(e) => set('format', e.target.value)}>
              <option value="png">PNG</option><option value="svg">SVG</option><option value="pdf">PDF</option>
            </select></label>
          <label>Width
            <select value={opts.width} onChange={(e) => set('width', e.target.value)}>
              {WIDTHS.map((w) => <option key={w.key} value={w.key}>{w.label}</option>)}
              <option value="custom">Custom…</option>
            </select></label>
          {opts.width === 'custom' && <label>inches<input type="number" step="0.1" value={opts.custom} onChange={(e) => set('custom', e.target.value)} /></label>}
          {opts.format === 'png' && <label>Resolution
            <select value={opts.dpi} onChange={(e) => set('dpi', e.target.value)}><option value="300">300 dpi</option><option value="600">600 dpi</option></select></label>}
          {!(figure && opts.paper) && <label className="check"><input type="checkbox" checked={opts.serif} onChange={(e) => set('serif', e.target.checked)} />Serif font (Times)</label>}
          <label className="check"><input type="checkbox" checked={opts.withTitle} onChange={(e) => set('withTitle', e.target.checked)} />Include title</label>
          <button className="btn small primary" disabled={busy} onClick={run}>{busy ? 'Exporting…' : 'Export'}</button>
        </div>
      )}
    </span>
  )
}

// ------------------------------------------------------- frequency results
function magSeries(name, f, e, color, dash) {
  return { name, color, dash, x: f, y: e.re.map((re, i) => 20 * Math.log10(Math.max(Math.hypot(re, e.im[i]), 1e-300))) }
}
function phaseSeries(name, f, e, color, dash) {
  return { name, color, dash, x: f, y: e.re.map((re, i) => (Number.isFinite(re) ? (Math.atan2(e.im[i], re) * 180) / Math.PI : NaN)) }
}

/**
 * result: {name, frequency, size, entries, margins?, converter_id?}
 * siblings: other frequency results of the same run (for "compare with")
 * pinned:   result with the same name from the pinned run (or null)
 * sweep:    [{value, result}] when this run is a sweep, parameter: its name
 */
/**
 * Network view of a loop transfer function with many ports (Harmony writes <name>_loci.csv):
 * characteristic loci around −1 (the closest locus in red), the mode shape at the closest approach,
 * min |1+λ| over frequency and the curve of the exact Nyquist count.
 */
function NetworkCard({ result, highlight, onSelectComponent }) {
  const cardRef = useRef(null)
  const [view, setView] = useState('loci')
  const m = result.margins
  const nv = result.network
  const f = result.frequency
  const crit = nv.critical_locus ? String(nv.critical_locus) : null
  const lociSeries = useMemo(() => {
    if (!m) return []
    const out = []
    if (crit && m.loci[crit]) out.push({ name: `λ${crit} (closest)`, color: '#e34948', x: m.loci[crit].re, y: m.loci[crit].im, width: 2.2, solid: true })
    for (const [k, l] of Object.entries(m.loci)) {
      if (k === crit) continue
      out.push({ name: `λ${k}`, color: '#2a78d6', x: l.re, y: l.im, width: 1, opacity: 0.45, solid: true, noLegend: true })
    }
    if (out.length > 1) out[1] = { ...out[1], noLegend: false, name: 'other loci' }
    return out
  }, [m, crit])
  const kMin = useMemo(() => {
    if (!m || !Number.isFinite(m.min_distance_frequency)) return -1
    let best = -1, bd = Infinity
    f.forEach((v, i) => { const d = Math.abs(Math.log(v / m.min_distance_frequency)); if (d < bd) { bd = d; best = i } })
    return best
  }, [m, f])
  const distDb = nv.min_distance_curve.map((v) => 20 * Math.log10(Math.max(v, 1e-12)))
  const closest = m && crit && m.loci[crit] && kMin >= 0 ? { x: m.loci[crit].re[kMin], y: m.loci[crit].im[kMin] } : null
  const half = Math.max(2, 1.5 * (m?.min_distance ?? 1))
  const modeShape = (nv.mode_shape || []).slice(0, 12)
  const lociTip = (i) => (
    <>
      <div className="tip-head">{fmt(f[i])} Hz</div>
      {lociSeries[0] && <div className="tip-row"><span className="swatch" style={{ background: '#e34948' }} /><span className="tip-name">{lociSeries[0].name}</span>
        <span className="tip-val">{fmt(lociSeries[0].x[i])} {lociSeries[0].y[i] >= 0 ? '+' : '−'} j{fmt(Math.abs(lociSeries[0].y[i]))}</span></div>}
      <div className="tip-row"><span className="tip-name">min |1+λ| (all loci)</span><span className="tip-val">{fmt(nv.min_distance_curve[i])}</span></div>
    </>
  )
  const paperFigure = () => (view === 'loci'
    ? { kind: 'nyquist', symbol: '\\lambda', critical: true, curves: lociSeries.map((c) => ({ label: c.noLegend ? '' : c.name, re: c.x, im: c.y })) }
    : null)

  return (
    <div className={`result-card ${highlight ? 'highlight' : ''}`} ref={cardRef}>
      <div className="result-head">
        <button className="link" onClick={() => onSelectComponent?.(result.name)} title="Select on the diagram">{result.name}</button>
        <span className="muted">network view · {result.size} ports · {f.length} pts · {f[0]?.toPrecision(3)}–{f[f.length - 1]?.toPrecision(3)} Hz</span>
        <div className="seg">
          <button className={view === 'loci' ? 'on' : ''} onClick={() => setView('loci')} title="Eigenvalues of H(jω) with the −1 point">Loci</button>
          <button className={view === 'distance' ? 'on' : ''} onClick={() => setView('distance')} title="min |1+λ| over frequency: dips are lightly damped modes">Distance to −1</button>
          {nv.grid && <button className={view === 'count' ? 'on' : ''} onClick={() => setView('count')} title="Phase of det of the nodal matrix: the curve the exact count is taken on">Exact count</button>}
        </div>
        <ExportMenu cardRef={cardRef} filename={`${result.name}_${view}`} title={result.name} figure={view === 'loci' ? paperFigure : null} />
      </div>

      {m && (
        <div className="margins">
          <VerdictBadge verdict={m.verdict} title={m.screening_note} />
          <span>min |1+λ| <b>{fmt(m.min_distance)}</b> @ {fmt(m.min_distance_frequency)} Hz</span>
          <span>GM <b>{m.gain_margin_db == null ? '–' : `${fmt(m.gain_margin_db)} dB`}</b></span>
          <span>PM <b>{m.phase_margin_deg == null ? '–' : `${fmt(m.phase_margin_deg)}°`}</b></span>
          {m.critical_mode && (
            <span title="Closed-loop mode at the closest approach: zero of det(I+H) continued from the jω axis (local Padé fit)">
              mode <b>{fmt(m.critical_mode.frequency)} Hz</b>, ζ <b className={m.critical_mode.damping_pct < 0 ? 'bad-text' : undefined}>{fmt(m.critical_mode.damping_pct)} %</b>
            </span>
          )}
          {m.nyquist && (
            <span title={(m.nyquist.notes || []).join('\n')}>
              RHP poles <b>{m.nyquist.closed_loop_rhp_poles ?? '?'}</b>
              <span className="muted"> (P {m.nyquist.open_loop_rhp_poles ?? '?'}, N {m.nyquist.encirclements_closed_loop_det}{m.nyquist.reliable ? '' : ', undetermined'})</span>
            </span>
          )}
          <div className="muted small-note">{m.reason}</div>
        </div>
      )}
      <div className="muted small-note">
        H(jω) has {result.size} ports, so its {result.size * result.size} entries are not plotted. Each characteristic locus λᵢ(jω) is
        the loop gain of one interaction pattern of the ports; a locus close to −1 is a lightly damped mode, and the mode shape
        shows which devices take part in it.
      </div>

      {view === 'loci' && (
        <LineChart series={lociSeries} mode="points" xLabel="Re λ(H)" yLabel="Im λ(H)" height={300} equalAspect
          initialView={{ x: [-1 - half, -1 + half], y: [-half, half] }} pointLabel={lociTip}
          marks={[{ x: -1, y: 0, label: '−1' }, ...(closest ? [{ x: closest.x, y: closest.y, label: `|1+λ| = ${fmt(m.min_distance)}` }] : [])]}
          title={`${result.name} characteristic loci`} />
      )}
      {view === 'distance' && (
        <LineChart series={[{ name: 'min |1+λ|', x: f, y: distDb, solid: true }]} xLog xLabel="Frequency (Hz)" yLabel="min |1+λ| (dB)"
          unitX="Hz" unitY="dB" height={220} guides={[{ x1: f[0], x2: f[f.length - 1], y1: 0, y2: 0 }]}
          marks={kMin >= 0 ? [{ x: f[kMin], y: distDb[kMin], label: `${fmt(f[kMin])} Hz` }] : []}
          title={`${result.name} distance to −1`} />
      )}
      {view === 'count' && nv.grid && (
        <LineChart series={[{ name: 'phase of det', x: nv.grid.frequency, y: nv.grid.phase_deg, solid: true }]} xLog xLabel="Frequency (Hz)"
          yLabel="Unwrapped phase (°)" unitX="Hz" unitY="°" height={220} title={`${result.name} exact count`} />
      )}
      {modeShape.length > 0 && (
        <>
          <div className="small-note">Mode shape at the closest approach ({fmt(m?.min_distance_frequency)} Hz): participation of each device in the closest locus</div>
          <BarChart categories={modeShape.map((d) => d.device)} series={[{ name: 'participation (%)', values: modeShape.map((d) => 100 * d.participation) }]}
            yLabel="%" unitY="%" height={190} keepLabels title={`${result.name} mode shape`} />
        </>
      )}
    </div>
  )
}

/** Stability scan (stability_scan): verdict, distance to −1 and damping over the scan variable. */
export function ScanCard({ scan }) {
  const cardRef = useRef(null)
  const [view, setView] = useState(scan.criterion === 'min_distance' ? 'distance' : 'damping')
  const pts = (scan.points || []).filter((p) => p.evaluated)
  const xs = pts.map((p) => p.x)
  const unit = scan.unit ? ` (${scan.unit})` : ''
  const metric = view === 'distance' ? pts.map((p) => p.min_distance ?? NaN) : view === 'z' ? pts.map((p) => p.Z) : pts.map((p) => p.mode_damping_pct ?? NaN)
  const yLabel = view === 'distance' ? 'min |1+λ|' : view === 'z' ? 'closed-loop RHP poles Z' : 'damping ratio ζ (%)'
  const colors = pts.map((p) => (p.acceptable ? '#2e9d57' : '#e34948'))
  const finite = metric.filter(Number.isFinite)
  const lo = finite.length ? Math.min(...finite, 0) : 0
  const hi = finite.length ? Math.max(...finite, 1) : 1
  // first view: the whole scan range with a margin, so that the end points are not cut in half
  const xPad = 0.04 * Math.max(Math.max(...xs) - Math.min(...xs), 1e-9)
  const yPad = 0.08 * Math.max(hi - lo, 1e-9)
  // an invisible series spans the padded range (an initial zoom would show the Reset zoom button over the plot)
  const frame = xs.length ? { name: 'frame', x: [Math.min(...xs) - xPad, Math.max(...xs) + xPad], y: [lo - yPad, hi + yPad], solid: true, width: 0, opacity: 0, noLegend: true } : null
  const guides = []
  if (scan.boundary_found && Number.isFinite(scan.boundary)) guides.push({ x1: scan.boundary, x2: scan.boundary, y1: lo, y2: hi })
  if (view === 'damping' && scan.criterion === 'damping') guides.push({ x1: Math.min(...xs), x2: Math.max(...xs), y1: scan.threshold, y2: scan.threshold })
  if (view === 'distance' && scan.criterion === 'min_distance') guides.push({ x1: Math.min(...xs), x2: Math.max(...xs), y1: scan.threshold, y2: scan.threshold })
  if (view === 'damping') guides.push({ x1: Math.min(...xs), x2: Math.max(...xs), y1: 0, y2: 0 })
  const tip = (i) => {
    const p = pts[i]
    return (
      <>
        <div className="tip-head">{scan.variable} = {fmt(p.x)}{scan.unit ? ` ${scan.unit}` : ''}</div>
        <div className="tip-row"><span className="tip-name">Z</span><span className="tip-val">{p.Z} ({p.verdict})</span></div>
        <div className="tip-row"><span className="tip-name">min |1+λ|</span><span className="tip-val">{fmt(p.min_distance)} @ {fmt(p.min_distance_hz)} Hz</span></div>
        <div className="tip-row"><span className="tip-name">critical mode</span><span className="tip-val">{fmt(p.mode_hz)} Hz, ζ {fmt(p.mode_damping_pct)} %</span></div>
        {p.dominant_device && <div className="tip-row"><span className="tip-name">dominant</span><span className="tip-val">{p.dominant_device} {fmt(100 * p.dominant_share)} %</span></div>}
      </>
    )
  }
  const failed = (scan.points || []).filter((p) => !p.evaluated)
  return (
    <div className="result-card" ref={cardRef}>
      <div className="result-head">
        <strong>{scan.name}</strong>
        <span className="muted">stability scan · {pts.length} points · criterion {scan.criterion}{scan.criterion !== 'stable' ? ` ≥ ${fmt(scan.threshold)}${scan.criterion === 'damping' ? ' %' : ''}` : ''}</span>
        <div className="seg">
          <button className={view === 'damping' ? 'on' : ''} onClick={() => setView('damping')} title="Damping ratio of the critical closed-loop mode">Damping</button>
          <button className={view === 'distance' ? 'on' : ''} onClick={() => setView('distance')} title="Closest approach of the characteristic loci to −1">Distance to −1</button>
          <button className={view === 'z' ? 'on' : ''} onClick={() => setView('z')} title="Closed-loop RHP poles of the exact count">Z</button>
        </div>
        <ExportMenu cardRef={cardRef} filename={`${scan.name}_scan_${view}`} title={scan.name} />
      </div>
      <div className="margins">
        {scan.boundary_found
          ? <span>boundary <b>{fmt(scan.boundary)}{scan.unit ? ` ${scan.unit}` : ''}</b> <span className="muted">(next value {fmt(scan.boundary_unacceptable)} not acceptable)</span></span>
          : <span>{scan.summary}</span>}
        <span><span className="swatch round" style={{ background: '#2e9d57', width: 9, height: 9 }} /> acceptable <span className="swatch round" style={{ background: '#e34948', width: 9, height: 9, marginLeft: 8 }} /> not acceptable{scan.boundary_found ? <span className="muted"> · dashed line: boundary</span> : null}</span>
      </div>
      <LineChart series={[{ name: yLabel, x: xs, y: metric, solid: true, color: '#7a8aa0', width: 1.5 },
        { name: 'points', x: xs, y: metric, markers: true, pointColors: colors, noLegend: true }, ...(frame ? [frame] : [])]}
        key={view}
        xLabel={`${scan.variable}${unit}`} yLabel={yLabel} height={230} guides={guides} pointLabel={tip}
        title={`${scan.name} ${yLabel}`} />
      {failed.length > 0 && (
        <div className="muted small-note">Not evaluated: {failed.map((p) => `${fmt(p.x)} (${p.message})`).join('; ')}</div>
      )}
    </div>
  )
}

export function FrequencyCard(props) {
  return props.result.network ? <NetworkCard {...props} /> : <MatrixFrequencyCard {...props} />
}

function MatrixFrequencyCard({ result, highlight, onSelectComponent, siblings = [], pinned = null, pinnedLabel = '', sweep = null, parameter = '', focus = null }) {
  const cardRef = useRef(null)
  const n = result.size
  const seqAvailable = n === 2
  const [frame, setFrame] = useState('dq')
  const [view, setView] = useState(focus === 'loci' && result.margins ? 'loci' : 'bode')
  const [compareWith, setCompareWith] = useState('')
  const [refs, setRefs] = useState([])
  const [refError, setRefError] = useState('')
  const [xr, setXr] = useState(null)   // shared x zoom of the magnitude and phase charts
  const fileRef = useRef(null)

  const transform = (r) => (frame === 'seq' && r.size === 2 ? toSequence(r) : r)
  const base = useMemo(() => transform(result), [result, frame]) // eslint-disable-line react-hooks/exhaustive-deps
  const letter = quantityLetter(result.name)
  const label = (k) => (frame === 'seq' ? `${letter}${{ 11: 'pp', 12: 'pn', 21: 'np', 22: 'nn' }[k]}` : `${letter}${k}`)
  const allKeys = Object.keys(base.entries)
  const defaults = useMemo(() => {
    const diag = Array.from({ length: n }, (_, i) => `${i + 1}${i + 1}`)
    return (sweep ? diag.slice(0, 1) : n <= 3 ? diag : diag.slice(0, 2)).filter((k) => result.entries[k])
  }, [n, result, sweep])
  const [keys, setKeys] = useState(defaults)
  const [allChips, setAllChips] = useState(n <= 3)
  const chipKeys = allChips ? allKeys : allKeys.filter((k) => k[0] === k[1] || keys.includes(k))
  const f = base.frequency

  // Overlays: pinned run, another result of this run, uploaded references.
  const overlays = useMemo(() => {
    const out = []
    if (pinned && pinned.size === n) out.push({ label: pinnedLabel || 'pinned', data: alignReference(transform(pinned), f) })
    const sib = siblings.find((s) => s.name === compareWith)
    if (sib) out.push({ label: sib.name, data: alignReference(transform(sib), f) })
    for (const r of refs) if (r.size === n) out.push({ label: r.label, data: alignReference(transform(r), f), metric: true })
    return out
  }, [pinned, pinnedLabel, siblings, compareWith, refs, f, n, frame]) // eslint-disable-line react-hooks/exhaustive-deps

  const toggle = (k) => setKeys((cur) => {
    if (sweep) return [k]
    if (cur.includes(k)) return cur.length > 1 ? cur.filter((x) => x !== k) : cur
    if (cur.length >= MAX_SERIES) return cur
    return [...cur, k]
  })

  // Build series ---------------------------------------------------------
  let mag = []; let phase = []; let nyq = []
  if (sweep) {
    const colors = sequentialColors(sweep.length)
    const k = keys[0]
    sweep.forEach((s, i) => {
      const r = transform(s.result)
      const e = alignReference(r, f).entries[k]
      if (!e) return
      const nm = `${parameter}=${s.value}`
      mag.push(magSeries(nm, f, e, colors[i])); phase.push(phaseSeries(nm, f, e, colors[i]))
      nyq.push({ name: nm, color: colors[i], x: e.re, y: e.im })
    })
  } else {
    const perKey = Math.max(1, Math.floor(MAX_SERIES / (1 + overlays.length)))
    keys.slice(0, perKey).forEach((k, idx) => {
      const c = SERIES_COLORS[idx]
      const e = base.entries[k]
      mag.push(magSeries(label(k), f, e, c)); phase.push(phaseSeries(label(k), f, e, c))
      nyq.push({ name: label(k), color: c, x: e.re, y: e.im })
      overlays.forEach((o, j) => {
        const oe = o.data.entries[k]
        if (!oe) return
        const nm = `${label(k)} · ${o.label}`
        const dash = ['6 4', '2 3', '10 3 2 3'][j % 3]
        mag.push(magSeries(nm, f, oe, c, dash)); phase.push(phaseSeries(nm, f, oe, c, dash))
        nyq.push({ name: nm, color: c, dash, x: oe.re, y: oe.im })
      })
    })
  }
  const unit = letter === 'Y' ? 'dB S' : letter === 'Z' ? 'dB Ω' : 'dB'
  const metrics = overlays.filter((o) => o.metric).map((o) => ({ label: o.label, m: errorMetrics(base, o.data) }))

  const onRefFile = (ev) => {
    const file = ev.target.files?.[0]
    ev.target.value = ''
    if (!file) return
    file.text().then((text) => {
      try {
        const parsed = parseReferenceCsv(text, file.name.replace(/\.[^.]+$/, ''))
        const fitting = parsed.filter((r) => r.size === n)
        if (!fitting.length) throw new Error(`no ${n}×${n} matrix in this file (found ${parsed.map((r) => `${r.label} ${r.size}×${r.size}`).join(', ')})`)
        setRefs((cur) => [...cur, ...fitting].slice(-3))
        setRefError('')
      } catch (e) {
        setRefError(e.message)
      }
    })
  }

  const m = result.margins
  const lociSeries = m ? Object.entries(m.loci).map(([k, l], i) => ({ name: `λ${k}`, color: SERIES_COLORS[i], x: l.re, y: l.im })) : []
  const comparable = siblings.filter((s) => s.name !== result.name && s.size === n)

  // Paper-style (matplotlib) export of what is on screen.
  const paperFigure = () => {
    const sub = (k) => (frame === 'seq' ? { 11: 'pp', 12: 'pn', 21: 'np', 22: 'nn' }[k] : k)
    if (view === 'nyquist') return { kind: 'nyquist', symbol: letter, critical: false, curves: nyq.map((c) => ({ label: c.name, re: c.x, im: c.y })) }
    if (view === 'loci') return { kind: 'nyquist', symbol: '\\lambda', critical: true, curves: lociSeries.map((c) => ({ label: c.name, re: c.x, im: c.y })) }
    const shown = sweep ? keys.slice(0, 1) : keys.slice(0, Math.max(1, Math.floor(MAX_SERIES / (1 + overlays.length))))
    const pick = (src) => Object.fromEntries(shown.filter((k) => src.entries[k]).map((k) => [sub(k), src.entries[k]]))
    const curves = sweep
      ? sweep.map((sw) => ({ label: `${parameter}=${sw.value}`, frequency: f, entries: pick(alignReference(transform(sw.result), f)) }))
      : [{ label: result.name, frequency: f, entries: pick(base) }, ...overlays.map((o) => ({ label: o.label, frequency: f, entries: pick(o.data) }))]
    return { kind: 'bode', symbol: letter, unit: letter === 'Y' ? 'S' : letter === 'Z' ? 'Ohm' : '', db: true,
      names: shown.map(sub), curves, xlim: xr }
  }

  return (
    <div className={`result-card ${highlight ? 'highlight' : ''}`} ref={cardRef}>
      <div className="result-head">
        <button className="link" onClick={() => onSelectComponent?.(result.name)} title="Select on the diagram">{result.name}</button>
        <span className="muted">{n}×{n} · {f.length} pts · {f[0]?.toPrecision(3)}–{f[f.length - 1]?.toPrecision(3)} Hz</span>
        <div className="seg">
          <button className={view === 'bode' ? 'on' : ''} onClick={() => setView('bode')}>Bode</button>
          <button className={view === 'nyquist' ? 'on' : ''} onClick={() => setView('nyquist')}>Nyquist</button>
          {m && <button className={view === 'loci' ? 'on' : ''} onClick={() => setView('loci')} title="Characteristic loci of H with the -1 point">Loci</button>}
        </div>
        <ExportMenu cardRef={cardRef} filename={view === 'bode' ? result.name : `${result.name}_${view}`} title={result.name} figure={paperFigure} />
      </div>

      {m && (
        <div className="margins">
          <VerdictBadge verdict={m.verdict} title={m.screening_note} />
          <span>min |1+λ| <b>{fmt(m.min_distance)}</b> @ {fmt(m.min_distance_frequency)} Hz</span>
          <span>GM <b>{m.gain_margin_db == null ? '–' : `${fmt(m.gain_margin_db)} dB`}</b></span>
          <span>PM <b>{m.phase_margin_deg == null ? '–' : `${fmt(m.phase_margin_deg)}°`}</b></span>
          {m.critical_mode && (
            <span title="Closed-loop mode at the closest approach: zero of det(I+H) continued from the jω axis (local Padé fit)">
              mode <b>{fmt(m.critical_mode.frequency)} Hz</b>, ζ <b className={m.critical_mode.damping_pct < 0 ? 'bad-text' : undefined}>{fmt(m.critical_mode.damping_pct)} %</b>
            </span>
          )}
          {m.nyquist && (
            <span title={`Generalized Nyquist count over ${m.nyquist.frequency_range_hz?.join('–')} Hz: Z = P − N` +
              (m.nyquist.open_loop_details?.length ? `\nopen-loop RHP poles: ${m.nyquist.open_loop_details.join(', ')}` : '') +
              (m.nyquist.notes?.length ? `\n${m.nyquist.notes.join('\n')}` : '')}>
              RHP poles <b>{m.nyquist.closed_loop_rhp_poles ?? '?'}</b>
              <span className="muted"> (P {m.nyquist.open_loop_rhp_poles ?? '?'}, N {m.nyquist.encirclements_closed_loop_det}{m.nyquist.reliable ? '' : ', undetermined'})</span>
            </span>
          )}
          <div className="muted small-note">{m.reason}</div>
        </div>
      )}

      <div className="card-tools">
        {seqAvailable && (
          <div className="seg" title="dq frame or modified sequence domain (Rygg et al.): Y_pn = A·Y_dq·A⁻¹; + at f+f1, − at f−f1">
            <button className={frame === 'dq' ? 'on' : ''} onClick={() => setFrame('dq')}>dq</button>
            <button className={frame === 'seq' ? 'on' : ''} onClick={() => setFrame('seq')}>+/−</button>
          </div>
        )}
        {!sweep && comparable.length > 0 && (
          <select value={compareWith} onChange={(e) => setCompareWith(e.target.value)} title="Overlay another result of this run (e.g. the Yeff variant)">
            <option value="">compare with…</option>
            {comparable.map((s) => <option key={s.name} value={s.name}>{s.name}</option>)}
          </select>
        )}
        {!sweep && <button className="btn small" onClick={() => fileRef.current?.click()} title="Overlay a PSCAD scan or measured response (CSV)">＋ Reference</button>}
        <input ref={fileRef} type="file" accept=".csv,.txt" hidden onChange={onRefFile} />
        {refs.length > 0 && <button className="link small" onClick={() => setRefs([])}>clear references</button>}
      </div>
      {refError && <div className="note warn">{refError}</div>}
      {metrics.map(({ label: lb, m: em }) => em && (
        <div key={lb} className="metric">
          vs <b>{lb}</b>: mean error <b>{(100 * em.mean).toPrecision(3)} %</b>, max <b>{(100 * em.max).toPrecision(3)} %</b> at {fmt(em.maxAt)} Hz
          <span className="muted"> · max |Δ| {keys.map((k) => `${label(k)} ${fmt(em.maxDb[k])} dB`).join(', ')} · {em.points} common points</span>
        </div>
      ))}

      {view !== 'loci' && n > 1 && (
        <div className="chips">
          {chipKeys.map((k) => (
            <button key={k} className={`chip ${keys.includes(k) ? 'on' : ''}`} onClick={() => toggle(k)}
              style={keys.includes(k) && !sweep ? { '--chip': SERIES_COLORS[keys.indexOf(k)] } : undefined}>
              {label(k)}
            </button>
          ))}
          {n > 3 && <button className="link small" onClick={() => setAllChips(!allChips)}>{allChips ? 'diagonal only' : `all ${n * n} entries`}</button>}
        </div>
      )}
      {sweep && <div className="muted small-note">Sweep of <b>{parameter}</b>: one curve per value (light → dark = first → last).</div>}

      {view === 'bode' && (
        <>
          <LineChart series={mag} xLog xLabel={frame === 'seq' ? 'Frequency, dq frame (Hz)' : 'Frequency (Hz)'} yLabel={`|${letter}| (${unit})`} unitX="Hz" unitY={unit.split(' ')[0]} height={165} title={`${result.name} magnitude`} xRange={xr} onXRange={setXr} />
          <LineChart series={phase} xLog xLabel={frame === 'seq' ? 'Frequency, dq frame (Hz)' : 'Frequency (Hz)'} yLabel="Phase (°)" unitX="Hz" unitY="°" height={140} title={`${result.name} phase`} xRange={xr} onXRange={setXr} />
        </>
      )}
      {view === 'nyquist' && <LineChart series={nyq} mode="points" xLabel="Real" yLabel="Imaginary" height={250} equalAspect title={`${result.name} Nyquist`} />}
      {view === 'loci' && m && (
        <LineChart series={lociSeries} mode="points" xLabel="Re λ(H)" yLabel="Im λ(H)" height={260} equalAspect
          marks={[{ x: -1, y: 0, label: '−1' }]} title={`${result.name} characteristic loci`} />
      )}
    </div>
  )
}

// ------------------------------------------------------------- time domain
export function TimeCard({ result, onLinearizeAt = null, onContinueFrom = null }) {
  const cardRef = useRef(null)
  const [tStar, setTStar] = useState(null)
  const [extra, setExtra] = useState('')
  const [txr, setTxr] = useState(null)
  const tEnd = result.time[result.time.length - 1]
  const groups = useMemo(() => {
    const g = {}
    for (const name of Object.keys(result.signals)) {
      const mm = name.match(/^(.*)_([abc])$/)
      const key = mm ? mm[1] : name
      ;(g[key] ||= []).push(name)
    }
    return g
  }, [result])
  const groupNames = Object.keys(groups)
  const [group, setGroup] = useState(groupNames[0])
  const series = (groups[group] || []).slice(0, MAX_SERIES).map((name) => ({
    name: name.replace(`${group}_`, ''), x: result.time, y: result.signals[name],
  }))
  return (
    <div className="result-card" ref={cardRef}>
      <div className="result-head">
        <strong>{result.name}</strong>
        <span className="muted" title={result.samples > result.time.length ? 'Min/max per bucket for display; the CSV (download) has every sample' : undefined}>
          {result.samples > result.time.length ? `${result.time.length} of ${result.samples} samples` : `${result.time.length} samples`} · {result.time[result.time.length - 1]?.toPrecision(3)} s</span>
        <span className="spacer" />
        <ExportMenu cardRef={cardRef} filename={`${result.name}_${group}`} title={`${result.name} ${group}`}
          figure={() => ({ kind: 'time', ylabel: group, xlim: txr, tstar: tStar,
            curves: series.map((sr) => ({ label: sr.name, t: sr.x, y: sr.y })) })} />
      </div>
      {groupNames.length > 1 && (
        <div className="chips">
          {groupNames.map((g) => <button key={g} className={`chip ${g === group ? 'on' : ''}`} onClick={() => setGroup(g)}>{g}</button>)}
        </div>
      )}
      <LineChart series={series} xLabel="Time (s)" yLabel={group} unitX="s" height={190} title={`${result.name} ${group}`}
        xRange={txr} onXRange={setTxr} vline={tStar} onPickX={(onLinearizeAt || onContinueFrom) ? (t) => setTStar(Math.min(Math.max(t, result.time[0]), tEnd)) : null} />
      {(onLinearizeAt || onContinueFrom) && (
        <div className="tstar-bar">
          {tStar == null
            ? <span className="muted">Click the plot to pick t*; drag to zoom, Ctrl+wheel to zoom, double-click to reset.</span>
            : <>
                <span>t* = <b>{fmt(tStar)} s</b></span>
                {onLinearizeAt && <button className="btn small" title="Re-run up to t* and linearize every MMC and PV/WT plant there: eigenvalues, participation factors, Y(f) and impedance margins"
                  onClick={() => onLinearizeAt(result.name, tStar)}>Linearize at t*</button>}
                {onContinueFrom && <>
                  <input className="small-input" type="number" min="0" step="any" placeholder={`+Δt (s)`} value={extra} onChange={(e) => setExtra(e.target.value)} />
                  <button className="btn small" disabled={!(Number(extra) > 0)} title="Re-run the case to t* + Δt (the run up to t* is repeated; it is deterministic)"
                    onClick={() => onContinueFrom(result.name, tStar, Number(extra))}>Continue from t*</button>
                </>}
                <button className="link" onClick={() => setTStar(null)}>clear</button>
              </>}
        </div>
      )}
    </div>
  )
}

// --------------------------------------------------------------- eigenvalues
export function EigenCard({ eig, participation, onSelectComponent, highlight }) {
  const cardRef = useRef(null)
  const id = eig.name.replace(/_eig$/, '')
  const c = eig.columns
  const nModes = c.real.length
  // Default to the poorly damped / unstable subset only when there is one; otherwise show all modes.
  const [focus, setFocus] = useState(() => c.real.some((r, i) => c.damping_ratio[i] < 0.3 || r > 0))
  const [sel, setSel] = useState(null)
  const idx = useMemo(() => {
    const all = Array.from({ length: nModes }, (_, i) => i)
    return focus ? all.filter((i) => c.damping_ratio[i] < 0.3 || c.real[i] > 0) : all
  }, [c, nModes, focus])
  const unstable = c.real.filter((r) => r > 0).length
  const pts = {
    name: 'modes', markers: true,
    x: idx.map((i) => c.real[i]),
    y: idx.map((i) => c.imag[i] / (2 * Math.PI)),
    pointColors: idx.map((i) => (c.real[i] > 0 ? '#e34948' : SERIES_COLORS[0])),
  }
  const fmax = Math.max(1, ...pts.y.map(Math.abs))
  const guides = [0.05, 0.1].flatMap((z) => {
    const k = (-z * 2 * Math.PI) / Math.sqrt(1 - z * z)
    return [{ x1: 0, y1: 0, x2: k * fmax, y2: fmax }, { x1: 0, y1: 0, x2: k * fmax, y2: -fmax }]
  })
  const mode = sel != null ? idx[sel] : null
  const top = useMemo(() => {
    if (mode == null || !participation) return []
    const col = participation.columns[`m${mode + 1}`] || []
    return participation.columns.state.map((s, i) => ({ s, p: col[i] })).sort((a, b) => b.p - a.p).slice(0, 6)
  }, [mode, participation])

  return (
    <div className={`result-card ${highlight ? 'highlight' : ''}`} ref={cardRef}>
      <div className="result-head">
        <button className="link" onClick={() => onSelectComponent?.(id)}>{id}</button>
        <span className="muted">eigenvalues · {nModes} states</span>
        {unstable > 0
          ? <span className="verdict bad small"><b>✕</b> {unstable} unstable mode{unstable > 1 ? 's' : ''}</span>
          : <span className="verdict ok small"><b>✓</b> all modes stable</span>}
        <span className="spacer" />
        <ExportMenu cardRef={cardRef} filename={`${id}_eigenvalues`} title={`${id} eigenvalues`}
          figure={() => ({ kind: 'eigen', real: idx.map((i) => c.real[i]), freq: idx.map((i) => c.imag[i] / (2 * Math.PI)) })} />
      </div>
      <div className="card-tools">
        <label className="check small"><input type="checkbox" checked={focus} onChange={(e) => { setFocus(e.target.checked); setSel(null) }} />only ζ &lt; 30 % or unstable ({idx.length} of {nModes})</label>
      </div>
      <LineChart series={[pts]} mode="points" xLabel="Re λ (1/s)" yLabel="Frequency Im λ/2π (Hz)" height={220} guides={guides}
        title={`${id} eigenvalues`}
        onPointClick={(i) => setSel(i)}
        pointLabel={(i) => {
          const j = idx[i]
          return (
            <div>
              <div className="tip-head">mode {j + 1}</div>
              <div className="tip-row"><span className="tip-name">λ</span><span className="tip-val">{fmt(c.real[j])} {c.imag[j] >= 0 ? '+' : '−'} j{fmt(Math.abs(c.imag[j]))}</span></div>
              <div className="tip-row"><span className="tip-name">f</span><span className="tip-val">{fmt(c.freq_Hz[j])} Hz</span></div>
              <div className="tip-row"><span className="tip-name">ζ</span><span className="tip-val">{(100 * c.damping_ratio[j]).toFixed(1)} %</span></div>
              <div className="tip-row"><span className="tip-name">dominant</span><span className="tip-val">{c.dominant_state[j]}</span></div>
            </div>
          )
        }} />
      <div className="muted small-note">Dashed lines: 5 % and 10 % damping. Click a mode for its participation factors.</div>
      {mode != null && (
        <table className="pf">
          <thead><tr><th colSpan={2}>Mode {mode + 1}: {fmt(c.real[mode])} {c.imag[mode] >= 0 ? '+' : '−'} j{fmt(Math.abs(c.imag[mode]))} · {fmt(c.freq_Hz[mode])} Hz · ζ {(100 * c.damping_ratio[mode]).toFixed(1)} %</th></tr></thead>
          <tbody>
            {top.map((t) => (
              <tr key={t.s}><td className="mono">{t.s}</td><td><span className="bar" style={{ width: `${Math.round(100 * t.p)}%` }} />{(100 * t.p).toFixed(1)} %</td></tr>
            ))}
          </tbody>
        </table>
      )}
    </div>
  )
}

// -------------------------------------------------------------- certificates
const CHECK_LABELS = {
  passivity: 'Passivity λmin(Her Y)', phase: 'Eigenphase', shifted: 'Shifted passivity', nr_phase: 'Numerical-range phase',
  nr_zero_outside: '0 ∉ W(Y)', small_gain: 'Small gain σmax', dw: 'DW-lite', sector: 'Sector',
}

export function CertificatesCard({ cert, tables, onSelectComponent, selectedId }) {
  const cardRef = useRef(null)
  const devices = cert.devices || []
  const [pick, setPick] = useState(devices[0]?.device_id)
  const dev = devices.find((d) => d.device_id === (devices.some((d) => d.device_id === selectedId) ? selectedId : pick)) || devices[0]
  const local = dev && tables[`${dev.device_id}_certificate`]
  const sysName = dev?.system?.location ? `${dev.device_id}_${dev.system.location}_certificate_system` : null
  const system = sysName && tables[sysName]
  const series = []
  if (local) series.push({ name: 'local λmin(Her Y)', color: SERIES_COLORS[0], x: local.columns.freq_Hz, y: local.columns.passivity_index })
  if (system && dev.system.valid !== false) series.push({ name: 'system λmin(Her(I+H))', color: SERIES_COLORS[1], x: system.columns.freq_Hz, y: system.columns.passivity_index })
  const fr = local?.columns.freq_Hz || []
  return (
    <div className="result-card" ref={cardRef}>
      <div className="result-head">
        <strong>Device certificates</strong>
        <span className="muted">{devices.length} device{devices.length === 1 ? '' : 's'}</span>
        <span className="spacer" />
        <ExportMenu cardRef={cardRef} filename={`${dev?.device_id || 'device'}_certificate`} title={`${dev?.device_id} certificate`} />
      </div>
      <table className="cert-table">
        <thead><tr><th>Device</th><th>Local gate</th><th>System Her(I+H)</th></tr></thead>
        <tbody>
          {devices.map((d) => (
            <tr key={d.device_id} className={d === dev ? 'sel' : ''} onClick={() => { setPick(d.device_id); onSelectComponent?.(d.device_id) }}>
              <td className="mono">{d.device_id}</td>
              <td>{d.allow ? <span className="verdict ok small"><b>✓</b> allow</span> : <span className="verdict bad small"><b>✕</b> block</span>}</td>
              <td>{!d.system ? <span className="muted">–</span>
                : d.system.valid === false ? <span className="muted" title={d.system.note}>n/a</span>
                : d.system.error ? <span className="muted" title={d.system.error}>error</span>
                : d.system.pass ? <span className="verdict ok small"><b>✓</b> pass</span> : <span className="verdict warn small"><b>!</b> not passive</span>}</td>
            </tr>
          ))}
        </tbody>
      </table>
      {dev && (
        <>
          <div className="muted small-note">{dev.reason}</div>
          <table className="checks">
            <tbody>
              {Object.entries(dev.checks || {}).map(([k, v]) => (
                <tr key={k} className={v.required ? '' : 'muted'}>
                  <td>{CHECK_LABELS[k] || k}{v.required ? '' : ' (not required)'}</td>
                  <td>{v.pass ? '✓' : '✕'}</td>
                  <td className="mono">{k === 'sector' ? '' : fmt(v.worst)}</td>
                </tr>
              ))}
            </tbody>
          </table>
          {series.length > 0 && (
            <LineChart series={series} xLog xLabel="Frequency (Hz)" yLabel="Passivity index" unitX="Hz" height={170}
              guides={fr.length ? [{ x1: fr[0], y1: 0, x2: fr[fr.length - 1], y2: 0 }] : []} title={`${dev.device_id} passivity index`} />
          )}
          <div className="muted small-note">Local gate: certificates on the device Y alone (sufficient, conservative). System: passivity of I+H at the converter cut, a sufficient condition for closed-loop stability.</div>
        </>
      )}
    </div>
  )
}

// ------------------------------------------------------------------- OPF
const OPF_VIEWS = [
  { key: 'net', label: 'Network' },
  { key: 'v', label: 'AC voltages' },
  { key: 'gen', label: 'Generation' },
  { key: 'flow', label: 'AC flows' },
  { key: 'dc', label: 'DC grid' },
]

/** OPF solution (files/opf_*.csv): voltages with limits, generation, flows, DC grid. */
// ACBUS7 -> 7, DCBUS2 -> DC2 (branch labels stay short; tooltips and the table keep full names)
const trimBus = (b) => String(b).replace(/^ACBUS0*(?=\d)/i, '').replace(/^DCBUS0*(?=\d)/i, 'DC')

/** Wideband line model: exact series impedance per length against the fitted passive model. */
export function WidebandFitCard({ table }) {
  const cardRef = useRef(null)
  const c = table.columns || {}
  const f = c.wideband_hz || []
  const [what, setWhat] = useState('R')
  if (!f.length) return null
  const maxErr = Math.max(...(c.error_percent || [0]))
  const id = table.name.replace(/_wideband_fit$/, '')
  const exact = what === 'R' ? c.r_exact_ohm_per_km : c.l_exact_mh_per_km
  const fit = what === 'R' ? c.r_fit_ohm_per_km : c.l_fit_mh_per_km
  const series = what === 'error'
    ? [{ name: 'fit error', x: f, y: c.error_percent }]
    : [{ name: 'line data', x: f, y: exact }, { name: 'fitted model', x: f, y: fit, dash: '5 3' }]
  const yLabel = what === 'R' ? "R' (Ω/km)" : what === 'L' ? "L' (mH/km)" : 'error (%)'
  return (
    <div className="result-card" ref={cardRef}>
      <div className="result-head">
        <strong>{id}</strong>
        <span className="muted">wideband series impedance · max fit error {fmt(maxErr)} %</span>
        <span className="spacer" />
        <ExportMenu cardRef={cardRef} filename={table.name} title={`${id} wideband fit`} />
      </div>
      <div className="chips">
        {[['R', "R'(f)"], ['L', "L'(f)"], ['error', 'fit error']].map(([k, label]) => (
          <button key={k} className={`chip ${k === what ? 'on' : ''}`} onClick={() => setWhat(k)}>{label}</button>
        ))}
      </div>
      <LineChart series={series} xLog xLabel="Frequency (Hz)" yLabel={yLabel} unitX="Hz" height={170} title={`${id} ${yLabel}`} />
    </div>
  )
}

export function OpfCard({ tables }) {
  const cardRef = useRef(null)
  const bus = tables.opf_ac_buses?.columns
  const gen = tables.opf_generators?.columns
  const br = tables.opf_ac_branches?.columns
  const dcb = tables.opf_dc_buses?.columns
  const conv = tables.opf_converters?.columns
  const dcl = tables.opf_dc_branches?.columns
  const views = OPF_VIEWS.filter((v) => (v.key === 'net' && (bus || dcb)) || (v.key === 'v' && bus) || (v.key === 'gen' && gen) || (v.key === 'flow' && br) || (v.key === 'dc' && (dcb || conv)))
  const [view, setView] = useState(views[0]?.key)
  if (!views.length) return null
  const multiGrid = bus && new Set(bus.grid).size > 1
  const busLabel = (i) => (multiGrid ? `${bus.grid[i]}:${bus.bus[i]}` : String(bus.bus[i]))
  const sumOf = (a) => (a || []).reduce((s, v) => s + (Number.isFinite(v) ? v : 0), 0)
  const vmin = bus ? Math.min(...bus.vm_pu) : NaN
  const vmax = bus ? Math.max(...bus.vm_pu) : NaN
  const lim = bus && bus.vmin_pu?.some((v) => v > 0)
  const violations = bus ? bus.vm_pu.filter((v, i) => lim && (v < bus.vmin_pu[i] - 1e-4 || v > bus.vmax_pu[i] + 1e-4)).length : 0
  const topFlows = br ? br.s_mva.map((s, i) => i).sort((a, b) => br.s_mva[b] - br.s_mva[a]).slice(0, 30) : []
  return (
    <div className="result-card" ref={cardRef}>
      <div className="result-head">
        <strong>OPF solution</strong>
        <span className="muted">
          {bus && `${bus.bus.length} AC buses · |V| ${fmt(vmin)}–${fmt(vmax)} p.u.`}
          {gen && ` · P_g ${fmt(sumOf(gen.pg_mw))} MW`}
          {bus && ` · load ${fmt(sumOf(bus.pd_mw))} MW`}
          {conv && ` · ${conv.ps_mw.length} converters`}
        </span>
        {violations > 0 && <span className="verdict bad small"><b>!</b> {violations} voltage limit{violations > 1 ? 's' : ''}</span>}
        <span className="spacer" />
        <ExportMenu cardRef={cardRef} filename={`opf_${view}`} title={`OPF ${view}`} />
      </div>
      <div className="chips">
        {views.map((v) => <button key={v.key} className={`chip ${v.key === view ? 'on' : ''}`} onClick={() => setView(v.key)}>{v.label}</button>)}
      </div>
      {view === 'net' && <OpfNetwork tables={tables} />}
      {view === 'v' && bus && (
        <>
          <BarChart categories={bus.bus.map((_, i) => busLabel(i))} series={[{ name: '|V|', values: bus.vm_pu }]}
            yLabel="|V| (p.u.)" unitY="p.u." zeroLine={false} title="AC bus voltage magnitude"
            bands={lim ? [{ lo: Math.max(...bus.vmin_pu), hi: Math.min(...bus.vmax_pu.filter((v) => v > 0)) }] : []} />
          <BarChart categories={bus.bus.map((_, i) => busLabel(i))} series={[{ name: 'angle', values: bus.va_deg }]}
            yLabel="angle (°)" unitY="°" height={130} title="AC bus voltage angle" />
        </>
      )}
      {view === 'gen' && gen && (
        <>
          <BarChart categories={gen.bus.map((b, i) => (multiGrid ? `${gen.grid[i]}:${b}` : `G@${b}`))}
            series={[{ name: 'P (MW)', values: gen.pg_mw }, { name: 'Q (MVAr)', values: gen.qg_mvar }]} yLabel="MW / MVAr" title="Generator dispatch" />
          <table className="mini-table">
            <thead><tr><th>Bus</th><th>P (MW)</th><th>P range</th><th>Q (MVAr)</th><th>Q range</th></tr></thead>
            <tbody>{gen.bus.map((b, i) => (
              <tr key={i}><td>{multiGrid ? `${gen.grid[i]}:${b}` : b}</td><td>{fmt(gen.pg_mw[i])}</td><td className="muted">{fmt(gen.pmin_mw[i])}…{fmt(gen.pmax_mw[i])}</td>
                <td>{fmt(gen.qg_mvar[i])}</td><td className="muted">{fmt(gen.qmin_mvar[i])}…{fmt(gen.qmax_mvar[i])}</td></tr>
            ))}</tbody>
          </table>
        </>
      )}
      {view === 'flow' && br && (
        <BarChart categories={topFlows.map((i) => `${trimBus(br.from[i])}–${trimBus(br.to[i])}`)}
          series={[{ name: 'P (MW)', values: topFlows.map((i) => br.p_mw[i]) }, { name: 'Q (MVAr)', values: topFlows.map((i) => br.q_mvar[i]) }]}
          yLabel="MW / MVAr" title={`AC branch flows (from end${br.p_mw.length > 30 ? ', 30 largest' : ''})`} height={200} />
      )}
      {view === 'dc' && (
        <>
          {dcb && <BarChart categories={dcb.bus.map(String)} series={[{ name: 'V_dc', values: dcb.vdc_pu }]} yLabel="V_dc (p.u.)" unitY="p.u." zeroLine={false}
            bands={dcb.vmin_pu?.some((v) => v > 0) ? [{ lo: Math.max(...dcb.vmin_pu), hi: Math.min(...dcb.vmax_pu.filter((v) => v > 0)) }] : []} title="DC bus voltage" />}
          {conv && <BarChart categories={conv.dc_bus.map((b, i) => `${b}→${conv.ac_bus[i]}`)} series={[{ name: 'P_s (MW)', values: conv.ps_mw }, { name: 'Q_s (MVAr)', values: conv.qs_mvar }]}
            yLabel="MW / MVAr" title="Converter AC-side power (DC bus → AC bus)" />}
          {dcl && dcl.p_mw.length > 0 && <BarChart categories={dcl.from.map((f, i) => `${trimBus(f)}–${trimBus(dcl.to[i])}`)} series={[{ name: 'P (MW)', values: dcl.p_mw }]} yLabel="MW" height={130} title="DC branch flows" />}
        </>
      )}
    </div>
  )
}
