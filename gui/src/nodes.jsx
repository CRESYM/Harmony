import { Handle, NodeResizer, Position } from '@xyflow/react'
import { Symbol, isShuntSymbol } from './symbols.jsx'
import { areaColor, terminalsOf } from './model.js'

export function BusNode({ data, selected }) {
  const bus = data.json
  const color = areaColor(bus.location)
  return (
    <div className={`bus-node ${selected ? 'selected' : ''} ${bus.enabled === false ? 'disabled' : ''}`}
      style={{ '--area': color }}>
      <NodeResizer isVisible={selected} minWidth={70} minHeight={8} maxHeight={8}
        handleClassName="bus-resize" lineClassName="bus-resize-line" />
      <Handle type="source" position={Position.Top} id="b" className="bus-handle" />
      <div className="bus-bar" />
      <div className="bus-label">
        <span className="bus-id">{bus.id}</span>
        <span className="bus-meta">{bus.location} · {bus.pins}p</span>
      </div>
    </div>
  )
}

export function ComponentNode({ data, selected }) {
  const comp = data.json
  const count = Math.max(terminalsOf(comp.type).length, data.usedTerminals || 0)
  const shunt = isShuntSymbol(comp.type)
  const isMmc = ['mmc', '2lc'].includes(String(comp.type).toLowerCase())
  const pos1 = shunt ? Position.Top : Position.Left
  const pos2 = shunt ? Position.Bottom : Position.Right
  return (
    <div className={`comp-node ${shunt ? 'shunt' : ''} ${selected ? 'selected' : ''} ${comp.enabled === false ? 'disabled' : ''}`}
      style={{ '--area': areaColor(comp.location) }} title={`${comp.id} (${comp.type})`}>
      <Handle type="source" position={pos1} id="t1" className="term-handle" />
      {count >= 2 && <Handle type="source" position={pos2} id="t2" className="term-handle" />}
      {isMmc && <span className="term-tag left">AC</span>}
      {isMmc && <span className="term-tag right">DC</span>}
      <Symbol type={comp.type} json={comp} />
      <div className="comp-label">{comp.id}</div>
      {data.badge && <NodeBadges badge={data.badge} />}
    </div>
  )
}

const VERDICT = { stable: ['ok', '✓', 'stable'], marginal: ['warn', '!', 'marginal'], unstable: ['bad', '✕', 'unstable'] }

function NodeBadges({ badge }) {
  const v = VERDICT[badge.verdict]
  return (
    <div className="node-badges">
      {v && <span className={`verdict small ${v[0]}`} title={badge.reason}><b>{v[1]}</b> {v[2]}</span>}
      {badge.gate && (
        <span className={`verdict small ${badge.gate === 'allow' ? 'ok' : 'bad'}`} title={badge.gateReason}>
          <b>{badge.gate === 'allow' ? '✓' : '✕'}</b> cert
        </span>
      )}
    </div>
  )
}

export const nodeTypes = { bus: BusNode, component: ComponentNode }
