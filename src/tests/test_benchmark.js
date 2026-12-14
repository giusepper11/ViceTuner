// node --test src/tests/test_benchmark.js
const test=require('node:test');
const assert=require('node:assert/strict');
const B=require('../../ui/benchmark.js');
function snap(i, fps=40, change={}) {
  return {pid:12,attach_id:1,sample_seq:i,sample_ms:10000+i*500,game_attached:1,
    telemetry_valid:1,fg_valid:1,frame_count:i*fps/2,fg_flips:i*fps/2,fg_skips:0,
    drs_pct:50,cpu_temp_c:60,soc_temp_c:65,vrr_on:1,config:{fg:1,fps},...change};
}
for(const fps of [30,40,60]) test(fps+' FPS · all durations, duplicate reads, round-trip',()=>{
  for(const seconds of [30,60,120,300]) {
    const run=B.start(snap(0,fps),seconds);
    for(let i=1;i<=seconds*2;i++){
      const next=snap(i,fps);
      run.sample(next);
      run.sample(next);
    }
    const data=B.read(JSON.stringify(run.data)), s=B.summary(data);
    assert.equal(s.ms,seconds*1000);
    assert.equal(s.real_fps.avg,fps);
    assert.equal(s.fg_fps.avg,fps);
    assert.equal(s.frame_ms.avg,1000/fps);
    assert.equal(s.below_ms,0);
    assert.equal(s.idle_ms,0);
    assert.equal(B.csv(data).split('\r\n').length,seconds*2+1);
    assert.equal(B.csv(data),B.csv(run.data));
  }
});
test('weighted rates, FG stalls, variable intervals, DRS and temperatures',()=>{
  const r=B.start(snap(0),30);
  r.sample(snap(1));
  r.sample(snap(2,40,{sample_ms:11500,fg_flips:20,fg_skips:20,drs_pct:47,cpu_temp_c:0}));
  const s=B.summary(r.data);
  assert.equal(s.real_fps.avg,40/1.5);
  assert.equal(s.real_fps.min,20);
  assert.equal(s.real_fps.max,40);
  assert.equal(s.frame_ms.avg,37.5);
  assert.equal(s.below_ms,1000);
  assert.equal(s.idle_ms,1000);
  assert.equal(s.skips,20);
  assert.equal(s.drs_pct.avg,48);
  assert.equal(s.cpu_c.avg,60);
  assert.match(B.csv(r.data),/No FG submissions/);
});
test('gaps, network failures and invalid counters never invent FPS',()=>{
  const r=B.start(snap(0),30);
  r.sample(snap(2));
  r.issue('Disconnected',1200);
  r.sample(snap(4));
  r.sample(snap(5,40,{telemetry_valid:0}));
  r.sample(snap(6));
  r.sample(snap(7,40,{fg_valid:0}));
  const s=B.summary(r.data);
  assert.equal(s.gaps,3);
  assert.equal(s.ms,500);
  assert.equal(s.fg_ms,0);
  assert.equal(s.fg_fps.avg,null);
  assert.equal(r.data.rows[0].missed,1);
  for(const change of [{pid:13},{attach_id:2},{game_attached:0},{frame_count:0},{fg_flips:0},{config:{fps:30}}])
    assert.ok(B.start(snap(1),30).sample(snap(2,40,change)));
  assert.throws(()=>B.read('{}'));
  assert.throws(()=>B.start(null,30));
});
test('FG off, stalled frame counter and 3x submissions',()=>{
  const off={config:{fps:40,fg:0}};
  const r=B.start(snap(0,40,off),30);
  r.sample(snap(1,40,{...off,frame_count:0}));
  const s=B.summary(r.data);
  assert.equal(s.real_fps.avg,0);
  assert.equal(s.frame_ms.avg,null);
  assert.equal(s.fg_ms,0);
  assert.equal(s.skips,null);
  const t=B.start(snap(0),30);
  t.sample(snap(1,40,{fg_flips:40}));
  assert.equal(B.summary(t.data).fg_fps.avg,80);
});
