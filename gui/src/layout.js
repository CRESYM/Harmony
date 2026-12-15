/**
 * Automatic single-line layout with ELK (Eclipse Layout Kernel, layered algorithm).
 *
 * Buses are wide, flat nodes; series devices (two buses) sit in the layer between
 * their buses; shunt devices (one bus) hang one layer below their bus. The result
 * has the saved-layout format ({version, buses: {id: {x, y, w}}, components: {id: {x, y}}}),
 * so it is used exactly like a `<case>.layout.json` file.
 *
 * Plain ES module without browser APIs: tools/gui_layouts.mjs uses it in Node to
 * write the layouts of the bundled examples.
 */

const COMP_W = 76
const COMP_H = 64
const BUS_H = 10
const MIN_BUS_W = 160
const PER_DEVICE_W = 96

function connectionsOf(comp) {
  if (Array.isArray(comp.connected_buses)) return comp.connected_buses
  if (comp.connected_bus && typeof comp.connected_bus === 'object') return [comp.connected_bus]
  return []
}

let elkInstance = null
async function elk() {
  // Loaded on first use: keeps the 1.5 MB layout engine out of the initial page load.
  if (!elkInstance) {
    const { default: ELK } = await import('elkjs/lib/elk.bundled.js')
    elkInstance = new ELK()
  }
  return elkInstance
}

/** ELK layout of a Harmony case document. Returns a layout object (see above). */
export async function elkLayout(doc, options = {}) {
  const buses = (doc.buses || []).filter((b) => b && b.id !== undefined)
  const busIds = new Set(buses.map((b) => String(b.id)))
  const comps = doc.components || []
  // A ground bus with many shunts would become a very long bar: hide it from the layout
  // and draw it below its devices afterwards.
  const ground = buses.filter((b) => /^(gnd|ground|0)$/i.test(String(b.id))).map((b) => String(b.id))
  const degree = new Map()
  const edges = []
  for (const c of comps) {
    const ends = connectionsOf(c)
      .slice().sort((a, b) => (Number(a.terminal) || 1) - (Number(b.terminal) || 1))
      .map((x) => String(x.bus_id)).filter((id) => busIds.has(id) && !ground.includes(id))
    ends.forEach((id) => degree.set(id, (degree.get(id) || 0) + 1))
    if (ends.length >= 2 && ends[0] !== ends[1]) {
      edges.push({ id: `e${edges.length}`, sources: [`b:${ends[0]}`], targets: [`c:${c.id}`] })
      edges.push({ id: `e${edges.length}`, sources: [`c:${c.id}`], targets: [`b:${ends[1]}`] })
    } else if (ends.length >= 1) {
      edges.push({ id: `e${edges.length}`, sources: [`b:${ends[0]}`], targets: [`c:${c.id}`] })
    }
  }
  const busWidth = (id) => Math.max(MIN_BUS_W, PER_DEVICE_W * (degree.get(id) || 0))
  const graph = {
    id: 'root',
    layoutOptions: {
      'elk.algorithm': 'layered',
      'elk.direction': options.direction || 'DOWN',
      'elk.edgeRouting': 'ORTHOGONAL',
      'elk.spacing.nodeNode': '46',
      'elk.layered.spacing.nodeNodeBetweenLayers': '62',
      'elk.layered.crossingMinimization.strategy': 'LAYER_SWEEP',
      'elk.layered.nodePlacement.strategy': 'NETWORK_SIMPLEX',
      'elk.layered.considerModelOrder.strategy': 'NODES_AND_EDGES',
      'elk.separateConnectedComponents': 'true',
      'elk.spacing.componentComponent': '90',
    },
    children: [
      ...buses.filter((b) => !ground.includes(String(b.id)))
        .map((b) => ({ id: `b:${b.id}`, width: busWidth(String(b.id)), height: BUS_H })),
      ...comps.map((c) => ({ id: `c:${c.id}`, width: COMP_W, height: COMP_H })),
    ],
    edges,
  }
  const out = await (await elk()).layout(graph)
  const layout = { version: 1, buses: {}, components: {} }
  let maxY = 0
  let minX = Infinity
  let maxX = -Infinity
  for (const n of out.children || []) {
    const [kind, ...rest] = n.id.split(':')
    const id = rest.join(':')
    const x = Math.round((n.x || 0) / 10) * 10 + 60
    const y = Math.round((n.y || 0) / 10) * 10 + 60
    if (kind === 'b') layout.buses[id] = { x, y, w: Math.round(n.width) }
    else layout.components[id] = { x, y }
    maxY = Math.max(maxY, y + (n.height || 0))
    minX = Math.min(minX, x)
    maxX = Math.max(maxX, x + (n.width || 0))
  }
  for (const id of ground) {
    const w = Number.isFinite(minX) ? Math.max(MIN_BUS_W, maxX - minX) : MIN_BUS_W
    layout.buses[id] = { x: Number.isFinite(minX) ? minX : 60, y: maxY + 70, w }
  }
  return layout
}
