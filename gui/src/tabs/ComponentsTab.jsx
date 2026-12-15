import { useEffect, useMemo, useRef, useState } from 'react'
import { componentTypes } from '../model.js'
import { Symbol } from '../symbols.jsx'
import { deletePreset, importPresets, loadPresets, presetsJson } from '../presets.js'
import { downloadText } from '../api.js'

const ORDER = ['Buses', 'Loads & sources', 'Passives', 'Lines & cables', 'Transformers', 'Converters & RES']

function startDrag(ev, payload) {
  ev.dataTransfer.setData('application/harmony', JSON.stringify(payload))
  ev.dataTransfer.effectAllowed = 'move'
}

export default function ComponentsTab({ onAdd }) {
  const groups = useMemo(() => {
    const g = { Buses: [
      { key: 'bus-ac', label: 'AC bus (3 pins)', payload: { kind: 'bus', location: 'AC1', pins: 3 } },
      { key: 'bus-dc', label: 'DC bus (2 pins)', payload: { kind: 'bus', location: 'DC1', pins: 2 } },
    ] }
    for (const [type, info] of Object.entries(componentTypes)) {
      ;(g[info.category] ||= []).push({ key: type, type, label: info.label, payload: { kind: 'component', type } })
    }
    return ORDER.filter((k) => g[k]).map((k) => [k, g[k]]).concat(Object.entries(g).filter(([k]) => !ORDER.includes(k)))
  }, [])

  const [presets, setPresets] = useState(loadPresets)
  useEffect(() => {
    const refresh = () => setPresets(loadPresets())
    window.addEventListener('harmony-presets', refresh)
    return () => window.removeEventListener('harmony-presets', refresh)
  }, [])
  const fileRef = useRef(null)

  return (
    <div className="tab-body">
      <p className="hint">Drag a block onto the diagram (or double-click it), then drag from a terminal dot to a bus to connect it.</p>
      <section>
        <div className="row spread">
          <h4 className="group-title">My presets</h4>
          <span className="row gap">
            {presets.length > 0 && <button className="link small" onClick={() => downloadText('harmony-presets.json', presetsJson())}>Export</button>}
            <button className="link small" onClick={() => fileRef.current?.click()}>Import</button>
            <input ref={fileRef} type="file" accept=".json,application/json" hidden onChange={async (e) => {
              const f = e.target.files?.[0]
              if (!f) return
              try { setPresets(importPresets(await f.text())) } catch (err) { alert(`Import failed: ${err.message}`) }
              e.target.value = ''
            }} />
          </span>
        </div>
        {presets.length === 0
          ? <p className="hint">Select a configured component and use <b>Save as preset</b> in Properties to reuse it here.</p>
          : (
            <div className="palette">
              {presets.map((p) => (
                <div key={p.name} className="palette-item preset" draggable
                  onDragStart={(e) => startDrag(e, { kind: 'preset', type: p.type, json: p.json, name: p.name })}
                  onDoubleClick={() => onAdd({ kind: 'preset', type: p.type, json: p.json, name: p.name })}
                  title={`${p.name} (${p.type}), saved ${p.saved || ''}`}>
                  <Symbol type={p.type} json={p.json} />
                  <span>{p.name}</span>
                  <button className="preset-del" title="Delete preset" onClick={(e) => {
                    e.stopPropagation()
                    if (window.confirm(`Delete preset "${p.name}"?`)) setPresets(deletePreset(p.name))
                  }}>×</button>
                </div>
              ))}
            </div>
          )}
      </section>
      {groups.map(([group, items]) => (
        <section key={group}>
          <h4 className="group-title">{group}</h4>
          <div className="palette">
            {items.map((it) => (
              <div key={it.key} className="palette-item" draggable onDragStart={(e) => startDrag(e, it.payload)}
                onDoubleClick={() => onAdd(it.payload)} title={componentTypes[it.type]?.notes || it.label}>
                {it.payload.kind === 'bus'
                  ? <div className={`palette-bus ${it.payload.location.startsWith('DC') ? 'dc' : ''}`} />
                  : <Symbol type={it.type} />}
                <span>{it.label}</span>
              </div>
            ))}
          </div>
        </section>
      ))}
    </div>
  )
}
