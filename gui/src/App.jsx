import { useCallback, useEffect, useMemo, useRef, useState } from 'react'
import {
  Background, ConnectionMode, Controls, MiniMap, ReactFlow, ReactFlowProvider,
  useEdgesState, useNodesState, useReactFlow,
} from '@xyflow/react'
import { api, downloadText, runAndWait } from './api.js'
import DiagramExport from './DiagramExport.jsx'
import {
  areaColor, docToGraph, emptyDoc, graphLayout, graphToDoc, isCsvOpf, makeEdge, newUid,
  nextBusId, nextComponentId, typeInfo,
} from './model.js'
import { nodeTypes } from './nodes.jsx'
import { edgeTypes } from './edges.jsx'
import ResultsPanel from './ResultsPanel.jsx'
import ComponentsTab from './tabs/ComponentsTab.jsx'
import ExamplesTab from './tabs/ExamplesTab.jsx'
import PropertiesTab from './tabs/PropertiesTab.jsx'
import RunTab from './tabs/RunTab.jsx'
import { elkLayout } from './layout.js'
import AlignBar from './AlignBar.jsx'
import { CsvNetworkPreview } from './opfnetwork.jsx'

const TABS = [
  ['examples', 'Examples'],
  ['components', 'Components'],
  ['run', 'Run'],
  ['properties', 'Properties'],
]
const LAYOUT_KEY = (title) => `harmony-gui:layout:${title}`
const clone = (x) => JSON.parse(JSON.stringify(x))

function loadLocalLayout(title) {
  try { return JSON.parse(localStorage.getItem(LAYOUT_KEY(title)) || 'null') } catch { return null }
}
function saveLocalLayout(title, layout) {
  try { localStorage.setItem(LAYOUT_KEY(title), JSON.stringify(layout)) } catch { /* private mode */ }
}

const THEME_KEY = 'harmony-gui:theme'
function initialTheme() {
  try {
    const t = localStorage.getItem(THEME_KEY)
    if (t === 'light' || t === 'dark') return t
  } catch { /* private mode */ }
  return window.matchMedia?.('(prefers-color-scheme: dark)').matches ? 'dark' : 'light'
}

/** Apply a layout object ({buses, components}) to the nodes, keyed by Harmony id. */
function applyLayout(ns, layout) {
  return ns.map((n) => {
    const p = layout[n.type === 'bus' ? 'buses' : 'components']?.[n.data.json.id]
    if (!p) return n
    return { ...n, position: { x: p.x, y: p.y }, ...(n.type === 'bus' && p.w ? { width: p.w } : {}) }
  })
}

function Editor() {
  const flow = useReactFlow()
  const [theme, setTheme] = useState(initialTheme)
  useEffect(() => {
    document.documentElement.dataset.theme = theme
    try { localStorage.setItem(THEME_KEY, theme) } catch { /* private mode */ }
  }, [theme])
  const clipboard = useRef(null)
  const [nodes, setNodes, onNodesChange] = useNodesState([])
  const [edges, setEdges, onEdgesChange] = useEdgesState([])
  const [meta, setMetaRaw] = useState(() => {
    const d = emptyDoc()
    return { simulation: d.simulation, parameters: d.parameters, computations: d.computations }
  })
  const [checked, setChecked] = useState([])
  const [tab, setTab] = useState('examples')
  const [selectedId, setSelectedId] = useState(null)
  const [casePath, setCasePath] = useState(null)
  const [dirty, setDirty] = useState(false)
  const [status, setStatus] = useState({ state: 'checking' })
  const [validation, setValidation] = useState(null)
  const [runs, setRuns] = useState([])
  const [activeRunId, setActiveRunId] = useState(null)
  const [logOpen, setLogOpen] = useState(false)
  const [pinnedRunId, setPinnedRunId] = useState(null)
  const history = useRef([])
  const [canUndo, setCanUndo] = useState(false)
  const runCounter = useRef(0)

  // ------------------------------------------------------------ server status
  useEffect(() => {
    api.status()
      .then((s) => setStatus({ state: s.exe ? 'ready' : 'noexe', ...s }))
      .catch(() => setStatus({ state: 'offline' }))
  }, [])
  const serverOk = status.state === 'ready' || status.state === 'noexe'

  // ------------------------------------------------------------------ history
  const snapshot = useCallback(() => {
    history.current.push(JSON.stringify({ meta, nodes, edges }))
    if (history.current.length > 60) history.current.shift()
    setCanUndo(true)
    setDirty(true)
  }, [meta, nodes, edges])

  const undo = useCallback(() => {
    const last = history.current.pop()
    setCanUndo(history.current.length > 0)
    if (!last) return
    const s = JSON.parse(last)
    setMetaRaw(s.meta); setNodes(s.nodes); setEdges(s.edges)
  }, [setNodes, setEdges])

  useEffect(() => {
    const onKey = (e) => {
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'z' && !['INPUT', 'TEXTAREA', 'SELECT'].includes(e.target.tagName)) {
        e.preventDefault(); undo()
      }
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [undo])

  const setMeta = (next) => { snapshot(); setMetaRaw(next) }

  // --------------------------------------------------------------- documents
  const currentDoc = useCallback(() => graphToDoc(meta, nodes, edges), [meta, nodes, edges])

  const loadDoc = useCallback((doc, layout, path) => {
    const title = doc.simulation?.title || 'case'
    const saved = layout || loadLocalLayout(title)
    const graph = docToGraph(doc, saved)
    // No saved layout: replace the quick layered placement by an ELK single-line layout.
    if (!saved && (doc.buses || []).length) {
      elkLayout(doc).then((l) => {
        setNodes((ns) => applyLayout(ns, l))
        setTimeout(() => flow.fitView({ padding: 0.2, duration: 300, maxZoom: 1.5 }), 30)
      }).catch(() => { /* keep the quick layout */ })
    }
    setMetaRaw({
      simulation: clone(doc.simulation || {}),
      parameters: clone(doc.parameters || {}),
      computations: clone(doc.computations || []),
    })
    setNodes(graph.nodes)
    setEdges(graph.edges)
    setChecked((doc.computations || []).map(() => true))
    setCasePath(path || null)
    setSelectedId(null)
    setValidation(null)
    setDirty(false)
    history.current = []
    setCanUndo(false)
    setTimeout(() => {
      if (graph.nodes.length) flow.fitView({ padding: 0.2, duration: 300, maxZoom: 1.5 })
      else flow.setViewport({ x: 0, y: 0, zoom: 1 })
    }, 60)
  }, [flow, setNodes, setEdges])

  const openCase = useCallback((path) => {
    api.example(path).then((r) => { loadDoc(r.doc, r.layout, r.path); setTab('run') })
      .catch((e) => alert(e.message))
  }, [loadDoc])

  // Persist the diagram layout per case title in the browser.
  useEffect(() => {
    if (!nodes.length) return undefined
    const t = setTimeout(() => saveLocalLayout(meta.simulation?.title || 'case', graphLayout(nodes)), 500)
    return () => clearTimeout(t)
  }, [nodes, meta.simulation?.title])

  // ----------------------------------------------------------------- editing
  const takenIds = (kind) => new Set(nodes.filter((n) => n.type === kind).map((n) => n.data.json.id))

  const addItem = useCallback((payload, position) => {
    snapshot()
    const pos = position || flow.screenToFlowPosition({ x: window.innerWidth / 2, y: window.innerHeight / 2 })
    if (payload.kind === 'preset') {
      const json = { ...clone(payload.json), type: payload.type }
      json.id = nextComponentId(payload.type, takenIds('component'))
      const node = { id: newUid('c'), type: 'component', position: pos, data: { json } }
      setNodes((ns) => [...ns.map((n) => ({ ...n, selected: false })), { ...node, selected: true }])
      setSelectedId(node.id)
    } else if (payload.kind === 'bus') {
      const id = nextBusId(takenIds('bus'), payload.location)
      const node = { id: newUid('b'), type: 'bus', position: pos, width: 160,
        data: { json: { id, location: payload.location, pins: payload.pins, enabled: true } } }
      setNodes((ns) => [...ns.map((n) => ({ ...n, selected: false })), { ...node, selected: true }])
      setSelectedId(node.id)
    } else {
      const info = typeInfo(payload.type)
      const json = clone(info.template)
      json.id = nextComponentId(payload.type, takenIds('component'))
      const node = { id: newUid('c'), type: 'component', position: pos, data: { json } }
      setNodes((ns) => [...ns.map((n) => ({ ...n, selected: false })), { ...node, selected: true }])
      setSelectedId(node.id)
    }
    setTab('properties')
  }, [flow, setNodes, snapshot, nodes]) // eslint-disable-line react-hooks/exhaustive-deps

  const onDrop = useCallback((ev) => {
    ev.preventDefault()
    const raw = ev.dataTransfer.getData('application/harmony')
    if (!raw) return
    addItem(JSON.parse(raw), flow.screenToFlowPosition({ x: ev.clientX - 32, y: ev.clientY - 20 }))
  }, [addItem, flow])

  const nodeById = useMemo(() => new Map(nodes.map((n) => [n.id, n])), [nodes])

  const normalizeConnection = useCallback((c) => {
    const a = nodeById.get(c.source)
    const b = nodeById.get(c.target)
    if (!a || !b) return null
    if (a.type === 'component' && b.type === 'bus') return { comp: a, handle: c.sourceHandle, bus: b }
    if (b.type === 'component' && a.type === 'bus') return { comp: b, handle: c.targetHandle, bus: a }
    return null
  }, [nodeById])

  const isValidConnection = useCallback((c) => !!normalizeConnection(c), [normalizeConnection])

  const onConnect = useCallback((c) => {
    const conn = normalizeConnection(c)
    if (!conn) return
    snapshot()
    const { comp, handle, bus } = conn
    const nextEdges = [...edges.filter((e) => !(e.source === comp.id && e.sourceHandle === handle)), makeEdge(comp.id, handle, bus.id)]
    setEdges(nextEdges)
    // Keep location / pins consistent with the bus, as Harmony requires.
    const info = typeInfo(comp.data.json.type)
    const json = { ...comp.data.json }
    const busJson = bus.data.json
    if (['mmc', '2lc'].includes(String(json.type).toLowerCase())) {
      const ends = nextEdges.filter((e) => e.source === comp.id).map((e) => [e.sourceHandle, nodeById.get(e.target)?.data.json])
      const ac = ends.find(([h]) => h === 't1')?.[1]
      const dc = ends.find(([h]) => h === 't2')?.[1]
      if (ac && dc) json.location = `${ac.location || 'AC1'}_${dc.location || 'DC1'}`
    } else {
      if (busJson.location) json.location = busJson.location
      if (info.pins === 'bus' && busJson.pins) json.pins = busJson.pins
    }
    const used = Math.max(comp.data.usedTerminals || 0, Number(String(handle).slice(1)) || 1)
    setNodes((ns) => ns.map((n) => (n.id === comp.id ? { ...n, data: { ...n.data, json, usedTerminals: used } } : n)))
  }, [edges, normalizeConnection, nodeById, setEdges, setNodes, snapshot])

  const updateJson = useCallback((uid, json) => {
    snapshot()
    setNodes((ns) => ns.map((n) => (n.id === uid ? { ...n, data: { ...n.data, json } } : n)))
  }, [setNodes, snapshot])

  const rename = useCallback((uid, newId) => {
    const node = nodeById.get(uid)
    if (!node) return false
    if (takenIds(node.type).has(newId)) { alert(`"${newId}" is already used.`); return false }
    snapshot()
    const old = node.data.json.id
    setNodes((ns) => ns.map((n) => (n.id === uid ? { ...n, data: { ...n.data, json: { ...n.data.json, id: newId } } } : n)))
    setMetaRaw((m) => ({
      ...m,
      computations: (m.computations || []).map((c) => {
        const next = { ...c }
        for (const k of ['component_id', 'converter_id']) if (next[k] === old && node.type === 'component') next[k] = newId
        if (node.type === 'bus' && Array.isArray(next.output_bus_ids)) next.output_bus_ids = next.output_bus_ids.map((b) => (b === old ? newId : b))
        return next
      }),
    }))
    return true
  }, [nodeById, setNodes, snapshot]) // eslint-disable-line react-hooks/exhaustive-deps

  // ------------------------------------------------- layout, copy/paste, align
  const autoArrange = useCallback(async () => {
    if (!nodes.length) return
    snapshot()
    const l = await elkLayout(currentDoc())
    setNodes((ns) => applyLayout(ns, l))
    setTimeout(() => flow.fitView({ padding: 0.2, duration: 300, maxZoom: 1.5 }), 30)
  }, [nodes, snapshot, currentDoc, setNodes, flow])

  const copySelection = useCallback(() => {
    const sel = nodes.filter((n) => n.selected)
    if (!sel.length) return false
    const ids = new Set(sel.map((n) => n.id))
    clipboard.current = {
      nodes: clone(sel.map(({ id, type, position, width, data }) => ({ id, type, position, width, data }))),
      edges: clone(edges.filter((e) => ids.has(e.source) && ids.has(e.target))),
    }
    try { navigator.clipboard?.writeText(JSON.stringify(graphToDoc({}, sel, clipboard.current.edges), null, 2)) } catch { /* no permission */ }
    return true
  }, [nodes, edges])

  const paste = useCallback((offset = 40) => {
    const clip = clipboard.current
    if (!clip?.nodes?.length) return
    snapshot()
    const busIds = takenIds('bus')
    const compIds = takenIds('component')
    const uidMap = new Map()
    const fresh = clip.nodes.map((n) => {
      const uid = newUid(n.type === 'bus' ? 'b' : 'c')
      uidMap.set(n.id, uid)
      const json = { ...n.data.json }
      if (n.type === 'bus') { json.id = nextBusId(busIds, json.location); busIds.add(json.id) }
      else { json.id = nextComponentId(json.type, compIds); compIds.add(json.id) }
      return { ...n, id: uid, selected: true, position: { x: n.position.x + offset, y: n.position.y + offset }, data: { ...n.data, json } }
    })
    const freshEdges = clip.edges.map((e) => makeEdge(uidMap.get(e.source), e.sourceHandle, uidMap.get(e.target), e.targetHandle))
    setNodes((ns) => [...ns.map((n) => ({ ...n, selected: false })), ...fresh])
    setEdges((es) => [...es, ...freshEdges])
    // Paste again lands one step further.
    clipboard.current = { ...clip, nodes: clip.nodes.map((n) => ({ ...n, position: { x: n.position.x + offset, y: n.position.y + offset } })) }
  }, [snapshot, setNodes, setEdges, nodes]) // eslint-disable-line react-hooks/exhaustive-deps

  useEffect(() => {
    const onKey = (e) => {
      if (!(e.ctrlKey || e.metaKey) || ['INPUT', 'TEXTAREA', 'SELECT'].includes(e.target.tagName)) return
      const k = e.key.toLowerCase()
      if (k === 'c') { if (copySelection()) e.preventDefault() }
      else if (k === 'v') { e.preventDefault(); paste() }
      else if (k === 'd') { e.preventDefault(); if (copySelection()) paste() }
      else if (k === 'a') { e.preventDefault(); setNodes((ns) => ns.map((n) => ({ ...n, selected: true }))) }
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [copySelection, paste, setNodes])

  const selectedNodes = useMemo(() => nodes.filter((n) => n.selected), [nodes])
  const alignSelection = useCallback((mode) => {
    const sel = nodes.filter((n) => n.selected)
    if (sel.length < 2) return
    snapshot()
    const size = (n) => ({ w: n.measured?.width || n.width || (n.type === 'bus' ? 160 : 76), h: n.measured?.height || (n.type === 'bus' ? 8 : 64) })
    const box = sel.map((n) => ({ n, ...n.position, ...size(n) }))
    const minX = Math.min(...box.map((b) => b.x)); const maxX = Math.max(...box.map((b) => b.x + b.w))
    const minY = Math.min(...box.map((b) => b.y)); const maxY = Math.max(...box.map((b) => b.y + b.h))
    const pos = new Map()
    const set = (b, x, y) => pos.set(b.n.id, { x: Math.round(x), y: Math.round(y) })
    if (mode === 'left') box.forEach((b) => set(b, minX, b.y))
    if (mode === 'right') box.forEach((b) => set(b, maxX - b.w, b.y))
    if (mode === 'hcenter') box.forEach((b) => set(b, (minX + maxX) / 2 - b.w / 2, b.y))
    if (mode === 'top') box.forEach((b) => set(b, b.x, minY))
    if (mode === 'bottom') box.forEach((b) => set(b, b.x, maxY - b.h))
    if (mode === 'vcenter') box.forEach((b) => set(b, b.x, (minY + maxY) / 2 - b.h / 2))
    if (mode === 'hdist' || mode === 'vdist') {
      const horiz = mode === 'hdist'
      const sorted = [...box].sort((a, b) => (horiz ? a.x - b.x : a.y - b.y))
      const total = sorted.reduce((s, b) => s + (horiz ? b.w : b.h), 0)
      const gap = ((horiz ? maxX - minX : maxY - minY) - total) / (sorted.length - 1)
      let cur = horiz ? minX : minY
      for (const b of sorted) { if (horiz) set(b, cur, b.y); else set(b, b.x, cur); cur += (horiz ? b.w : b.h) + gap }
    }
    setNodes((ns) => ns.map((n) => (pos.has(n.id) ? { ...n, position: pos.get(n.id) } : n)))
  }, [nodes, snapshot, setNodes])

  const deleteNode = useCallback((uid) => {
    snapshot()
    setNodes((ns) => ns.filter((n) => n.id !== uid))
    setEdges((es) => es.filter((e) => e.source !== uid && e.target !== uid))
    setSelectedId(null)
  }, [setNodes, setEdges, snapshot])

  const selectByName = useCallback((name) => {
    const hit = nodes.find((n) => n.type === 'component' && name.startsWith(n.data.json.id))
    if (!hit) return
    setNodes((ns) => ns.map((n) => ({ ...n, selected: n.id === hit.id })))
    setSelectedId(hit.id)
    flow.fitView({ nodes: [{ id: hit.id }], duration: 300, maxZoom: 1.4, padding: 1.2 })
  }, [nodes, setNodes, flow])

  // ------------------------------------------------------------- run / check
  const busy = runs.some((r) => r.state === 'running' || r.state === 'queued')

  const validate = useCallback(async () => {
    setValidation({ ok: true, message: 'Checking…' })
    try {
      const r = await api.validate(currentDoc())
      setValidation({ ok: r.ok, message: r.message + (r.source === 'schema' ? '\n(JSON Schema only: Harmony executable not found)' : '') })
    } catch (e) {
      setValidation({ ok: false, message: e.message })
    }
  }, [currentDoc])

  const run = useCallback(async (indices, sweep = null, patches = null) => {
    const doc = currentDoc()
    doc.computations = indices.map((i) => {
      const c = { ...meta.computations[i], ...(patches?.[i] || {}) }
      const t = String(c.type).toLowerCase()
      if ((t === 'time_domain' || t === 'dqsym') && !c.csv_file && c.store_history !== false) c.csv_file = `./files/time_domain_${i + 1}.csv`
      return c
    })
    runCounter.current += 1
    const id = `run${runCounter.current}`
    const label = `#${runCounter.current} ${doc.simulation?.title || 'case'}${sweep ? ` · sweep ${sweep.parameter}` : indices.length === 1 ? ` · ${meta.computations[indices[0]].type}` : ''}`
    setRuns((rs) => [{ id, label, state: 'queued', log: '', result: null }, ...rs].slice(0, 20))
    setActiveRunId(id)
    const patch = (p) => setRuns((rs) => rs.map((r) => (r.id === id ? { ...r, ...(typeof p === 'function' ? p(r) : p) } : r)))
    try {
      const snap = await runAndWait(doc, {
        sweep,
        onLog: (text) => patch((r) => ({ log: r.log + text })),
        onState: (s) => patch({ state: s.state, elapsed: s.elapsed }),
      })
      patch({ state: snap.state, result: snap.result })
      if (snap.state === 'failed') setLogOpen(true)
    } catch (e) {
      patch((r) => ({ state: 'failed', log: `${r.log}\n${e.message}\n`, result: { ok: false, results: [] } }))
      setLogOpen(true)
    }
  }, [currentDoc, meta.computations])

  // Time-domain result -> its computation (by the CSV file stem), for t* actions.
  const timeComputationIndex = useCallback((resultName) => {
    const stem = (p) => String(p || '').split(/[\\/]/).pop().replace(/\.csv$/i, '')
    const isTime = (c) => ['time_domain', 'dqsym'].includes(String(c.type).toLowerCase())
    const exact = meta.computations.findIndex((c, i) => isTime(c) && stem(c.csv_file || `time_domain_${i + 1}.csv`) === resultName)
    if (exact >= 0) return exact
    // Per-component outputs (e.g. PV1_injection.csv) come from a time run too: prefer dqsym, then any time run.
    const dq = meta.computations.findIndex((c) => String(c.type).toLowerCase() === 'dqsym')
    return dq >= 0 ? dq : meta.computations.findIndex(isTime)
  }, [meta.computations])
  const linearizeAt = useCallback((resultName, tStar) => {
    const i = timeComputationIndex(resultName)
    if (i < 0) return
    const c = meta.computations[i]
    run([i], null, { [i]: { t_end: Math.max(tStar, (c.t_start || 0) + (c.dt || 1e-5)), snapshot_time: tStar, plot: false } })
  }, [timeComputationIndex, meta.computations, run])
  const continueFrom = useCallback((resultName, tStar, extra) => {
    const i = timeComputationIndex(resultName)
    if (i < 0) return
    run([i], null, { [i]: { t_end: tStar + extra } })
  }, [timeComputationIndex, run])

  const save = useCallback(async () => {
    const doc = currentDoc()
    const title = doc.simulation?.title || 'case'
    const suggestion = casePath && casePath.startsWith('cases/') ? casePath : `cases/${title}.json`
    const path = window.prompt('Save case to (relative to the repository root):', suggestion)
    if (!path) return
    try {
      const r = await api.save(path, doc, graphLayout(nodes))
      setCasePath(r.path)
      setDirty(false)
    } catch (e) {
      alert(`Save failed: ${e.message}\nUse “Download JSON” instead.`)
    }
  }, [currentDoc, casePath, nodes])

  // ------------------------------------------------------------------ render
  // Stability verdicts and certificate gates of the shown run, per component id.
  const activeRun = runs.find((r) => r.id === activeRunId) || runs[0]
  const badges = useMemo(() => {
    const out = {}
    const rank = { stable: 0, marginal: 1, unstable: 2 }
    for (const r of activeRun?.result?.results || []) {
      if (r.margins && r.converter_id) {
        const cur = out[r.converter_id]
        if (!cur?.verdict || rank[r.margins.verdict] > rank[cur.verdict]) {
          out[r.converter_id] = { ...(cur || {}), verdict: r.margins.verdict, reason: `${r.name}: ${r.margins.reason}` }
        }
      }
      if (r.kind === 'certificates') {
        for (const d of r.devices || []) out[d.device_id] = { ...(out[d.device_id] || {}), gate: d.allow ? 'allow' : 'block', gateReason: d.reason }
      }
    }
    return out
  }, [activeRun])
  const displayNodes = useMemo(() => nodes.map((n) => {
    const b = n.type === 'component' ? badges[n.data.json.id] : null
    return b ? { ...n, data: { ...n.data, badge: b } } : n
  }), [nodes, badges])

  const styledEdges = useMemo(() => edges.map((e) => {
    const bus = nodeById.get(e.target)
    return { ...e, style: { stroke: areaColor(bus?.data.json.location), strokeWidth: 1.8 } }
  }), [edges, nodeById])

  const selectedNode = selectedId ? nodeById.get(selectedId) : null
  const connections = useMemo(() => {
    const out = {}
    if (!selectedNode) return out
    for (const e of edges) if (e.source === selectedNode.id) out[Number(String(e.sourceHandle).slice(1))] = nodeById.get(e.target)?.data.json.id
    return out
  }, [edges, selectedNode, nodeById])

  const ctx = useMemo(() => ({
    components: nodes.filter((n) => n.type === 'component').map((n) => n.data.json),
    buses: nodes.filter((n) => n.type === 'bus').map((n) => n.data.json),
    currentDoc,   // the whole case (state names of the plants for state events)
  }), [nodes, currentDoc])

  const csvOpfSteps = meta.computations.filter(isCsvOpf)
  const showCsvSource = csvOpfSteps.length > 0 && (!nodes.length || csvOpfSteps.length === meta.computations.length)
  const csvNames = [...new Set(csvOpfSteps.flatMap((c) => [c.case_name, c.dc_case_name]).filter(Boolean))]

  const statusPill = {
    checking: ['…', 'Connecting to server'],
    ready: ['ok', `Harmony: ${status.exe?.split(/[\\/]/).pop()}`],
    noexe: ['warn', 'Harmony executable not found'],
    offline: ['bad', 'Server offline'],
  }[status.state]

  return (
    <div className="app">
      <header className="topbar">
        <div className="brand"><svg viewBox="0 0 32 32" width="22" height="22"><rect width="32" height="32" rx="6" fill="#1d3557" /><path d="M4 16c3-8 6-8 8 0s5 8 8 0 5-8 8 0" fill="none" stroke="#fff" strokeWidth="2.5" strokeLinecap="round" /></svg>Harmony</div>
        <div className="case-name">
          <strong>{meta.simulation?.title || 'untitled'}</strong>{dirty && <span className="dirty" title="Unsaved changes">●</span>}
          {casePath && <span className="muted mono">{casePath}</span>}
        </div>
        <div className="top-actions">
          <button className="btn ghost" onClick={undo} title="Undo (Ctrl+Z)" disabled={!canUndo}>↶ Undo</button>
          <button className="btn ghost" disabled={showCsvSource} onClick={() => flow.fitView({ padding: 0.2, duration: 300 })}>Fit</button>
          <button className="btn ghost" onClick={autoArrange} disabled={showCsvSource || !nodes.length} title="Automatic single-line layout (ELK); Ctrl+Z restores the previous one">Auto-layout</button>
          <button className="btn ghost icon" onClick={() => setTheme(theme === 'dark' ? 'light' : 'dark')} title={theme === 'dark' ? 'Light mode' : 'Dark mode'} aria-label="Toggle dark mode">{theme === 'dark' ? '☀' : '☾'}</button>
          <DiagramExport nodes={showCsvSource ? [] : nodes} title={meta.simulation?.title || 'network'} />
          <button className="btn ghost" onClick={() => downloadText(`${meta.simulation?.title || 'case'}.json`, JSON.stringify(currentDoc(), null, 2) + '\n')}>Download JSON</button>
          <button className="btn ghost" onClick={save} disabled={!serverOk}>Save…</button>
          <button className="btn ghost" onClick={() => { setTab('run'); validate() }} disabled={!serverOk}>Validate</button>
          <button className="btn primary" disabled={busy || !serverOk || !(meta.computations || []).length}
            onClick={() => run((meta.computations || []).map((_, i) => i).filter((i) => checked[i] !== false))}>
            {busy ? 'Running…' : '▶ Run'}
          </button>
          <span className={`status-pill ${statusPill[0]}`} title={status.exe || status.repo_root || ''}>{statusPill[1]}</span>
        </div>
      </header>

      <aside className="left-panel">
        <nav className="tabs" role="tablist">
          {TABS.map(([k, label]) => (
            <button key={k} role="tab" aria-selected={tab === k} className={tab === k ? 'on' : ''} onClick={() => setTab(k)}>
              {label}{k === 'run' && (meta.computations || []).length ? <span className="count">{meta.computations.length}</span> : null}
            </button>
          ))}
        </nav>
        {tab === 'examples' && (
          <ExamplesTab serverOk={serverOk} currentPath={casePath} onOpenCase={openCase}
            onOpenDoc={(doc, name) => { loadDoc(doc, null, null); setTab('run'); if (!doc.simulation?.title) setMetaRaw((m) => ({ ...m, simulation: { ...m.simulation, title: name.replace(/\.json$/, '') } })) }}
            onNew={() => { loadDoc(emptyDoc(), null, null); setTab('components') }} />
        )}
        {tab === 'components' && <ComponentsTab onAdd={(p) => addItem(p)} />}
        {tab === 'run' && (
          <RunTab meta={meta} setMeta={setMeta} ctx={ctx} onRun={run} onSweep={(sw, idx) => run(idx, sw)} busy={busy || !serverOk}
            checked={checked} setChecked={setChecked} onValidate={validate} validation={validation} />
        )}
        {tab === 'properties' && (
          <PropertiesTab node={selectedNode} connections={connections} parameters={meta.parameters}
            onChange={(json) => updateJson(selectedNode.id, json)}
            onRename={(id) => rename(selectedNode.id, id)}
            onDelete={() => deleteNode(selectedNode.id)} />
        )}
      </aside>

      <main className="canvas" onDragOver={showCsvSource ? undefined : (e) => { e.preventDefault(); e.dataTransfer.dropEffect = 'move' }}
        onDrop={showCsvSource ? undefined : onDrop}>
        {showCsvSource ? (
          <CsvNetworkPreview ac={csvOpfSteps[0].case_name} dc={csvOpfSteps[0].dc_case_name}
            names={csvNames} serverOk={serverOk} />
        ) : <ReactFlow
          nodes={displayNodes} edges={styledEdges} nodeTypes={nodeTypes} edgeTypes={edgeTypes}
          onNodesChange={onNodesChange} onEdgesChange={onEdgesChange}
          onConnect={onConnect} isValidConnection={isValidConnection}
          connectionMode={ConnectionMode.Loose}
          onNodeClick={(_, n) => { setSelectedId(n.id); setTab('properties') }}
          onSelectionChange={({ nodes: sel }) => { if (sel.length === 1) setSelectedId(sel[0].id); else if (!sel.length) setSelectedId(null) }}
          onNodeDragStart={snapshot}
          onBeforeDelete={async () => { snapshot(); return true }}
          deleteKeyCode={['Delete', 'Backspace']}
          snapToGrid snapGrid={[10, 10]}
          defaultEdgeOptions={{ type: 'bus' }}
          minZoom={0.15} maxZoom={3}
          proOptions={{ hideAttribution: true }}
          colorMode={theme}
          multiSelectionKeyCode={['Shift', 'Meta', 'Control']}
        >
          <Background gap={20} size={1} color="var(--grid-dot)" />
          <MiniMap pannable zoomable nodeColor={(n) => (n.type === 'bus' ? 'var(--text-2)' : 'var(--muted)')} />
          <Controls showInteractive={false} />
        </ReactFlow>}
        {!showCsvSource && !nodes.length && (
          <div className="canvas-empty">
            <h3>Start a network</h3>
            <p>Open an example from the <b>Examples</b> tab, or drag buses and components from the <b>Components</b> tab onto this canvas.</p>
          </div>
        )}
        {!showCsvSource && selectedNodes.length >= 2 && <AlignBar count={selectedNodes.length} onAlign={alignSelection} onCopy={() => { copySelection(); paste() }} />}
        {!showCsvSource && <div className="legend-bar">
          <span><i style={{ background: 'var(--ac)' }} />AC</span>
          <span><i style={{ background: 'var(--dc)' }} />DC</span>
          <span><i style={{ background: 'var(--conv)' }} />AC/DC converter</span>
        </div>}
      </main>

      <ResultsPanel runs={runs} activeRunId={activeRunId} setActiveRunId={setActiveRunId}
        pinnedRunId={pinnedRunId} setPinnedRunId={setPinnedRunId}
        selectedId={selectedNode?.type === 'component' ? selectedNode.data.json.id : null}
        onSelectComponent={selectByName} logOpen={logOpen} setLogOpen={setLogOpen}
        onLinearizeAt={linearizeAt} onContinueFrom={continueFrom} />
    </div>
  )
}

export default function App() {
  return (
    <ReactFlowProvider>
      <Editor />
    </ReactFlowProvider>
  )
}
