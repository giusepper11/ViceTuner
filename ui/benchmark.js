// Session math is independent of the DOM. All rates use console time.
const Benchmark = (() => {
  const schema = 'vicetuner.bench/1';
  const keys = ['real_fps','fg_fps','frame_ms','drs_pct','cpu_c','soc_c'];
  const valid = j => j && j.game_attached && j.telemetry_valid && j.config &&
    [j.pid,j.attach_id,j.sample_seq,j.sample_ms,j.frame_count].every(Number.isSafeInteger);
  const settings = j => JSON.stringify([j.config,j.camera,j.sliders,j.preset,j.lod_lock,j.sky_fix,j.quality_lock]);
  function start(j, seconds) {
    if (!valid(j)) throw Error('Waiting for game telemetry');
    const data = {schema, started:new Date().toISOString(), seconds, target:j.config.fps || 40,
      initial:j, rows:[], reason:'Recording'};
    let prev = j, last = j;
    const signature = settings(j);
    function issue(event, at_ms) {
      data.rows.push({at_ms,event});
      prev = null;
    }
    function sample(next) {
      const at = next.sample_ms - j.sample_ms;
      if (!next.game_attached || next.pid !== j.pid || next.attach_id !== j.attach_id)
        return 'Game detached or restarted';
      if (settings(next) !== signature) return 'Settings changed';
      if (next.sample_ms===last.sample_ms && next.sample_seq===last.sample_seq) return;
      if (at<0 || next.sample_ms<last.sample_ms || next.sample_seq<last.sample_seq)
        return 'Counters reset';
      last=next;
      if (!valid(next)) {
        issue('Invalid sample', Number.isFinite(at) ? at : null);
        return;
      }
      const p = prev;
      prev = next;
      if (!p) return;
      const dt = next.sample_ms - p.sample_ms;
      const count = next.frame_count - p.frame_count;
      const seq = next.sample_seq - p.sample_seq;
      if (dt <= 0 || seq <= 0 || count < 0) return 'Counters reset';
      if (seq > 1 || dt > 1250) {
        data.rows.push({at_ms:at,dt_ms:dt,event:'Gap',missed:seq-1,seq:next.sample_seq});
        return;
      }
      const fg = !!j.config.fg;
      const ready = fg && p.fg_valid && next.fg_valid &&
        [next.fg_flips,p.fg_flips,next.fg_skips,p.fg_skips].every(Number.isSafeInteger);
      const flips = ready ? next.fg_flips-p.fg_flips : null;
      const skips = ready ? next.fg_skips-p.fg_skips : null;
      if (ready && (flips < 0 || skips < 0)) return 'FG counters reset';
      const fps = count*1000/dt;
      data.rows.push({at_ms:at,dt_ms:dt,seq:next.sample_seq,frames:count,flips,skips,
        real_fps:fps,fg_fps:ready ? flips*1000/dt : null,frame_ms:count ? dt/count : null,
        drs_pct:next.drs_pct || null,cpu_c:next.cpu_temp_c>0 ? next.cpu_temp_c : null,
        soc_c:next.soc_temp_c>0 ? next.soc_temp_c : null,vrr:next.vrr_on,
        below:fps < data.target,fg_idle:!!ready && flips===0,
        event:!fg ? 'FG off' : !ready ? 'FG unavailable' : flips===0 ? 'No FG submissions' : 'OK'});
    }
    return {data,sample,issue};
  }

  function summary(data) {
    const rows = data.rows.filter(r=>Number.isFinite(r.real_fps));
    const sum = (list,k)=>list.reduce((n,r)=>n+r[k],0);
    const fgRows = rows.filter(r=>Number.isFinite(r.flips));
    const out = {ms:sum(rows,'dt_ms'),fg_ms:sum(fgRows,'dt_ms'),
      skips:fgRows.length ? sum(fgRows,'skips') : null, gaps:data.rows.length-rows.length,
      below_ms:sum(rows.filter(r=>r.below),'dt_ms'),
      idle_ms:sum(rows.filter(r=>r.fg_idle),'dt_ms')};
    for (const key of keys) {
      const list=rows.filter(r=>Number.isFinite(r[key]));
      const vals=list.map(r=>r[key]);
      // Total elapsed time includes stalled windows even when zero frames completed.
      const avg=key==='frame_ms' ? out.ms/sum(rows,'frames') :
        list.reduce((n,r)=>n+r[key]*r.dt_ms,0)/sum(list,'dt_ms');
      out[key]={avg:Number.isFinite(avg)?avg:null,min:vals.length?Math.min(...vals):null,
        max:vals.length?Math.max(...vals):null};
    }
    return out;
  }

  function csv(data) {
    const cols=['at_ms','dt_ms','seq','frames','flips','skips',...keys,'vrr','below','fg_idle','event','missed'];
    const c=data.initial.config;
    const meta=[data.started,data.target,data.seconds,data.reason,c.fg,c.fg_mode,c.res_pct,c.drs];
    return ['started,target,seconds,reason,fg,fg_mode,res_pct,drs,'+cols.join(','),
      ...data.rows.map(r=>[...meta,...cols.map(k=>r[k])].join(','))].join('\r\n');
  }
  function read(text) {
    const data=JSON.parse(text);
    if (!data || data.schema!==schema || !valid(data.initial) || !Array.isArray(data.rows) ||
        data.rows.length>2000 || !data.rows.some(r=>Number.isFinite(r.real_fps)) ||
        data.rows.some(r=>!r || typeof r.event!=='string' ||
          ('real_fps' in r && (![r.real_fps,r.dt_ms,r.frames].every(Number.isFinite) || r.dt_ms<=0))))
      throw Error('Select a ViceTuner benchmark JSON with valid samples.');
    return data;
  }
  return {start,summary,csv,read,keys,valid};
})();
if (typeof module !== 'undefined') module.exports=Benchmark;

// Browser-only presentation. No samples are written back to the console.
function mountBenchmark(pollEvery) {
  const el = name=>document.getElementById('bench'+name);
  const fmt = n=>Number.isFinite(n) ? n.toFixed(2) : '—';
  const labels = ['Real FPS','FG submitted/s','Frame interval (ms)','DRS request (%)','CPU (°C)','SoC (°C)'];
  const colors = ['#64b7ff','#46dba7'];
  const charts = [[0,1],[2],[3],[4,5]].map(indices=>{
    const figure=document.createElement('figure');
    figure.innerHTML='<figcaption>'+indices.map(i=>'<b>'+labels[i]+'</b>').join('')+
      '</figcaption><canvas width="720" height="220"></canvas>';
    el('Charts').appendChild(figure);
    return {indices,figure};
  });
  function draw(rows,end) {
    for(const {indices,figure} of charts) {
      const ctx=figure.querySelector('canvas').getContext('2d');
      const values=indices.map(i=>rows.map(r=>r[Benchmark.keys[i]]));
      const valid=values.flat().filter(Number.isFinite);
      const low=valid.length ? Math.max(0,Math.floor(Math.min(...valid))-1) : 0;
      const high=Math.ceil(Math.max(...valid,low+1))+1;
      ctx.clearRect(0,0,720,220);
      ctx.font='20px sans-serif';
      ctx.fillStyle='#aaaab4';
      ctx.strokeStyle='#313139';
      for(const y of [20,100,180]) {
        ctx.beginPath(); ctx.moveTo(70,y); ctx.lineTo(716,y); ctx.stroke();
        if(valid.length) ctx.fillText(String(Math.round(high-(high-low)*(y-20)/160)),0,y+6);
      }
      ctx.fillText('0 s',70,214);
      ctx.fillText((end/1000).toFixed(1)+' s',626,214);
      values.forEach((series,k)=>{
        figure.querySelectorAll('b')[k].textContent=labels[indices[k]]+'  '+fmt(series[series.length-1]);
        ctx.strokeStyle=colors[k]; ctx.lineWidth=3; ctx.beginPath();
        let connected=false;
        series.forEach((v,i)=>{
          if(!Number.isFinite(v)){connected=false;return;}
          const y=20+160*(high-v)/(high-low);
          const x=70+646*rows[i].at_ms/end;
          if(!connected) ctx.moveTo(x-646*rows[i].dt_ms/end,y);
          ctx.lineTo(x,y); connected=true;
        });
        ctx.stroke(); ctx.lineWidth=1;
      });
    }
  }

  function table(parent,head,rows) {
    const t=document.createElement('table');
    for(const [i,row] of [head,...rows].entries()) {
      const tr=t.insertRow();
      for(const cell of row) {
        const td=document.createElement(i?'td':'th');
        td.textContent=cell;
        tr.appendChild(td);
      }
    }
    parent.replaceChildren(t);
  }
  function metrics(s) {
    return [...Benchmark.keys.map(k=>s[k].avg),s.skips,s.ms/1000,s.fg_ms/1000,s.below_ms/1000,
      s.fg_ms?s.idle_ms/1000:null,s.gaps];
  }
  const allLabels=labels.concat(['FG skips','Valid time (s)','FG coverage (s)','Below target (s)','No FG sends (s)','Interruptions']);
  function events(rows) {
    const lines=[];
    let last;
    for(const r of rows) {
      const flags=[];
      if(r.below) flags.push('Below target');
      if(r.event!=='OK' && r.event!=='FG off') flags.push(r.event);
      if(r.skips) flags.push(r.skips+' skipped');
      if(r.missed) flags.push(r.missed+' missing');
      if(!flags.length){last=null; continue;}
      const text=flags.join(' · ');
      const start=r.at_ms-(r.dt_ms||0);
      if(last && last.text===text && last.end===start && !r.skips) last.end=r.at_ms;
      else {last={start,end:r.at_ms,text}; lines.push(last);}
    }
    return lines.map(l=>fmt(l.start/1000)+'–'+fmt(l.end/1000)+' s  '+l.text).join('\n') || 'No events';
  }
  let run, latest, running=false, timer, began, lastSeen, lastFresh, stale=false;
  let arming=false;
  function render() {
    const d=run.data, s=Benchmark.summary(d), vals=metrics(s);
    el('Progress').value=d.elapsed_ms/1000;
    const vrr=latest?.vrr_on ?? -1;
    const state=running && (!latest || stale) ? 'Signal lost' : d.reason;
    el('Status').textContent=[state,fmt(d.elapsed_ms/1000)+' / '+d.seconds+' s',
      'Target '+d.target+' FPS','VRR '+(vrr<0?'unknown':vrr?'on':'off'),
      'Sampled '+fmt(s.ms/1000)+' s'].join('  ·  ');
    table(el('Summary'),['Metric','Avg / total','Min','Max'],allLabels.map((name,i)=>{
      const stat=s[Benchmark.keys[i]];
      return [name,fmt(vals[i]),fmt(stat?.min),fmt(stat?.max)];
    }));
    el('Events').textContent=events(d.rows);
    draw(d.rows,Math.max(1000,d.elapsed_ms,d.rows[d.rows.length-1]?.at_ms||0));
  }
  function controls(){
    el('Start').disabled=arming || running || !Benchmark.valid(latest) || stale;
    el('Stop').disabled=!running && !arming;
    el('Duration').disabled=running || arming;
    el('JSON').disabled=el('CSV').disabled=running || arming || !run;
  }
  function finish(reason) {
    if(arming){
      arming=false; clearTimeout(timer); pollEvery(1000); controls();
      el('Status').textContent=reason;
      return;
    }
    if(!running) return;
    running=false;
    clearInterval(timer);
    run.data.elapsed_ms=Math.round(performance.now()-began);
    run.data.reason=reason;
    if(!run.data.rows.length) run.issue('No intervals',run.data.elapsed_ms);
    run.data.summary=Benchmark.summary(run.data);
    pollEvery(1000); controls(); render();
  }
  function tick(){
    const now=performance.now();
    run.data.elapsed_ms=Math.round(now-began);
    if(now-lastFresh>1500 && !stale) {
      stale=true; run.issue('Stale telemetry',run.data.elapsed_ms);
    }
    if(run.data.elapsed_ms>=run.data.seconds*1000+1500) finish('Timeout');
    else render();
  }
  el('Start').onclick=()=>{
    if(!Benchmark.valid(latest) || performance.now()-lastFresh>1500) {
      el('Status').textContent='Waiting for a fresh sample';
      return;
    }
    // Anchor at a fresh console sample so pre-start gameplay cannot affect the run.
    arming=true;
    el('Status').textContent='Waiting for first sample…';
    controls(); pollEvery(500);
    timer=setTimeout(()=>finish('No fresh sample'),3000);
  };
  function begin() {
    clearTimeout(timer); arming=false;
    const seconds=Number(el('Duration').value);
    run=Benchmark.start(latest,seconds);
    el('Progress').max=seconds;
    running=true; began=performance.now();
    controls(); timer=setInterval(tick,500); tick();
  }
  el('Stop').onclick=()=>finish('Stopped');
  function receive(j) {
    const now=performance.now();
    const id=[j.pid,j.attach_id,j.sample_seq,j.sample_ms].join('/');
    const fresh=lastSeen!==id;
    if(fresh){lastFresh=now;lastSeen=id;stale=false;}
    else if(!running && now-lastFresh>1500) stale=true;
    latest=j;
    if(arming){
      if(fresh && Benchmark.valid(j)) begin();
    } else if(running) {
      const reason=run.sample(j);
      if(reason) finish(reason);
      else if(j.sample_ms-run.data.initial.sample_ms>=run.data.seconds*1000) finish('Complete');
    } else if(!run) {
      el('Status').textContent=Benchmark.valid(j) && !stale?'Ready · capture a session before changing settings':'Waiting for game telemetry';
    }
    controls();
  }
  function offline(){
    if(running && latest) run.issue('Disconnected',Math.round(performance.now()-began));
    latest=null; controls();
    if(!run) el('Status').textContent='Disconnected';
  }
  for(const format of ['CSV','JSON']) el(format).onclick=()=>{
    const data=run.data;
    const json=format==='JSON';
    const blob=new Blob([json?JSON.stringify(data,null,2):Benchmark.csv(data)],
      {type:json?'application/json':'text/csv;charset=utf-8'});
    const a=document.createElement('a');
    a.href=URL.createObjectURL(blob);
    a.download='ViceTuner-'+data.started.replace(/[:.]/g,'-')+'.'+format.toLowerCase();
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(()=>URL.revokeObjectURL(a.href),30000);
  };
  async function compare() {
    const box=el('Compare');
    box.textContent='';
    const files=[el('A').files[0],el('B').files[0]];
    if(files.some(f=>!f)) return;
    try {
      if(files.some(f=>f.size>2000000)) throw Error('File exceeds 2 MB');
      const data=await Promise.all(files.map(async f=>Benchmark.read(await f.text())));
      const [a,b]=data.map(d=>metrics(Benchmark.summary(d)));
      table(box,['Metric','A','B','B − A'],allLabels.map((name,i)=>[name,fmt(a[i]),fmt(b[i]),
        a[i]==null || b[i]==null ? '—' : fmt(b[i]-a[i])]));
      const note=document.createElement('p');
      note.textContent=data.map((d,i)=>{
        const c=d.initial.config;
        return (i?'B':'A')+' · '+d.target+' FPS · '+(c.fg?['Low latency','Smooth 2×','Smooth 3×'][c.fg_mode]:'FG off')+
          ' · '+c.res_pct+'% · DRS '+(c.drs||'off')+' · '+d.reason;
      }).join('   /   ');
      box.prepend(note);
    }catch(e){box.textContent='Cannot compare. Choose two valid ViceTuner JSON exports.';}
  }
  el('A').onchange=el('B').onchange=compare;
  draw([],120000);
  return {receive,offline};
}
