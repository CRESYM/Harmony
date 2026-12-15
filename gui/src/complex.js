/** Parse "re+1i*(im)" (Harmony), "(a+bj)" / "a+bj" (Python) or a plain number. */
export function parseComplex(text) {
  const t = String(text).trim()
  const k = t.indexOf('+1i*(')
  if (k >= 0) return { re: Number(t.slice(0, k)), im: Number(t.slice(k + 5, -1)) }
  const py = t.replace(/^\(|\)$/g, '')
  const m = py.match(/^([-+]?[\d.]+(?:[eE][-+]?\d+)?)([-+][\d.]+(?:[eE][-+]?\d+)?)j$/)
  if (m) return { re: Number(m[1]), im: Number(m[2]) }
  const onlyImag = py.match(/^([-+]?[\d.]+(?:[eE][-+]?\d+)?)j$/)
  if (onlyImag) return { re: 0, im: Number(onlyImag[1]) }
  return { re: Number(py), im: 0 }
}
