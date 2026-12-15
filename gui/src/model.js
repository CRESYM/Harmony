// Conversion between a Harmony JSON case and the React Flow graph.
//
// Buses become "bus" nodes, components become "component" nodes and every
// entry of connected_bus / connected_buses becomes an edge from the component
// terminal handle ("t1", "t2") to a bus handle. The Harmony document stays the
// source of truth for everything that is not drawn (simulation, parameters,
// computations); node.data.json holds the component / bus JSON without its
// connections.
import catalogJson from '../../schema/harmony-components.json'
import inputSchema from '../../schema/harmony-input.schema.json'

export const catalog = catalogJson
export const componentTypes = catalogJson.component_types

// ---- the input schema (schema/harmony-input.schema.json): the keys a case can have ----
// The same file is embedded in Harmony for --validate; here it lists the options the forms can add.

/** Schema node with its $ref resolved (one level, as the schema uses them). */
export function schemaResolve(node) {
  if (node && typeof node === 'object' && typeof node.$ref === 'string' && node.$ref.startsWith('#/$defs/')) {
    return { ...inputSchema.$defs[node.$ref.slice(8)], ...node, $ref: undefined }
  }
  return node || {}
}

/** Definition of a component type (its "type" enum or const). */
export function componentSchema(type) {
  const t = String(type || '').toLowerCase()
  for (const [name, def] of Object.entries(inputSchema.$defs)) {
    if (!name.startsWith('c_')) continue
    const tp = def.properties?.type
    if (tp && (tp.const === t || (tp.enum || []).includes(t))) return def
  }
  return null
}

export const simulationSchema = inputSchema.$defs.simulation
export const computationSchema = (type) =>
  (String(type) === 'stability_scan' ? inputSchema.$defs.c_stability_scan : inputSchema.$defs.computation)

/** Properties of a schema object node ({} when it has none). */
export const schemaProperties = (node) => schemaResolve(node).properties || {}

/** A value to start an added option with: the schema default, the first choice, else a neutral value of its type;
 *  an object starts with its required keys. */
export function schemaDefault(node) {
  const n = schemaResolve(node)
  if ('default' in n) return n.default
  if (n.const !== undefined) return n.const
  if (Array.isArray(n.enum) && n.enum.length) return n.enum[0]
  const type = Array.isArray(n.type) ? n.type[0] : n.type
  if (type === 'boolean') return false
  if (type === 'number' || type === 'integer') return n.minimum ?? (n.exclusiveMinimum !== undefined ? n.exclusiveMinimum + 1 : 0)
  if (type === 'string') return ''
  if (type === 'array') return []
  if (type === 'object' || n.properties) {
    const out = {}
    for (const k of n.required || []) out[k] = schemaDefault(n.properties?.[k])
    return out
  }
  if (n.oneOf || n.anyOf) return 0   // numberOrRef and similar
  return 0
}

/** Short help text of a schema node (its description). */
export const schemaHelp = (node) => schemaResolve(node).description || ''

let uidCounter = 0
export const newUid = (prefix = 'n') => `${prefix}${Date.now().toString(36)}${(uidCounter++).toString(36)}`

const ID_PREFIX = {
  load: 'LOAD', load_pq: 'LOAD', ac_source: 'SRC', generator: 'G', dc_source: 'VDC',
  resistor: 'R', inductor: 'L', capacitor: 'C', impedance: 'Z', admittance: 'Y', switch: 'SW',
  transmission_line: 'TL', pi_line: 'PI', cable: 'CAB', overhead_line: 'OHL', mmc: 'MMC', '2lc': 'VSC',
  pv_plant: 'PV', wt4_plant: 'WT4', wt3_plant: 'WT3',
}

export function typeInfo(type) {
  return componentTypes[String(type || '').toLowerCase()] || {
    label: type, category: 'Other', terminals: [{ index: 1, name: 'bus' }, { index: 2, name: 'to' }],
    pins: 'bus', vectors: {}, notes: '', template: { type },
  }
}

export function terminalsOf(type) {
  return typeInfo(type).terminals
}

export function isCsvOpf(computation) {
  const named = (s) => typeof s === 'string' && s.length > 0
  return (named(computation.case_name) || named(computation.dc_case_name))
    && ['opf', 'power_flow'].includes(String(computation.type).toLowerCase())
}

export function isConverter(type) {
  return ['mmc', '2lc', 'pv_plant', 'wt4_plant', 'wt3_plant', 'generator'].includes(String(type).toLowerCase())
}

export function uniqueId(base, taken) {
  if (!taken.has(base)) return base
  let k = 2
  while (taken.has(`${base}${k}`)) k += 1
  return `${base}${k}`
}

export function nextComponentId(type, taken) {
  const prefix = (type.startsWith('transformer') ? 'T' : ID_PREFIX[type]) || type.toUpperCase()
  let k = 1
  while (taken.has(`${prefix}${k}`)) k += 1
  return `${prefix}${k}`
}

export function nextBusId(taken, location = 'AC1') {
  const prefix = location.startsWith('DC') ? 'DCBUS' : 'BUS'
  let k = 1
  while (taken.has(`${prefix}${k}`)) k += 1
  return `${prefix}${k}`
}

// --------------------------------------------------------------- doc -> graph
function connectionsOf(comp) {
  if (Array.isArray(comp.connected_buses)) return comp.connected_buses
  if (comp.connected_bus && typeof comp.connected_bus === 'object') return [comp.connected_bus]
  return []
}

/**
 * Simple layered layout: buses are placed in columns by breadth-first search
 * over two-terminal components; two-terminal components sit between their
 * buses; one-terminal components hang below their bus.
 */
export function autoLayout(doc) {
  const buses = doc.buses || []
  const comps = doc.components || []
  const adj = new Map(buses.map((b) => [b.id, new Set()]))
  for (const c of comps) {
    const ids = connectionsOf(c).map((x) => x.bus_id).filter((id) => adj.has(id))
    for (let i = 0; i < ids.length; i++) for (let j = i + 1; j < ids.length; j++) {
      if (ids[i] !== ids[j]) { adj.get(ids[i]).add(ids[j]); adj.get(ids[j]).add(ids[i]) }
    }
  }
  const col = new Map()
  const rowsUsed = new Map()
  const busPos = {}
  let rowBase = 0
  for (const b of buses) {
    if (col.has(b.id)) continue
    const queue = [b.id]
    col.set(b.id, 0)
    let maxRow = 0
    while (queue.length) {
      const id = queue.shift()
      const c = col.get(id)
      const r = rowsUsed.get(`${rowBase}:${c}`) || 0
      rowsUsed.set(`${rowBase}:${c}`, r + 1)
      maxRow = Math.max(maxRow, r)
      busPos[id] = { x: 80 + c * 330, y: 80 + (rowBase + r) * 260 }
      for (const n of adj.get(id)) if (!col.has(n)) { col.set(n, c + 1); queue.push(n) }
    }
    rowBase += maxRow + 1
  }
  const compPos = {}
  const pairCount = new Map()
  const hangCount = new Map()
  let looseX = 80
  const looseY = 80 + rowBase * 260
  for (const c of comps) {
    const ids = connectionsOf(c).map((x) => x.bus_id).filter((id) => busPos[id])
    if (ids.length >= 2 && ids[0] !== ids[1]) {
      const [a, b] = ids
      const key = [a, b].sort().join('|')
      const k = pairCount.get(key) || 0
      pairCount.set(key, k + 1)
      const pa = busPos[a]
      const pb = busPos[b]
      if (Math.abs(pa.x - pb.x) < 1) {
        // Buses stacked in one column: put the device to the right, half-way down.
        compPos[c.id] = { x: pa.x + 200 + k * 100, y: (pa.y + pb.y) / 2 - 20 }
      } else {
        compPos[c.id] = { x: (pa.x + pb.x) / 2 + 40, y: (pa.y + pb.y) / 2 + 70 + k * 90 }
      }
    } else if (ids.length >= 1) {
      const k = hangCount.get(ids[0]) || 0
      hangCount.set(ids[0], k + 1)
      const p = busPos[ids[0]]
      compPos[c.id] = { x: p.x - 10 + k * 95, y: p.y + 95 }
    } else {
      compPos[c.id] = { x: looseX, y: looseY }
      looseX += 110
    }
  }
  // Push components down until they no longer overlap other blocks or bus bars.
  const placed = []
  const hitsBus = (p) => Object.values(busPos).some((b) => p.x > b.x - 75 && p.x < b.x + 165 && Math.abs(p.y - b.y) < 45)
  for (const c of comps) {
    const p = compPos[c.id]
    let guard = 0
    while (guard++ < 40 && (placed.some((q) => Math.abs(q.x - p.x) < 95 && Math.abs(q.y - p.y) < 75) || hitsBus(p))) p.y += 40
    placed.push(p)
  }
  return { buses: busPos, components: compPos }
}

export function docToGraph(doc, layout) {
  const auto = autoLayout(doc)
  const pos = (kind, id) => layout?.[kind]?.[id] || auto[kind][id] || { x: 100, y: 100 }
  const busUid = new Map()
  const nodes = []
  const edges = []
  for (const bus of doc.buses || []) {
    const uid = newUid('b')
    busUid.set(bus.id, uid)
    nodes.push({ id: uid, type: 'bus', position: pos('buses', bus.id), width: layout?.buses?.[bus.id]?.w || 160, data: { json: { ...bus } } })
  }
  for (const comp of doc.components || []) {
    const uid = newUid('c')
    const { connected_bus: _a, connected_buses: _b, ...rest } = comp
    const used = Math.max(0, ...connectionsOf(comp).map((c) => Number(c.terminal) || 1))
    nodes.push({ id: uid, type: 'component', position: pos('components', comp.id), data: { json: rest, usedTerminals: used } })
    for (const conn of connectionsOf(comp)) {
      const target = busUid.get(conn.bus_id)
      if (!target) continue
      edges.push(makeEdge(uid, `t${conn.terminal || 1}`, target))
    }
  }
  return { nodes, edges }
}

export function makeEdge(source, sourceHandle, target, targetHandle = 'b') {
  return {
    id: `e-${source}-${sourceHandle}`,
    source, sourceHandle, target, targetHandle,
    type: 'bus',
  }
}

// --------------------------------------------------------------- graph -> doc
export function graphToDoc(base, nodes, edges) {
  const byUid = new Map(nodes.map((n) => [n.id, n]))
  const buses = nodes.filter((n) => n.type === 'bus').map((n) => ({ ...n.data.json }))
  const components = nodes.filter((n) => n.type === 'component').map((n) => {
    const comp = { ...n.data.json }
    const conns = edges
      .filter((e) => e.source === n.id && byUid.get(e.target)?.type === 'bus')
      .map((e) => ({ bus_id: byUid.get(e.target).data.json.id, terminal: Number(String(e.sourceHandle).slice(1)) || 1 }))
      .sort((a, b) => a.terminal - b.terminal)
    if (conns.length === 1) comp.connected_bus = conns[0]
    else if (conns.length > 1) comp.connected_buses = conns
    return comp
  })
  const doc = {
    simulation: base.simulation || {},
    ...(base.parameters && Object.keys(base.parameters).length ? { parameters: base.parameters } : {}),
    buses,
    components,
    ...(base.computations ? { computations: base.computations } : {}),
  }
  return doc
}

export function graphLayout(nodes) {
  const layout = { version: 1, buses: {}, components: {} }
  for (const n of nodes) {
    const key = n.type === 'bus' ? 'buses' : 'components'
    const entry = { x: Math.round(n.position.x), y: Math.round(n.position.y) }
    if (n.type === 'bus') entry.w = Math.round(n.width || n.measured?.width || 160)
    layout[key][n.data.json.id] = entry
  }
  return layout
}

export function emptyDoc(title = 'new_network') {
  return {
    simulation: {
      title,
      description: '',
      output_directory: './files',
      frequency_range: { start: 1, end: 10000, points: 200 },
    },
    parameters: {},
    buses: [],
    components: [],
    computations: [],
  }
}

/** Parse a form value: number when it looks like one, otherwise a parameter name. */
export function parseNumberOrRef(text) {
  const t = String(text).trim()
  if (t === '') return ''
  const n = Number(t)
  return Number.isFinite(n) && /^[-+]?(\d|\.\d)/.test(t) ? n : t
}

export function areaColor(location) {
  const loc = String(location || '')
  if (loc.includes('_')) return 'var(--conv)'
  if (loc.startsWith('DC')) return 'var(--dc)'
  return 'var(--ac)'
}
