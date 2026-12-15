// Write <case>.layout.json (ELK single-line layout) next to every bundled example.
//   node gui/scripts/layouts.mjs [--force] [folder ...]     (default: src/examples/json)
// Existing hand-edited layouts are kept unless --force is given.
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { elkLayout } from '../src/layout.js'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')
const args = process.argv.slice(2)
const force = args.includes('--force')
const folders = args.filter((a) => !a.startsWith('--'))
if (!folders.length) folders.push(path.join(repo, 'src', 'examples', 'json'))

let written = 0
for (const folder of folders) {
  for (const name of fs.readdirSync(folder).sort()) {
    if (!name.endsWith('.json') || name.endsWith('.layout.json')) continue
    const file = path.join(folder, name)
    const target = file.replace(/\.json$/, '.layout.json')
    if (fs.existsSync(target) && !force) continue
    const doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    if (!(doc.buses || []).length) continue          // CSV-only OPF cases have no diagram
    const layout = await elkLayout(doc)
    fs.writeFileSync(target, JSON.stringify(layout, null, 1) + '\n')
    written += 1
  }
}
console.log(`wrote ${written} layout file(s)`)
