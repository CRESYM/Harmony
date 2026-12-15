// Reference curves (PSCAD scans, measurements, other runs) and matrix helpers.
import { parseComplex } from './complex.js'

/**
 * Parse a frequency-response CSV into one or more references.
 * Accepted layouts:
 *  1. Harmony:    f, re+1i*(im), ...            (no header, n*n entries, row-major)
 *  2. Re/Im columns with a header, e.g.
 *       frequency_Hz,PSCAD_dd_Re,PSCAD_dd_Im,...,Harmony_dd_Re,...
 *       freq_Hz,Re_Y11,Im_Y11,Re_Y12,...
 *     Columns are grouped by source prefix (PSCAD, Harmony, ...) -> one reference each.
 *  3. Complex columns with a header, e.g. frequency_Hz,Ydd,Ydq,Yqd,Yqq with "(a+bj)".
 * Returns [{ label, frequency, size, entries: {"11": {re, im}, ...} }].
 */
export function parseReferenceCsv(text, fileLabel = 'reference') {
  const lines = text.split(/\r?\n/).filter((l) => l.trim() !== '')
  if (!lines.length) throw new Error('empty file')
  const first = lines[0].split(',').map((c) => c.trim())
  if (Number.isFinite(Number(first[0]))) {
    const f = []; const rows = []
    for (const l of lines) {
      const cells = l.split(',').map((c) => c.trim()).filter((c) => c !== '')
      f.push(Number(cells[0])); rows.push(cells.slice(1).map(parseComplex))
    }
    return [fromRows(fileLabel, f, rows)]
  }
  const header = first
  const data = lines.slice(1).map((l) => splitCsv(l))
  const f = data.map((r) => Number(r[0]))
  const groups = new Map()   // source -> Map(entryKey -> {re, im} or {c})
  header.slice(1).forEach((h, idx) => {
    const col = idx + 1
    const m = h.match(/^(?:(re|im)_)?(.*?)(?:_(re|im))?$/i)
    let part = (m[1] || m[3] || '').toLowerCase()
    let rest = m[2]
    const tokens = rest.split('_')
    const entry = tokens.pop()
    const source = tokens.join('_') || fileLabel
    if (!groups.has(source)) groups.set(source, new Map())
    const g = groups.get(source)
    if (!g.has(entry)) g.set(entry, {})
    g.get(entry)[part || 'c'] = data.map((r) => r[col])
  })
  const refs = []
  for (const [source, entries] of groups) {
    const keys = [...entries.keys()].filter((k) => !/error/i.test(k))
    const n = Math.round(Math.sqrt(keys.length))
    if (n * n !== keys.length || n === 0) continue
    const ordered = orderEntries(keys, n)
    const rows = f.map((_, r) => ordered.map((k) => {
      const e = entries.get(k)
      if (e.c) return parseComplex(e.c[r])
      return { re: Number(e.re?.[r] ?? 0), im: Number(e.im?.[r] ?? 0) }
    }))
    refs.push(fromRows(source, f, rows))
  }
  if (!refs.length) throw new Error('no n x n matrix found in the columns')
  return refs
}

function splitCsv(line) {
  const out = []; let cur = ''; let depth = 0
  for (const ch of line) {
    if (ch === '(') depth++
    if (ch === ')') depth--
    if (ch === ',' && depth === 0) { out.push(cur.trim()); cur = '' } else cur += ch
  }
  out.push(cur.trim())
  return out
}

function orderEntries(keys, n) {
  const dq = { dd: '11', dq: '12', qd: '21', qq: '22', pp: '11', pn: '12', np: '21', nn: '22' }
  const idx = (k) => {
    let low = k.toLowerCase()
    const pre = low.match(/^[yzh]((?:dd|dq|qd|qq|pp|pn|np|nn)|\d\d)$/)
    if (pre) low = pre[1]
    if (dq[low]) return dq[low]
    const m = low.match(/(\d)(\d)$/)
    return m ? m[1] + m[2] : low
  }
  return [...keys].sort((a, b) => idx(a).localeCompare(idx(b))).slice(0, n * n)
}

function fromRows(label, frequency, rows) {
  const width = rows[0].length
  const n = Math.round(Math.sqrt(width))
  if (n * n !== width) throw new Error(`expected n*n entries per row, got ${width}`)
  const entries = {}
  for (let i = 0; i < n; i++) for (let j = 0; j < n; j++) {
    entries[`${i + 1}${j + 1}`] = { re: rows.map((r) => r[i * n + j].re), im: rows.map((r) => r[i * n + j].im) }
  }
  return { label, frequency, size: n, entries }
}

/** Interpolate (linear in log f, separately in re and im) onto frequencies f. NaN outside the range. */
export function interpolateEntry(srcF, srcRe, srcIm, f) {
  const lf = srcF.map((x) => Math.log10(x))
  const re = []; const im = []
  for (const x of f) {
    const lx = Math.log10(x)
    if (!(lx >= lf[0] - 1e-12 && lx <= lf[lf.length - 1] + 1e-12)) { re.push(NaN); im.push(NaN); continue }
    let k = 0
    while (k < lf.length - 2 && lf[k + 1] < lx) k++
    const t = lf[k + 1] === lf[k] ? 0 : (lx - lf[k]) / (lf[k + 1] - lf[k])
    re.push(srcRe[k] + t * (srcRe[k + 1] - srcRe[k]))
    im.push(srcIm[k] + t * (srcIm[k + 1] - srcIm[k]))
  }
  return { re, im }
}

/** Put a reference on the frequency grid of `result` (all entries). */
export function alignReference(ref, frequency) {
  const entries = {}
  for (const [k, e] of Object.entries(ref.entries)) entries[k] = interpolateEntry(ref.frequency, e.re, e.im, frequency)
  return { ...ref, frequency, entries }
}

/** Mean and max relative matrix error ||Y - Yref||_F / ||Yref||_F, and max |Δ| in dB per entry. */
export function errorMetrics(result, ref) {
  const keys = Object.keys(result.entries).filter((k) => ref.entries[k])
  const f = result.frequency
  const rel = []
  for (let i = 0; i < f.length; i++) {
    let num = 0; let den = 0; let ok = true
    for (const k of keys) {
      const a = result.entries[k]; const b = ref.entries[k]
      if (!Number.isFinite(b.re[i])) { ok = false; break }
      num += (a.re[i] - b.re[i]) ** 2 + (a.im[i] - b.im[i]) ** 2
      den += b.re[i] ** 2 + b.im[i] ** 2
    }
    if (ok && den > 0) rel.push({ f: f[i], e: Math.sqrt(num / den) })
  }
  if (!rel.length) return null
  const mean = rel.reduce((s, r) => s + r.e, 0) / rel.length
  const worst = rel.reduce((a, b) => (b.e > a.e ? b : a))
  const maxDb = {}
  for (const k of keys) {
    let m = 0
    for (let i = 0; i < f.length; i++) {
      const b = ref.entries[k]
      if (!Number.isFinite(b.re[i])) continue
      const da = 20 * Math.log10(Math.max(Math.hypot(result.entries[k].re[i], result.entries[k].im[i]), 1e-300))
      const db = 20 * Math.log10(Math.max(Math.hypot(b.re[i], b.im[i]), 1e-300))
      m = Math.max(m, Math.abs(da - db))
    }
    maxDb[k] = m
  }
  return { mean, max: worst.e, maxAt: worst.f, points: rel.length, maxDb }
}

/**
 * dq -> modified sequence domain (Rygg et al. 2016): Y_pn = A Y_dq A^-1,
 * A = 1/sqrt(2) [[1, j], [1, -j]]. Only for 2x2 results. Entries keep the dq-frame
 * frequency axis: the positive sequence is at f + f1, the negative at f - f1.
 */
export function toSequence(result) {
  if (result.size !== 2) return result
  const s = Math.SQRT1_2
  const A = [[{ re: s, im: 0 }, { re: 0, im: s }], [{ re: s, im: 0 }, { re: 0, im: -s }]]
  const Ai = [[{ re: s, im: 0 }, { re: s, im: 0 }], [{ re: 0, im: -s }, { re: 0, im: s }]]
  const mul = (a, b) => ({ re: a.re * b.re - a.im * b.im, im: a.re * b.im + a.im * b.re })
  const add = (a, b) => ({ re: a.re + b.re, im: a.im + b.im })
  const n = result.frequency.length
  const out = { '11': { re: [], im: [] }, '12': { re: [], im: [] }, '21': { re: [], im: [] }, '22': { re: [], im: [] } }
  for (let k = 0; k < n; k++) {
    const Y = [[0, 1].map((j) => ({ re: result.entries[`1${j + 1}`].re[k], im: result.entries[`1${j + 1}`].im[k] })),
      [0, 1].map((j) => ({ re: result.entries[`2${j + 1}`].re[k], im: result.entries[`2${j + 1}`].im[k] }))]
    for (let i = 0; i < 2; i++) for (let j = 0; j < 2; j++) {
      let acc = { re: 0, im: 0 }
      for (let a = 0; a < 2; a++) for (let b = 0; b < 2; b++) acc = add(acc, mul(mul(A[i][a], Y[a][b]), Ai[b][j]))
      out[`${i + 1}${j + 1}`].re.push(acc.re)
      out[`${i + 1}${j + 1}`].im.push(acc.im)
    }
  }
  return { ...result, entries: out }
}
