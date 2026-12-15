import { useMemo } from 'react'
import { CertificatesCard, EigenCard, FrequencyCard, OpfCard, ScanCard, TimeCard, VerdictBadge, WidebandFitCard } from './cards.jsx'

const startsWithId = (name, id) => !!id && (name === id || name.startsWith(`${id}_`))

/** Group the outputs of one run into what the cards need. */
function organise(results) {
  const tables = {}
  const frequency = []
  const time = []
  const eigen = []
  let certificates = null
  const opf = {}
  const wideband = []
  const scans = []
  for (const r of results) {
    if (r.kind === 'scan') { scans.push(r); continue }
    if (r.kind === 'frequency') frequency.push(r)
    else if (r.kind === 'time') time.push(r)
    else if (r.kind === 'eigen') eigen.push(r)
    else if (r.kind === 'certificates') certificates = r
    else if (r.kind === 'participation' || r.kind === 'certificate') tables[r.name] = r
    else if (r.kind.startsWith('opf_')) opf[r.name] = r
    else if (r.kind === 'wideband_fit') wideband.push(r)
  }
  return { tables, frequency, time, eigen, certificates, opf, wideband, scans }
}

export default function ResultsPanel({
  runs, activeRunId, setActiveRunId, pinnedRunId, setPinnedRunId,
  selectedId, onSelectComponent, logOpen, setLogOpen, onLinearizeAt = null, onContinueFrom = null,
}) {
  const run = runs.find((r) => r.id === activeRunId) || runs[0]
  const pinned = runs.find((r) => r.id === pinnedRunId && r.id !== run?.id)
  const sweep = run?.result?.sweep
  const results = run?.result?.results || []
  const org = useMemo(() => organise(results), [results])
  const pinnedByName = useMemo(() => {
    const m = {}
    for (const r of pinned?.result?.results || []) if (r.kind === 'frequency') m[r.name] = r
    return m
  }, [pinned])
  const sweepByName = useMemo(() => {
    if (!sweep) return null
    const m = {}
    for (const sr of sweep.runs) {
      for (const r of sr.results || []) {
        if (r.kind !== 'frequency') continue
        ;(m[r.name] ||= []).push({ value: sr.value, result: r })
      }
    }
    return m
  }, [sweep])

  const order = (list) => (selectedId ? [...list].sort((a, b) => Number(startsWithId(b.name, selectedId)) - Number(startsWithId(a.name, selectedId))) : list)
  const verdicts = org.frequency.filter((r) => r.margins)

  return (
    <aside className="right-panel">
      <div className="panel-title">
        <span>Results</span>
        {runs.length > 0 && (
          <>
            <select value={run?.id} onChange={(e) => setActiveRunId(e.target.value)} aria-label="Run history">
              {runs.map((r) => <option key={r.id} value={r.id}>{r.label} · {r.state}{r.id === pinnedRunId ? ' · pinned' : ''}</option>)}
            </select>
            <button className={`icon pin ${pinnedRunId && pinnedRunId === run?.id ? 'on' : ''}`} disabled={!run || run.state !== 'done' || !!sweep}
              title={pinnedRunId === run?.id ? 'Unpin this run' : 'Pin this run: later runs are overlaid on it (dashed)'}
              onClick={() => setPinnedRunId(pinnedRunId === run?.id ? null : run?.id)}>📌</button>
          </>
        )}
      </div>
      <div className="results-scroll">
        {!run && (
          <div className="empty-state">
            <p><strong>No runs yet.</strong></p>
            <p>Open an example or draw a network, then press <em>Run</em> in the <em>Run</em> tab. Bode, Nyquist, stability, eigenvalue, certificate and time-domain results appear here as soon as Harmony finishes.</p>
          </div>
        )}
        {run && (
          <div className={`run-status ${run.state}`}>
            {run.state === 'running' || run.state === 'queued' ? <span className="spinner" /> : null}
            <span>{run.state === 'running' ? `Running… ${run.elapsed ? run.elapsed.toFixed(1) + ' s' : ''}` :
              run.state === 'done' ? `Finished in ${run.result?.seconds?.toFixed(2)} s` :
              run.state === 'failed' ? `Failed (exit code ${run.result?.returncode ?? '?'})` : run.state}</span>
            {sweep && <span className="pill">sweep · {sweep.parameter} × {sweep.values.length}</span>}
            {run.result?.workdir && <span className="muted mono" title="Run folder">{run.result.workdir}</span>}
          </div>
        )}
        {run && (run.state === 'done' || run.state === 'failed') && (() => {
          // Computations that failed inside an otherwise finished run (Harmony continues with the next one).
          const failed = String(run.log || '').split('\n').filter((l) => /\[WARN\] Computation .* failed/.test(l))
          return failed.length > 0 && (
            <div className="note warn-note" role="alert">
              <b>{failed.length} computation{failed.length > 1 ? 's' : ''} failed</b> — results below are from the others.
              <ul>{failed.map((l, i) => <li key={i} className="mono">{l.replace(/^.*\[WARN\] /, '')}</li>)}</ul>
            </div>)
        })()}
        {pinned && !sweep && (
          <div className="note pinned-note">Overlaying pinned run <b>{pinned.label}</b> (dashed). <button className="link small" onClick={() => setPinnedRunId(null)}>unpin</button></div>
        )}
        {verdicts.length > 0 && (
          <div className="verdict-summary">
            {verdicts.map((r) => (
              <button key={r.name} className="verdict-row" onClick={() => onSelectComponent?.(r.converter_id || r.name)} title={r.margins.reason}>
                <span className="mono">{r.name}</span><VerdictBadge verdict={r.margins.verdict} small />
              </button>
            ))}
          </div>
        )}
        {run?.state === 'done' && results.length === 0 && (
          <div className="empty-state small">This run wrote no plottable files. Add a <code>y_matrix</code>, an <code>opf</code>, a <code>stability_assessment</code> with a converter, an <code>eigen_analysis</code>, a <code>certificate</code> or a <code>time_domain</code> computation.</div>
        )}

        {org.scans.map((sc) => <ScanCard key={`${run.id}-${sc.name}`} scan={sc} />)}
        {Object.keys(org.opf).length > 0 && <OpfCard key={`${run.id}-opf`} tables={org.opf} />}
        {org.certificates && (
          <CertificatesCard key={`${run.id}-cert`} cert={org.certificates} tables={org.tables}
            onSelectComponent={onSelectComponent} selectedId={selectedId} />
        )}
        {order(org.eigen).map((e) => (
          <EigenCard key={`${run.id}-${e.name}`} eig={e} participation={org.tables[e.name.replace(/_eig$/, '_participation')]}
            onSelectComponent={onSelectComponent} highlight={startsWithId(e.name, selectedId)} />
        ))}
        {order(org.frequency).map((res) => (
          <FrequencyCard key={`${run.id}-${res.name}`} result={res} highlight={startsWithId(res.name, selectedId)}
            onSelectComponent={onSelectComponent} siblings={org.frequency}
            pinned={pinnedByName[res.name] || null} pinnedLabel={pinned?.label?.split(' ')[0] || ''}
            sweep={sweepByName?.[res.name] || null} parameter={sweep?.parameter || ''} />
        ))}
        {org.wideband.map((res) => <WidebandFitCard key={`${run.id}-${res.name}`} table={res} />)}
        {org.time.map((res) => <TimeCard key={`${run.id}-${res.name}`} result={res} onLinearizeAt={onLinearizeAt} onContinueFrom={onContinueFrom} />)}
      </div>
      <div className={`log ${logOpen ? 'open' : ''}`}>
        <button className="log-toggle" onClick={() => setLogOpen(!logOpen)}>
          {logOpen ? '▾' : '▸'} Log {run?.state === 'failed' ? '(errors)' : ''}
        </button>
        {logOpen && <pre className="log-text">{run?.log || 'Harmony console output appears here.'}</pre>}
      </div>
    </aside>
  )
}
