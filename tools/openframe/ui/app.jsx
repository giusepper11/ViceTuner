import React, { useEffect, useState } from 'react'
import { createRoot } from 'react-dom/client'
import './app.css'

const flows = [[25, 'Leve'], [33, 'Equilibrado'], [50, 'Detalhado']]

function Frames() {
  // Three successive exposures of the same scene, drawn locally.
  return <svg className="frames" viewBox="0 0 380 165" fill="none" aria-hidden="true">
    <defs>
      <linearGradient id="sky" x2="0" y2="1">
        <stop stopColor="#161545" /><stop offset="1" stopColor="#803d98" />
      </linearGradient>
      <linearGradient id="sun" x2="0" y2="1">
        <stop stopColor="#ffc387" /><stop offset="1" stopColor="#ff5da8" />
      </linearGradient>
    </defs>
    <g transform="translate(30 0) skewX(-10)">
      {[0, 1, 2].map(i => <g key={i} transform={`translate(${i * 78} ${46 - i * 14})`}
        opacity={[0.4, 0.7, 1][i]}>
        <rect width="176" height="104" rx="8" fill="url(#sky)" />
        <circle cx={72 + i * 20} cy="48" r="31" fill="url(#sun)" />
        <path d="M0 48L28 36L62 64L84 52L124 67L160 39L176 44V94Q176 104 166 104H10Q0 104 0 94Z" fill="#161533"/>
        <path d="M0 70H176M0 76H176M0 84H176M0 95H176M88 70L6 103M88 70L54 104M88 70V104M88 70L122 104M88 70L170 103"
          stroke="#a877fa" strokeOpacity=".55" />
        <rect width="176" height="104" rx="8" stroke={['#63e6ff', '#ff74bc', '#f7f6ff'][i]} strokeWidth="2" />
      </g>)}
    </g>
  </svg>
}

function Inventory({ status }) {
  return <section>
    <h2>Arquivos locais</h2>
    <dl>
      {[
        ['Kit LSFG 4', status.kit, 'Ausente'],
        ['Lossless.dll', status.dll, 'Indisponível'],
        ['Shaders compilados', status.prepared, 'Pendentes'],
        ['OpenFrame', status.openframe, 'Indisponível']
      ].map(([label, found, missing]) => <div key={label}>
        <dt>{label}</dt>
        <dd className={found ? 'ok' : ''}>{found ? '✓ Disponível' : missing}</dd>
      </div>)}
    </dl>
    <p>{status.prepared ? 'Os shaders já compilados permitem montar o pack sem a DLL.' :
      'Para compilar os shaders, use uma cópia compatível da sua Lossless.dll.'}</p>
  </section>
}

function Results({ packs, viewer, viewerPath }) {
  return <section>
    <h2>Saídas locais</h2>
    {!packs.length && !viewer && <p>Os arquivos gerados neste computador aparecerão aqui.</p>}
    {viewer && <>
      <p className="ok">✓ OpenFrame · Viewer 1080p SDR 2× disponível</p>
      <div className="file">Pasta <code>{viewerPath}</code></div>
    </>}
    {packs.map(pack => <details key={pack.flow}>
      <summary>NGP1 · Flow {pack.flow}% <small>{pack.bytes.toLocaleString('pt-BR')} bytes</small></summary>
      <div className="file">Caminho <code>{pack.path}</code></div>
      <div className="file">SHA-256 <code>{pack.sha256}</code></div>
    </details>)}
  </section>
}

function App() {
  const [status, setStatus] = useState(null)
  const [offline, setOffline] = useState(false)
  const [error, setError] = useState('')
  const [sending, setSending] = useState(false)
  const [requested, setRequested] = useState(null)
  const [flow, setFlow] = useState(33)
  const [useViewer, setUseViewer] = useState(false)

  useEffect(() => {
    if (sending) return
    let timer
    const controller = new AbortController()
    async function poll() {
      let delay = 5000
      try {
        const response = await fetch('/api/status', { cache: 'no-store', signal: controller.signal })
        if (!response.ok) throw Error()
        const state = await response.json()
        if (controller.signal.aborted) return
        setOffline(false)
        setStatus(state)
        if (!state.openframe) setUseViewer(false)
        if (state.busy) delay = 850
      } catch {
        if (!controller.signal.aborted) setOffline(true)
      }
      if (!controller.signal.aborted) timer = setTimeout(poll, delay)
    }
    poll()
    return () => { controller.abort(); clearTimeout(timer) }
  }, [sending])

  const viewer = Boolean(useViewer && status?.openframe)
  const busy = sending || status?.busy
  const missing = !status?.kit ? 'O kit LSFG 4 é necessário para montar o pack.' :
    !status.prepared && !status.dll ? 'Forneça os shaders compilados ou a DLL compatível ao servidor local.' : ''
  const blocked = offline || busy || !!missing
  async function build() {
    if (blocked) return
    setSending(true)
    setRequested(null)
    setError('')
    try {
      const response = await fetch('/api/build', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ flow: viewer ? 33 : flow, viewer })
      })
      if (response.status !== 202) {
        const body = await response.json().catch(() => ({}))
        setError(body.error || `O servidor recusou o pedido (HTTP ${response.status}).`)
      } else {
        setRequested({ flow: viewer ? 33 : flow, viewer })
        setStatus(previous => ({ ...previous, busy: true, error: null }))
      }
    } catch {
      setError('Falha ao enviar o pedido. Confira a conexão com o servidor local.')
    } finally {
      setSending(false)
    }
  }

  const warning = offline ? 'Sem conexão com o servidor local. Tentando reconectar…' :
    error || (!busy && (status?.error || (status && missing)))
  const finished = requested && !warning && !busy && status.packs.some(p => p.flow === requested.flow)
    && (!requested.viewer || status.viewer)
  return <>
    <header>
      <strong>Vice<span>Tuner</span></strong>
      <small>{offline ? 'Sem conexão' : status ? 'Servidor local' : 'Conectando…'}</small>
    </header>
    <main>
      <div className="hero">
        <div>
          <small>OpenFrame / LSFG 4</small>
          <h1>Lossless Scaling</h1>
          <p>Monte o pack de geração de quadros no seu PC.</p>
        </div>
        <Frames />
      </div>
      {warning && <div role="alert">{warning}</div>}
      {status && <>
        <div className="grid">
          <section>
            <h2>Configuração</h2>
            <fieldset disabled={busy || offline}>
              <legend>Destino</legend>
              <div className="options">
                <button aria-pressed={!viewer} onClick={() => setUseViewer(false)}>Nativo · 4K</button>
                <button aria-pressed={viewer} disabled={!status.openframe}
                  onClick={() => setUseViewer(true)}>Viewer · 1080p</button>
              </div>
            </fieldset>
            {viewer ? <p className="viewer">Gera o pack NGP1 de 4K com Flow 33% e prepara os arquivos do Viewer do OpenFrame para 1080p SDR 2×.</p> :
              <fieldset disabled={busy || offline}>
                <legend>Escala de fluxo óptico</legend>
                <div className="options">
                  {flows.map(([value, title]) => <button key={value} aria-pressed={flow === value}
                    onClick={() => setFlow(value)}>{value}%<span>{title}</span></button>)}
                </div>
              </fieldset>}
            <button className="build" onClick={build} disabled={blocked} aria-live="polite">
              {busy ? 'Preparando arquivos…' : viewer ? 'Preparar Viewer' : `Gerar pack NGP1 · ${flow}%`}
            </button>
            {finished && <p role="status" className="ok">
              {requested.viewer ? 'Pack e arquivos do Viewer prontos.' : `Pack Flow ${requested.flow}% pronto.`} Consulte as saídas locais.
            </p>}
          </section>
          <Inventory status={status} />
        </div>
        <Results packs={status.packs} viewer={status.viewer} viewerPath={status.viewer_path || 'lsfg-private/build/viewer'} />
      </>}
    </main>
    <footer>Uso local e privado. Evite compartilhar a DLL, os shaders e os packs.</footer>
  </>
}

createRoot(document.getElementById('root')).render(<App />)
