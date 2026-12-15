// Single-line-diagram style symbols for Harmony component types (64 x 40 box).
const S = { fill: 'none', stroke: 'currentColor', strokeWidth: 1.8, strokeLinecap: 'round', strokeLinejoin: 'round' }

function Resistor() {
  return <g {...S}><path d="M2 20h12l3-6 5 12 5-12 5 12 5-12 5 12 3-6h17" /></g>
}
function Inductor() {
  return <g {...S}><path d="M2 20h12" /><path d="M14 20a4.5 4.5 0 0 1 9 0a4.5 4.5 0 0 1 9 0a4.5 4.5 0 0 1 9 0a4.5 4.5 0 0 1 9 0" /><path d="M50 20h12" /></g>
}
function Capacitor() {
  return <g {...S}><path d="M2 20h26M36 20h26M28 9v22M36 9v22" /></g>
}
function Impedance({ text = 'Z' }) {
  return <g {...S}><path d="M2 20h14M48 20h14" /><rect x="16" y="11" width="32" height="18" rx="2" />
    <text x="32" y="24.5" textAnchor="middle" fontSize="11" fill="currentColor" stroke="none">{text}</text></g>
}
function Switch({ closed = true }) {
  return <g {...S}><path d="M2 20h18M44 20h18" /><circle cx="20" cy="20" r="2" /><circle cx="44" cy="20" r="2" />
    {closed ? <path d="M22 20h20" /> : <path d="M22 19l18-9" />}</g>
}
function Line() {
  return <g {...S}><path d="M2 20h60" /><path d="M14 13v14M50 13v14" strokeWidth="1.2" /></g>
}
function PiLine() {
  // series branch with a capacitor to ground at each end
  return <g {...S}><path d="M2 20h60" /><path d="M14 20v6M50 20v6M9 26h10M9 30h10M45 26h10M45 30h10M14 30v5M50 30v5" strokeWidth="1.2" /></g>
}
function Cable() {
  return <g {...S}><path d="M2 20h60" /><ellipse cx="32" cy="20" rx="8" ry="8" /><circle cx="32" cy="20" r="3" /></g>
}
function Ohl() {
  return <g {...S}><path d="M2 20h60" /><path d="M24 34l8-26 8 26M27 24h10M25.5 29h13" strokeWidth="1.3" /></g>
}
function Transformer() {
  return <g {...S}><path d="M2 20h14M48 20h14" /><circle cx="26" cy="20" r="10" /><circle cx="38" cy="20" r="10" /></g>
}
function Source() {
  return <g {...S}><path d="M32 2v8" /><circle cx="32" cy="22" r="12" /><path d="M25 22c2.5-6 4.5-6 7 0s4.5 6 7 0" /></g>
}
function DcSource() {
  return <g {...S}><path d="M2 20h18M44 20h18" /><circle cx="32" cy="20" r="12" />
    <path d="M26 16h4M28 14v4M34 24h4" strokeWidth="1.4" /></g>
}
function Generator() {
  return <g {...S}><path d="M32 2v8" /><circle cx="32" cy="22" r="12" />
    <text x="32" y="26.5" textAnchor="middle" fontSize="12" fill="currentColor" stroke="none">G</text></g>
}
function Load() {
  return <g {...S}><path d="M32 2v12" /><path d="M24 14h16l-8 14z" fill="currentColor" fillOpacity="0.12" /></g>
}
function Mmc() {
  return <g {...S}><path d="M2 20h10M52 20h10" /><rect x="12" y="6" width="40" height="28" rx="2" /><path d="M12 34L52 6" strokeWidth="1.2" />
    <path d="M16 15c2-4 3.5-4 5.5 0s3.5 4 5.5 0" strokeWidth="1.3" /><path d="M37 27h11M37 30.5h11" strokeWidth="1.3" /></g>
}
function Pv() {
  return <g {...S}><path d="M32 2v6" /><rect x="16" y="8" width="32" height="24" rx="1.5" />
    <path d="M16 16h32M16 24h32M26.7 8v24M37.3 8v24" strokeWidth="1" /></g>
}
function Wind() {
  return <g {...S}><path d="M32 2v6" /><circle cx="32" cy="20" r="2.2" /><path d="M32 18V8M33.8 21.2l8.7 5M30.2 21.2l-8.7 5" /><path d="M32 22v16" strokeWidth="1.2" /></g>
}
function Generic({ type }) {
  return <g {...S}><path d="M2 20h14M48 20h14" /><rect x="16" y="9" width="32" height="22" rx="3" />
    <text x="32" y="24" textAnchor="middle" fontSize="8" fill="currentColor" stroke="none">{String(type).slice(0, 7)}</text></g>
}

export function Symbol({ type, json }) {
  const t = String(type || '').toLowerCase()
  let body
  if (t === 'resistor') body = <Resistor />
  else if (t === 'inductor') body = <Inductor />
  else if (t === 'capacitor') body = <Capacitor />
  else if (t === 'impedance') body = <Impedance />
  else if (t === 'admittance') body = <Impedance text="Y" />
  else if (t === 'switch') body = <Switch closed={json?.closed !== false} />
  else if (t === 'transmission_line') body = <Line />
  else if (t === 'pi_line') body = <PiLine />
  else if (t === 'cable') body = <Cable />
  else if (t === 'overhead_line') body = <Ohl />
  else if (t.startsWith('transformer')) body = <Transformer />
  else if (t === 'ac_source') body = <Source />
  else if (t === 'dc_source') body = <DcSource />
  else if (t === 'generator') body = <Generator />
  else if (t === 'load' || t === 'load_pq') body = <Load />
  else if (t === 'mmc' || t === '2lc') body = <Mmc />
  else if (t === 'pv_plant') body = <Pv />
  else if (t === 'wt4_plant' || t === 'wt3_plant') body = <Wind />
  else body = <Generic type={t} />
  return (
    <svg className="symbol" viewBox="0 0 64 40" width="64" height="40" aria-hidden="true">{body}</svg>
  )
}

/** Does the symbol draw its terminal at the top (shunt devices)? */
export function isShuntSymbol(type) {
  const t = String(type || '').toLowerCase()
  return ['ac_source', 'generator', 'load', 'load_pq', 'pv_plant', 'wt4_plant', 'wt3_plant'].includes(t)
}
