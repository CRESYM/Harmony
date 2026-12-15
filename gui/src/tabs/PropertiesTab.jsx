import { useEffect, useState } from 'react'
import { componentSchema, parseNumberOrRef, schemaDefault, schemaHelp, schemaProperties, schemaResolve, typeInfo } from '../model.js'
import { Symbol } from '../symbols.jsx'
import { loadPresets, savePreset } from '../presets.js'

const FIXED = new Set(['id', 'type', 'location', 'pins', 'enabled'])
// keys set elsewhere: the connections on the diagram, the line model by its own control
const NOT_OFFERED = new Set(['connected_bus', 'connected_buses', 'line_model'])

function ScalarInput({ value, onChange }) {
  const [text, setText] = useState(String(value ?? ''))
  useEffect(() => setText(String(value ?? '')), [value])
  return <input value={text} onChange={(e) => setText(e.target.value)}
    onBlur={() => onChange(parseNumberOrRef(text))} onKeyDown={(e) => e.key === 'Enter' && e.currentTarget.blur()} />
}

function VectorEditor({ name, value, labels, onChange }) {
  const [raw, setRaw] = useState(false)
  const [text, setText] = useState(JSON.stringify(value))
  useEffect(() => setText(JSON.stringify(value)), [value])
  const scalarsOnly = value.every((v) => typeof v === 'number' || typeof v === 'string')
  return (
    <div className="vector">
      <div className="vector-head">
        <span className="mono">{name}</span><span className="muted">[{value.length}]</span>
        {scalarsOnly && <button className="link small" onClick={() => setRaw(!raw)}>{raw ? 'table' : 'JSON'}</button>}
      </div>
      {scalarsOnly && !raw ? (
        <div className="vector-grid">
          {value.map((v, i) => (
            <label key={i} title={labels?.[i] ? `${name}[${i}] = ${labels[i]}` : `${name}[${i}]`}>
              <span>{labels?.[i] || i}</span>
              <ScalarInput value={v} onChange={(nv) => onChange(value.map((x, k) => (k === i ? nv : x)))} />
            </label>
          ))}
        </div>
      ) : (
        <textarea className="mono" rows={Math.min(10, 2 + Math.ceil(text.length / 40))} value={text}
          onChange={(e) => setText(e.target.value)}
          onBlur={() => { try { onChange(JSON.parse(text)) } catch { setText(JSON.stringify(value)) } }} />
      )}
    </div>
  )
}

// optional: {name: {default, with: [names added together], note}} from the catalogue (blocks.optional[block]).
// Optional values that are present get an x; the missing ones can be added (with their group).
// schema: the schema node of this object; its properties that are not set can be added as well.
function ObjectEditor({ name, value, optional, schema, onChange }) {
  const opt = optional || {}
  const props = schemaProperties(schema)
  const required = new Set(schemaResolve(schema).required || [])
  const schemaMissing = Object.keys(props).filter((k) => !(k in value) && !(k in opt))
  const missing = Object.keys(opt).filter((k) => !(k in value))
  const add = (k) => {
    const next = { ...value }
    for (const n of [...(opt[k].with || []), k]) if (!(n in next) && n in opt) next[n] = opt[n].default
    onChange(next)
  }
  const drop = (k) => {   // a value goes together with the values it is needed by
    const next = { ...value }
    delete next[k]
    for (const [n, o] of Object.entries(opt)) if ((o.with || []).includes(k) && n !== k) delete next[n]
    for (const n of opt[k].with || []) if (n !== k && !Object.entries(opt).some(([m, o]) => m in next && (o.with || []).includes(n))) delete next[n]
    onChange(next)
  }
  return (
    <fieldset className="object">
      <legend className="mono">{name}</legend>
      {Object.entries(value).map(([k, v]) => (k in opt
        ? <div key={k} className="block-slot" title={opt[k].note || ''}>
            <ValueEditor name={k} value={v} schema={props[k]} onChange={(nv) => onChange({ ...value, [k]: nv })} />
            <button className="link small" title={`remove ${k} (built-in default)`} onClick={() => drop(k)}>×</button>
          </div>
        : k in props && !required.has(k)
          ? <div key={k} className="block-slot" title={schemaHelp(props[k])}>
              <ValueEditor name={k} value={v} schema={props[k]} onChange={(nv) => onChange({ ...value, [k]: nv })} />
              <button className="link small" title={`remove ${k} (default)`} onClick={() => { const next = { ...value }; delete next[k]; onChange(next) }}>×</button>
            </div>
          : <ValueEditor key={k} name={k} value={v} schema={props[k]} onChange={(nv) => onChange({ ...value, [k]: nv })} />))}
      {missing.length > 0 && (
        <select value="" onChange={(e) => e.target.value && add(e.target.value)}>
          <option value="">+ add optional value…</option>
          {missing.map((n) => <option key={n} value={n} title={opt[n].note || ''}>{n}</option>)}
        </select>
      )}
      {schemaMissing.length > 0 && (
        <select value="" onChange={(e) => e.target.value && onChange({ ...value, [e.target.value]: schemaDefault(props[e.target.value]) })}>
          <option value="">+ add option…</option>
          {schemaMissing.map((n) => <option key={n} value={n} title={schemaHelp(props[n])}>{n}</option>)}
        </select>
      )}
    </fieldset>
  )
}

// "controllers" / "filters" of a converter or plant: one group per loop or filter that is on;
// + add switches one on (default values 0), x switches it off (an absent loop is off).
function newSlot(kind, blocks, name) {
  if (kind === 'filters') return blocks.filter_style === 'wt4' ? { shape: 'low_pass', T: 0.001 } : { T: 0.001 }
  if (name === 'frequency_droop') return { type: 'P', kp: 0, ref: 0 }   // 2LC P-f droop: proportional only
  if (name === 'voltage_droop') return { type: 'P', kp: 0, ref: 0 }     // 2LC Q-V droop in the AC-voltage loop
  const n = blocks.controllers[name]
  if (!n) return true
  return { kp: 0, ki: 0, ref: n > 1 ? Array(n).fill(0) : 0 }
}

function BlockEditor({ name, value, blocks, onChange }) {
  const names = name === 'filters' ? blocks.filters : Object.keys(blocks.controllers)
  const on = value || {}
  const missing = names.filter((n) => !(n in on) || on[n] === false || on[n] === null)
  const drop = (k) => { const next = { ...on }; delete next[k]; onChange(next) }
  return (
    <fieldset className="object">
      <legend className="mono">{name}</legend>
      {Object.entries(on).map(([k, v]) => (
        <div key={k} className="block-slot">
          <ValueEditor name={k} value={v} onChange={(nv) => onChange({ ...on, [k]: nv })} />
          <button className="link small" title={`switch ${k} off`} onClick={() => drop(k)}>×</button>
        </div>
      ))}
      {missing.length > 0 && (
        <select value="" onChange={(e) => e.target.value && onChange({ ...on, [e.target.value]: newSlot(name, blocks, e.target.value) })}>
          <option value="">+ add {name === 'filters' ? 'filter' : 'loop'}…</option>
          {missing.map((n) => <option key={n} value={n}>{n}</option>)}
        </select>
      )}
    </fieldset>
  )
}

function ValueEditor({ name, value, labels, blocks, schema, onChange }) {
  if (blocks && (name === 'controllers' || (name === 'filters' && blocks.filters))) {
    return <BlockEditor name={name} value={value} blocks={blocks} onChange={onChange} />
  }
  const help = schemaHelp(schema)
  if (Array.isArray(value)) return <VectorEditor name={name} value={value} labels={labels} onChange={onChange} />
  if (value && typeof value === 'object') return <ObjectEditor name={name} value={value} optional={blocks?.optional?.[name]} schema={schema} onChange={onChange} />
  if (typeof value === 'boolean') {
    return <label className="field check" title={help}><input type="checkbox" checked={value} onChange={(e) => onChange(e.target.checked)} />{name}</label>
  }
  const choices = schemaResolve(schema).enum
  if (Array.isArray(choices) && choices.every((c) => typeof c === 'string')) {
    return (
      <label className="field" title={help}><span className="mono">{name}</span>
        <select value={value ?? ''} onChange={(e) => onChange(e.target.value)}>
          {!choices.includes(value) && <option value={value ?? ''}>{String(value ?? '')}</option>}
          {choices.map((c) => <option key={c} value={c}>{c}</option>)}
        </select>
      </label>
    )
  }
  return <label className="field" title={help}><span className="mono">{name}</span><ScalarInput value={value} onChange={onChange} /></label>
}

function RawJson({ json, onApply }) {
  const [text, setText] = useState(JSON.stringify(json, null, 2))
  const [err, setErr] = useState('')
  useEffect(() => { setText(JSON.stringify(json, null, 2)); setErr('') }, [json])
  return (
    <div>
      <textarea className="mono raw" rows={14} value={text} onChange={(e) => setText(e.target.value)} />
      {err && <div className="note warn">{err}</div>}
      <button className="btn small" onClick={() => {
        try { onApply(JSON.parse(text)); setErr('') } catch (e) { setErr(e.message) }
      }}>Apply JSON</button>
    </div>
  )
}

export default function PropertiesTab({ node, onChange, onRename, onDelete, connections, parameters }) {
  const [raw, setRaw] = useState(false)
  if (!node) {
    return <div className="tab-body"><p className="hint">Select a bus or a component on the diagram to edit it here.</p></div>
  }
  const json = node.data.json
  const isBus = node.type === 'bus'
  const info = isBus ? null : typeInfo(json.type)
  const set = (k, v) => onChange({ ...json, [k]: v })
  const remove = (k) => { const next = { ...json }; delete next[k]; onChange(next) }
  const extra = Object.keys(json).filter((k) => !FIXED.has(k))
  for (const k of ['controllers', 'filters']) {   // an empty block can still get loops / filters
    if (info?.blocks && (k === 'controllers' || info.blocks.filters) && !extra.includes(k)) extra.push(k)
  }
  const usesPins = isBus || info.pins === 'bus' || ('pins' in json)
  // options of this component type in the input schema that the component does not have yet
  const def = isBus ? null : componentSchema(json.type)
  const props = def ? def.properties || {} : {}
  const required = new Set(def?.required || [])
  const inTemplate = new Set(Object.keys(info?.template || {}))
  // keys the schema forbids for this type ("if type is X then not required [k]", e.g. 2lc control_options)
  const forbidden = new Set(def?.if?.properties?.type?.const === String(json.type).toLowerCase() ? def?.then?.not?.required || [] : [])
  const options = Object.keys(props).filter((k) => !(k in json) && !FIXED.has(k) && !NOT_OFFERED.has(k) && !extra.includes(k) && !forbidden.has(k))
  const removable = (k) => k in props && !required.has(k) && !inTemplate.has(k) && !NOT_OFFERED.has(k)

  return (
    <div className="tab-body">
      <div className="prop-head">
        {isBus ? <div className="palette-bus" /> : <Symbol type={json.type} json={json} />}
        <div>
          <div className="prop-title">{json.id}</div>
          <div className="muted">{isBus ? 'Bus' : `${info.label} · ${json.type}`}</div>
        </div>
      </div>
      {info?.notes && <p className="hint">{info.notes}</p>}

      <label className="field"><span>id</span><IdInput value={json.id} onRename={onRename} /></label>
      <label className="field"><span>location</span>
        <input value={json.location ?? ''} onChange={(e) => set('location', e.target.value)} placeholder="AC1, DC1, AC1_DC1…" /></label>
      {usesPins && <label className="field"><span>pins</span>
        <input type="number" min="1" value={json.pins ?? ''} onChange={(e) => set('pins', Number(e.target.value))} /></label>}
      <label className="field check"><input type="checkbox" checked={json.enabled !== false} onChange={(e) => (e.target.checked ? remove('enabled') : set('enabled', false))} />enabled</label>

      {!isBus && (
        <div className="connections">
          <span className="muted">Terminals:</span>
          {info.terminals.map((t) => (
            <span key={t.index} className="pill">{t.index} {t.name} → {connections[t.index] || <em>not connected</em>}</span>
          ))}
        </div>
      )}

      {!isBus && (
        <div className="row spread">
          <h4 className="group-title">Parameters</h4>
          <button className="link small" onClick={() => setRaw(!raw)}>{raw ? 'Form' : 'Edit JSON'}</button>
        </div>
      )}
      {!isBus && (raw
        ? <RawJson json={json} onApply={(next) => onChange({ ...next, id: json.id })} />
        : extra.filter((k) => !NOT_OFFERED.has(k)).map((k) => (removable(k)
          ? <div key={k} className="block-slot" title={schemaHelp(props[k])}>
              <ValueEditor name={k} value={json[k]} labels={info.vectors?.[k]} blocks={info.blocks} schema={props[k]} onChange={(v) => set(k, v)} />
              <button className="link small" title={`remove ${k} (default)`} onClick={() => remove(k)}>×</button>
            </div>
          : <ValueEditor key={k} name={k} value={json[k]} labels={info.vectors?.[k]} blocks={info.blocks} schema={props[k]} onChange={(v) => set(k, v)} />)))}
      {!isBus && !raw && options.length > 0 && (
        <select value="" aria-label="Add an option" onChange={(e) => e.target.value && set(e.target.value, schemaDefault(props[e.target.value]))}>
          <option value="">+ add option…</option>
          {options.map((n) => <option key={n} value={n} title={schemaHelp(props[n])}>{n}</option>)}
        </select>
      )}
      {!isBus && !raw && ['cable', 'overhead_line'].includes(String(json.type).toLowerCase()) && (
        <label className="field"><span title="Time-domain (DQsym) line model: lumped ladder with R′, L′ frozen at the fit frequency, or wideband (frequency-dependent series impedance, passive fit)">line model</span>
          <select value={json.line_model ?? ''} onChange={(e) => (e.target.value ? set('line_model', e.target.value) : remove('line_model'))}>
            <option value="">ladder (default)</option>
            <option value="wideband">wideband</option>
          </select>
        </label>
      )}
      {!isBus && Object.keys(parameters || {}).length > 0 && (
        <p className="hint">Named parameters you can type in any numeric field: {Object.keys(parameters).map((p) => <code key={p}>{p}</code>).reduce((a, b) => [a, ' ', b])}</p>
      )}
      <div className="row gap top">
        {!isBus && (
          <button className="btn" title="Keep this configured block in Components → My presets" onClick={() => {
            const name = window.prompt('Preset name:', `${json.type} ${json.id}`)
            if (!name) return
            if (loadPresets().some((p) => p.name === name) && !window.confirm(`Replace preset "${name}"?`)) return
            savePreset(name, json)
          }}>Save as preset</button>
        )}
        <button className="btn danger" onClick={onDelete}>Delete {isBus ? 'bus' : 'component'}</button>
      </div>
    </div>
  )
}

function IdInput({ value, onRename }) {
  const [text, setText] = useState(value)
  useEffect(() => setText(value), [value])
  return <input value={text} onChange={(e) => setText(e.target.value.replace(/\s/g, '_'))}
    onBlur={() => { if (text && text !== value && !onRename(text)) setText(value) }}
    onKeyDown={(e) => e.key === 'Enter' && e.currentTarget.blur()} />
}
