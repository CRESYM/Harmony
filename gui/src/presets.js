/** User component presets (a configured block saved for reuse), kept in browser storage. */
const KEY = 'harmony-gui:presets'

export function loadPresets() {
  try { return JSON.parse(localStorage.getItem(KEY) || '[]') } catch { return [] }
}

function store(list) {
  try { localStorage.setItem(KEY, JSON.stringify(list)) } catch { /* private mode */ }
  window.dispatchEvent(new Event('harmony-presets'))
  return list
}

/** Save a component (id, location and connections are not part of a preset). */
export function savePreset(name, json) {
  const { id: _id, location: _loc, connected_bus: _a, connected_buses: _b, ...rest } = json
  const list = loadPresets().filter((p) => p.name !== name)
  return store([...list, { name, type: json.type, json: rest, saved: new Date().toISOString().slice(0, 10) }])
}

export function deletePreset(name) {
  return store(loadPresets().filter((p) => p.name !== name))
}

/** Export / import all presets as a JSON file (to share a library). */
export function presetsJson() { return JSON.stringify(loadPresets(), null, 2) + '\n' }
export function importPresets(text) {
  const incoming = JSON.parse(text)
  if (!Array.isArray(incoming)) throw new Error('expected a list of presets')
  const byName = new Map(loadPresets().map((p) => [p.name, p]))
  for (const p of incoming) if (p && p.name && p.json && p.type) byName.set(p.name, p)
  return store([...byName.values()])
}
