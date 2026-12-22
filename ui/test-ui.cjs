// Run with Node and playwright-core. Set CHROME to a Chromium executable if needed.
const { chromium } = require('playwright-core');
const assert = require('node:assert/strict');
const path = require('node:path');
async function test() {
  const browser = await chromium.launch({ executablePath: process.env.CHROME });
  try {
    const page = await browser.newPage({ viewport: { width: 960, height: 860 } });
    page.setDefaultTimeout(3000);
    const errors = [],
      posts = [];
    page.on('pageerror', (e) => {
      errors.push(e);
      console.error(e);
    });
    const config = {
      fps: 40,
      fg: 1,
      fg_mode: 1,
      refresh_hz: 0,
      res_pct: 60,
      output_res: 0,
      motion_blur: 0,
      low_shadows: 0,
      low_reflections: 0,
      low_volumetric: 0,
      low_bvh: 0,
      lod_scale: 0,
      pro_highres: 0,
      base_highres: 0,
      pro_rt_half: 0,
      pro_taa2u: 0,
      drs: 0,
      lfc: 0,
      fg_enhanced_hud: 0,
      atw: 1,
      reflex: 0,
      fg_sharpness: 0,
      fg_depth_fx: 0,
      fg_dof_focus: 50,
      weather_fix: 0,
      shortcuts: 1,
    };
    const status = {
      config,
      is_pro: 1,
      version: '2.4.1',
      game_attached: 1,
      pid: 42,
      live_fps: 40,
      fg_reg_state: 8,
      fg_flips: 100,
      fg_skips: 0,
      hz120: 1,
      vrr_on: 1,
      cpu_temp_c: 62,
      preset: 0,
      sliders: { saturation: 1, exposure: 0, color_temp: 0, bloom: 1 },
      camera: { fov_scale: 1, aspect_mode: 0 },
    };
    let fail = false,
      offline = false;
    await page.route('**/*', (route) => {
      const req = route.request(),
        url = new URL(req.url()).pathname;
      if (url === '/') return route.fulfill({ path: path.join(__dirname, 'index.html') });
      if (url === '/api/status') {
        status.fg_flips += 44;
        return offline ? route.abort() : route.fulfill({ json: status });
      }
      if (req.method() === 'POST') {
        const data = Object.fromEntries([...new URLSearchParams(req.postData())].map(([k, v]) => [k, +v]));
        posts.push([url, data]);
        if (fail) return route.fulfill({ status: 500, json: { ok: false } });
        Object.assign(status[url.slice(5)] instanceof Object ? status[url.slice(5)] : status, data);
      }
      return route.fulfill({ json: { ok: true } });
    });
    const click = (act) => page.click('[data-act="' + act + '"]');
    const tab = (i) => click('tab:' + i);
    const idle = () => page.waitForFunction(() => !document.querySelector('main').inert);
    // Exercise regional variants and fallback without writing to the console.
    await page.addInitScript(() => {
      const lang = location.search.slice(1) || 'en-US';
      Object.defineProperty(navigator, 'language', { configurable: true, value: lang });
      Object.defineProperty(navigator, 'languages', { configurable: true, value: [lang] });
    });
    for (const [locale, expected, home, apply] of [
      ['en-GB', 'en', 'Home', 'Apply'],
      ['pt-PT', 'pt-BR', 'Início', 'Aplicar'],
      ['es-MX', 'es', 'Inicio', 'Aplicar'],
      ['pl-PL', 'pl', 'Start', 'Zastosuj'],
      ['fr-FR', 'en', 'Home', 'Apply'],
    ]) {
      await page.goto('http://vice.test/?' + locale);
      await page.waitForSelector('#out');
      assert.equal(await page.getAttribute('html', 'lang'), expected);
      assert.equal(await page.inputValue('#headerLanguage'), 'auto');
      assert.equal(await page.innerText('[data-act="tab:0"]'), home);
      await tab(1);
      await page.selectOption('[data-key=res_pct]', '55');
      assert.equal(await page.innerText('[data-act=apply]'), apply);
      await tab(4);
      assert.equal(await page.inputValue('#systemLanguage'), 'auto');
    }
    for (const [lang, sys, apply] of [
      ['pt', 'Sistema', 'Aplicar'],
      ['en', 'System', 'Apply'],
      ['es', 'Sistema', 'Aplicar'],
      ['pl', 'System', 'Zastosuj'],
    ]) {
      await page.selectOption('#systemLanguage', lang);
      assert.equal(await page.inputValue('#headerLanguage'), lang);
      assert.equal(await page.innerText('[aria-current=page]'), sys);
      assert.equal(await page.innerText('[data-act=apply]'), apply);
      assert.match(await page.innerText('#pending'), /55%/);
      await page.setViewportSize({ width: 320, height: 760 });
      for (let i = 0; i < 5; i++) {
        await tab(i);
        assert.equal(
          await page.evaluate(() => document.documentElement.scrollWidth),
          320,
          lang + ' overflow tab ' + i,
        );
        if (process.env.PREVIEW && i === 0)
          await page.screenshot({ path: '/tmp/vice-lang-' + lang + '.png', fullPage: true });
        assert.doesNotMatch(await page.innerText('body'), /undefined|NaN/);
      }
    }
    assert.equal(posts.length, 0);
    await page.reload();
    await page.waitForSelector('#out');
    assert.equal(await page.getAttribute('html', 'lang'), 'pl');
    assert.equal(await page.inputValue('#headerLanguage'), 'pl');
    await page.selectOption('#headerLanguage', 'auto');
    assert.equal(await page.getAttribute('html', 'lang'), 'en');
    await page.evaluate(() => {
      Object.defineProperty(navigator, 'languages', { value: ['fr-FR', 'es-AR'] });
      window.dispatchEvent(new Event('languagechange'));
    });
    assert.equal(await page.getAttribute('html', 'lang'), 'es');
    await page.selectOption('#headerLanguage', 'pt');
    await page.setViewportSize({ width: 960, height: 860 });
    await page.goto('http://vice.test/');
    await page.waitForSelector('#out');
    await page.waitForFunction(() => document.querySelector('#out').textContent === '80');
    if (process.env.PREVIEW) await page.screenshot({ path: '/tmp/vice-home.png', fullPage: true });
    await tab(1);
    await page.selectOption('[data-key=res_pct]', '55');
    await click('write:config:fps:30');
    await idle();
    assert.deepEqual(posts, [['/api/config', { fps: 30 }]]);
    await tab(3);
    await page.selectOption('[data-key=preset]', '5');
    await idle();
    assert.equal(status.preset, 5);
    await click('step:saturation:-1');
    await idle();
    assert.equal(status.sliders.saturation, 0.95);
    fail = true;
    await click('apply');
    await idle();
    assert.equal(config.res_pct, 60);
    assert.match(await page.innerText('#toast'), /Falha/);
    assert.ok(await page.isVisible('#pending'));
    fail = false;
    await click('apply');
    await idle();
    assert.equal(config.res_pct, 55);
    assert.ok(await page.isHidden('#pending'));
    await tab(2);
    await click('write:config:fg_mode:3');
    await idle();
    assert.equal(config.fg_mode, 3);
    assert.equal(await page.locator('[data-act=lab]').count(), 0);
    status.hz120 = 0;
    status.is_pro = 0;
    status.vrr_on = 0;
    await tab(0);
    await page.waitForFunction(() => document.querySelector('#display').textContent === '60 Hz');
    assert.match(await page.innerText('[data-act="profile:0"]'), /30 → 60/);
    await tab(2);
    assert.ok(await page.isDisabled('[data-act="write:config:fg_mode:2"]'));
    await tab(0);
    await click('profile:0');
    await click('discard');
    assert.equal(config.fg_mode, 3);
    await click('save');
    await page.reload();
    await page.waitForSelector('#out');
    assert.match(await page.textContent('#screen'), /Meu perfil/);
    for (const width of [960, 390, 320]) {
      await page.setViewportSize({ width, height: 844 });
      for (let i = 0; i < 5; i++) {
        await tab(i);
        if (process.env.PREVIEW && width === 390)
          await page.screenshot({ path: '/tmp/vice-' + i + '.png', fullPage: true });
        assert.equal(await page.evaluate(() => document.documentElement.scrollWidth), width, 'overflow tab ' + i);
      }
    }
    await tab(1);
    await page.selectOption('[data-key=res_pct]', '80');
    assert.ok(await page.isDisabled('[data-act=apply]'));
    await click('discard');
    await tab(2);
    await click('write:config:fg:0');
    await idle();
    await click('write:config:fps:60');
    await idle();
    await click('write:config:fg:1');
    assert.equal(config.fg, 0);
    assert.match(await page.textContent('#pending'), /30 FPS/);
    await click('apply');
    await idle();
    assert.equal(config.fps, 30);
    assert.equal(config.fg, 1);
    // LSFG engine preference: available -> requested -> starting -> active -> direct -> draining
    await tab(2);
    Object.assign(status, {
      fg_lsfg_available: 1,
      fg_engine_active: 0,
      fg_session: 7,
      fg_session_state: 0,
      fg_pairs: 0,
      fg_direct: 0,
      fg_fallback: '',
    });
    await page.waitForFunction(() => document.body.innerText.includes('LSFG 4.0 X2'));
    await page.waitForFunction(
      () => !document.querySelector('[data-act="write:config:fg_engine:1"]')?.disabled,
    );
    await click('write:config:fg_engine:1');
    await idle();
    assert.equal(config.fg_engine, 1);
    // Requested but the renderer cannot host it: explanation, built-in stays active
    status.fg_lsfg_available = 0;
    await page.waitForFunction(() => document.body.innerText.includes('Requer um renderer cooperante'));
    // Starting session without an acknowledged engine: requested, not active
    Object.assign(status, { fg_lsfg_available: 1, fg_session: 7, fg_session_state: 1 });
    await page.waitForFunction(() => document.body.innerText.includes('Iniciando…'));
    // A confirmed pair activates the effective engine; the multiplier follows it
    Object.assign(status, { fg_engine_active: 1, fg_session_state: 2, fg_pairs: 5 });
    await tab(0);
    await page.waitForFunction(() => document.querySelector('#runtime').textContent.includes('LSFG 4.0 X2'));
    // A stationary pair count must ignore the still-increasing built-in counter.
    await page.waitForFunction(() => document.querySelector('#out').textContent === '40');
    status.fg_pairs += 6;
    await page.waitForFunction(() => {
      const fps = Number(document.querySelector('#out').textContent);
      return fps > 40 && fps < 60;
    });
    Object.assign(status, { fg_session_state: 1 });
    await page.waitForFunction(() => document.querySelector('#runtime').textContent.includes('Iniciando'));
    assert.equal(await page.textContent('#out'), '—');
    Object.assign(status, { fg_session_state: 2 });
    await tab(2);
    await page.waitForFunction(() => document.body.innerText.includes('Pares confirmados 11'));
    // Direct fallback: real frames only, with the renderer's reason surfaced
    Object.assign(status, { fg_session_state: 3, fg_fallback: 'pack unavailable' });
    await page.waitForFunction(() => document.body.innerText.includes('Somente frames reais'));
    assert.match(await page.textContent('#warning'), /pack unavailable/);
    await tab(0);
    await page.waitForFunction(() => document.querySelector('#runtime').textContent.includes('Somente frames reais'));
    await page.waitForFunction(() => document.querySelector('#out').textContent === '40');
    await tab(2);
    // Draining
    status.fg_session_state = 4;
    await page.waitForFunction(() => document.body.innerText.includes('Encerrando a sessão…'));
    // Old status response without engine fields still renders on the built-in path
    for (const k of [
      'fg_lsfg_available',
      'fg_engine_active',
      'fg_session',
      'fg_session_state',
      'fg_pairs',
      'fg_direct',
      'fg_fallback',
    ])
      delete status[k];
    await page.waitForFunction(() => document.body.innerText.includes('MOTION 2×'));
    assert.doesNotMatch(await page.textContent('body'), /undefined|NaN/);
    offline = true;
    await page.waitForSelector('#connection:text("Desconectado")');
    offline = false;
    await page.waitForSelector('#connection:text("Jogo conectado")');
    assert.deepEqual(errors, []);
    console.log('UI checks passed');
  } finally {
    await browser.close();
  }
}
test().catch((e) => {
  console.error(e);
  process.exitCode = 1;
});
