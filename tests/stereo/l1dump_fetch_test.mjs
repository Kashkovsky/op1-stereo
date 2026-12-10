// Host test: tools/stereo/l1dump_fetch.html's two jobs against the device's real replies. l1dump_test wrote them:
// l1dump_replies.bin (u32 offset, u8 length, the L1DUMP reply from devupd/du.c du_handle) next to the dump they came
// from (l1dump_served.bin), and l1dump_make.bin (u8 action, u8 length, the L1MAKE reply) for the whole make exchange.
// l1dump_stats.bin (u8 group, u8 length, the STATS reply) covers the page's third job, the read-only counters.
// A fake MIDI port answers each request with the recorded reply, under the request's seq. Checks: Make dump asks once
// and polls to the end, a refused or failed dump says why, the fetch assembles exactly the dump file, survives a lost
// reply and a late one, the stats come back whole, and a firmware without the commands is reported.
// Usage: node tests/stereo/l1dump_fetch_test.mjs <out-dir> (tests/stereo/run.sh).
// Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

const out = process.argv[2];
const page = readFileSync(fileURLToPath(new URL('../../tools/stereo/l1dump_fetch.html', import.meta.url)), 'utf8');
const script = page.match(/<script>([\s\S]*)<\/script>/)[1];
const el = () => ({ onclick: null, value: 0, textContent: '', innerHTML: '', appendChild() {} });
const ctx = { document: { getElementById: el, createElement: el, body: el() }, navigator: {}, setTimeout, clearTimeout,
              Date, Uint8Array, Array, Error, Promise, URL, Blob };
vm.createContext(ctx);
vm.runInContext(script, ctx);

const dump = readFileSync(`${out}/l1dump_served.bin`), recs = readFileSync(`${out}/l1dump_replies.bin`);
const replies = new Map();
for (let i = 0; i < recs.length;) {
  const off = recs.readUInt32LE(i), n = recs[i + 4];
  replies.set(off, recs.subarray(i + 5, i + 5 + n)); i += 5 + n;
}
const made = readFileSync(`${out}/l1dump_make.bin`), makeRecs = [];
for (let i = 0; i < made.length;) {
  const action = made[i], n = made[i + 1];
  makeRecs.push({ action, reply: made.subarray(i + 2, i + 2 + n) }); i += 2 + n;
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

function maker(replies, lost = new Set()) {     // an OP-1 that answers L1MAKE from `replies`, in order, the last one on
  const input = { onmidimessage: null }, actions = [];   // repeat; an empty list never answers. `lost`: reply indexes
  let at = 0;                                            // the OP-1 sends and the host never sees
  const output = {
    send(m) {
      actions.push(ctx.unpack7(Array.from(m.slice(8, m.length - 1)))[0]);
      if (!replies.length) return;
      const i = at < replies.length ? at++ : replies.length - 1;
      if (lost.has(i)) return;
      const r = Uint8Array.from(replies[i]);
      r[6] = m[6]; r[7] = m[7];                                              // the request's seq
      setTimeout(() => input.onmidimessage && input.onmidimessage({ data: r }), 0);
    },
  };
  return { input, output, actions };
}
const u32 = v => [v & 255, v >> 8 & 255, v >> 16 & 255, v >>> 24];
const makeReply = (status, state, why, done = 0, total = 65584) =>            // one the device never gave (refusals)
  Uint8Array.from([0xF0, 0, 0x20, 0x76, 0x7D, 0x50, 0, 0,
                   ...ctx.pack7([status, state, why, ...u32(done), ...u32(total)]), 0xF7]);
const shortReply = (status, cmd = 0x50) =>
  Uint8Array.from([0xF0, 0, 0x20, 0x76, 0x7D, cmd, 0, 0, ...ctx.pack7([status]), 0xF7]);

let polled = 0;
const dev = maker(makeRecs.map(r => r.reply));
const size = await ctx.makeDump(dev.input, dev.output, () => polled++, 30, 0);
check(size === dump.length, `made a dump of ${size} bytes (the file is ${dump.length})`);
check(dev.actions.join() === makeRecs.map(r => r.action).join(),
      `one start then ${dev.actions.length - 1} status polls, as the device answered`);
check(polled === makeRecs.length - 1, `progress per poll: ${polled}`);

// a start whose reply was lost: the retry is told a dump is already running, which is this one. Poll it, don't fail.
const late = maker([makeReply(0, 1, 0), makeReply(2, 1, 5), makeReply(0, 2, 0, 65584)], new Set([0]));
const after = await ctx.makeDump(late.input, late.output, () => {}, 30, 0);
check(after === 65584, `a lost start reply still ends in a dump: ${after}`);
check(late.actions.join() === '1,1,0', `start, start again, then poll: ${late.actions.join()}`);

const refused = await ctx.makeDump(...Object.values(maker([makeReply(2, 2, 1)])).slice(0, 2), () => {}, 30, 0).catch(e => e);
check(/stop the tape first/.test(refused.message), `refused: ${refused.message}`);
let bar = -1;                                            // FAILED is reported before progress resets the bar
const failedBar = await ctx.makeDump(...Object.values(maker([makeReply(0, 1, 0), makeReply(0, 1, 0, 2096),
                                                             makeReply(0, 3, 4)])).slice(0, 2),
                                     n => { bar = n; }, 30, 0).catch(e => e);
check(/file write/.test(failedBar.message) && bar === 2096, `the bar keeps the last count: ${bar}`);
const stuck = await ctx.makeDump(...Object.values(maker([makeReply(0, 1, 0), makeReply(0, 1, 0, 2096)])).slice(0, 2),
                                 () => {}, 30, 0, 20).catch(e => e);
check(/did not finish the dump within 20 ms \(2096 of 65584 bytes\)/.test(stuck.message), `stuck: ${stuck.message}`);
const failed = await ctx.makeDump(...Object.values(maker([makeReply(0, 1, 0), makeReply(0, 3, 4)])).slice(0, 2),
                                  () => {}, 30, 0).catch(e => e);
check(/file write on the OP-1 failed/.test(failed.message), `failed while it ran: ${failed.message}`);
const noCmd = await ctx.makeDump(...Object.values(maker([shortReply(1)])).slice(0, 2), () => {}, 30, 0).catch(e => e);
check(/no L1 dump command/.test(noCmd.message), `a core without L1MAKE: ${noCmd.message}`);
const mute = await ctx.makeDump(...Object.values(maker([])).slice(0, 2), () => {}, 5, 0).catch(e => e);
check(/no answer/.test(mute.message), `unanswered start: ${mute.message}`);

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

// STATS: the device's own reply to the one group the page asks for (devupd/du.c DU_STATS, recorded by l1dump_test)
const statsRec = readFileSync(`${out}/l1dump_stats.bin`);
const statsReply = statsRec.subarray(2, 2 + statsRec[1]);
const sd = maker([statsReply]);
const words = await ctx.readStats(sd.input, sd.output, 30);
const wantWords = Array.from({ length: 12 }, (_, i) => (i === 3 ? 0xFFFFFFFF : 0x01020300 + i));
check(sd.actions.join() === '0', `one request for group 0: ${sd.actions.join()}`);
check(words.join() === wantWords.join(), `the counters come back whole: ${words.join()}`);
const text = ctx.statsText(words);
check(/pair-writer blocks: 16909060/.test(text), `named lines: ${text.split('\n')[4]}`);
check(/pair-writer cycles a block: 254 \(of 580499\)/.test(text), `cycles a block: ${text}`);
const noStats = await ctx.readStats(...Object.values(maker([shortReply(1, 0x51)])).slice(0, 2), 30).catch(e => e);
check(/no stats command/.test(noStats.message), `a core without STATS: ${noStats.message}`);
const quiet = await ctx.readStats(...Object.values(maker([])).slice(0, 2), 5).catch(e => e);
check(/no answer/.test(quiet.message), `unanswered stats: ${quiet.message}`);

console.log(`${fails ? 'FAIL' : 'ok'}: ${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
