// AC/DC OPF network view (the web counterpart of HarmonyUI's "AC/DC OPF" tab): spring layout of AC buses,
// DC buses and converters; branches coloured by apparent power, AC buses sized by load and generation,
// labels with the bus number and the solved voltage. In preview mode (a CSV-backed OPF case before the run)
// the same graph shows the case data: branch impedances and the voltage and power set-points.
import { useEffect, useMemo, useRef, useState } from 'react'
import { api } from './api.js'
import { fmt, useWidth } from './charts.jsx'

// Sequential orange ramp (light -> dark) for branch loading, like HarmonyUI's Oranges colormap.
const RAMP = [[0xfd, 0xc4, 0x8f], [0xfd, 0xae, 0x6b], [0xf1, 0x69, 0x13], [0xa6, 0x36, 0x03]]
function ramp(t) {
  const x = Math.min(1, Math.max(0, t)) * (RAMP.length - 1)
  const i = Math.min(RAMP.length - 2, Math.floor(x))
  const u = x - i
  return `rgb(${RAMP[i].map((v, k) => Math.round(v + (RAMP[i + 1][k] - v) * u)).join(',')})`
}
const LOAD = '#e34948'
const GEN = '#1baf7a'
const RES = '#38bdf8'
const DC = '#2a78d6'
const NEUTRAL = 'var(--text-2)'

function buildGraph(tables) {
  const bus = tables.opf_ac_buses?.columns
  const br = tables.opf_ac_branches?.columns
  const dcb = tables.opf_dc_buses?.columns
  const dcl = tables.opf_dc_branches?.columns
  const conv = tables.opf_converters?.columns
  const nodes = []
  const index = new Map()
  const add = (key, node) => { index.set(key, nodes.length); nodes.push({ key, ...node }) }
  const multiGrid = bus && new Set(bus.grid).size > 1
  // Generation per bus from the generator table (also covers several units on one bus).
  const gen = tables.opf_generators?.columns
  const genAt = new Map()
  if (gen) gen.bus.forEach((b, i) => {
    const k = `${gen.grid[i]}:${b}`
    const g = genAt.get(k) || [0, 0]
    genAt.set(k, [g[0] + (gen.pg_mw[i] || 0), g[1] + (gen.qg_mvar[i] || 0)])
  })
  if (bus) bus.bus.forEach((b, i) => {
    const g = genAt.get(`${bus.grid[i]}:${b}`) || [bus.pg_mw[i], bus.qg_mvar[i]]
    add(`ac:${bus.grid[i]}:${b}`, {
      kind: 'ac', label: multiGrid ? `${bus.grid[i]}:${b}` : String(b), v: bus.vm_pu[i], va: bus.va_deg[i],
      pd: bus.pd_mw[i], qd: bus.qd_mvar[i], pg: g[0], qg: g[1],
      hasRes: bus.has_res?.[i] === 1, pres: bus.pres_mw?.[i] ?? 0, qres: bus.qres_mvar?.[i] ?? 0,
    })
  })
  if (dcb) dcb.bus.forEach((b, i) => add(`dc:${b}`, { kind: 'dc', label: `DC${b}`, v: dcb.vdc_pu[i] }))
  const edges = []
  let unlinked = 0
  // AC bus by number alone, when the number is unique over the grids (robust to grid-id mismatches)
  const acByNumber = new Map()
  nodes.forEach((nd, i) => {
    if (nd.kind !== 'ac') return
    const num = nd.key.split(':')[2]
    acByNumber.set(num, acByNumber.has(num) ? -1 : i)
  })
  const resolve = (key) => {
    if (index.has(key)) return index.get(key)
    if (key.startsWith('ac:')) {
      const i = acByNumber.get(key.split(':')[2])
      if (i != null && i >= 0) return i
    }
    return null
  }
  const link = (a, b, e) => {
    const s = resolve(a), t = resolve(b)
    if (s == null || t == null || s === t) { unlinked += 1; return }
    edges.push({ s, t, ...e })
  }
  if (br) br.from.forEach((f, i) => link(`ac:${br.grid[i]}:${f}`, `ac:${br.grid[i]}:${br.to[i]}`,
    { kind: 'ac', p: br.p_mw[i], q: br.q_mvar[i], sa: Math.hypot(br.p_mw[i], br.q_mvar[i]), r: br.r_pu?.[i], x: br.x_pu?.[i] }))
  if (dcl) dcl.from.forEach((f, i) => link(`dc:${f}`, `dc:${dcl.to[i]}`,
    { kind: 'dc', p: dcl.p_mw[i], sa: Math.abs(dcl.p_mw[i]), r: dcl.r_pu?.[i] }))
  if (conv) conv.dc_bus.forEach((d, i) => link(`dc:${d}`, `ac:${conv.grid[i]}:${conv.ac_bus[i]}`,
    { kind: 'conv', p: conv.ps_mw[i], q: conv.qs_mvar[i], sa: Math.hypot(conv.ps_mw[i], conv.qs_mvar[i]) }))
  return { nodes, edges, unlinked }
}

// Fruchterman-Reingold on one connected component, deterministic start on a circle.
function springComponent(ids, edges, iterations = 500) {
  const n = ids.length
  if (n === 1) return [[0, 0]]
  const loc = new Map(ids.map((g, i) => [g, i]))
  const es = edges.filter((e) => loc.has(e.s)).map((e) => [loc.get(e.s), loc.get(e.t)])
  const pos = Array.from({ length: n }, (_, i) => {
    const a = (2 * Math.PI * i) / n
    return [Math.cos(a) + 1e-3 * Math.sin(7 * i), Math.sin(a) + 1e-3 * Math.cos(5 * i)]
  })
  const k = 2 / Math.sqrt(n)
  let temp = 0.3
  for (let it = 0; it < iterations; ++it) {
    const disp = Array.from({ length: n }, () => [0, 0])
    for (let i = 0; i < n; ++i) for (let j = i + 1; j < n; ++j) {
      const dx = pos[i][0] - pos[j][0], dy = pos[i][1] - pos[j][1]
      const d2 = Math.max(dx * dx + dy * dy, 1e-6)
      const f = (k * k) / d2
      disp[i][0] += dx * f; disp[i][1] += dy * f; disp[j][0] -= dx * f; disp[j][1] -= dy * f
    }
    for (const [s, t] of es) {
      const dx = pos[s][0] - pos[t][0], dy = pos[s][1] - pos[t][1]
      const d = Math.max(Math.hypot(dx, dy), 1e-9)
      const f = d / k
      disp[s][0] -= dx * f; disp[s][1] -= dy * f; disp[t][0] += dx * f; disp[t][1] += dy * f
    }
    for (let i = 0; i < n; ++i) {
      const d = Math.max(Math.hypot(disp[i][0], disp[i][1]), 1e-9)
      pos[i][0] += (disp[i][0] / d) * Math.min(d, temp)
      pos[i][1] += (disp[i][1] / d) * Math.min(d, temp)
    }
    temp = Math.max(0.002, temp * 0.985)
  }
  return pos
}

// Layout of the whole graph in [0, 1]^2: components laid out separately (no isolated bus flies
// off to a corner), packed left to right, one common scale (no axis stretching).
function springLayout(n, edges) {
  if (n === 0) return []
  const parent = Array.from({ length: n }, (_, i) => i)
  const find = (x) => (parent[x] === x ? x : (parent[x] = find(parent[x])))
  for (const e of edges) parent[find(e.s)] = find(e.t)
  const comps = new Map()
  for (let i = 0; i < n; ++i) { const r = find(i); if (!comps.has(r)) comps.set(r, []); comps.get(r).push(i) }
  const list = [...comps.values()].sort((a, b) => b.length - a.length)
  const out = new Array(n)
  let x = 0
  const boxes = list.map((ids) => {
    const p = springComponent(ids, edges)
    const xs = p.map((q) => q[0]), ys = p.map((q) => q[1])
    const x0 = Math.min(...xs), y0 = Math.min(...ys)
    const w = Math.max(...xs) - x0, h = Math.max(...ys) - y0
    const box = { ids, p: p.map(([a, c]) => [a - x0, c - y0]), w, h, x }
    x += w + 1.2
    return box
  })
  const W = Math.max(x - 1.2, 1e-9), H = Math.max(...boxes.map((b) => b.h), 1e-9)
  const s = 1 / Math.max(W, H)
  for (const b of boxes) b.ids.forEach((g, i) => {
    out[g] = [(b.x + b.p[i][0]) * s + (1 - W * s) / 2, (b.p[i][1] + (H - b.h) / 2) * s + (1 - H * s) / 2]
  })
  return out
}

// Push nodes apart in screen space so labels (above) and values (below) never overlap.
function separate(px, minDx = 46, minDy = 40, rounds = 60) {
  const p = px.map((q) => [...q])
  for (let r = 0; r < rounds; ++r) {
    let moved = false
    for (let i = 0; i < p.length; ++i) for (let j = i + 1; j < p.length; ++j) {
      const dx = p[j][0] - p[i][0], dy = p[j][1] - p[i][1]
      const ox = minDx - Math.abs(dx), oy = minDy - Math.abs(dy)
      if (ox <= 0 || oy <= 0) continue
      moved = true
      if (ox < oy) { const m = (ox / 2 + 0.5) * (dx >= 0 ? 1 : -1); p[i][0] -= m; p[j][0] += m }
      else { const m = (oy / 2 + 0.5) * (dy >= 0 ? 1 : -1); p[i][1] -= m; p[j][1] += m }
    }
    if (!moved) break
  }
  return p
}

export function OpfNetwork({ tables, height = 380, preview = false }) {
  const box = useRef(null)
  const svgRef = useRef(null)
  const width = useWidth(box)
  const [hover, setHover] = useState(null)
  const [view, setView] = useState({ k: 1, tx: 0, ty: 0 })   // zoom about the cursor, drag to pan
  const drag = useRef(null)
  const { nodes, edges, unlinked } = useMemo(() => buildGraph(tables), [tables])
  const pos = useMemo(() => springLayout(nodes.length, edges), [nodes, edges])
  const pad = 40
  const base = useMemo(() => separate(pos.map(([x, y]) => [pad + x * (width - 2 * pad), pad + 14 + y * (height - 2 * pad - 24)])),
    [pos, width, height])
  useEffect(() => {
    const el = svgRef.current
    if (!el) return undefined
    const onWheel = (ev) => {
      // plain wheel scrolls the page; Ctrl/⌘ + wheel zooms (as in the plots)
      if (!(ev.ctrlKey || ev.metaKey)) return
      ev.preventDefault()
      const r = el.getBoundingClientRect()
      zoomAt(Math.exp(-ev.deltaY * 0.0015), ev.clientX - r.left, ev.clientY - r.top)
    }
    el.addEventListener('wheel', onWheel, { passive: false })
    return () => el.removeEventListener('wheel', onWheel)
  })
  if (!nodes.length) return <div className="chart-empty">{preview ? 'No buses in the case files' : 'No buses in the OPF result'}</div>
  function zoomAt(f, cx, cy) {
    setView((v) => {
      const k = Math.min(20, Math.max(0.3, v.k * f))
      const g = k / v.k
      return { k, tx: cx - g * (cx - v.tx), ty: cy - g * (cy - v.ty) }
    })
  }
  const reset = () => setView({ k: 1, tx: 0, ty: 0 })
  const onDown = (ev) => {
    if (ev.button !== 0) return
    ev.preventDefault()
    drag.current = { x: ev.clientX, y: ev.clientY, v: view }
  }
  const onMove = (ev) => {
    const d = drag.current
    if (!d) return
    setView({ ...d.v, tx: d.v.tx + ev.clientX - d.x, ty: d.v.ty + ev.clientY - d.y })
  }
  const onUp = () => { drag.current = null }
  const smax = Math.max(1e-9, ...edges.map((e) => e.sa).filter(Number.isFinite))
  const smin = Math.min(smax, ...edges.map((e) => e.sa).filter(Number.isFinite))
  const pmax = Math.max(1, ...nodes.filter((nd) => nd.kind === 'ac').map((nd) => Math.max(
    Math.hypot(nd.pd, nd.qd), Math.hypot(nd.pg, nd.qg), Math.hypot(nd.pres, nd.qres),
  )))
  const radius = (mva) => 4 + 10 * Math.sqrt(Math.max(0, mva) / pmax)
  const X = (i) => view.tx + view.k * base[i][0]
  const Y = (i) => view.ty + view.k * base[i][1]
  const dense = nodes.length > 40 && view.k < 2
  const tip = hover && (hover.node != null ? nodes[hover.node] : edges[hover.edge])
  const zoomed = view.k !== 1 || view.tx !== 0 || view.ty !== 0
  // preview: no flows yet, AC branches and converters neutral, DC branches in the DC-bus colour;
  // results: coloured by |S|
  const edgeColor = (e) => (preview ? (e.kind === 'dc' ? DC : NEUTRAL) : ramp((e.sa - smin) / Math.max(smax - smin, 1e-9)))
  const deviceLegend = [[LOAD, 'load'], [GEN, 'generation']]
  if (nodes.some((nd) => nd.hasRes)) deviceLegend.push([RES, 'RES'])
  return (
    <div className="chart opf-net" ref={box}>
      <div className="opf-tools">
        <button title="Zoom in (or Ctrl + wheel)" onClick={() => zoomAt(1.4, width / 2, height / 2)}>+</button>
        <button title="Zoom out (or Ctrl + wheel)" onClick={() => zoomAt(1 / 1.4, width / 2, height / 2)}>−</button>
        <button title="Fit (or double-click)" onClick={reset} disabled={!zoomed}>Fit</button>
      </div>
      <svg ref={svgRef} className={`chart-svg opf-canvas${drag.current ? ' grabbing' : ''}`} width={width} height={height} role="img"
        aria-label={preview ? 'AC/DC OPF case network' : 'AC/DC OPF network'} onMouseDown={onDown} onMouseMove={onMove} onMouseUp={onUp}
        onMouseLeave={() => { onUp(); setHover(null) }} onDoubleClick={reset}>
        <title>{preview ? 'AC/DC OPF case network' : 'AC/DC OPF network'}</title>
        {edges.map((e, k) => (
          <g key={`e${k}`} onMouseEnter={() => setHover({ edge: k, x: (X(e.s) + X(e.t)) / 2, y: (Y(e.s) + Y(e.t)) / 2 })}>
            <line x1={X(e.s)} y1={Y(e.s)} x2={X(e.t)} y2={Y(e.t)} stroke="transparent" strokeWidth={10} />
            <line x1={X(e.s)} y1={Y(e.s)} x2={X(e.t)} y2={Y(e.t)} style={{ stroke: edgeColor(e) }}
              strokeWidth={hover?.edge === k ? 4.5 : 3} strokeLinecap="round" strokeDasharray={e.kind === 'conv' ? '6 4' : undefined} />
          </g>
        ))}
        {nodes.map((nd, i) => {
          const x = X(i), y = Y(i)
          const on = hover?.node === i
          let shape
          let rTop = 8
          if (nd.kind === 'dc') {
            const r = 8
            shape = <polygon points={`${x},${y - r} ${x - r * 0.95},${y + r * 0.7} ${x + r * 0.95},${y + r * 0.7}`} fill={DC} className="opf-node" />
          } else {
            const load = Math.hypot(nd.pd, nd.qd)
            const gen = Math.hypot(nd.pg, nd.qg)
            const disks = [
              load > 1e-6 && { r: radius(load), color: LOAD },
              gen > 1e-6 && { r: radius(gen), color: GEN },
              nd.hasRes && { r: radius(Math.hypot(nd.pres, nd.qres)), color: RES },
            ].filter(Boolean).sort((a, b) => b.r - a.r)
            rTop = disks[0]?.r ?? 4
            shape = disks.length
              ? disks.map((d, k) => (
                <circle key={d.color} cx={x + 5 * (k - (disks.length - 1) / 2)} cy={y} r={d.r} fill={d.color} className="opf-node" />
              ))
              : <circle cx={x} cy={y} r={4} className="opf-node opf-plain" />
          }
          return (
            <g key={nd.key} onMouseEnter={() => setHover({ node: i, x, y })} opacity={hover && !on && hover.node != null ? 0.75 : 1}>
              <circle cx={x} cy={y} r={14} fill="transparent" />
              {shape}
              <text className="opf-label" x={x} y={y - rTop - 4} textAnchor="middle">{nd.label}</text>
              {!dense && <text className="opf-value" x={x} y={y + rTop + 11} textAnchor="middle">{fmt(nd.v)}</text>}
            </g>
          )
        })}
      </svg>
      {tip && (
        <div className="tooltip" style={{ left: Math.min(width - 170, hover.x + 12), top: Math.max(4, hover.y - 10) }}>
          {hover.node != null ? (
            <>
              <div className="tip-head">{tip.kind === 'dc' ? `DC bus ${tip.label.slice(2)}` : `AC bus ${tip.label}`}</div>
              {preview
                ? <div className="tip-row"><span className="tip-name">{tip.kind === 'dc' ? 'V_dc set-point' : '|V| set-point'}</span><b>{fmt(tip.v)} p.u.</b></div>
                : <div className="tip-row"><span className="tip-name">{tip.kind === 'dc' ? 'V_dc' : '|V| ∠'}</span>
                  <b>{fmt(tip.v)} p.u.{tip.kind === 'ac' ? ` ∠ ${fmt(tip.va)}°` : ''}</b></div>}
              {tip.kind === 'ac' && Math.hypot(tip.pg, tip.qg) > 1e-6 && <div className="tip-row"><span className="tip-name">{preview ? 'generation set-point' : 'generation'}</span><b>{fmt(tip.pg)} MW, {fmt(tip.qg)} MVAr</b></div>}
              {tip.kind === 'ac' && Math.hypot(tip.pd, tip.qd) > 1e-6 && <div className="tip-row"><span className="tip-name">load</span><b>{fmt(tip.pd)} MW, {fmt(tip.qd)} MVAr</b></div>}
              {tip.hasRes && <div className="tip-row"><span className="tip-name">{preview ? 'RES, max' : 'RES'}</span><b>{fmt(tip.pres)} MW{preview ? '' : `, ${fmt(tip.qres)} MVAr`}</b></div>}
            </>
          ) : (
            <>
              <div className="tip-head">{tip.kind === 'conv' ? 'Converter' : tip.kind === 'dc' ? 'DC branch' : 'AC branch'} {nodes[tip.s].label}–{nodes[tip.t].label}</div>
              {preview && tip.kind !== 'conv' ? (
                <>
                  {tip.r != null && <div className="tip-row"><span className="tip-name">r</span><b>{fmt(tip.r)} p.u.</b></div>}
                  {tip.x != null && <div className="tip-row"><span className="tip-name">x</span><b>{fmt(tip.x)} p.u.</b></div>}
                </>
              ) : (
                <>
                  <div className="tip-row"><span className="tip-name">{preview ? 'P set-point' : 'P'}</span><b>{fmt(tip.p)} MW</b></div>
                  {tip.q != null && <div className="tip-row"><span className="tip-name">{preview ? 'Q set-point' : 'Q'}</span><b>{fmt(tip.q)} MVAr</b></div>}
                  {!preview && tip.kind !== 'dc' && <div className="tip-row"><span className="tip-name">|S|</span><b>{fmt(tip.sa)} MVA</b></div>}
                </>
              )}
            </>
          )}
        </div>
      )}
      <div className="legend opf-legend">
        {preview ? (
          <>
            <span><span className="swatch" style={{ background: NEUTRAL }} />AC branch</span>
            {edges.some((e) => e.kind === 'dc') && <span><span className="swatch" style={{ background: DC }} />DC branch</span>}
          </>
        ) : (
          <span className="opf-ramp"><span className="muted">{fmt(smin)}</span>
            <span className="opf-bar" style={{ background: `linear-gradient(90deg, ${[0, 0.33, 0.67, 1].map(ramp).join(', ')})` }} />
            <span className="muted">{fmt(smax)} MVA</span></span>
        )}
        {deviceLegend.map(([color, label]) => (
          <span key={label} className="opf-device-key">
            <svg width="9" height="9" viewBox="0 0 9 9" aria-hidden="true">
              <circle cx="4.5" cy="4.5" r="4.5" fill={color} />
            </svg>
            {label}
          </span>
        ))}
        {nodes.some((nd) => nd.kind === 'dc') && <span><span className="swatch tri" style={{ borderBottomColor: DC }} />DC bus</span>}
        {edges.some((e) => e.kind === 'conv') && <span><span className="swatch dash" style={preview ? { borderTopColor: NEUTRAL } : undefined} />converter</span>}
        <span className="muted">labels: bus · {dense ? 'hover for voltages' : preview ? '|V| set-point (p.u.)' : '|V| (p.u.)'} · drag to pan, Ctrl + wheel to zoom</span>
        {unlinked > 0 && <span className="muted">{unlinked} branch(es) refer to buses missing from the bus table</span>}
      </div>
    </div>
  )
}

// Canvas view of a CSV-backed OPF case before the run: the network of src/data/<case>_*.csv, drawn as in
// the OPF solution card, with the set-points of the case files.
export function CsvNetworkPreview({ ac, dc, names, serverOk }) {
  const box = useRef(null)
  const [size, setSize] = useState(0)
  const caseKey = `${ac || ''}|${dc || ''}`
  const [state, setState] = useState({ key: null, tables: null, error: null })
  useEffect(() => {
    if (!box.current) return undefined
    const ro = new ResizeObserver((entries) => setSize(entries[0].contentRect.height))
    ro.observe(box.current)
    return () => ro.disconnect()
  }, [])
  useEffect(() => {
    if (!serverOk) return undefined
    let live = true
    api.csvCase(ac, dc)
      .then((r) => { if (live) setState({ key: caseKey, tables: r.tables || {}, error: null }) })
      .catch((e) => { if (live) setState({ key: caseKey, tables: null, error: String(e.message || e) }) })
    return () => { live = false }
  }, [ac, dc, caseKey, serverOk])
  // a result read for another case is not shown (the request for this one is under way)
  const { tables, error } = state.key === caseKey ? state : { tables: null, error: null }
  const empty = tables && !Object.keys(tables).length
  return (
    <div className="csv-preview" ref={box}>
      <div className="csv-preview-head">
        <h3>Network loaded from CSV</h3>
        <span className="muted">The OPF reads <b>{names.join(' + ')}</b> from <code>src/data/</code>; after a run the
          {' '}<b>OPF solution</b> card shows the solved network.</span>
      </div>
      {!serverOk && <div className="chart-empty">Start the server to draw the network.</div>}
      {error && <div className="chart-empty">Network not available: {error}</div>}
      {empty && <div className="chart-empty">No case files found for {names.join(' + ')} in src/data/.</div>}
      {serverOk && !tables && !error && <div className="chart-empty">Reading the case files…</div>}
      {tables && !empty && size > 0 && <OpfNetwork key={caseKey} tables={tables} preview height={Math.max(240, size - 150)} />}
    </div>
  )
}
