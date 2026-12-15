// Figure export for papers: PNG (300/600 dpi), SVG, PDF at IEEE column widths.
const PX_PER_IN = 96

export const WIDTHS = [
  { key: 'single', label: 'IEEE single column (3.5 in)', inches: 3.5 },
  { key: 'double', label: 'IEEE double column (7.16 in)', inches: 7.16 },
  { key: 'slide', label: 'Slide 16:9 (10 in)', inches: 10 },
]

const STYLE_PROPS = ['fill', 'stroke', 'stroke-width', 'stroke-dasharray', 'stroke-linejoin', 'stroke-linecap',
  'font-size', 'font-family', 'font-weight', 'opacity', 'text-anchor', 'dominant-baseline']

function inlineStyles(src, dst, serif) {
  const cs = getComputedStyle(src)
  for (const prop of STYLE_PROPS) {
    const v = cs.getPropertyValue(prop)
    if (v && v !== 'normal' && v !== 'auto') dst.setAttribute(prop, v)
  }
  if (serif && src.tagName === 'text') dst.setAttribute('font-family', 'Times New Roman, Times, serif')
  const sk = src.children; const dk = dst.children
  for (let i = 0; i < sk.length; i++) inlineStyles(sk[i], dk[i], serif)
}

/** Stack chart SVGs vertically into one standalone SVG (styles inlined). */
export function composeSvg(svgs, { serif = false, title = '' } = {}) {
  const NS = 'http://www.w3.org/2000/svg'
  const width = Math.max(...svgs.map((s) => s.width.baseVal.value))
  const titleH = title ? 22 : 0
  let y = titleH
  const out = document.createElementNS(NS, 'svg')
  out.setAttribute('xmlns', NS)
  const bg = document.createElementNS(NS, 'rect')
  bg.setAttribute('width', '100%'); bg.setAttribute('height', '100%'); bg.setAttribute('fill', '#ffffff')
  out.appendChild(bg)
  if (title) {
    const t = document.createElementNS(NS, 'text')
    t.textContent = title
    t.setAttribute('x', String(width / 2)); t.setAttribute('y', '15'); t.setAttribute('text-anchor', 'middle')
    t.setAttribute('font-size', '12'); t.setAttribute('font-family', serif ? 'Times New Roman, Times, serif' : 'Helvetica, Arial, sans-serif')
    out.appendChild(t)
  }
  for (const svg of svgs) {
    const clone = svg.cloneNode(true)
    inlineStyles(svg, clone, serif)
    const g = document.createElementNS(NS, 'g')
    g.setAttribute('transform', `translate(0 ${y})`)
    while (clone.firstChild) g.appendChild(clone.firstChild)
    out.appendChild(g)
    y += svg.height.baseVal.value + 6
  }
  out.setAttribute('viewBox', `0 0 ${width} ${y}`)
  out.setAttribute('width', String(width)); out.setAttribute('height', String(y))
  return { svg: out, width, height: y }
}

function download(blob, filename) {
  const a = document.createElement('a')
  a.href = URL.createObjectURL(blob)
  a.download = filename
  document.body.appendChild(a); a.click(); a.remove()
  setTimeout(() => URL.revokeObjectURL(a.href), 2000)
}

/**
 * Export chart SVGs. format: 'png' | 'svg' | 'pdf'; widthIn: physical width in inches;
 * dpi: raster resolution for PNG. The figure keeps the on-screen aspect ratio.
 */
export async function exportCharts(svgs, { format = 'png', widthIn = 3.5, dpi = 300, serif = false, title = '', filename = 'figure' } = {}) {
  if (!svgs.length) return
  const { svg, width, height } = composeSvg(svgs, { serif, title })
  const heightIn = widthIn * (height / width)
  if (format === 'svg') {
    svg.setAttribute('width', `${widthIn}in`); svg.setAttribute('height', `${heightIn.toFixed(3)}in`)
    download(new Blob([new XMLSerializer().serializeToString(svg)], { type: 'image/svg+xml' }), `${filename}.svg`)
    return
  }
  if (format === 'pdf') {
    const [{ jsPDF }, { svg2pdf }] = await Promise.all([import('jspdf'), import('svg2pdf.js')])
    const pdf = new jsPDF({ unit: 'in', format: [widthIn, heightIn], orientation: widthIn > heightIn ? 'landscape' : 'portrait' })
    document.body.appendChild(svg)       // svg2pdf needs the element in the DOM
    try {
      await svg2pdf(svg, pdf, { x: 0, y: 0, width: widthIn, height: heightIn })
    } finally {
      svg.remove()
    }
    pdf.save(`${filename}.pdf`)
    return
  }
  const pxW = Math.round(widthIn * dpi)
  const pxH = Math.round(heightIn * dpi)
  const url = URL.createObjectURL(new Blob([new XMLSerializer().serializeToString(svg)], { type: 'image/svg+xml' }))
  const img = new Image()
  await new Promise((resolve, reject) => { img.onload = resolve; img.onerror = reject; img.src = url })
  const canvas = document.createElement('canvas')
  canvas.width = pxW; canvas.height = pxH
  const ctx = canvas.getContext('2d')
  ctx.fillStyle = '#fff'; ctx.fillRect(0, 0, pxW, pxH)
  ctx.drawImage(img, 0, 0, pxW, pxH)
  URL.revokeObjectURL(url)
  const blob = await new Promise((r) => canvas.toBlob(r, 'image/png'))
  download(await withPngDpi(blob, dpi), `${filename}.png`)
}

/** Add a pHYs chunk so the PNG opens at the right physical size. */
async function withPngDpi(blob, dpi) {
  const buf = new Uint8Array(await blob.arrayBuffer())
  const ppm = Math.round(dpi / 0.0254)
  const chunk = new Uint8Array(21)
  const dv = new DataView(chunk.buffer)
  dv.setUint32(0, 9)
  chunk.set([0x70, 0x48, 0x59, 0x73], 4)        // "pHYs"
  dv.setUint32(8, ppm); dv.setUint32(12, ppm); chunk[16] = 1
  dv.setUint32(17, crc32(chunk.subarray(4, 17)))
  const out = new Uint8Array(buf.length + 21)
  out.set(buf.subarray(0, 33), 0)                // signature + IHDR
  out.set(chunk, 33)
  out.set(buf.subarray(33), 54)
  return new Blob([out], { type: 'image/png' })
}

let CRC_TABLE
function crc32(bytes) {
  if (!CRC_TABLE) {
    CRC_TABLE = new Uint32Array(256)
    for (let n = 0; n < 256; n++) {
      let c = n
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1
      CRC_TABLE[n] = c >>> 0
    }
  }
  let c = 0xffffffff
  for (const b of bytes) c = CRC_TABLE[(c ^ b) & 0xff] ^ (c >>> 8)
  return (c ^ 0xffffffff) >>> 0
}

export { download }
