import { useState } from 'react'
import { getNodesBounds, getViewportForBounds } from '@xyflow/react'

// Export the network diagram as PNG (300 dpi at the chosen width) or SVG.
export default function DiagramExport({ nodes, title }) {
  const [open, setOpen] = useState(false)
  const [busy, setBusy] = useState(false)
  const run = async (format, widthIn) => {
    if (!nodes.length) return
    setBusy(true)
    // Figures for papers are always exported in the light theme.
    const root = document.documentElement
    const theme = root.dataset.theme
    root.dataset.theme = 'light'
    await new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r)))
    try {
      const { toPng, toSvg } = await import('html-to-image')
      const bounds = getNodesBounds(nodes)
      const pad = 40
      const w = Math.round(bounds.width + 2 * pad)
      const h = Math.round(bounds.height + 2 * pad)
      const vp = getViewportForBounds(bounds, w, h, 0.1, 4, pad / Math.max(w, h))
      const el = document.querySelector('.react-flow__viewport')
      const scale = format === 'png' ? Math.max(1, (widthIn * 300) / w) : 1
      const opts = {
        backgroundColor: '#ffffff', width: w, height: h, pixelRatio: scale,
        style: { width: `${w}px`, height: `${h}px`, transform: `translate(${vp.x}px, ${vp.y}px) scale(${vp.zoom})` },
        filter: (node) => !(node.classList && (node.classList.contains('react-flow__resize-control') || node.classList.contains('react-flow__handle'))),
      }
      const url = format === 'png' ? await toPng(el, opts) : await toSvg(el, opts)
      const a = document.createElement('a')
      a.href = url
      a.download = `${title}_diagram.${format}`
      a.click()
      setOpen(false)
    } catch (e) {
      alert(`Diagram export failed: ${e.message}`)
    } finally {
      root.dataset.theme = theme
      setBusy(false)
    }
  }
  return (
    <span className="export">
      <button className="btn ghost" onClick={() => setOpen(!open)} disabled={!nodes.length}>Export diagram</button>
      {open && (
        <div className="export-pop right">
          <button className="btn small" disabled={busy} onClick={() => run('png', 3.5)}>PNG · single column (300 dpi)</button>
          <button className="btn small" disabled={busy} onClick={() => run('png', 7.16)}>PNG · double column (300 dpi)</button>
          <button className="btn small" disabled={busy} onClick={() => run('svg', 0)}>SVG</button>
        </div>
      )}
    </span>
  )
}
