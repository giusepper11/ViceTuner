// Local integration test. Uses an isolated Chromium profile and synthetic /api/status.
const fs=require('node:fs'), os=require('node:os'), path=require('node:path');
const {execFileSync}=require('node:child_process');
const assert=require('node:assert/strict');
const chrome=process.env.CHROME_BIN || (process.platform==='win32' ?
  'C:/Program Files/Google/Chrome/Application/chrome.exe':'chromium');
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'vt-bench-'));
const file=path.join(dir,'fixture.html');
const url=require('node:url').pathToFileURL(file).href;
let page;
if(process.argv[2]){
  const elf=fs.readFileSync(process.argv[2]);
  const start=elf.indexOf('<!DOCTYPE html>'), end=elf.indexOf('</html>',start);
  assert.ok(start>=0 && end>start);
  page=elf.toString('utf8',start,end+7);
} else {
  const ui=path.resolve(__dirname,'../../ui');
  page=fs.readFileSync(path.join(ui,'index.html'),'utf8').replace('<script src="benchmark.js"></script>',
    ()=>'<script>'+fs.readFileSync(path.join(ui,'benchmark.js'),'utf8')+'</script>');
}
function simulate(){
  let n=0;
  window.fetch=async()=>({ok:true,json:async()=>({
    version:'test',game_attached:1,telemetry_valid:1,fg_valid:1,attach_id:1,pid:2,
    sample_ms:10000+500*n,frame_count:n*20,fg_flips:n*20,fg_skips:0,sample_seq:n++,
    live_fps:40,drs_pct:50,cpu_temp_c:65,soc_temp_c:64,fg_reg_state:8,vrr_on:1,
    config:{fps:40,fg:1,fg_mode:1,res_pct:50},preset:0,camera:{},sliders:{}
  })});
  const blobs=[];
  URL.createObjectURL=b=>{blobs.push(b);return '#';};
  HTMLAnchorElement.prototype.click=()=>{};
  const get=k=>document.getElementById('bench'+k);
  function check(cond,msg){if(!cond)throw Error(msg);}
  window.addEventListener('load',async()=>{
    try {
      document.querySelector('[data-tab="4"]').click();
      check(get('Duration').value==='120','duration');
      get('Duration').value='30';
      get('Start').click();
      check(!get('Stop').disabled,'start');
      await new Promise(resolve=>setTimeout(resolve,31100));
      check(get('Stop').disabled && get('Status').textContent.includes('Complete'),'timer');
      check(document.querySelectorAll('#benchCharts canvas').length===4,'charts');
      const ctx=document.querySelector('#benchCharts canvas').getContext('2d');
      check(ctx.getImageData(0,0,720,220).data.some((v,i)=>i%4===2 && v===255),'plot');
      get('CSV').click(); get('JSON').click();
      check((await blobs[0].text()).includes('real_fps,fg_fps'),'csv');
      const a=JSON.parse(await blobs[1].text());
      check(a.summary.real_fps.avg===40 && a.summary.ms>=29000,'average');
      for(const id of ['A','B']){
        if(id==='B') for(const row of a.rows){row.real_fps=30;row.frames=15;}
        const dt=new DataTransfer();
        dt.items.add(new File([JSON.stringify(a)],id+'.json'));
        get(id).files=dt.files;
      }
      await get('B').onchange();
      check(get('Compare').textContent.includes('-10.00'),'comparison');
      get('Start').click();get('Stop').click();
      check(get('Status').textContent.includes('Stopped'),'manual stop');
      check(document.documentElement.scrollWidth<=innerWidth,'overflow');
      document.body.textContent='BENCH_OK';
    }catch(e){document.body.textContent='BENCH_FAIL '+e.message;}
  });
}
try{
  fs.writeFileSync(file,page.replace('<head>',()=>'<head><script>('+simulate.toString()+')()</script>'));
  for(const width of [390,1200]){
    const dom=execFileSync(chrome,['--headless','--disable-gpu','--no-first-run','--disable-background-networking',
      '--user-data-dir='+dir,'--window-size='+width+',870','--virtual-time-budget=36000','--dump-dom',url],
      {timeout:45000,encoding:'utf8',windowsHide:true,stdio:['ignore','pipe','pipe']});
    assert.ok(dom.includes('<body>BENCH_OK</body>'),dom.match(/<body>BENCH_FAIL[^<]*/)?.[0] || dom.slice(-220));
    console.log('PASS browser '+width);
  }
}finally{
  if(path.dirname(dir)===os.tmpdir() && path.basename(dir).startsWith('vt-bench-'))
    fs.rmSync(dir,{recursive:true,force:true,maxRetries:3});
}
