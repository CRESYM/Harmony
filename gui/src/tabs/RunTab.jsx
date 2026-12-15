import { useState } from 'react'
import { catalog, computationSchema, isConverter, parseNumberOrRef, schemaDefault, schemaHelp, schemaResolve, simulationSchema } from '../model.js'
import { api } from '../api.js'

const BOOL_FIELDS = new Set(['plot', 'plot_result', 'yeff', 'park_per_component', 'periodic_linearisation', 'periodic_operating_point', 'skip_opf', 'vsc_control', 'write_txt', 'print_info', 'include_dc', 'misocp',
  'system_check', 'ac_dq_block', 'require_passivity', 'require_phase', 'require_shifted', 'require_nr_phase',
  'require_nr_zero_outside', 'require_small_gain', 'require_dw', 'require_sector'])
const NUM_FIELDS = new Set(['dt', 't_start', 't_end', 'frequency', 'snapshot_time', 'n_keep', 'measurement_filter_hz', 'mmc_start_ramp', 'mmc_pll_release', 'mmc_precharge_voltage_V', 'coupling_order', 'output_step', 'hss_order',
  'phase_limit_deg', 'passivity_eps', 'shift_delta', 'gain_limit', 'sector_alpha', 'sector_beta'])
// OPF solvers (which of them a build has: Harmony --list-solvers)
const OPF_SOLVERS = ['gurobi', 'clarabel', 'scip', 'ipopt']
// simulation keys with their own control in the Case section
const SIM_OWN = new Set(['title', 'frequency_range', 'opf_solver'])
const TYPE_ALIASES = { y_matrx: 'y_matrix', stability_assesment: 'stability_assessment', power_flow: 'opf', dqsym: 'time_domain' }

const canon = (t) => TYPE_ALIASES[String(t).toLowerCase()] || String(t).toLowerCase()

export function defaultComputation(type, ctx) {
  const firstConv = ctx.components.find((c) => isConverter(c.type))
  if (type === 'y_matrix') return { type, ...(ctx.components[0] ? { component_id: ctx.components[0].id } : {}) }
  if (type === 'stability_assessment') {
    return firstConv ? { type, converter_id: firstConv.id, location: 'AC' } : { type, location: 'system' }
  }
  if (type === 'time_domain') {
    // first three-phase AC bus (DC and ground buses give empty or trivial waveforms)
    const outBus = ctx.buses.find((b) => /^ac/i.test(String(b.location)) && Number(b.pins) === 3) || ctx.buses.find((b) => !/^gnd/i.test(String(b.location))) || ctx.buses[0]
    // steady_state: start at the power-flow point (a zero start of a converter case needs set-point ramps)
    return { type, dt: 2e-5, t_start: 0, t_end: 0.05, frequency: 50, initial_state: 'steady_state',
      ...(outBus ? { output_bus_ids: [outBus.id] } : {}), csv_file: './files/time_domain.csv' }
  }
  if (type === 'certificate') return { type, frequency_range: { start: 1, end: 1000, points: 80 }, system_check: true }
  if (type === 'equivalent_impedance') return { type, frequency_range: { start: 1, end: 1000, points: 200 } }
  return { type }
}

function FreqRange({ value, onChange }) {
  const v = value || {}
  const set = (k, text) => {
    const next = { ...v }
    if (text === '') delete next[k]
    else next[k] = k === 'points' ? Math.max(2, Math.round(Number(text))) : Number(text)
    if (k === 'points') delete next.step
    onChange(Object.keys(next).length ? next : undefined)
  }
  return (
    <div className="freq">
      <label>from<input type="number" value={v.start ?? ''} onChange={(e) => set('start', e.target.value)} /></label>
      <label>to<input type="number" value={v.end ?? ''} onChange={(e) => set('end', e.target.value)} /></label>
      <label>points<input type="number" value={v.points ?? (v.step ? '' : '')} placeholder={v.step ? `step ${v.step}` : ''} onChange={(e) => set('points', e.target.value)} /></label>
      <span className="muted">Hz</span>
    </div>
  )
}

// Plant states by name for state events "x<k>" (Harmony --state-names through the GUI server)
function StatePicker({ ev, ctx, onPick }) {
  const [names, setNames] = useState(null)
  const [err, setErr] = useState('')
  const load = async () => {
    setErr('')
    try {
      const r = await api.stateNames(ctx.currentDoc ? ctx.currentDoc() : {})
      setNames(r.names || {})
    } catch (e) { setErr(String(e.message || e)) }
  }
  const list = names ? names[ev.component] || [] : null
  return (
    <span className="state-picker">
      {list === null
        ? <button className="link small" onClick={load} title="List the states of this plant by name">states…</button>
        : list.length === 0
          ? <span className="muted small">no named states</span>
          : (
            <select aria-label="plant state" value={/^x\d+$/.test(ev.quantity) ? ev.quantity : ''}
              onChange={(e) => e.target.value && onPick(e.target.value)}>
              <option value="">state…</option>
              {list.map((n, k) => <option key={k} value={`x${k}`}>{n}</option>)}
            </select>
          )}
      {err && <span className="muted small" title={err}> (no list: {err.slice(0, 60)})</span>}
    </span>
  )
}

function Field({ name, value, onChange, ctx, schema }) {
  if (name === 'frequency_range') {
    return <div className="field wide"><span>frequency range</span><FreqRange value={value} onChange={onChange} /></div>
  }
  if (name === 'store_history') {   // default true: unchecked writes false
    return <label className="field check"><input type="checkbox" checked={value !== false} onChange={(e) => onChange(e.target.checked ? undefined : false)} />store network history (plot, csv_file)</label>
  }
  if (BOOL_FIELDS.has(name)) {
    return <label className="field check"><input type="checkbox" checked={!!value} onChange={(e) => onChange(e.target.checked || undefined)} />{name}</label>
  }
  if (name === 'component_id') {
    return (
      <label className="field"><span>component</span>
        <select value={value ?? ''} onChange={(e) => onChange(e.target.value || undefined)}>
          <option value="">(all components)</option>
          {ctx.components.map((c) => <option key={c.id} value={c.id}>{c.id} · {c.type}</option>)}
        </select>
      </label>
    )
  }
  if (name === 'converter_id') {
    return (
      <label className="field"><span>converter</span>
        <select value={value ?? ''} onChange={(e) => onChange(e.target.value || undefined)}>
          <option value="">(none: summary only)</option>
          {ctx.components.filter((c) => isConverter(c.type)).map((c) => <option key={c.id} value={c.id}>{c.id} · {c.type}</option>)}
        </select>
      </label>
    )
  }
  if (name === 'location') {
    const locs = [...new Set([...ctx.buses.map((b) => b.location || 'AC1'), ...(value ? [value] : [])])]
    return (
      <label className="field"><span>location</span>
        <select value={value ?? ''} onChange={(e) => onChange(e.target.value || undefined)}>
          <option value="">—</option>
          {locs.map((l) => <option key={l} value={l}>{l}</option>)}
        </select>
      </label>
    )
  }
  if (name === 'plot_type' || name === 'quantity' || name === 'initial_state' || name === 'res_operating_point' || name === 'operating_point' || name === 'solver') {
    const opts = name === 'solver' ? OPF_SOLVERS : name === 'plot_type' ? ['bode', 'nyquist'] : name === 'quantity' ? ['h', 'zeq']
      : name === 'initial_state' ? ['zero', 'steady_state'] : name === 'operating_point' ? ['power_flow', 'parameters', 'opf'] : ['power_flow', 'parameters']
    return (
      <label className="field"><span>{name}</span>
        <select value={value ?? ''} onChange={(e) => onChange(e.target.value || undefined)}>
          <option value="">default</option>
          {opts.map((o) => <option key={o} value={o}>{o}</option>)}
        </select>
      </label>
    )
  }
  if (name === 'setpoint_events') {
    // steps / ramps of references during a time-domain run
    const QUANTITIES = { mmc: ['P', 'Q', 'Vdc', 'dc_droop', 'block_reset'], pv_plant: ['P', 'Q'], wt4_plant: ['P', 'Q'], wt3_plant: ['Q', 'P'], generator: ['P', 'V'], '2lc': ['P', 'Q', 'V'], ac_source: ['V'] }
    const UNIT = { P: 'W', Q: 'var', Vdc: 'V', V: 'V peak, phase' }
    const devices = ctx.components.filter((c) => QUANTITIES[String(c.type).toLowerCase()])
    const quantitiesOf = (id) => QUANTITIES[String(devices.find((d) => d.id === id)?.type).toLowerCase()] || ['P', 'Q', 'Vdc', 'V']
    const list = Array.isArray(value) ? value : []
    const upd = (i, patch) => onChange(list.map((e, j) => (j === i ? { ...e, ...patch } : e)))
    const num = (i, k, label) => (
      <input type="number" step="any" aria-label={label} title={label} value={list[i][k] ?? ''}
        onChange={(e) => upd(i, { [k]: e.target.value === '' ? 0 : Number(e.target.value) })} />
    )
    return (
      <div className="field wide cut-editor">
        <span>set-point events</span>
        <div className="cut-list">
          {list.map((ev, i) => (
            <div key={i} className="event-item">
              <div className="event-line head">
                <select value={ev.component} aria-label="component"
                  onChange={(e) => {
                    const qs = quantitiesOf(e.target.value)
                    upd(i, { component: e.target.value, quantity: qs.includes(ev.quantity) ? ev.quantity : qs[0] })
                  }}>
                  {!devices.some((d) => d.id === ev.component) && <option value={ev.component}>{ev.component}</option>}
                  {devices.map((d) => <option key={d.id} value={d.id}>{d.id}</option>)}
                </select>
                <select value={ev.quantity} onChange={(e) => upd(i, { quantity: e.target.value })} aria-label="quantity">
                  {/* a quantity outside the list (a plant state "x<k>" written in the JSON) is kept */}
                  {!quantitiesOf(ev.component).includes(ev.quantity) && <option value={ev.quantity}>{ev.quantity}</option>}
                  {quantitiesOf(ev.component).map((q) => <option key={q} value={q}>{q}</option>)}
                </select>
                {['pv_plant', 'wt3_plant', 'wt4_plant'].includes(String(devices.find((d) => d.id === ev.component)?.type).toLowerCase()) &&
                  <StatePicker ev={ev} ctx={ctx} onPick={(q) => upd(i, { quantity: q })} />}
                <button className="icon" title="Remove event" aria-label="Remove event"
                  onClick={() => onChange(list.length > 1 ? list.filter((_, j) => j !== i) : undefined)}>✕</button>
              </div>
              <div className="event-line">
                <label><span>time (s)</span>{num(i, 'time', 'time (s)')}</label>
                <label><span>new value ({UNIT[ev.quantity] || (/^x\d+$/.test(ev.quantity) ? 'state units' : '')})</span>{num(i, 'value', `new value (${UNIT[ev.quantity] || ''})`)}</label>
                <label><span>ramp (s)</span>{num(i, 'ramp', 'ramp (s), 0 = step')}</label>
                <label><span>lag (s)</span>{num(i, 'tau', 'first-order lag (s) instead of a ramp, 0 = none')}</label>
                <label title="start value; empty = the reference at the event"><span>from</span>
                  <input type="number" step="any" aria-label="from" value={ev.from ?? ''}
                    onChange={(e) => upd(i, { from: e.target.value === '' ? undefined : Number(e.target.value) })} /></label>
              </div>
            </div>
          ))}
          <button className="link small" disabled={!devices.length}
            onClick={() => onChange([...list, { component: devices[0].id, quantity: quantitiesOf(devices[0].id)[0], time: 0.5, value: 0, ramp: 0 }])}>
            + step / ramp of a reference
          </button>
          {list.length > 0 && <span className="muted small">values of the whole plant; ramp 0 = step</span>}
        </div>
      </div>
    )
  }
  if (name === 'switch_events') {
    // timed breakers: an impedance or resistor opens or closes at a time (DQsym rebuilds the network model)
    const imps = ctx.components.filter((c) => ['impedance', 'resistor', 'inductor', 'capacitor'].includes(String(c.type).toLowerCase()))
    const list = Array.isArray(value) ? value : []
    const upd = (i, patch) => onChange(list.map((e, j) => (j === i ? { ...e, ...patch } : e)))
    return (
      <div className="field wide cut-editor">
        <span>timed breakers</span>
        <div className="cut-list">
          {list.map((ev, i) => (
            <div key={i} className="event-line head">
              <select value={ev.component} aria-label="breaker element" onChange={(e) => upd(i, { component: e.target.value })}>
                {!imps.some((d) => d.id === ev.component) && <option value={ev.component}>{ev.component}</option>}
                {imps.map((d) => <option key={d.id} value={d.id}>{d.id}</option>)}
              </select>
              <label><span>time (s)</span><input type="number" step="any" aria-label="switching time (s)" value={ev.time ?? ''}
                onChange={(e) => upd(i, { time: e.target.value === '' ? 0 : Number(e.target.value) })} /></label>
              <select value={ev.closed ? 'close' : 'open'} aria-label="action" onChange={(e) => upd(i, { closed: e.target.value === 'close' })}>
                <option value="close">closes</option>
                <option value="open">opens</option>
              </select>
              <button className="icon" title="Remove breaker event" aria-label="Remove breaker event"
                onClick={() => onChange(list.length > 1 ? list.filter((_, j) => j !== i) : undefined)}>✕</button>
            </div>
          ))}
          <button className="link small" disabled={!imps.length}
            onClick={() => onChange([...list, { component: imps[0].id, time: 1.0, closed: true }])}>+ timed breaker</button>
          {list.length > 0 && <span className="muted small">the element starts in the opposite state</span>}
        </div>
      </div>
    )
  }
  if (name === 'signal_element_ids') {   // comma-separated element ids -> array
    const list = Array.isArray(value) ? value : []
    return (
      <label className="field wide"><span>signal elements (ids, comma separated)</span>
        <input value={list.join(', ')} onChange={(e) => { const v = e.target.value.split(/[,;\s]+/).filter(Boolean); onChange(v.length ? v : undefined) }} />
      </label>
    )
  }
  if (name === 'output_bus_ids' || name === 'signal_bus_ids') {
    const list = Array.isArray(value) ? value : []
    return (
      <label className="field wide"><span>{name === 'output_bus_ids' ? 'output buses' : 'signal buses'}</span>
        <select multiple value={list} onChange={(e) => { const v = [...e.target.selectedOptions].map((o) => o.value); onChange(name === 'signal_bus_ids' && !v.length ? undefined : v) }} size={Math.min(4, Math.max(2, ctx.buses.length))}>
          {ctx.buses.map((b) => <option key={b.id} value={b.id}>{b.id}</option>)}
        </select>
      </label>
    )
  }
  if (name === 'n_keep') {
    // DQsym: harmonics kept in the dq frame (0 = DC component, 1 = fundamental, ...); default 5
    return (
      <label className="field" title="Harmonics kept in DQsym (orders 0 … n_keep − 1 in the dq frame; default 5). MMC cold starts with arm saturation: 7."><span>harmonics kept (n_keep)</span>
        <input type="number" min="1" step="1" placeholder="5" value={value ?? ''}
          onChange={(e) => onChange(e.target.value === '' ? undefined : Math.max(1, Math.round(Number(e.target.value))))} />
      </label>
    )
  }
  if (NUM_FIELDS.has(name)) {
    return (
      <label className="field"><span>{name}</span>
        <input type="number" step="any" value={value ?? ''} onChange={(e) => onChange(e.target.value === '' ? undefined : Number(e.target.value))} />
      </label>
    )
  }
  return <SchemaField name={name} value={value} schema={schema} onChange={onChange} />
}

// A field typed by its schema node: checkbox, number, choice, list (JSON) or text.
function SchemaField({ name, value, schema, onChange }) {
  const n = schemaResolve(schema)
  const help = n.description || ''
  const type = Array.isArray(n.type) ? n.type[0] : n.type
  if (type === 'boolean' || typeof value === 'boolean') {
    return <label className="field check" title={help}><input type="checkbox" checked={!!value} onChange={(e) => onChange(e.target.checked)} />{name}</label>
  }
  if (Array.isArray(n.enum) && n.enum.every((c) => typeof c === 'string')) {
    return (
      <label className="field" title={help}><span>{name}</span>
        <select value={value ?? ''} onChange={(e) => onChange(e.target.value || undefined)}>
          <option value="">default</option>
          {n.enum.map((c) => <option key={c} value={c}>{c}</option>)}
        </select>
      </label>
    )
  }
  if (type === 'number' || type === 'integer' || typeof value === 'number') {
    return (
      <label className="field" title={help}><span>{name}</span>
        <input type="number" step={type === 'integer' ? 1 : 'any'} value={value ?? ''}
          onChange={(e) => onChange(e.target.value === '' ? undefined : Number(e.target.value))} />
      </label>
    )
  }
  if (type === 'array' || type === 'object' || (value && typeof value === 'object')) return <JsonField name={name} value={value} help={help} onChange={onChange} />
  return (
    <label className="field" title={help}><span>{name}</span>
      <input value={value ?? ''} onChange={(e) => onChange(e.target.value || undefined)} />
    </label>
  )
}

function JsonField({ name, value, help, onChange }) {
  const [text, setText] = useState(JSON.stringify(value ?? null))
  const [bad, setBad] = useState(false)
  return (
    <label className="field wide" title={help}><span>{name}</span>
      <input className={`mono${bad ? ' invalid' : ''}`} value={text} onChange={(e) => setText(e.target.value)}
        onBlur={() => { try { onChange(JSON.parse(text)); setBad(false) } catch { setBad(true) } }} />
    </label>
  )
}

// "+ add option…": the keys of a schema object that are not set yet
function AddOption({ props, present, onAdd }) {
  const missing = Object.keys(props).filter((k) => !present.includes(k))
  if (!missing.length) return null
  return (
    <select value="" aria-label="Add an option" onChange={(e) => e.target.value && onAdd(e.target.value, schemaDefault(props[e.target.value]))}>
      <option value="">+ add option…</option>
      {missing.map((k) => <option key={k} value={k} title={schemaHelp(props[k])}>{k}</option>)}
    </select>
  )
}

function parseValues(text) {
  return text.split(/[,;\s]+/).map((t) => t.trim()).filter(Boolean).map(Number).filter(Number.isFinite)
}

function SweepPanel({ params, onSweep, busy, nChecked }) {
  const names = Object.keys(params)
  const [parameter, setParameter] = useState(names[0] || '')
  const [custom, setCustom] = useState('')
  const [mode, setMode] = useState('list')
  const [list, setList] = useState('')
  const [range, setRange] = useState({ from: '', to: '', n: 5, log: false })
  const chosen = parameter || names[0] || '__custom'
  const param = chosen === '__custom' ? custom.trim() : chosen
  let values = []
  if (mode === 'list') values = parseValues(list)
  else {
    const a = Number(range.from); const b = Number(range.to); const n = Math.max(2, Math.min(50, Math.round(Number(range.n) || 2)))
    if (Number.isFinite(a) && Number.isFinite(b) && range.from !== '' && range.to !== '') {
      values = Array.from({ length: n }, (_, i) => {
        const t = i / (n - 1)
        const v = range.log && a > 0 && b > 0 ? a * (b / a) ** t : a + t * (b - a)
        return Number(v.toPrecision(6))
      })
    }
  }
  const valid = param && values.length >= 2 && values.length <= 50 && (param.startsWith('/') || !/\s/.test(param))
  return (
    <section className="sweep">
      <h4 className="group-title">Parameter sweep</h4>
      <label className="field"><span>parameter</span>
        <select value={chosen} onChange={(e) => setParameter(e.target.value)}>
          {names.map((n) => <option key={n} value={n}>{n} = {params[n]}</option>)}
          <option value="__custom">JSON pointer…</option>
        </select>
      </label>
      {chosen === '__custom' && (
        <label className="field"><span>pointer</span>
          <input placeholder="/components/0/values/0" value={custom} onChange={(e) => setCustom(e.target.value)} /></label>
      )}
      <div className="seg sweep-mode">
        <button className={mode === 'list' ? 'on' : ''} onClick={() => setMode('list')}>List</button>
        <button className={mode === 'range' ? 'on' : ''} onClick={() => setMode('range')}>Range</button>
      </div>
      {mode === 'list'
        ? <label className="field"><span>values</span><input placeholder="5, 10, 20" value={list} onChange={(e) => setList(e.target.value)} /></label>
        : (
          <div className="freq">
            <label>from<input type="number" step="any" value={range.from} onChange={(e) => setRange({ ...range, from: e.target.value })} /></label>
            <label>to<input type="number" step="any" value={range.to} onChange={(e) => setRange({ ...range, to: e.target.value })} /></label>
            <label>n<input type="number" min="2" max="50" value={range.n} onChange={(e) => setRange({ ...range, n: e.target.value })} /></label>
            <label className="check small"><input type="checkbox" checked={range.log} onChange={(e) => setRange({ ...range, log: e.target.checked })} />log</label>
          </div>
        )}
      {values.length > 0 && <div className="hint">{values.length} runs: {values.slice(0, 8).join(', ')}{values.length > 8 ? ', …' : ''}</div>}
      <button className="btn" disabled={busy || !valid || !nChecked} onClick={() => onSweep({ parameter: param, values })}>
        ▶ Sweep {values.length || ''} runs × {nChecked} computation(s)
      </button>
      {!names.length && <div className="hint">Add a named parameter above (and use it in a component field), or sweep any field with a JSON pointer.</div>}
    </section>
  )
}

/** Where to cut for stability_assessment: one device port (AC / DC), a whole device, the whole
 *  system, or several device ports at once ("cuts"). */
function CutEditor({ calc, ctx, onChange }) {
  const devices = ctx.components.filter((c) => isConverter(c.type))
  const first = devices[0]?.id || ''
  const loc = String(calc.location || '').toLowerCase()
  const mode = calc.cuts ? 'cuts' : loc === 'system' ? 'system' : loc === 'device' || loc === 'all' ? 'device'
    : loc.startsWith('dc') ? 'DC' : 'AC'
  const setMode = (m) => {
    const next = { ...calc }
    delete next.cuts; delete next.name
    if (m === 'cuts') {
      delete next.location; delete next.converter_id
      next.name = 'cut'
      next.cuts = [{ device: calc.converter_id || first, port: 'AC' }]
    }
    else if (m === 'system') { delete next.converter_id; next.location = 'system' }
    else { next.converter_id = calc.converter_id || first; next.location = m }
    onChange(next)
  }
  const setCut = (i, k, v) => onChange({ ...calc, cuts: calc.cuts.map((c, j) => (j === i ? { ...c, [k]: v } : c)) })
  const ports = (id) => {
    const t = String(devices.find((d) => d.id === id)?.type || '').toLowerCase()
    return ['mmc', '2lc'].includes(t) ? ['AC', 'DC', 'ALL'] : ['AC']
  }
  return (
    <div className="field wide cut-editor">
      <span>cut</span>
      <div className="seg">
        {[['AC', 'AC port'], ['DC', 'DC port'], ['device', 'whole device'], ['system', 'whole system'], ['cuts', 'several ports']]
          .map(([m, label]) => <button key={m} className={mode === m ? 'on' : ''} onClick={() => setMode(m)}>{label}</button>)}
      </div>
      {['AC', 'DC', 'device'].includes(mode) && (
        <label className="field"><span>device</span>
          <select value={calc.converter_id ?? ''} onChange={(e) => onChange({ ...calc, converter_id: e.target.value })}>
            {devices.map((c) => <option key={c.id} value={c.id}>{c.id} · {c.type}</option>)}
          </select>
        </label>
      )}
      {mode === 'cuts' && (
        <div className="cut-list">
          <label className="field"><span>name</span>
            <input value={calc.name ?? ''} onChange={(e) => onChange({ ...calc, name: e.target.value || 'cut' })} /></label>
          {calc.cuts.map((c, i) => (
            <div key={i} className="row gap">
              <select value={c.device} onChange={(e) => setCut(i, 'device', e.target.value)} aria-label="device">
                {devices.map((d) => <option key={d.id} value={d.id}>{d.id}</option>)}
              </select>
              <select value={c.port || 'ALL'} onChange={(e) => setCut(i, 'port', e.target.value)} aria-label="port">
                {ports(c.device).map((p) => <option key={p} value={p}>{p}</option>)}
              </select>
              <button className="icon" title="Remove this port" disabled={calc.cuts.length < 2}
                onClick={() => onChange({ ...calc, cuts: calc.cuts.filter((_, j) => j !== i) })}>✕</button>
            </div>
          ))}
          <button className="btn small" onClick={() => onChange({ ...calc, cuts: [...calc.cuts, { device: first, port: 'AC' }] })}>+ port</button>
        </div>
      )}
      <div className="hint">
        {mode === 'system' ? 'Generalized Nyquist of the whole system: every device at every port against the passive network.'
          : mode === 'cuts' ? 'All listed ports are cut at once; the cut must separate the system (otherwise Harmony names the loop).'
          : mode === 'device' ? 'The device at all its ports (AC and DC) against the rest of the system; exact also in meshed AC/DC grids.'
          : 'One port of the device; the other port stays closed through the real system. If a loop bypasses the cut, use whole device or several ports.'}
      </div>
    </div>
  )
}

function ComputationRow({ calc, index, checked, onCheck, onChange, onRemove, onRun, ctx, busy }) {
  const [open, setOpen] = useState(false)
  const type = canon(calc.type)
  const meta = catalog.computation_types[type] || { label: calc.type, fields: [] }
  const fields = [...new Set([...meta.fields, ...Object.keys(calc).filter((k) => k !== 'type')])]
  const props = computationSchema(type).properties || {}
  const summary = calc.component_id || calc.converter_id || calc.case_name
    || (calc.cuts ? `${calc.name || 'cut'} (${calc.cuts.length} ports)` : '') || (String(calc.location).toLowerCase() === 'system' ? 'whole system' : '')
  const set = (k, v) => {
    const next = { ...calc }
    if (v === undefined || v === '' || (Array.isArray(v) && !v.length)) delete next[k]
    else next[k] = v
    onChange(next)
  }
  return (
    <div className={`calc ${open ? 'open' : ''}`}>
      <div className="calc-head">
        <input type="checkbox" checked={checked} onChange={(e) => onCheck(e.target.checked)} aria-label="Include in Run" />
        <button className="calc-title" onClick={() => setOpen(!open)}>
          <span className="calc-index">{index + 1}</span>{meta.label}{summary && <span className="muted"> · {summary}</span>}
        </button>
        <button className="icon" title="Run only this computation" disabled={busy} onClick={onRun}>▶</button>
        <button className="icon" title="Remove" onClick={onRemove}>✕</button>
      </div>
      {open && (
        <div className="calc-body">
          {type === 'stability_assessment' && <CutEditor calc={calc} ctx={ctx} onChange={onChange} />}
          {fields.filter((f) => !(type === 'stability_assessment' && ['converter_id', 'location', 'cuts', 'name'].includes(f)))
            .map((f) => <Field key={f} name={f} value={calc[f]} ctx={ctx} schema={props[f]} onChange={(v) => set(f, v)} />)}
          <AddOption props={Object.fromEntries(Object.entries(props).filter(([k]) => k !== 'type'))}
            present={[...fields, ...(type === 'stability_assessment' ? ['converter_id', 'location', 'cuts', 'name'] : [])]}
            onAdd={(k, v) => onChange({ ...calc, [k]: v })} />
          {meta.outputs && <div className="hint">Writes {meta.outputs}</div>}
        </div>
      )}
    </div>
  )
}

export default function RunTab({ meta, setMeta, ctx, onRun, onSweep, busy, checked, setChecked, onValidate, validation }) {
  const [newType, setNewType] = useState('y_matrix')
  const sim = meta.simulation || {}
  const params = meta.parameters || {}
  const calcs = meta.computations || []
  const setSim = (k, v) => setMeta({ ...meta, simulation: { ...sim, [k]: v } })
  const setCalcs = (list) => setMeta({ ...meta, computations: list })
  const [pName, setPName] = useState('')

  const runSelection = (indices) => onRun(indices)

  return (
    <div className="tab-body">
      <section>
        <h4 className="group-title">Case</h4>
        <label className="field wide"><span>title</span><input value={sim.title || ''} onChange={(e) => setSim('title', e.target.value)} /></label>
        <div className="field wide"><span>frequency range (default for sweeps)</span>
          <FreqRange value={sim.frequency_range} onChange={(v) => setSim('frequency_range', v)} /></div>
        <label className="field" title="Solver of every OPF of this case (also the OPF before a stability study). default = the first solver of the build that can solve the model: clarabel, ipopt, gurobi, scip. A MISOCP needs clarabel, gurobi or scip. Gurobi is used when it is installed (loaded at run time).">
          <span>OPF solver</span>
          <select value={sim.opf_solver ?? ''}
            onChange={(e) => { const { opf_solver, ...rest } = sim; setMeta({ ...meta, simulation: e.target.value ? { ...rest, opf_solver: e.target.value } : rest }) }}>
            <option value="">default</option>
            {OPF_SOLVERS.map((o) => <option key={o} value={o}>{o}</option>)}
          </select>
        </label>
        {Object.keys(sim).filter((k) => !SIM_OWN.has(k)).map((k) => (
          <div key={k} className="block-slot">
            <SchemaField name={k} value={sim[k]} schema={simulationSchema.properties?.[k]} onChange={(v) => setSim(k, v)} />
            <button className="link small" title={`remove ${k} (default)`} onClick={() => { const { [k]: _, ...rest } = sim; setMeta({ ...meta, simulation: rest }) }}>×</button>
          </div>
        ))}
        <AddOption props={Object.fromEntries(Object.entries(simulationSchema.properties || {}).filter(([k]) => !SIM_OWN.has(k)))}
          present={Object.keys(sim)} onAdd={(k, v) => setSim(k, v)} />
      </section>

      <section>
        <h4 className="group-title">Parameters <span className="muted">(referenced by name in fields)</span></h4>
        <table className="params">
          <tbody>
            {Object.entries(params).map(([k, v]) => (
              <tr key={k}>
                <td className="mono">{k}</td>
                <td><input type="number" step="any" value={v} onChange={(e) => setMeta({ ...meta, parameters: { ...params, [k]: Number(e.target.value) } })} /></td>
                <td><button className="icon" title="Remove parameter" onClick={() => { const p = { ...params }; delete p[k]; setMeta({ ...meta, parameters: p }) }}>✕</button></td>
              </tr>
            ))}
            <tr>
              <td><input placeholder="name" value={pName} onChange={(e) => setPName(e.target.value.replace(/\s/g, ''))} /></td>
              <td colSpan={2}><button className="btn small" disabled={!pName || pName in params || typeof parseNumberOrRef(pName) === 'number'}
                onClick={() => { setMeta({ ...meta, parameters: { ...params, [pName]: 0 } }); setPName('') }}>Add parameter</button></td>
            </tr>
          </tbody>
        </table>
      </section>

      <section>
        <h4 className="group-title">Computations</h4>
        {calcs.length === 0 && <div className="muted">No computations yet. Add one below.</div>}
        {calcs.map((c, i) => (
          <ComputationRow key={i} calc={c} index={i} ctx={ctx} busy={busy}
            checked={checked[i] !== false}
            onCheck={(v) => { const next = [...checked]; next[i] = v; setChecked(next) }}
            onChange={(next) => setCalcs(calcs.map((x, k) => (k === i ? next : x)))}
            onRemove={() => { setCalcs(calcs.filter((_, k) => k !== i)); setChecked(checked.filter((_, k) => k !== i)) }}
            onRun={() => runSelection([i])} />
        ))}
        <div className="row gap">
          <select value={newType} onChange={(e) => setNewType(e.target.value)} aria-label="Computation type">
            {Object.entries(catalog.computation_types).map(([k, v]) => <option key={k} value={k}>{v.label}</option>)}
          </select>
          <button className="btn" onClick={() => { setCalcs([...calcs, defaultComputation(newType, ctx)]); setChecked([...checked, true]) }}>Add</button>
        </div>
      </section>

      <SweepPanel params={params} busy={busy} nChecked={calcs.filter((_, i) => checked[i] !== false).length}
        onSweep={(sw) => onSweep(sw, calcs.map((_, i) => i).filter((i) => checked[i] !== false))} />

      <div className="run-bar">
        <button className="btn" onClick={onValidate} disabled={busy}>Validate</button>
        <button className="btn primary" disabled={busy || !calcs.length}
          onClick={() => runSelection(calcs.map((_, i) => i).filter((i) => checked[i] !== false))}>
          {busy ? 'Running…' : `▶ Run ${calcs.filter((_, i) => checked[i] !== false).length} computation(s)`}
        </button>
      </div>
      {validation && <div className={`note ${validation.ok ? 'ok' : 'warn'}`}><pre>{validation.message}</pre></div>}
    </div>
  )
}
