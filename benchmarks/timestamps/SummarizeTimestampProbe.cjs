const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const groups = new Map();
const order = values => values.toSorted((a, b) => a - b);
const percentile = (values, p) => order(values)[Math.ceil(p * values.length) - 1];

for (let run = 1; run <= 3; run++) {
  const text = fs.readFileSync(path.join(process.argv[2] || __dirname, `timestamp-probe-${run}.csv`), 'utf8');
  const log = fs.readFileSync(path.join(process.argv[2] || __dirname, `timestamp-probe-${run}.log`), 'utf8');
  assert(log.includes('adapter 10de:2b85') && log.includes('final completed fence 144'));
  const [header, ...lines] = text.trim().split(/\r?\n/);
  const keys = header.split(',');
  const rows = lines.map(line => Object.fromEntries(line.split(',').map((v, i) => [keys[i], Number(v)])));
  assert.equal(rows.length, 120);
  for (let i = 0; i < rows.length; i += 2) {
    const pair = rows.slice(i, i + 2), off = pair.find(row => row.enabled === 0), on = pair.find(row => row.enabled === 1);
    assert(off && on && off.pair === on.pair && off.transitions === on.transitions && off.groups === on.groups);
    assert(off.stamps === 0 && on.stamps === on.transitions + 2 && off.verified_words === on.verified_words);
    assert.equal(off.verified_words, off.groups * off.transitions * 32);
    const key = `${off.groups}x32 threads, ${off.transitions} transitions`;
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push({ run, off: off.gpu_ms, on: on.gpu_ms,
      gpu: on.gpu_ms-off.gpu_ms, record: on.record_ms-off.record_ms });
  }
}
for (const [work, rows] of groups) {
  const values = field => rows.map(r => r[field]);
  assert.equal(rows.length,45);
  console.log(JSON.stringify({work,pairs:rows.length,medianOffMs:percentile(values('off'),0.5),
    medianOnMs:percentile(values('on'),0.5),pairedMedianGpuMs:percentile(values('gpu'),0.5),
    pairedP95GpuMs:percentile(values('gpu'),0.95),pairedMedianCmdRecordMs:percentile(values('record'),0.5),
    perRunGpuMedians:[1,2,3].map(run => percentile(rows.filter(row => row.run === run).map(row=>row.gpu),0.5)),
    positivePairs:rows.filter(row => row.gpu > 0).length}));
}
