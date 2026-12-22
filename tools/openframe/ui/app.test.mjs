import assert from 'node:assert/strict'
import { test } from 'node:test'
import { chromium } from 'playwright'

const state = {
  kit: true, prepared: true, dll: false, openframe: true, busy: false,
  packs: [], viewer: false, error: null
}

test('offline builder', async t => {
  const browser = await chromium.launch()
  t.after(() => browser.close())
  const page = await browser.newPage()
  page.setDefaultTimeout(4000)
  const requests = []
  const errors = []
  let status = state
  let reject = false
  const base = 'http://127.0.0.1:8888/'
  page.on('pageerror', err => errors.push(err.message))
  await page.route('**/*', route => {
    const request = route.request()
    const url = request.url()
    if (url === base + 'api/status') return route.fulfill({ json: status })
    if (url === base + 'api/build') {
      requests.push({ method: request.method(), body: request.postDataJSON() })
      if (reject) return route.fulfill({ status: 409, json: { error: 'Ocupado' } })
      status = { ...status, busy: true }
      return route.fulfill({ status: 202 })
    }
    for (const file of ['', 'app.css', 'app.js']) {
      if (url === base + file) return route.fulfill({ path: 'dist/' + (file || 'index.html') })
    }
    errors.push(url)
    return route.abort()
  })
  const build = page.locator('.build')
  await t.test('native selection, busy state and output metadata', async () => {
    await page.goto(base)
    assert.match(await build.innerText(), /33%/)
    await page.getByText('Leve').click()
    await build.click()
    await page.getByText(/Preparando arquivos/).waitFor()
    assert.equal(await build.isDisabled(), true)
    assert.deepEqual(requests.pop(), { method: 'POST', body: { flow: 25, viewer: false } })
    const pack = { flow: 25, bytes: 425000, path: 'lsfg-private/f25/lsfg4.ngp', sha256: 'f'.repeat(64) }
    status = { ...state, packs: [pack] }
    await page.locator('summary').click()
    assert.match(await page.getByRole('status').innerText(), /Pack Flow 25% pronto/)
    await page.getByText(pack.path).waitFor()
    await page.getByText(pack.sha256).waitFor()
    if (process.env.UI_PREVIEW) await page.screenshot({ path: 'dist/desktop.png', fullPage: true })
    await page.setViewportSize({ width: 320, height: 760 })
    assert.equal(await page.evaluate(() => document.body.scrollWidth), 320)
    if (process.env.UI_PREVIEW) await page.screenshot({ path: 'dist/mobile.png', fullPage: true })
  })

  await t.test('viewer forces Flow 33, native choice preserved', async () => {
    await page.getByText('Viewer · 1080p').click()
    assert.match(await build.innerText(), /Preparar Viewer/)
    await build.click()
    await page.getByText(/Preparando arquivos/).waitFor()
    assert.deepEqual(requests.pop(), { method: 'POST', body: { flow: 33, viewer: true } })
    status = { ...state, viewer: true, packs: [{ flow: 33, bytes: 429580, path: 'native-33/lsfg4.ngp', sha256: 'a'.repeat(64) }] }
    await page.getByText(/Viewer 1080p SDR 2× disponível/).waitFor()
    assert.match(await page.getByRole('status').innerText(), /arquivos do Viewer prontos/)
    await page.getByText('Nativo · 4K').click()
    assert.match(await build.innerText(), /25%/)
  })

  await t.test('missing inputs and request rejection', async () => {
    status = { ...state, prepared: false, openframe: false }
    await page.reload()
    assert.equal(await build.isDisabled(), true)
    assert.equal(await page.getByText('Viewer · 1080p').isDisabled(), true)
    status = { ...state, prepared: false, dll: true }
    reject = true
    await page.reload()
    await build.click()
    await page.getByText('Ocupado').waitFor()
    assert.equal(await build.isDisabled(), false)
  })
  assert.deepEqual(errors, [])
})
