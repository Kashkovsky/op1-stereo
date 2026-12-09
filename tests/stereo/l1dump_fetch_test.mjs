// Host test: tools/stereo/l1dump_fetch.html's fetch against the device's real replies. l1dump_test wrote them
// (l1dump_replies.bin: u32 offset, u8 length, the SysEx reply from devupd/du.c du_handle) next to the dump they came
// from (l1dump_served.bin). A fake MIDI port answers each request with the recorded reply for its offset, under the
// request's seq. Checks: the page assembles exactly the dump file, survives a lost reply and a late one, and reports a
// firmware without the command. Usage: node tests/stereo/l1dump_fetch_test.mjs <out-dir> (tests/stereo/run.sh).
// Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

const out = process.argv[2];
const page = readFileSync(fileURLToPath(new URL('../../tools/stereo/l1dump_fetch.html', import.meta.url)), 'utf8');
const script = page.match(/<script>([\s\S]*)<\/script>/)[1];
const el = () => ({ onclick: null, value: 0, textContent: '', innerHTML: '', appendChild() {} });
const ctx = { document: { getElementById: el, createElement: el, body: el() }, navigator: {}, setTimeout, clearTimeout,
              Uint8Array, Array, Error, Promise, URL, Blob };
vm.createContext(ctx);
vm.runInContext(script, ctx);

const dump = readFileSync(`${out}/l1dump_served.bin`), recs = readFileSync(`${out}/l1dump_replies.bin`);
const replies = new Map();
for (let i = 0; i < recs.length;) {
  const off = recs.readUInt32LE(i), n = recs[i + 4];
  replies.set(off, recs.subarray(i + 5, i + 5 + n)); i += 5 + n;
}

let fails = 0, checks = 0;
const check = (c, msg) => { checks++; if (!c) { fails++; console.log('FAIL', msg); } };

function device({ drop = new Set(), late = new Set(), status = 0 } = {}) {   // a fake OP-1 on a MIDI port pair
  const input = { onmidimessage: null }, seen = new Map();
  const output = {
    send(m) {
      const p = ctx.unpack7(Array.from(m.slice(8, m.length - 1))), off = (p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24) >>> 0;
      const k = (seen.get(off) || 0) + 1; seen.set(off, k);
      let r = Uint8Array.from(replies.get(off) || []);
      if (status) r = Uint8Array.from([0xF0, 0, 0x20, 0x76, 0x7D, 0x4F, 0, 0, ...ctx.pack7([status]), 0xF7]);
      r[6] = m[6]; r[7] = m[7];                                              // the request's seq
      if (drop.has(off) && k === 1) return;                                  // the first reply is lost
      const send = () => input.onmidimessage && input.onmidimessage({ data: r });
      if (late.has(off) && k === 1) setTimeout(send, 60); else setTimeout(send, 0);   // late: after the page gave up
    },
  };
  return { input, output, seen };
}

let progressed = 0;
const got = await ctx.fetchDump(device().input, device().output, () => progressed++, 200).catch(e => e);
// (two devices above: the input never answers the output's requests, so this must fail)
check(got instanceof Error && /no answer/.test(got.message), `unanswered: ${got && got.message}`);

const d = device({ drop: new Set([64 * 10]), late: new Set([64 * 20]) });
const data = await ctx.fetchDump(d.input, d.output, () => progressed++, 30);
check(data.length === dump.length && Buffer.from(data).equals(dump), `assembled ${data.length} of ${dump.length} bytes`);
check(d.seen.get(640) === 2 && d.seen.get(1280) === 2, 'a lost and a late reply are asked again');
check(progressed === Math.ceil(dump.length / 64), `progress per message: ${progressed}`);

const e1 = await ctx.fetchDump(...Object.values(device({ status: 1 })).slice(0, 2), () => {}, 30).catch(e => e);
check(/no L1 dump command/.test(e1.message), `format status: ${e1.message}`);
const e7 = await ctx.fetchDump(...Object.values(device({ status: 7 })).slice(0, 2), () => {}, 30).catch(e => e);
check(/make one first/.test(e7.message), `I/O status: ${e7.message}`);

console.log(`${fails ? 'FAIL' : 'ok'}: ${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
