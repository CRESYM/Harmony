import { BaseEdge, Position, getSmoothStepPath, useInternalNode } from '@xyflow/react'

// Edge from a component terminal to a bus bar. It lands on the bar at the point
// closest to the terminal (not at the bar centre), from above or below, so the
// drawing reads like a single-line diagram.
export function BusEdge({ id, target, sourceX, sourceY, sourcePosition, targetX, targetY, style, selected }) {
  const bus = useInternalNode(target)
  let tx = targetX
  let ty = targetY
  let tpos = Position.Top
  if (bus) {
    const p = bus.internals.positionAbsolute
    const w = bus.measured?.width ?? bus.width ?? 160
    tx = Math.min(Math.max(sourceX, p.x + 6), p.x + w - 6)
    const below = sourceY > p.y + 4
    ty = below ? p.y + 8 : p.y
    tpos = below ? Position.Bottom : Position.Top
  }
  const [path] = getSmoothStepPath({ sourceX, sourceY, sourcePosition, targetX: tx, targetY: ty, targetPosition: tpos, borderRadius: 6, offset: 14 })
  return <BaseEdge id={id} path={path} style={{ ...style, strokeWidth: selected ? 3 : style?.strokeWidth }} />
}

export const edgeTypes = { bus: BusEdge }
