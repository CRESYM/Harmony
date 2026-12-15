// Thin client for the Python GUI server (bindings/python/harmony/server.py).

async function request(path, options = {}) {
  const res = await fetch(path, {
    headers: { 'Content-Type': 'application/json' },
    ...options,
  })
  const text = await res.text()
  let body
  try {
    body = text ? JSON.parse(text) : {}
  } catch {
    throw new Error(`Server returned non-JSON (${res.status}). Is "python -m harmony gui" running?`)
  }
  if (!res.ok) throw new Error(body.error || `HTTP ${res.status}`)
  return body
}

export const api = {
  status: () => request('/api/status'),
  examples: () => request('/api/examples'),
  example: (path) => request(`/api/example?path=${encodeURIComponent(path)}`),
  csvCase: (ac, dc) => request(`/api/csv_case?ac=${encodeURIComponent(ac || '')}&dc=${encodeURIComponent(dc || '')}`),
  validate: (doc) => request('/api/validate', { method: 'POST', body: JSON.stringify({ doc }) }),
  run: (doc) => request('/api/run', { method: 'POST', body: JSON.stringify({ doc }) }),
  stateNames: (doc) => request('/api/state_names', { method: 'POST', body: JSON.stringify({ doc }) }),
  sweep: (doc, parameter, values) => request('/api/sweep', { method: 'POST', body: JSON.stringify({ doc, parameter, values }) }),
  job: (id, since = 0) => request(`/api/jobs/${id}?since=${since}`),
  importNetwork: (name, data) => request('/api/import', { method: 'POST', body: JSON.stringify({ name, data }) }),
  save: (path, doc, layout) => request('/api/save', { method: 'POST', body: JSON.stringify({ path, doc, layout }) }),
}

/** Start a run and poll it. onLog(text) gets new log text, resolves with the final job. */
export async function runAndWait(doc, { onLog, onState, interval = 400, sweep = null } = {}) {
  const { job } = sweep ? await api.sweep(doc, sweep.parameter, sweep.values) : await api.run(doc)
  let since = 0
  for (;;) {
    const snap = await api.job(job, since)
    if (snap.log) onLog?.(snap.log)
    since = snap.log_lines
    onState?.(snap)
    if (snap.state === 'done' || snap.state === 'failed') return snap
    await new Promise((r) => setTimeout(r, interval))
  }
}

export function downloadText(filename, text, type = 'application/json') {
  const blob = new Blob([text], { type })
  const a = document.createElement('a')
  a.href = URL.createObjectURL(blob)
  a.download = filename
  document.body.appendChild(a)
  a.click()
  a.remove()
  setTimeout(() => URL.revokeObjectURL(a.href), 1000)
}

/** Paper-style figure rendered by the server with harmony.plotting (same look as benchmarking/). */
export async function exportPaperFigure(figure, format, filename) {
  const res = await fetch('/api/figure', { method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ figure, format }) })
  if (!res.ok) {
    let msg = res.statusText
    try { msg = (await res.json()).error || msg } catch { /* not JSON */ }
    throw new Error(msg)
  }
  const blob = await res.blob()
  const a = document.createElement('a')
  a.href = URL.createObjectURL(blob)
  a.download = `${filename}.${format}`
  document.body.appendChild(a); a.click(); a.remove()
  setTimeout(() => URL.revokeObjectURL(a.href), 2000)
}
