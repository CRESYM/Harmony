import { useEffect, useMemo, useRef, useState } from 'react'
import { api } from '../api.js'

export default function ExamplesTab({ onOpenCase, onOpenDoc, onNew, currentPath, serverOk }) {
  const [cases, setCases] = useState([])
  const [error, setError] = useState('')
  const [query, setQuery] = useState('')
  const fileRef = useRef(null)
  const importRef = useRef(null)
  const [importing, setImporting] = useState('')
  const [importNote, setImportNote] = useState(null)

  const refresh = () => {
    api.examples().then((r) => { setCases(r.cases); setError('') }).catch((e) => setError(e.message))
  }
  useEffect(() => { if (serverOk) refresh() }, [serverOk])

  const groups = useMemo(() => {
    const q = query.trim().toLowerCase()
    const out = {}
    for (const c of cases) {
      const hay = `${c.name} ${c.title} ${c.description} ${c.types.join(' ')} ${c.computations.join(' ')}`.toLowerCase()
      if (q && !hay.includes(q)) continue
      ;(out[c.group] ||= []).push(c)
    }
    return out
  }, [cases, query])

  const openFile = (ev) => {
    const file = ev.target.files?.[0]
    if (!file) return
    file.text().then((text) => {
      try { onOpenDoc(JSON.parse(text), file.name) } catch (e) { alert(`Not a JSON file: ${e.message}`) }
    })
    ev.target.value = ''
  }

  // MATPOWER (.m/.mat) or CGMES (.zip/.xml) -> Harmony case, converted by the server.
  const importFile = (ev) => {
    const file = ev.target.files?.[0]
    ev.target.value = ''
    if (!file) return
    setImporting(file.name)
    setImportNote(null)
    file.arrayBuffer().then((buf) => {
      const bytes = new Uint8Array(buf)
      let bin = ''
      for (let i = 0; i < bytes.length; i += 0x8000) bin += String.fromCharCode(...bytes.subarray(i, i + 0x8000))
      return api.importNetwork(file.name, btoa(bin))
    }).then((r) => {
      onOpenDoc(r.doc, file.name)
      setImportNote({ ok: true, name: file.name, warnings: r.warnings || [],
        summary: `${r.doc.buses.length} buses, ${r.doc.components.length} components` })
    }).catch((e) => setImportNote({ ok: false, name: file.name, warnings: [e.message] }))
      .finally(() => setImporting(''))
  }

  return (
    <div className="tab-body">
      <div className="row gap">
        <button className="btn" onClick={onNew}>＋ New network</button>
        <button className="btn" onClick={() => fileRef.current?.click()}>Open file…</button>
        <input ref={fileRef} type="file" accept=".json,application/json" hidden onChange={openFile} />
        <button className="btn" disabled={!serverOk || !!importing} onClick={() => importRef.current?.click()}
          title="MATPOWER case (.m, .mat) or CGMES model (.zip of EQ/SSH/TP/SV, .xml); CGMES needs pypowsybl on the server">
          {importing ? `Importing ${importing}…` : 'Import network…'}</button>
        <input ref={importRef} type="file" accept=".m,.mat,.zip,.xml" hidden onChange={importFile} />
      </div>
      {importNote && (
        <div className={`note ${importNote.ok ? '' : 'warn'}`}>
          {importNote.ok ? <>Imported <b>{importNote.name}</b>: {importNote.summary}. Save it to keep it.</> : <>Import of <b>{importNote.name}</b> failed.</>}
          {importNote.warnings.length > 0 && <ul>{importNote.warnings.map((w, i) => <li key={i}>{w}</li>)}</ul>}
        </div>
      )}
      <input className="search" placeholder="Search examples (mmc, pv, stability…)" value={query} onChange={(e) => setQuery(e.target.value)} />
      {!serverOk && <div className="note warn">The Harmony server is not reachable, so examples cannot be listed. Start it with <code>python -m harmony gui</code>. You can still open a JSON file.</div>}
      {error && <div className="note warn">{error}</div>}
      {Object.entries(groups).map(([group, items]) => (
        <section key={group}>
          <h4 className="group-title">{group === 'cases' ? 'My cases (cases/)' : 'Examples'}</h4>
          {items.map((c) => (
            <button key={c.path} className={`example ${c.path === currentPath ? 'current' : ''}`} onClick={() => onOpenCase(c.path)}>
              <div className="example-title">{c.name}{c.needs_gurobi && <span className="pill" title="The case runs an OPF (Ipopt by default; any solver of the build)">OPF</span>}</div>
              {c.description && <div className="example-desc">{c.description}</div>}
              <div className="example-meta">{c.buses} buses · {c.components} components · {c.computations.join(', ') || 'no computations'}</div>
            </button>
          ))}
        </section>
      ))}
      {serverOk && cases.length > 0 && Object.keys(groups).length === 0 && <div className="muted">No example matches “{query}”.</div>}
    </div>
  )
}
