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
      fg_engine: 0,
      lsfg_multiplier: 2,
      lsfg_flow: 33,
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
      skip_intro: 0,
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
    const respond = (route) => {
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
    };
    await page.route('**/*', respond);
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
    await tab(4);
    await click('write:config:skip_intro:1');
    assert.match(await page.innerText('#pending'), /Pular introdução/);
    assert.equal(config.skip_intro, 0);
    await click('apply');
    await idle();
    assert.equal(config.skip_intro, 1);
    assert.ok(await page.isHidden('#pending'));
    await tab(2);
    await click('write:config:fg_mode:3');
    await idle();
    assert.equal(config.fg_mode, 3);
    assert.match(await page.innerText('#lsfgState'), /Sem renderizador/);
    await click('write:config:fg_engine:1');
    await click('write:config:lsfg_multiplier:3');
    await click('write:config:lsfg_flow:50');
    assert.equal(config.fg_engine, 0);
    await click('apply');
    await idle();
    assert.deepEqual(posts.at(-1), ['/api/config', {fg_engine:1, lsfg_multiplier:3, lsfg_flow:50}]);
    assert.equal(config.fg_mode, 3);
    assert.equal(await page.innerText('#lsfgCurrent'), '—');
    status.lsfg = {session:1,state:5,flow:33,multiplier:2,pairs:0,added:0,partial:0,direct:0,late:0};
    await page.waitForSelector('#lsfgCurrent:text("Flow 33%")');
    assert.equal(await page.getAttribute('[data-act="write:config:lsfg_multiplier:3"]','aria-pressed'),'true');
    status.lsfg.state = 6;
    await page.waitForSelector('#lsfgState:text("Medindo")');
    Object.assign(status.lsfg, {pairs:4, added:4});
    await page.waitForSelector('#lsfgState:text("Ativo")');
    assert.equal(await page.innerText('#lsfg-added'),'4');
    status.lsfg.state = 1;
    status.lsfg.multiplier = 0;
    await page.waitForSelector('#lsfgPack:text("Pacote")');
    status.lsfg = null;
    await page.waitForSelector('#lsfgState:text("Sem renderizador")');
    await click('write:config:fg_engine:0');
    await click('apply');
    await idle();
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
    offline = true;
    await page.waitForSelector('#connection:text("Desconectado")');
    offline = false;
    await page.waitForSelector('#connection:text("GTA VI conectado")');
    // A browser may supply keyboard events, a standard Gamepad, or both.
    await page.setViewportSize({width:1920,height:1080});
    await tab(2);
    const focused = () => page.evaluate(() => document.activeElement.dataset.act);
    await page.keyboard.press('ArrowRight');
    assert.equal(await focused(), 'tab:3');
    await page.keyboard.press('PageDown');
    assert.equal(await focused(), 'tab:3');
    await page.keyboard.press('PageUp');
    assert.equal(await focused(), 'tab:2');
    await page.evaluate(() => {
      window.buttons = Array.from({length: 16}, () => ({pressed:false}));
      Object.defineProperty(navigator, 'getGamepads', {value: () => [{mapping:'standard', buttons:window.buttons}]});
    });
    const press = async (i) => {
      await page.evaluate(i => window.buttons[i].pressed = true, i);
      await page.waitForTimeout(160);
      await page.evaluate(i => window.buttons[i].pressed = false, i);
      await page.waitForTimeout(100);
    };
    await press(5);
    assert.equal(await focused(), 'tab:3');
    await press(4);
    assert.equal(await focused(), 'tab:2');
    await press(13);
    assert.match(await focused(), /^write:config:fg_engine:/);
    await press(13);
    assert.equal(await focused(), 'write:config:fg_engine:1');
    await press(0);
    await press(9);
    assert.equal(await focused(), 'apply');
    await press(0);
    await idle();
    assert.equal(config.fg_engine, 1);
    await press(1);
    assert.equal(await focused(), 'tab:2');
    await press(14);
    await press(0);
    assert.equal(await page.getAttribute('nav [aria-current]', 'data-act'), 'tab:1');

    for (const touch of [true, false]) {
      const screen = await browser.newPage({isMobile: touch, hasTouch: touch});
      screen.on('pageerror', e => errors.push(e));
      await screen.route('**/*', respond);
      await screen.goto('http://vice.test/');
      for (const width of touch ? [320,390] : [1280,1920,3840]) {
        await screen.setViewportSize({width, height: touch ? 844 : width * 9 / 16});
        for (const lang of ['en','pt','es','pl']) {
          await screen.selectOption('#headerLanguage', lang);
          for (let i = 0; i < 5; i++) {
            const button = screen.locator('[data-act="tab:' + i + '"]');
            if (touch) await button.tap();
            else await button.click();
            const label = [width,lang,i].join('/');
            assert.equal(await screen.getAttribute('nav [aria-current]', 'data-act'), 'tab:' + i, label);
            assert.equal(await screen.evaluate(() => document.documentElement.scrollWidth), width, label);
            const small = await screen.evaluate(() =>
              [...document.querySelectorAll('#viceux :is(button,select,input,summary)')]
                .filter(e => e.checkVisibility() && e.getBoundingClientRect().height < 43.9)
                .map(e => e.outerHTML.slice(0,80)));
            assert.deepEqual(small, [], label);
            if (process.env.PREVIEW && i === 2 && lang === 'en' && [390,1920].includes(width))
              await screen.screenshot({path:'/tmp/vice-lsfg-' + width + '.png', fullPage:touch});
          }
        }
      }
      if (touch) {
        await screen.tap('[data-act="tab:2"]');
        await screen.tap('[data-act="write:config:lsfg_flow:25"]');
        await screen.tap('[data-act="write:config:fg_mode:1"]');
        await screen.waitForSelector('#toast:not(:empty)');
        const toast = await screen.locator('#toast').boundingBox();
        const apply = await screen.locator('[data-act=apply]').boundingBox();
        assert.ok(toast.y + toast.height <= apply.y);
        await screen.tap('[data-act=apply]');
        await screen.waitForSelector('#pending', {state:'hidden'});
        assert.equal(config.lsfg_flow,25);
      }
      await screen.close();
    }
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
