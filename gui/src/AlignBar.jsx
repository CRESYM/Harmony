/** Floating toolbar shown when two or more diagram blocks are selected. */
const ICON = {
  left: <path d="M3 2v12M6 4h7v3H6zM6 9h4v3H6z" />,
  hcenter: <path d="M8 1v14M4 4h8v3H4zM5.5 9h5v3h-5z" />,
  right: <path d="M13 2v12M3 4h7v3H3zM6 9h4v3H6z" />,
  top: <path d="M2 3h12M4 6v7h3V6zM9 6v4h3V6z" />,
  vcenter: <path d="M1 8h14M4 4v8h3V4zM9 5.5v5h3v-5z" />,
  bottom: <path d="M2 13h12M4 3v7h3V3zM9 6v4h3V6z" />,
  hdist: <path d="M2 2v12M14 2v12M5 5h2v6H5zM9 5h2v6H9z" />,
  vdist: <path d="M2 2h12M2 14h12M5 5v2h6V5zM5 9v2h6V9z" />,
}
const LABEL = {
  left: 'Align left', hcenter: 'Align centres (vertical axis)', right: 'Align right',
  top: 'Align top', vcenter: 'Align middles (horizontal axis)', bottom: 'Align bottom',
  hdist: 'Distribute horizontally', vdist: 'Distribute vertically',
}

export default function AlignBar({ count, onAlign, onCopy }) {
  const group = (keys) => keys.map((k) => (
    <button key={k} className="align-btn" title={LABEL[k]} aria-label={LABEL[k]} onClick={() => onAlign(k)}>
      <svg viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="1.3">{ICON[k]}</svg>
    </button>
  ))
  return (
    <div className="align-bar" role="toolbar" aria-label="Arrange selection">
      <span className="muted">{count} selected</span>
      {group(['left', 'hcenter', 'right'])}
      <span className="sep" />
      {group(['top', 'vcenter', 'bottom'])}
      {count >= 3 && <><span className="sep" />{group(['hdist', 'vdist'])}</>}
      <span className="sep" />
      <button className="align-btn text" title="Duplicate (Ctrl+D)" onClick={onCopy}>Duplicate</button>
    </div>
  )
}
