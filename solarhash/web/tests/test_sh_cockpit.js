// SPDX-License-Identifier: Elastic-2.0
// SolarHash firmware for the Avalon Nano 3S – tests of web/sh-cockpit.js (cockpit, 0.8.0, ADR-0029).
// Copyright (c) 2026, Libor Šaněk / SolarHash.
// CZ: Test kokpitu: výpočty, výstrahy, všech 10 stránek a každé tlačítko proti falešnému Nanu.
//
// 1. pure functions: route, derive, MASTER WARN/CAUT, day bands, chip commands, password check
// 2. every page renders from real-shaped data without "undefined" / "NaN" and with a way back
// 3. every control sends exactly the command the firmware knows (and nothing for a refusal)
// 4. the files are served: civetweb list, recipe, fonts, licence, sh-build checks
"use strict";
const fs = require("fs");
const path = require("path");
const assert = require("assert");
const vm = require("vm");

const WEB = path.join(__dirname, "..");
const ROOT = path.join(WEB, "..", "..");
const C = require(path.join(WEB, "sh-cockpit.js"));
const RAWFIX = JSON.parse(fs.readFileSync(path.join(__dirname, "estats_all.fixture.json"), "utf8"));
/* the fixture's chips run 1.9–3.6 % errors (chip page tests); a healthy Nano for the cockpit: 1.5 % */
const FIX = JSON.parse(JSON.stringify(RAWFIX));
(hb => hb.C_00_01.forEach((v, i) => { hb.C_00_01[i] = Math.round(hb.C_00_00[i] * 0.015); }))(FIX.STATS[0].HBinfo.HB_0_Info);
let fails = 0, oks = 0;
async function check(name, fn) {
    try { await fn(); oks++; console.log("  ok: " + name); }
    catch (e) { fails++; console.log("  FAIL: " + name + "\n        " + (e && e.stack ? e.stack.split("\n").slice(0, 3).join("\n        ") : e)); }
}
const msg = m => ({STATUS: [{STATUS: "I", Msg: m}]});
const TUNE = "PROFILE[mode 2 volt 3730 freq 426 off 5:-20 7:+4] BOOST[on] AUTO[idle] CHIPS[ok] LOW[0]";
const FAN = "FIXED[auto] TARGET[0:def 1:def 2:92] NIGHT[0 22-7] NMODE[0 22-7] CLOCK[14:05]";
const HEALTH = "HEALTH[start 1/5 unclean 0/1 chip 0/3 gave 0/0 wifi 0/7 boot 0/0 safety 0/1] LAST[chip 1796374800 chip 12]";
/* 0.8.4: the cgminer "pools" answer of the Nano (field names from mc_api_cmds_json.c) */
const POOLS = {STATUS: [{STATUS: "S"}], POOLS: [
    {POOL: 0, URL: "stratum+tcp://pool.example:3333", Status: "Alive", "Stratum Active": true, Accepted: 120, Rejected: 1, User: "w1",
        "Last Share Time": Math.floor(new Date(2026, 11, 11, 14, 4, 30).getTime() / 1000), "Last Share Difficulty": 10000, "Stratum Difficulty": 10000,
        "Best Share": 1234567, "Current Block Height": 930000, "Difficulty Accepted": 120 * 10000},
    {POOL: 1, URL: "stratum+tcp://backup.example:3333", Status: "Alive", "Stratum Active": false, Accepted: 0, Rejected: 0, User: "w1",
        "Last Share Time": 0, "Difficulty Accepted": 0}]};
const DASH = {mac: "AA:BB:CC:DD:EE:FF", address: "stratum+tcp://pool.example:3333", worker: "w1", accepted: 120,
    pool1: "stratum+tcp://pool.example:3333", worker1: "w1", pool2: "stratum+tcp://backup.example:3333", worker2: "w1", pool3: "", worker3: "",
    reject: 1, rejected_percentage: "0.8", ping: 31, pool_status: "1", version: "0.8.0"};
function raw(o) {
    o = o || {};
    return {estats: o.estats || FIX, power: msg(o.power || "PMW[133750] VIN[27440] GHSspd[6553.00] JTH[20.411]"),
        tune: msg(o.tune || TUNE), fan: msg(o.fan || FAN), health: msg(o.health || HEALTH),
        net: msg(o.net || "IF[wlan0] QUAL[47] LEVEL[-63] NOISE[0] RETRY[0] MISC[0] BEACON[0] PS[off]"), dash: o.dash || DASH, pools: o.pools || POOLS,
        light: msg(o.light || "LIGHT[on] STATE[none] W[] C[]"), /* ADR-0047 */
        sound: msg(o.sound || "SOUND[on blk warn pov caut]"), /* krok 91 */
        app: o.app ? msg(o.app) : null, /* krok 159 */
        split: o.split ? msg(o.split) : null, /* 0.9.0 */
        sv2: o.sv2 ? msg(o.sv2) : null, /* 0.10.0 */
        flash: o.flash ? msg(o.flash) : null, /* ADR-0102 */
        signal: o.signal ? msg(o.signal) : null, /* ADR-0103 */
        wnet: msg(o.wnet || "WNET[idle]")}; /* krok 92 */
}
/* 0.8.5: sh-profiles.json of mm_miner; the Boost carries the offsets of TUNE */
const OFF0 = [0, 0, 0, 0, -20, 0, 4, 0, 0, 0, 0, 0];
function profFix() {
    /* names are the user's: without accents here, the language check reads the whole page */
    return {active: 1, edit: 0, boost: {name: "Leto", t: 1, mode: 2, v: 3730, f: 426, off: OFF0.slice()},
        slots: [{name: "Leto", t: 1, mode: 2, v: 3730, f: 426, off: OFF0.slice()}, null,
            {name: "", t: 0, mode: 2, v: 3700, f: 420, off: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]}, null, null]};
}
/* 0.8.7: core_miner's hours (local 11. 12. 0:00-14:00, the page's clock is 14:05) and the pool's web */
const HT = h => Math.floor(new Date(2026, 11, 11, h, 0).getTime() / 1000);
function histFix() {
    const h = [[HT(0) - 3600, 60, 6400, 1460, 1460, 94]]; /* yesterday 23:00 */
    for (let i = 0; i <= 14; i++) h.push([HT(i), i === 14 ? 5 : 60, 6500 + i * 10, 1470, i === 14 ? 122 : 1470, 95 + (i % 3), i === 14 ? 300 : 3600, 6400 + i * 10]);
    return {v: 1, now: HT(14) + 300, step: 60, h};
}
const POOLWEB = {v: 1, host: "eusolo.ckpool.org", user: "bc1qtest", worker: "bc1qtest.NanoDoma_2", at: Math.floor(new Date(2026, 11, 11, 14, 2).getTime() / 1000),
    try: Math.floor(new Date(2026, 11, 11, 14, 2).getTime() / 1000), err: "",
    data: {hashrate1m: "6.61T", hashrate5m: "6.58T", hashrate1hr: "6.52T", hashrate1d: "6.47T", hashrate7d: "650G",
        lastshare: Math.floor(new Date(2026, 11, 11, 14, 4, 40).getTime() / 1000), workers: 2, shares: 123456789, bestshare: 2345678, bestever: 98765432,
        worker: [{workername: "bc1qtest.NanoDoma_2", hashrate1hr: "6.41T", hashrate1d: "6.38T", hashrate7d: "6.2T",
            lastshare: Math.floor(new Date(2026, 11, 11, 14, 4, 40).getTime() / 1000), shares: 23456789, bestshare: 1000, bestever: 5432100},
            {workername: "bc1qtest.S21", hashrate1hr: "120T", hashrate1d: "118T", hashrate7d: "117T", lastshare: 0, shares: 99999999, bestever: 98765432}]}};
/* ADR-0046: sh-boost.json of a finished search (v4): points that passed, one with errors, a repeat */
const PT = (f, v, fan, ths, ok, k) => ({f, v, fan, n: 2, w: 147.6, ths, eths: 0, spd: ths + 0.1, nv: 1, fr: f + 60, jth: 22.6, t: 98, ta: 92, e: 1.2,
    c: 4, ew: 2.1, k: k || "measure", ok: ok ? 1 : 0, why: ok ? "ok" : "errors"});
const BOOSTFIX = {v: 4, state: "done", why: "", when: 0, start: 0, best: PT(426, 3730, 95, 6.52, 1, "final"),
    points: [PT(410, 3704, 95, 6.31, 1), PT(426, 3730, 95, 6.52, 1, "final"), PT(440, 3756, 95, 6.70, 0), PT(418, 3730, 95, 6.45, 1),
        PT(426, 3730, 95, 6.49, 1), PT(422, 3704, 100, 6.40, 1), PT(414, 3678, 100, 6.33, 1), PT(406, 3678, 100, 6.25, 1)]};
const hexName = h => decodeURIComponent(h.replace(/(..)/g, "%$1"));
/* what mm_miner does with the slot commands (sh_tune_mm.c), enough for the page */
function profModel(pr, param, run) {
    let m;
    if ((m = /^slot-store-([1-5])-([tg])-([0-9a-f]*)$/.exec(param))) {
        const sl = {name: hexName(m[3]), t: m[2] === "t" ? 1 : 0, mode: 2, v: run.v, f: 426, off: run.off.slice()};
        pr.slots[m[1] - 1] = sl; pr.boost = JSON.parse(JSON.stringify(sl)); pr.active = +m[1]; pr.edit = 0;
    } else if ((m = /^slot-use-([1-5])$/.exec(param))) { pr.boost = JSON.parse(JSON.stringify(pr.slots[m[1] - 1])); pr.active = +m[1]; pr.edit = 0; }
    else if ((m = /^slot-edit-([1-5])$/.exec(param)) && pr.slots[m[1] - 1]) { pr.edit = +m[1]; run.off = pr.slots[m[1] - 1].off.slice(); run.v = pr.slots[m[1] - 1].v; }
    else if ((m = /^slot-name-([1-5])-([0-9a-f]*)$/.exec(param))) pr.slots[m[1] - 1].name = hexName(m[2]);
    else if ((m = /^slot-drop-([1-5])$/.exec(param))) { pr.slots[m[1] - 1] = null; if (pr.active === +m[1]) { pr.active = 0; pr.boost = null; } if (pr.edit === +m[1]) pr.edit = 0; }
    else if ((m = /^chip-(\d+)-(-?\d+)$/.exec(param))) run.off[m[1] - 1] = +m[2];
    else if (param === "chip-all-0") run.off = run.off.map(() => 0);
    else if ((m = /^volt-(\d+)$/.exec(param))) run.v = +m[1];
    else if (param === "off") pr.edit = 0;
}
const CS = C.TXT.cs;
/* 0.8.1: the stub Nano allows only what the real web server allows (11. 12.: sh-net was not on
   the web plugin's list, the stub allowed everything and the tests did not see it) */
const SHWEB = fs.readFileSync(path.join(__dirname, "..", "..", "web-plugin", "sh_web.c"), "utf8");
const ALLOWED = (/sh_ascset\[\] = \{([^}]*)\}/.exec(SHWEB)[1].match(/"sh-[a-z0-9]+"/g) || []).map(x => x.slice(1, -1));

(async () => {
    console.log("== 1. pure functions");
    await check("ADR-0085 (Libor 27. 12.): the ZIP from the web as it is – the page takes the .aup out of it", async () => {
        const os = require("os"), cp = require("child_process"), dir = fs.mkdtempSync(path.join(os.tmpdir(), "shzip"));
        const aup = require("crypto").randomBytes(300000);
        const zip = (name, py) => { const f = path.join(dir, name);
            fs.writeFileSync(path.join(dir, "a.aup"), aup);
            cp.execFileSync("python3", ["-I", "-c", "import sys,zipfile as z\nd,f=sys.argv[1:]\na=open(d+'/a.aup','rb').read()\nw=z.ZipFile(f,'w',z.ZIP_DEFLATED)\n" + py + "\nw.close()", dir, f]);
            return new File([fs.readFileSync(f)], name); };
        const inside = "w.writestr('S/NAVOD.html','x'*5000)\nw.writestr('S/zdroj.zip',b'PK'*50)\n";
        const same = async f => Buffer.from(await f.arrayBuffer()).equals(aup);
        for (const how of ["z.ZIP_STORED", "z.ZIP_DEFLATED"]) {
            const f = await C.zipAup(zip("w.zip", inside + "w.writestr('S/aktualizace/SolarHash-Nano3S-1.0.5.aup',a," + how + ")\nw.comment=b'PK note'"), globalThis);
            assert.ok(f.name === "SolarHash-Nano3S-1.0.5.aup" && await same(f), how);
        }
        const why = async f => { try { await C.zipAup(f, globalThis); return "ok"; } catch (e) { return e; } };
        assert.equal(await why(zip("n.zip", inside)), "no");
        assert.equal(await why(zip("m.zip", "w.writestr('a.aup',a)\nw.writestr('b.aup',a)")), "many");
        const ok = zip("c.zip", inside + "w.writestr('a.aup',a,z.ZIP_STORED)");
        assert.equal(await why(new File([ok.slice(0, ok.size - 5000)], "c.zip")), "bad", "not downloaded whole");
        assert.equal(await why(new File(["not a zip"], "x.zip")), "bad");
        assert.equal(await why(new File([], "x.zip")), "bad");
        fs.rmSync(dir, {recursive: true});
    });
    await check("route: only known pages, the rest is the cockpit", () => {
        assert.equal(C.route("#/cipy"), "cipy");
        assert.equal(C.route("#/system"), "system");
        assert.equal(C.route("#/xyz"), "");
        assert.equal(C.route(""), "");
        assert.equal(C.route("#/cipy/../x"), "");
        assert.equal(C.DETAIL.length, 11);
    });
    await check("fmt / fill / esc", () => {
        assert.equal(C.fmt(6.553, 2), "6,55");
        assert.equal(C.fmt(null, 1), "–");
        assert.equal(C.fmt(NaN, 1), "–");
        assert.equal(C.fill("a {x} {y}", {x: 1}), "a 1 {y}");
        assert.equal(C.esc("<a href=\"x\">&'"), "&lt;a href=&quot;x&quot;&gt;&amp;&#39;");
    });
    await check("derive: real-shaped reads", () => {
        const s = C.derive(raw());
        assert.equal(s.ok, true);
        assert.equal(s.chips.length, 12);
        assert.equal(s.ths.toFixed(3), "6.553");
        assert.equal(s.w, 133.75);
        assert.equal(s.vin, 27.44);
        assert.equal(s.rail, 3450);
        assert.equal(s.tmax, 100);
        assert.equal(s.power, "boost");
        assert.equal(s.boostFreq, 426);
        assert.equal(s.freq, 444, "0.8.12: average of the chips' real MHz, not the stored point");
        assert.deepEqual(s.profOff, [0, 0, 0, 0, -20, 0, 4, 0, 0, 0, 0, 0]);
        assert.equal(s.net.qual, 47);
        assert.equal(s.mac, "AA:BB:CC:DD:EE:FF");
        assert.equal(s.night.mode, 0);
        assert.equal(Math.round(s.amps * 100), 487);
    });
    await check("derive: guard lowered frequency is shown", () => {
        assert.equal(C.derive(raw({tune: "PROFILE[mode 2 volt 3730 freq 426 off] BOOST[on] LOW[6]"})).boostFreq, 420);
        assert.equal(C.derive(raw({tune: "PROFILE[mode 2 volt 3730 freq 426 off] BOOST[on] LOW[6 wait 4]"})).boostFreq, 426);
        /* 0.8.12: MHz follows the chips – other chip frequencies give another average, the profile stays */
        const est = JSON.parse(JSON.stringify(FIX)), hb = est.STATS[0].HBinfo.HB_0_Info;
        [0, 1, 2, 3].forEach(l => { hb["CF0_" + l] = hb["CF0_" + l].map(() => 400); });
        const s2 = C.derive(raw({estats: est}));
        assert.equal(s2.freq, 400);
        assert.equal(s2.boostFreq, 426);
        assert.equal(C.derive({}).freq, null, "no chips -> no number");
    });
    await check("derive: nothing read -> no crash, ok false", () => {
        const s = C.derive({});
        assert.equal(s.ok, false);
        assert.equal(s.chips.length, 0);
        assert.deepEqual(C.alerts(s, CS), {warn: [], caut: []});
        const s2 = C.derive({estats: FIX});
        assert.equal(s2.ok, true);
        assert.equal(s2.w, 134, "without sh-power the estats PS[6] watts");
    });
    await check("sh-net QUAL[?] (no link data) -> null", () => {
        assert.equal(C.parseNet(msg("IF[wlan0] QUAL[?] PS[on]")), null);
        assert.equal(C.parseNet({STATUS: [{STATUS: "E", Msg: "x"}]}), null);
    });
    await check("profile offsets: off list, empty, garbage", () => {
        assert.deepEqual(C.profileOffsets(msg("PROFILE[off] BOOST[on]")), [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
        assert.deepEqual(C.profileOffsets(msg("PROFILE[mode 2 volt 1 freq 2 off 12:-100 1:+100 13:5]")), [100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -100]);
        assert.deepEqual(C.profileOffsets(null), [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
    });

    console.log("== MASTER WARN / CAUT");
    const keys = l => l.map(x => x.key);
    await check("the chip-page fixture (errors 2.7–3.6 %) lights CAUT per chip, as approved 11. 12.", () => {
        assert.deepEqual(keys(C.alerts(C.derive(raw({estats: RAWFIX})), CS).caut), ["err4", "err5", "err8", "err9", "err11"]);
    });
    await check("healthy Nano: nothing lit", () => {
        const a = C.alerts(C.derive(raw()), CS);
        assert.deepEqual(keys(a.warn), []);
        assert.deepEqual(keys(a.caut), []);
    });
    await check("WARN: fuse stop / wait, hot chip, stopped, gave-up", () => {
        assert.deepEqual(keys(C.alerts(C.derive(raw({tune: TUNE.replace("LOW[0]", "LOW[20 stop]")})), CS).warn), ["fuse-stop"]);
        const w = C.alerts(C.derive(raw({tune: TUNE.replace("LOW[0]", "LOW[4 wait 9]")})), CS).warn;
        assert.deepEqual(keys(w), ["fuse-wait"]);
        assert.ok(/za 9:00$/.test(w[0].text), w[0].text);
        const s2 = C.derive(raw({tune: TUNE.replace("LOW[0]", "LOW[4 wait 9 521]")}));
        assert.ok(/za 8:41$/.test(C.alerts(s2, CS).warn[0].text), "krok 85: the seconds");
        s2.fuseEnd = 1000 + 521;
        assert.ok(/za 8:31$/.test(C.alerts(s2, CS, 1010).warn[0].text), "krok 85: counted down from the read");
        const hot = JSON.parse(JSON.stringify(FIX));
        hot.STATS[0].HBinfo.HB_0_Info.PVT_T0[3] = 106;
        const hw = C.alerts(C.derive(raw({estats: hot})), CS).warn;
        assert.deepEqual(keys(hw), ["hot"]);
        assert.ok(/Čip 4 má 106 °C/.test(hw[0].text), hw[0].text);
        assert.deepEqual(keys(C.alerts(C.derive(raw({tune: TUNE.replace("CHIPS[ok]", "CHIPS[gave-up chip 12]")})), CS).warn), ["gave"]);
        const off = JSON.parse(JSON.stringify(FIX));
        off.STATS[0].MMID0Summary.Sysinfo.SoftOFF = 3;
        assert.deepEqual(keys(C.alerts(C.derive(raw({estats: off})), CS).warn), ["stopped"]);
    });
    await check("standby (SoftOFF 4) is the user's choice: not a warning", () => {
        const sb = JSON.parse(JSON.stringify(FIX));
        sb.STATS[0].MMID0Summary.Sysinfo.SoftOFF = 4;
        assert.deepEqual(C.alerts(C.derive(raw({estats: sb})), CS), {warn: [], caut: []});
    });
    await check("WARN: fewer than 12 chips working", () => {
        const e = JSON.parse(JSON.stringify(FIX)), hb = e.STATS[0].HBinfo.HB_0_Info;
        hb.MW0[11] = 0; hb.C_00_00[11] = 0;
        assert.deepEqual(keys(C.alerts(C.derive(raw({estats: e})), CS).warn), ["chips"]);
    });
    await check("CAUT: guard over 10 MHz, chip errors, chip restart, pool, weak Wi-Fi", () => {
        assert.deepEqual(keys(C.alerts(C.derive(raw({tune: TUNE.replace("LOW[0]", "LOW[12]")})), CS).caut), ["low"]);
        assert.deepEqual(keys(C.alerts(C.derive(raw({tune: TUNE.replace("LOW[0]", "LOW[10]")})), CS).caut), [], "10 is not over 10");
        const e = JSON.parse(JSON.stringify(FIX)), hb = e.STATS[0].HBinfo.HB_0_Info;
        hb.C_00_01[2] = Math.ceil(hb.C_00_00[2] * 0.03);
        assert.deepEqual(keys(C.alerts(C.derive(raw({estats: e})), CS).caut), ["err3"]);
        assert.deepEqual(keys(C.alerts(C.derive(raw({tune: TUNE.replace("CHIPS[ok]", "CHIPS[restart 1 chip 12]")})), CS).caut), ["restart"]);
        assert.deepEqual(keys(C.alerts(C.derive(raw({dash: Object.assign({}, DASH, {pool_status: "0"})})), CS).caut), ["pool"]);
        assert.deepEqual(keys(C.alerts(C.derive(raw({net: "IF[wlan0] QUAL[20] LEVEL[-80]"})), CS).caut), ["wifi"]);
    });
    await check("acknowledge: dark until a new key appears", () => {
        const a = [{key: "low"}, {key: "pool"}];
        assert.equal(C.lit(a, []), true);
        assert.equal(C.lit(a, ["low", "pool"]), false);
        assert.equal(C.lit(a.concat([{key: "wifi"}]), ["low", "pool"]), true);
        assert.equal(C.lit([], ["low"]), false);
    });

    console.log("== day, chips, password, drawing");
    await check("dayBands: over midnight, same day, off, from == to", () => {
        assert.deepEqual(C.dayBands({mode: 0, from: 22, to: 7}), [{from: 0, to: 7, night: true}, {from: 7, to: 22, night: false}, {from: 22, to: 24, night: true}]);
        assert.deepEqual(C.dayBands({mode: 1, from: 1, to: 5}), [{from: 0, to: 1, night: false}, {from: 1, to: 5, night: true}, {from: 5, to: 24, night: false}]);
        assert.deepEqual(C.dayBands({mode: 0, from: 0, to: 6}), [{from: 0, to: 6, night: true}, {from: 6, to: 24, night: false}]);
        assert.deepEqual(C.dayBands({mode: -1, from: 22, to: 7}), [{from: 0, to: 24, night: false}]);
        assert.deepEqual(C.dayBands({mode: 0, from: 5, to: 5}), [{from: 0, to: 24, night: false}]);
        assert.deepEqual(C.dayBands(null), [{from: 0, to: 24, night: false}]);
        C.dayBands({mode: 0, from: 22, to: 7}).forEach(b => assert.ok(b.to > b.from));
    });
    await check("pct: dashboard rejected percentage in any form", () => {
        assert.equal(C.pct("0.25"), "0,25");
        assert.equal(C.pct(0.25), "0,25");
        assert.equal(C.pct("1.5%"), "1,50");
        assert.equal(C.pct(""), "–");
        assert.equal(C.pct(undefined), "–");
    });
    await check("cockpit clock: the Nano's (it switches the night mode), not the browser's", async () => {
        const p = page();
        await p.K.refresh(true);
        assert.ok(/class="clk">14:05</.test(p.el.innerHTML));
    });
    await check("upText", () => {
        assert.equal(C.upText(360000), "4 d 04:00");
        assert.equal(C.upText(59), "0 d 00:00");
        assert.equal(C.upText(null), "–");
    });
    await check("chipCommands: only changed chips; all zero -> chip-all-0", () => {
        const z = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];
        assert.deepEqual(C.chipCommands(z, z), []);
        assert.deepEqual(C.chipCommands(z, [2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -4]), ["chip-1-2", "chip-12--4"]);
        assert.deepEqual(C.chipCommands([0, 0, 0, 0, -20, 0, 4, 0, 0, 0, 0, 0], z), ["chip-all-0"]);
        assert.deepEqual(C.chipCommands([0, 0, 0, 0, -20, 0, 4, 0, 0, 0, 0, 0], [0, 0, 0, 0, -18, 0, 4, 0, 0, 0, 0, 0]), ["chip-5--18"]);
    });
    await check("passwordCheck", () => {
        assert.equal(C.passwordCheck("old", "abc", "abc", CS), CS.sy.pwShort);
        assert.equal(C.passwordCheck("old", "abcdef", "abcdeg", CS), CS.sy.pwSame);
        assert.equal(C.passwordCheck("old", "abc,def", "abc,def", CS), CS.sy.pwComma);
        assert.equal(C.passwordCheck("o,ld", "abcdef", "abcdef", CS), CS.sy.pwComma);
        assert.equal(C.passwordCheck("old", "x".repeat(65), "x".repeat(65), CS), CS.sy.pwLong);
        assert.equal(C.passwordCheck("", "abcdef", "abcdef", CS), CS.sy.pwBad);
        assert.equal(C.passwordCheck("old", "abcdef", "abcdef", CS), "");
    });
    await check("gauges: no NaN, clamp, coloured zones", () => {
        [-1, 0, 0.5, 1, 2, null, undefined, NaN].forEach(f => {
            const g = C.gaugeSvg(f, 0.95, 0.97, "x");
            assert.ok(!/NaN|undefined/.test(g), String(f));
        });
        assert.ok(/#ff5a4f/.test(C.gaugeSvg(1, 0.95, 0.97, "x")));
        assert.ok(!/NaN/.test(C.thermoSvg(null, "x") + C.thermoSvg(200, "x") + C.segSvg(NaN, "x") + C.segSvg(3, "x")));
    });

    console.log("== 2. pages against a stub Nano");
    function nano(o) {
        o = o || {};
        const log = [];
        const r = raw(o);
        const pr = o.prof === undefined ? profFix() : o.prof, run = {off: OFF0.slice(), v: 3730};
        const files = {"sh-hist.json": o.hist === undefined ? histFix() : o.hist, "sh-pool.json": o.poolWeb === undefined ? POOLWEB : o.poolWeb,
            "sh-pools.json": o.plist || null, "sh-boost.json": o.boost === undefined ? BOOSTFIX : o.boost,
            "sh-pnames.json": o.pnames || null, "sh-source.json": o.source || null};
        const fetch = (url, opt) => {
            opt = opt || {};
            if (url === "/runlog") { log.push({url, method: "POST", runlog: opt.body});
                if (o.diary && o.diary[opt.body]) return Promise.resolve({status: 200, ok: true, text: () => Promise.resolve(o.diary[opt.body])});
                if (o.crash && o.crash[opt.body]) return Promise.resolve({status: 200, ok: true, text: () => Promise.resolve(o.crash[opt.body])});
                if (files[opt.body]) return Promise.resolve({status: 200, ok: true, json: () => Promise.resolve(JSON.parse(JSON.stringify(files[opt.body])))});
                return opt.body === "sh-profiles.json" && pr ? Promise.resolve({status: 200, ok: true, json: () => Promise.resolve(JSON.parse(JSON.stringify(pr)))})
                    : Promise.resolve({status: 404, ok: false, json: () => Promise.reject(new Error("404"))}); }
            let body = null;
            try { body = opt.body && typeof opt.body === "string" ? JSON.parse(opt.body) : null; } catch (e) { body = null; }
            log.push({url, method: opt.method || "GET", body, len: opt.body ? opt.body.length : 0});
            if (o.login) return Promise.resolve({status: 401, ok: false, json: () => Promise.resolve({})});
            const ok = j => Promise.resolve({status: 200, ok: true, json: () => Promise.resolve(j)});
            if (url === "/api/v1/estats?parameter=all") return ok(r.estats);
            if (url === "/api/v1/dashboard") return ok(r.dash);
            if (url === "/api/v1/litestats") return o.lite === null ? Promise.resolve({status: 404, ok: false, json: () => Promise.reject(new Error("404"))})
                : ok({STATUS: [{STATUS: "S"}], STATS: [{MMID0Summary: {SSID: "Domaci \"wifi\" <5G>", RSSI: -63}}]});
            if (url === "/api/v1/pools" && (opt.method || "GET") === "GET") return ok(typeof r.pools === "function" ? r.pools() : r.pools);
            if (url === "/api/v1/pools") { log[log.length - 1].form = opt.body;
                return o.poolsReason ? Promise.resolve({status: 400, ok: false, json: () => Promise.resolve({reason: o.poolsReason})}) : ok({result: "ok"}); }
            if (url === "/api/v1/timezone" && (opt.method || "GET") === "GET") return o.zoneNano === undefined ?
                Promise.resolve({status: 404, ok: false, json: () => Promise.reject(new Error("404"))}) : ok({timezone: o.zoneNano});
            if (url === "/api/v1/timezone") { log[log.length - 1].form = opt.body;
                return o.zoneFail ? Promise.resolve({status: 503, ok: false, json: () => Promise.resolve({})}) : ok({result: "ok"}); }
            if (url === "/api/v1/session") return ok({});
            /* krok 120: as Canaan's router: a JSON type without a body = 400 (test_sh_web.c) */
            if (url === "/api/v1/system/reboot" && !opt.body && opt.headers && opt.headers["Content-Type"])
                return Promise.resolve({status: 400, ok: false, json: () => Promise.resolve({})});
            if (url === "/api/v1/system/reboot") return o.rebootFail ? Promise.reject(new Error("net")) : ok({result: "ok"});
            if (url === "/api/v1/password") return body.parameter.indexOf("bad,") === 0 ?
                Promise.resolve({status: 400, ok: false, json: () => Promise.resolve(msg("Auth Failed!"))}) : ok(msg("new password success set."));
            if (url === "/api/v1/solarhash" && ALLOWED.indexOf(body.command) < 0 || o.refuseRead && body && body.command === o.refuseRead && !body.parameter)
                return Promise.resolve({status: 400, ok: false, json: () => Promise.resolve({error: "command not allowed"})});
            if (url === "/api/v1/solarhash" && !body.parameter) {
                const m = {"sh-power": r.power, "sh-tune": r.tune, "sh-fan": r.fan, "sh-health": r.health, "sh-net": r.net, "sh-light": r.light, "sh-sound": r.sound, "sh-wnet": r.wnet, "sh-app": r.app, "sh-split": r.split, "sh-sv2": r.sv2, "sh-flash": r.flash, "sh-signal": typeof o.signalNow === "function" ? msg(o.signalNow()) : r.signal}[body.command];
                return m ? ok(m) : ok({STATUS: [{STATUS: "E", Msg: "unknown"}]});
            }
            if (body && body.command === "sh-bbox" && body.parameter === "list")
                return ok(msg("CRASH[" + Object.keys(o.crash || {}).map(k => /\d+/.exec(k)[0]).join(" ") + "]"));
            if (body && body.command === "sh-bbox" && body.parameter === "diary") {
                const k = Object.keys(o.diary || {}).map(x => +/\d+/.exec(x)[0]);
                return ok(msg("DIARY[" + (k.length ? Math.min(...k) + " " + Math.max(...k) : "0 0") + " " + k.length + "]"));
            }
            if (o.refuse && body && body.parameter === o.refuse) return ok({STATUS: [{STATUS: "E", Msg: "sh-tune: refused"}]});
            if (pr && body && body.command === "sh-tune" && body.parameter) profModel(pr, body.parameter, run);
            return ok(msg("ok"));
        };
        return {fetch, log, pr, run, writes: () => log.filter(l => l.body && l.body.parameter !== undefined && l.body.command !== "sh-bbox" || l.method === "DELETE" || l.url === "/api/v1/system/reboot")};
    }
    function page(o, hash) {
        o = o || {};
        const n = nano(o);
        const inputs = {};
        const el = {innerHTML: "", listeners: {}, addEventListener(t, f) { this.listeners[t] = f; }};
        const doc = {getElementById: id => inputs[id] || null};
        el.ownerDocument = doc;
        const win = {location: {hash: hash || "", hostname: "192.168.1.223", href: ""}, addEventListener() {}, scrollTo() {}};
        const store = {};
        const K = C.mount(el, {fetch: n.fetch, save: o.save, window: win, setTimeout: f => { f(); return 0; }, storage: {getItem: k => store[k] || null, setItem: (k, v) => { store[k] = v; }},
            now: o.now || (() => new Date(2026, 11, 11, 14, 5)), zone: o.zone === undefined ? "Europe/Prague" : o.zone});
        K.state.view = C.route(win.location.hash);
        return {K, el, n, win, store, inputs, doc};
    }
    const bad = h => (h.match(/undefined|NaN|\[object Object\]|\{\w+\}/g) || []);
    /* krok 218 (ADR-0083, Libor 27. 12.: "stránka se načítá i 1 minutu", "chci aby se to načetlo okamžitě") */
    const slowPage = (store, o) => {
        const n = nano(o || {}), hold = [], el = {innerHTML: "", addEventListener() {}}, note = {};
        el.ownerDocument = {getElementById: id => id === "shc-load" && /id="shc-load"/.test(el.innerHTML) ? note : null};
        const K = C.mount(el, {fetch: (u, q) => q && (q.body === "sh-boost.json" || o && o.holdAll) ? new Promise(r => hold.push(() => r(n.fetch(u, q)))) : n.fetch(u, q),
            window: {location: {hash: o && o.hash || "", hostname: "x"}, addEventListener() {}, scrollTo() {}}, setTimeout: () => 0, zone: "Europe/Prague",
            storage: {getItem: k => store[k] || null, setItem: (k, v) => { store[k] = v; }}, now: () => new Date(2026, 11, 11, 14, 5)});
        return {K, el, hold, note, n};
    };
    const settle = async () => { for (let i = 0; i < 60; i++) await Promise.resolve(); };
    await check("krok 218: one slow answer does not hold back the main page; it says what it waits for", async () => {
        const store = {}, p = slowPage(store);
        p.K.start(); await settle();
        assert.ok(/6,55/.test(p.el.innerHTML), "TH/s are there");
        assert.ok(/Načítám údaje z Nana: \d+ z \d+/.test(p.el.innerHTML), "and the note");
        assert.ok(!/ms [wc] lit/.test(p.el.innerHTML), "no alert from half of the data");
        assert.ok(!/class="ped"/.test(p.el.innerHTML), "and no default shown as a value (night off, 0 trips)");
        assert.ok(!store.sh_last, "half of the data is not kept");
        p.hold.forEach(f => f()); await settle();
        assert.ok(!/shc-load/.test(p.el.innerHTML), "the note is gone");
        assert.ok(store.sh_last, "the last values are kept");
        assert.ok(!/passw|heslo/i.test(store.sh_last), "no password in them");
    });
    await check("krok 218: the next opening shows the last values at once with their time, then the new ones", async () => {
        const store = {};
        const a = slowPage(store); a.K.start(); await settle(); a.hold.forEach(f => f()); await settle();
        const b = slowPage(store); b.K.start();
        assert.ok(/6,55/.test(b.el.innerHTML), "before any answer");
        assert.ok(/Hodnoty jsou z 14:05/.test(b.el.innerHTML), "with the time");
        await settle(); b.hold.forEach(f => f()); await settle();
        assert.ok(!/shc-load/.test(b.el.innerHTML) && /6,55/.test(b.el.innerHTML));
        const d = slowPage(store, {hash: "#/cipy"}); d.K.start();
        assert.ok(!d.K.state.s, "a detail page (it has controls) never opens on old values");
        const c = slowPage(store, {login: true}); c.K.start(); await settle(); c.hold.forEach(f => f()); await settle();
        assert.ok(/Nejste přihlášeni/.test(c.el.innerHTML) && !/6,55/.test(c.el.innerHTML), "not logged in: the old values go away");
        assert.ok(!store.sh_last, "and out of the browser");
    });
    await check("cockpit: six displays (0.8.12: POOL and SÍŤ apart, DEN in the pedestal), pedestal, every detail page reachable", async () => {
        const p = page();
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.deepEqual(bad(h), []);
        C.DETAIL.slice(0, 9).forEach(v => assert.ok(h.indexOf("href=\"#/" + v + "\"") >= 0, "link #/" + v));
        assert.ok(/6,55/.test(h), "TH/s");
        assert.ok(/134/.test(h), "W");
        assert.ok(/ODHLÁSIT/.test(h));
        assert.ok(/class="mb on">BOOST/.test(h), "Boost lit");
        assert.ok(!/ms w lit/.test(h) && !/ms c lit/.test(h), "nothing lit");
        /* 0.8.7: the hours of today as bars, the energy today, the best share since start */
        assert.equal((h.match(/class="hb"/g) || []).length, 15, "15 bars 0:00-14:00 (yesterday 23:00 not)");
        assert.ok(/průměr dne: Nano 6,57 TH\/s · pool 6,47 TH\/s/.test(h), "average of today's hours, the Nano's and the pool's");
        assert.equal((h.match(/class="hp"/g) || []).length, 15, "0.8.8: a pool bar beside every Nano bar");
        assert.ok(/Energie dnes<\/span><b[^>]*>2,07 kWh/.test(h), "14 × 0,147 kWh + 0,0122");
        assert.ok(/NEJLEPŠÍ<\/span><b[^>]*>1,2 M</.test(h), "0.8.12: best share on the POOL display");
        assert.ok(!/Nejlepší výsledek</.test(h.slice(h.indexOf('<div class="ped">'))), "0.8.12: not in STATISTIKA any more");
        assert.ok(!/přijde ve verzi 0\.8\.7/.test(h));
        assert.equal((h.match(/class="dp"/g) || []).length, 6);
        assert.ok(/class="nip"><i>IP ADRESA<\/i><b[^>]*>192\.168\.1\.223<\/b>/.test(h), "0.8.15: the IP address under its label, bigger");
    });
    await check("each detail page renders, has the way back, no undefined/NaN", async () => {
        for (const v of C.DETAIL) {
            const p = page({}, "#/" + v);
            await p.K.refresh(true);
            const h = p.el.innerHTML;
            assert.deepEqual(bad(h), [], v);
            assert.ok(/href="#\/" class="bk"/.test(h), v + ": way back");
            assert.ok(h.indexOf(CS.pages[v]) >= 0, v + ": title");
        }
    });
    await check("English: every page renders", async () => {
        for (const v of [""].concat(C.DETAIL)) {
            const p = page({}, v ? "#/" + v : "");
            await p.K.act("lang-en");
            await p.K.refresh(true);
            assert.deepEqual(bad(p.el.innerHTML), [], v || "cockpit");
            assert.equal(p.store.sh_lang, "en");
        }
    });
    await check("pages survive a Nano that answers nothing useful", async () => {
        for (const v of [""].concat(C.DETAIL)) {
            const p = page({estats: {STATS: [{}]}, dash: {}}, v ? "#/" + v : "");
            await p.K.refresh(true);
            assert.deepEqual(bad(p.el.innerHTML), [], v || "cockpit");
        }
    });
    await check("every sh- command of the cockpit is allowed by the web server (sh_web.c)", () => {
        const SRC = fs.readFileSync(path.join(WEB, "sh-cockpit.js"), "utf8");
        const used = Array.from(new Set(SRC.match(/command: "(sh-[a-z]+)"/g).map(x => x.slice(10, -1))));
        assert.deepEqual(used.filter(c => ALLOWED.indexOf(c) < 0), [], "not allowed: " + used.filter(c => ALLOWED.indexOf(c) < 0));
        ["sh-power", "sh-tune", "sh-fan", "sh-health", "sh-net", "sh-wifi"].forEach(c => assert.ok(used.indexOf(c) >= 0, c));
    });
    await check("krok 240: the wear of the memory, a bar at the bottom of DEN · ZDRAVÍ", async () => {
        const see = async (flash, lang) => {
            const p = page({flash});
            await p.K.refresh(true);
            if (lang) await p.K.act("lang-" + lang);
            const h = p.el.innerHTML;
            assert.deepEqual(bad(h), []);
            const dn = /<a href="#\/den" class="pd lk dn".*?<\/a>/.exec(h)[0];
            assert.ok(/<div class="wear"/.test(dn) && dn.indexOf('class="wear"') > dn.lastIndexOf('class="gs1"'), "under what was there");
            return dn;
        };
        let d = await see("FLASH[ec 431 life 60000 bad 3 ro 0]");
        assert.ok(/>OPOTŘEBENÍ PAMĚTI</.test(d) && />0,7 %</.test(d) && /width:0\.7%/.test(d), d);
        assert.ok(/smazán 431×/.test(d) && /60000 smazání/.test(d) && /Vadných bloků: 3 /.test(d), d);
        assert.ok(/>&lt; 0,1 %<|>< 0,1 %</.test(await see("FLASH[ec 12 life 60000 bad 0 ro 0]")));
        assert.ok(/>0,0 %</.test(await see("FLASH[ec 0 life 60000 bad 0 ro 0]")));
        d = await see("FLASH[ec 45000 life 60000 bad 0 ro 0]"); assert.ok(/>75 %</.test(d) && /background:#ffb000/.test(d), d);
        d = await see("FLASH[ec 90000 life 60000 bad 0 ro 0]"); assert.ok(/>100 %</.test(d) && /width:100\.0%/.test(d), d);
        d = await see("FLASH[ec 431 life 60000 bad 3 ro 1]"); assert.ok(/NEZAPISUJE/.test(d) && !/0,7 %/.test(d), d);
        d = await see("FLASH[ec 431 life 60000 bad 3 ro 0]", "en"); assert.ok(/>MEMORY WEAR</.test(d) && />0\.7 %</.test(d) && /erased 431×/.test(d), d);
        for (const f of ["FLASH[-]", undefined]) { d = await see(f); assert.ok(/>–</.test(d) && !/<i style/.test(d), "not known: a dash, no number"); }
    });
    await check("Wi-Fi window shows the signal from sh-net", async () => {
        const p = page();
        await p.K.refresh(true);
        assert.ok(/-63 dBm/.test(p.el.innerHTML) && />47 %<\/b>/.test(p.el.innerHTML));
        assert.ok(!/class="msg err"/.test(p.el.innerHTML));
    });
    await check("a refused secondary read does not say the Nano does not answer", async () => {
        for (const c of ["sh-net", "sh-health", "sh-fan", "sh-power", "sh-tune"]) {
            const p = page({refuseRead: c});
            await p.K.refresh(true);
            assert.ok(!/Nano neodpovídá/.test(p.el.innerHTML), c);
            assert.deepEqual(bad(p.el.innerHTML), [], c);
        }
    });
    await check("estats failing -> the Nano does not answer, last data stays", async () => {
        const p = page();
        await p.K.refresh(true);
        const f0 = p.n.fetch;
        p.K.state.view = "";
        const fail = () => Promise.reject(new Error("timeout"));
        p.K.state.raw.estats = p.K.state.raw.estats; // last data
        const C2 = C.mount(p.el, {fetch: (u, o) => u.indexOf("estats") >= 0 ? fail() : f0(u, o), window: p.win,
            setTimeout: f => { f(); return 0; }, storage: null});
        await C2.refresh(true);
        assert.ok(/Nano neodpovídá/.test(p.el.innerHTML));
    });
    await check("header: MASTER WARN and CAUT once, on the left; gap; log out", async () => {
        const p = page();
        await p.K.refresh(true);
        const h = p.el.innerHTML, head = h.slice(h.indexOf("<header"), h.indexOf("</header>"));
        assert.equal((head.match(/class="ms w/g) || []).length, 1);
        assert.equal((head.match(/class="ms c/g) || []).length, 1);
        assert.ok(head.indexOf("ms c") < head.indexOf("lcds") && head.indexOf("class=\"gap\"") > head.indexOf("modes") && head.indexOf("gap") < head.indexOf("logout"));
    });
    await check("0.8.12: the bar – TH/s, MHz, J/TH, W, °C MAX, CHYBY Ø, ODMÍT. % in this order, with help (CZ and EN)", async () => {
        const lcds = h => {
            const head = h.slice(h.indexOf("<div class=\"lcds\">"), h.indexOf("</header>"));
            return [...head.matchAll(/<div data-tip="([^"]*)"><span>([^<]*)<\/span><b([^>]*)>([^<]*)<\/b><\/div>/g)].map(m => ({tip: m[1], k: m[2], st: m[3], v: m[4]}));
        };
        let p = page();
        await p.K.refresh(true);
        let L = lcds(p.el.innerHTML);
        assert.deepEqual(L.map(x => x.k), ["TH/s", "MHz", "J/TH", "W", "°C MAX", "CHYBY Ø %", "ODMÍT. %"]);
        L.forEach(x => assert.ok(x.tip.length > 20, x.k + ": help"));
        assert.equal(L[2].v, "20,4", "J/TH from sh-power JTH[20.411]");
        let cs = C.chipStats(p.K.state.s.chips);
        assert.ok(cs && cs.avg < 2.5, "healthy Nano: about 1.5 % errors");
        assert.equal(L[5].v, C.fmt(cs.avg, 2), "the same average as the Čipy card");
        assert.equal(L[5].st, "", "green under 2.5 %");
        p = page({estats: RAWFIX});                       /* chips with 1.9–3.6 % errors */
        await p.K.refresh(true);
        L = lcds(p.el.innerHTML);
        cs = C.chipStats(p.K.state.s.chips);
        assert.ok(cs && cs.avg > 2.5, "fixture chips: over 2.5 % (" + (cs && cs.avg) + ")");
        assert.equal(L[5].v, C.fmt(cs.avg, 2));
        assert.ok(/color:#ffb000/.test(L[5].st), "amber over 2.5 %: " + L[5].v);
        p = page({power: "PMW[0]"});                       /* no J/TH from the Nano and no hashrate -> dash, no NaN */
        await p.K.refresh(true);
        assert.ok(!/NaN|undefined/.test(lcds(p.el.innerHTML).map(x => x.v).join()));
        p = page();
        await p.K.act("lang-en");
        await p.K.refresh(true);
        L = lcds(p.el.innerHTML);
        assert.deepEqual(L.map(x => x.k), ["TH/s", "MHz", "J/TH", "W", "°C MAX", "ERR. Ø %", "REJ. %"]);
        assert.equal(L[2].v, "20.4");
    });
    await check("0.8.12: the Výkon display shows MHz, the rail voltage in mV and J/TH", async () => {
        let p = page();
        await p.K.refresh(true);
        let h = p.el.innerHTML, vk = h.slice(h.indexOf('href="#/vykon" class="dp"'));
        vk = vk.slice(0, vk.indexOf("</a>"));
        assert.ok(/<div class="row2"><span>444 MHz<\/span><span>3450 mV<\/span><span>20,4 J\/TH<\/span><\/div>/.test(vk), vk.slice(-200));
        assert.ok(/napětí společné větve čipů/.test(h), "help names the voltage");
        const est = JSON.parse(JSON.stringify(FIX));
        est.STATS[0].MMID0Summary.Sysinfo.PS[5] = 0;     /* no rail number -> dash, no NaN */
        p = page({estats: est});
        await p.K.refresh(true);
        h = p.el.innerHTML;
        assert.ok(/<span>– mV<\/span>/.test(h) && !/NaN|undefined/.test(h));
    });
    await check("0.8.12: power limits follow what runs – guarded Boost 148.5/150 W, otherwise Canaan 155 W", async () => {
        const P = require(path.join(WEB, "sh-power.js"));
        const tg = P.parseTune(msg("PROFILE[mode 2 volt 3730 freq 426 n2 s1] BOOST[on] CHIPS[ok]"));
        const tu = P.parseTune(msg("PROFILE[mode 2 volt 3730 freq 426 n2 t s1] BOOST[on] CHIPS[ok]"));
        const tn = P.parseTune(msg("PROFILE[mode 2 volt 3730 freq 426 n0 t] BOOST[on]"));
        assert.equal(tg.profile.unguarded, false);
        assert.equal(tu.profile.unguarded, true);
        assert.equal(tn.profile.unguarded, true, "t without a slot");
        assert.equal(P.parseTune(msg(TUNE)).profile.unguarded, false, "pre-0.8.5 read: guarded");
        assert.deepEqual(C.powerLimits({power: "boost", tune: tg}), {guarded: true, amber: 148.5, red: 150}, "manual place");
        assert.deepEqual(C.powerLimits({power: "boost", tune: P.parseTune(msg(TUNE))}),
            {guarded: true, search: true, amber: 142, red: 143}, "no place: the Boost of the search (ADR-0052)");
        assert.deepEqual(C.powerLimits({power: "boost", tune: tu}), {guarded: false, amber: 150, red: 155});
        assert.deepEqual(C.powerLimits({power: "high", tune: tg}), {guarded: false, amber: 150, red: 155}, "factory High: no guard");
        assert.deepEqual(C.powerLimits(null), {guarded: false, amber: 150, red: 155});
        /* the cockpit: guarded Boost */
        let p = page({tune: "PROFILE[mode 2 volt 3730 freq 426 n2 s1] BOOST[on] CHIPS[ok] AUTO[idle] LOW[0]"});
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.equal(p.K.state.s.power, "boost");
        const gs = x => (x.match(/<div class="gs1">([^<]*)<\/div>/g) || []).join("|");
        assert.ok(/>hlídání 148,5 · pojistka 150</.test(gs(h)) && !/ochrana 155 W/.test(gs(h)), gs(h));
        /* the cockpit: manual profile "only 105 degC" */
        p = page({tune: "PROFILE[mode 2 volt 3730 freq 426 n2 t s1] BOOST[on] CHIPS[ok] AUTO[idle] LOW[0]"});
        await p.K.refresh(true);
        h = p.el.innerHTML;
        assert.ok(/>jen 105 °C</.test(gs(h)) && !/hlídání 148,5/.test(gs(h)), gs(h));
        p = page({tune: "PROFILE[mode 2 volt 3730 freq 426 n2 t s1] BOOST[on] CHIPS[ok] AUTO[idle] LOW[0]"}, "#/zdroj");
        await p.K.refresh(true);
        h = p.el.innerHTML;
        assert.ok(/Teď platí<\/span><b[^>]*>jen 105 °C \+ Canaan</.test(h), "Zdroj page: what is in force");
        assert.ok(/Canaan \(vždy\)<\/span><b>3× nad 175 W</.test(h) && /150 W 10 s · 165 W hned/.test(h) &&
            /Ochrana 155 W \(jen bez profilu a do stropu 140 W\)<\/span><b>30 s, pak restart Nana</.test(h), "ADR-0045 on the Zdroj page");
        assert.ok(!/NaN|undefined/.test(h));
        /* manual tuning: only 105 degC and Canaan's 165 W, 175 W since ADR-0073 (Libor 23. 12. 23:14: "165w u manuálního") */
        const cs = JSON.stringify(C.TXT.cs), en = JSON.stringify(C.TXT.en);
        assert.ok(!/příkon \(pod 148 W\)/.test(cs) && !/power \(under 148 W\)/.test(en));
        assert.equal((cs.match(/příkon \(pod 175 W\)/g) || []).length, 2);
        assert.equal((en.match(/power \(under 175 W\)/g) || []).length, 2);
    });
    await check("0.8.37: the test of a supply without PD and its values on the Supply page", async () => {
        const at = async (source, lang) => {
            const q = page(Object.assign({source}, lang ? {lang} : {}), "#/zdroj");
            await q.K.refresh(true);
            if (lang === "en") { await q.K.act("lang-en"); await q.K.refresh(true); }
            const h = q.el.innerHTML;
            assert.ok(!/NaN|undefined|\{[a-z]\}/.test(h), h);
            return q;
        };
        let q = await at(null);
        assert.ok(!/ZKOUŠKA ZDROJE/.test(q.el.innerHTML) && /28 V × 5 A/.test(q.el.innerHTML), "PD: no panel");
        const full = {v: 1, state: "full", mv: 27300, w: 0, min: 0, n: 2, m: [[110, 26900, 4080, 1], [151, 26410, 5720, 1]]};
        q = await at(full);
        let h = q.el.innerHTML;
        assert.ok(/ZKOUŠKA ZDROJE BEZ PD/.test(h) && /zvládl celou/.test(h) && !/28 V × 5 A/.test(h) && />bez PD</.test(h), h);
        for (const re of [/Napětí naprázdno<\/span><b>27,3 V</, />110 W</, />151 W</, />26,90 V</, />26,41 V</, />4,08 A</, />5,72 A</, /≥ 109 W/, /≥ 151 W/])
            assert.ok(re.test(h), String(re));
        assert.equal((h.match(/>PROŠEL</g) || []).length, 2);
        h = (await at({v: 1, state: "mid", mv: 27300, w: 0, min: 0, n: 2, m: [[110, 26900, 4080, 1], [96, 24500, 3900, 2]]})).el.innerHTML;
        assert.ok(/>PROŠEL</.test(h) && />NEPROŠEL</.test(h) && />24,50 V</.test(h) && />96 W</.test(h), h);
        h = (await at({v: 1, state: "hold", mv: 27300, w: 152, min: 4, n: 2, m: [[110, 26900, 4080, 1], [152, 26500, 5700, 0]]})).el.innerHTML;
        assert.ok(/držím 152 W ještě 4:00\./.test(h) && />PROBÍHÁ</.test(h) && !/data-a="src-again"/.test(h), h);
        {
            /* 0.8.38: the running time of the step, down every second */
            let t = Date.UTC(2026, 11, 22, 19, 0, 0);
            const run = {v: 1, state: "settle", mv: 27300, w: 0, min: 4, n: 1, s: 237, el: 63};
            const p = page({source: run, now: () => new Date(t)}, "#/zdroj");
            const box = {innerHTML: ""};
            await p.K.refresh(true);
            assert.ok(/čekám na ustálení \(zbývá 3:57\)/.test(p.el.innerHTML), p.el.innerHTML);
            p.doc.getElementById = id => id === "shc-src" ? box : null;
            t += 10000;
            p.K.tick();
            assert.ok(/zbývá 3:47\)/.test(box.innerHTML), box.innerHTML);
            const l = page({source: {v: 1, state: "load", mv: 27300, w: 104, min: 0, n: 1, s: 0, el: 42}}, "#/zdroj");
            await l.K.refresh(true);
            assert.ok(/teď 104 W, běží 0:42\./.test(l.el.innerHTML), l.el.innerHTML);
        }
        h = (await at({v: 1, state: "full", mv: 27300, w: 0, min: 0, n: 1})).el.innerHTML;
        assert.ok(/dřív, než Nano začalo hodnoty ukládat/.test(h) && />neměřeno</.test(h), "old firmware's verdict: said so");
        h = (await at(full, "en")).el.innerHTML;
        assert.ok(/TEST OF A SUPPLY WITHOUT PD/.test(h) && />PASSED</.test(h) && />27\.3 V</.test(h) && />5\.72 A</.test(h), h);
        q = await at(full);
        const sent = () => q.n.log.filter(x => x.body && x.body.parameter === "src-test").length;
        await q.K.act("src-again");
        assert.ok(sent() === 0 && /OPRAVDU\?/.test(q.el.innerHTML), "the first click only asks");
        await q.K.act("src-again");
        assert.equal(sent(), 1);
    });
    await check("ADR-0045: over 155 W a warning with a 30 s countdown, after the restart a day long a request to change", async () => {
        /* the read */
        const pw = C.parsePowerAll(msg("PMW[157000] VIN[27100] GHSspd[7000.00] JTH[22.429] POVER[23] PLAST[1797523200 158]"));
        assert.equal(pw.pover, 23);
        assert.deepEqual(pw.plast, {t: 1797523200, w: 158});
        const old = C.parsePowerAll(msg("PMW[133750] VIN[27440] GHSspd[6553.00] JTH[20.411]"));
        assert.equal(old.pover, 0, "a firmware without POVER: no countdown");
        assert.equal(old.plast, null);
        assert.ok(C.plastShown({t: 1797523200, w: 158}, 1797523200 + 3600) && !C.plastShown({t: 1797523200, w: 158}, 1797523200 + 86400),
            "shown for a day");
        assert.ok(!C.plastShown({t: 1000, w: 158}, 2000), "the Nano clock was not set: not shown (no date to say)");
        assert.ok(!C.plastShown(null, 1797523200));
        /* the alerts: both red, the countdown cannot be acknowledged */
        const s = C.derive(raw({power: "PMW[157000] VIN[27100] GHSspd[7000.00] JTH[22.429] POVER[23] PLAST[1797523200 158]"}));
        const al = C.alerts(s, CS, 1797523200 + 600);
        assert.deepEqual(al.warn.map(x => x.key), ["pover", "plast1797523200"]);
        assert.equal(al.warn[0].text, "Pozor, výkon dosáhl limitu 155 W. Pokud se výkon nesníží pod tuto hranici, miner bude restartován.");
        assert.ok(/30 s nad 155 W \(158 W\)/.test(al.warn[1].text) && /změňte ho/.test(al.warn[1].text), al.warn[1].text);
        assert.ok(C.lit(al.warn, ["pover", "plast1797523200"]), "an acknowledged countdown still lights");
        assert.ok(!C.lit(al.warn.slice(1), ["plast1797523200"]), "the acknowledged restart goes dark");
        assert.deepEqual(C.alerts(s, CS, 1797523200 + 90000).warn.map(x => x.key), ["pover"], "a day later only the countdown");
        /* the page: the banner on top, the countdown, the request with the way to Výkon */
        const now = new Date(2026, 11, 11, 14, 5), t0 = Math.floor(+now / 1000) - 3600;
        let t = +now;
        const p = page({power: "PMW[157000] VIN[27100] GHSspd[7000.00] JTH[22.429] POVER[23] PLAST[" + t0 + " 158]", now: () => new Date(t)});
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.deepEqual(bad(h), []);
        assert.ok(/class="msg err pov" role="alert"><b>Pozor, výkon dosáhl limitu 155 W\./.test(h), "the warning on top");
        assert.ok(/<span id="shc-pov">Restart za 23 s<\/span>/.test(h), "the countdown");
        assert.ok(/Nano se 11\. 12\. 13:05 restartovalo: příkon byl 30 s nad 155 W \(158 W\)/.test(h), "the request after the restart");
        assert.ok(/<a href="#\/vykon" class="">Nastavit výkon<\/a>/.test(h), "the way to change it");
        assert.ok(/ms w lit/.test(h), "VÝSTRAHA lit");
        const cd = {innerHTML: ""};
        p.inputs["shc-pov"] = cd;
        t += 5000;
        p.K.tick();
        assert.equal(cd.innerHTML, "Restart za 18 s", "it counts down every second between the reads");
        t += 20000;
        p.K.tick();
        assert.equal(cd.innerHTML, "Restartuje se…");
        /* English */
        const pe = page({power: "PMW[157000] POVER[9]"});
        pe.K.state.lang = "en";
        await pe.K.refresh(true);
        assert.ok(/Caution, the power reached the 155 W limit\./.test(pe.el.innerHTML) && /Restart in 9 s/.test(pe.el.innerHTML));
        /* under the limit, no restart: nothing */
        const pn = page();
        await pn.K.refresh(true);
        assert.ok(!/class="msg err pov"/.test(pn.el.innerHTML) && !/ms w lit/.test(pn.el.innerHTML));
    });
    await check("0.8.12: DEN · ZDRAVÍ bottom left in the pedestal, not in the top row; no Boost point there", async () => {
        for (const lang of ["cs", "en"]) {
            const p = page();
            if (lang === "en") await p.K.act("lang-en");
            await p.K.refresh(true);
            const h = p.el.innerHTML, row = h.slice(h.indexOf('<div class="row6">'), h.indexOf('<div class="ped">'));
            const ped = h.slice(h.indexOf('<div class="ped">'));
            const D = C.TXT[lang].d;
            assert.ok(!/href="#\/den"/.test(row), lang + ": not in the top row");
            const i2 = ped.indexOf('<div class="p3">', 10);
            const first = ped.slice(i2, ped.indexOf("</a>", i2));
            assert.ok(first.indexOf('href="#/den" class="pd lk dn"') >= 0, lang + ": first block of the second pedestal row");
            assert.ok(first.indexOf(D.den + " ›") >= 0 && /class="clk">14:05</.test(first) && /class="band"/.test(first), lang + ": clock and day band");
            assert.ok(first.indexOf(D.health0) >= 0 || /gs1/.test(first), lang + ": health line");
            assert.ok(!/MHz \/ \d+ mV/.test(ped), lang + ": the Boost point is gone");
            assert.ok(!/NaN|undefined/.test(h));
        }
    });
    await check("0.8.12: poolShort and bigShort", () => {
        const dec = C.dec;
        C.dec = ",";
        assert.equal(C.poolShort("stratum+tcp://eusolo.ckpool.org:3333"), "ckpool.org");
        assert.equal(C.poolShort("stratum+ssl://user@ss.antpool.com:443/x"), "antpool.com");
        assert.equal(C.poolShort("192.168.0.5:3333"), "192.168.0.5");
        assert.equal(C.poolShort("localhost:3333"), "localhost");
        assert.equal(C.poolShort(""), "");
        assert.equal(C.poolShort(undefined), "");
        assert.equal(C.bigShort(13300000000), "13,3 G");
        assert.equal(C.bigShort(1234567), "1,2 M");
        assert.equal(C.bigShort(950), "950");
        assert.equal(C.bigShort(0), "–");
        assert.equal(C.bigShort(null), "–");
        assert.equal(C.bigShort("x"), "–");
        C.dec = dec;
    });
    await check("0.8.12: POOL display (short name, 2 pools prepared, best, accepted, rejected, response) and SÍŤ display (dBm, %, IP) with help", async () => {
        for (const lang of ["cs", "en"]) {
            const p = page();
            if (lang === "en") await p.K.act("lang-en");
            await p.K.refresh(true);
            const h = p.el.innerHTML, R = C.TXT[lang].tip.r, D = C.TXT[lang].d;
            const disps = h.split('class="dp"').slice(1).map(x => x.slice(0, x.indexOf("</a>")));
            assert.equal(disps.length, 6);
            const po = disps[4].replace(/<\/?em>/g, ""), si = disps[5];
            assert.ok(po.indexOf(">" + D.poolCap + "<") >= 0 && si.indexOf(">" + D.sit + "<") >= 0, lang + ": order ... POOL, SÍŤ");
            assert.ok(!/stratum|:3333/.test(po), lang + ": no stratum address");
            const rows = [...po.matchAll(/<div data-tip="([^"]*)"><span>([^<]*)<\/span><b[^>]*>([^<]*)<\/b><\/div>/g)].map(m => [m[2], m[3], m[1]]);
            assert.deepEqual(rows.map(r => r[0]), ["POOL 1", "POOL 2", D.bestSh, D.acc, D.rej, D.ping]);
            assert.equal(rows[0][1], "pool.example · 100 %");
            assert.equal(rows[1][1], "backup.example · 0 %"); /* krok 190: its real name */
            assert.equal(rows[2][1], lang === "cs" ? "1,2 M" : "1.2 M", "best share 1234567");
            assert.equal(rows[3][1], "120");
            rows.forEach(r => assert.ok(r[2].length > 20, lang + ": help " + r[0]));
            assert.ok(si.indexOf('data-tip="' + C.esc(R.dbm) + '"') >= 0 && si.indexOf(C.esc(R.qual)) >= 0 && si.indexOf(C.esc(R.ip)) >= 0, lang + ": SÍŤ help");
            assert.ok(/-63 dBm/.test(si) && /color:#ffb000[^>]*>47 %/.test(si), lang + ": 47 % amber");
            assert.ok(/192\.168\.1\.223/.test(si), lang + ": IP");
            assert.ok(!/NaN|undefined/.test(po + si));
        }
    });
    await check("0.8.12: parseDays and periods – today, this week from Monday, this month from the 1st", () => {
        const D = (y, m, d) => Math.floor(new Date(y, m - 1, d).getTime() / 1000);
        const j = {v: 1, h: [], d: [[D(2026, 11, 30), 9000, 1], [D(2026, 12, 1), 30000, 2], [D(2026, 12, 13), 35000, 0],
            [D(2026, 12, 14), 35000, 1], [D(2026, 12, 16), 35000, 3], [D(2026, 12, 17), 21000, 1], [D(2026, 12, 18), 99999, 9]]};
        const days = C.parseDays(j);
        assert.equal(days.length, 7);
        assert.deepEqual(days[1], {t: D(2026, 12, 1), kwh: 3, starts: 2});
        const now = Math.floor(new Date(2026, 11, 17, 15, 0).getTime() / 1000); /* Thursday */
        const p = C.periods(days, now);
        assert.ok(Math.abs(p.e.d - 2.1) < 1e-9 && p.r.d === 1, "today");
        assert.ok(Math.abs(p.e.w - (3.5 + 3.5 + 2.1)) < 1e-9 && p.r.w === 5, "Mon 14 – Thu 17, Sunday 13 not");
        assert.ok(Math.abs(p.e.m - (3 + 3.5 + 3.5 + 3.5 + 2.1)) < 1e-9 && p.r.m === 7, "1 – 17 December, not November, not tomorrow");
        assert.equal(C.parseDays({v: 1, h: []}), null, "0.8.11 file: no days");
        assert.equal(C.periods(null, now), null);
        /* Monday itself and the 1st of a month on a Monday */
        const mon = Math.floor(new Date(2026, 5, 1, 9, 0).getTime() / 1000); /* Mon 1 June 2026 */
        const p2 = C.periods([{t: D(2026, 5, 31), kwh: 1, starts: 1}, {t: D(2026, 6, 1), kwh: 2, starts: 1}], mon);
        assert.ok(p2.e.d === 2 && p2.e.w === 2 && p2.e.m === 2 && p2.r.w === 1, "Sunday 31 May belongs to neither");
    });
    await check("0.8.12: STATISTIKA – uptime, energy and restarts today/week/month with help (CZ and EN)", async () => {
        const D = (y, m, d) => Math.floor(new Date(y, m - 1, d).getTime() / 1000);
        const hist = histFix();
        hist.d = [[D(2026, 12, 1), 30000, 2], [D(2026, 12, 7), 20000, 1], [D(2026, 12, 8), 35000, 0], [D(2026, 12, 11), 20700, 1]];
        for (const lang of ["cs", "en"]) {
            const p = page({hist});
            if (lang === "en") await p.K.act("lang-en");
            await p.K.refresh(true);
            const h = p.el.innerHTML, ped = h.slice(h.indexOf('<div class="ped">')), P0 = C.TXT[lang].ped, ST = C.TXT[lang].tip.st;
            const i = ped.indexOf(">" + P0.stat + "<");
            assert.ok(i > 0, lang + ": title");
            const box = ped.slice(i, ped.indexOf("</div></div>", i) + 12);
            const rows = [...box.matchAll(/<div data-tip="([^"]*)"><span>([^<]*)<\/span><b[^>]*>([^<]*)<\/b><\/div>/g)].map(m => [m[2], m[3], m[1]]);
            assert.deepEqual(rows.map(r => r[0]), [P0.elapsed, P0.eDay, P0.eWeek, P0.eMonth, P0.rDay, P0.rWeek, P0.rMonth], lang);
            const dec = lang === "cs" ? "," : ".";
            /* the page's clock: 11. 12. 2026 (Friday), the week from Mon 7. 12. */
            assert.deepEqual(rows.slice(1).map(r => r[1]), ["2" + dec + "07 kWh", "7" + dec + "57 kWh", "10" + dec + "57 kWh", "1", "2", "4"], lang);
            rows.forEach(r => assert.ok(r[2].length > 20, lang + ": help " + r[0]));
            assert.equal(rows[1][2], C.esc(ST.eDay));
        }
        /* a file of 0.8.11: today from the hours, week and month unknown */
        const p = page();
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/Energie dnes<\/span><b[^>]*>2,07 kWh/.test(h) && /Energie týden<\/span><b[^>]*>–</.test(h) && /Restarty měsíc<\/span><b[^>]*>–</.test(h));
    });
    await check("0.8.12: Systém – the Nano restart red, no pool link under the language", async () => {
        for (const lang of ["cs", "en"]) {
            const p = page({}, "#/system");
            if (lang === "en") await p.K.act("lang-en");
            await p.K.refresh(true);
            const h = p.el.innerHTML, E = C.TXT[lang].sy;
            assert.ok(h.indexOf('class="b dng" data-a="reboot">' + C.esc(E.reboot) + "<") >= 0, lang + ": red restart");
            assert.ok(!/href="#\/pooly"/.test(h), lang + ": no pool link");
            await p.K.act("reboot");
            assert.ok(/color:#ff5a4f[^>]*>/.test(p.el.innerHTML.slice(p.el.innerHTML.indexOf('data-a="reboot"'))), lang + ": the question red");
        }
    });
    await check("0.8.12: Síť – Wi-Fi card with signal, SSID, IP, interface, MAC and help; the pool card without the signal", async () => {
        assert.deepEqual(C.parseLite({STATS: [{MMID0Summary: {SSID: "x", RSSI: -60}}]}), {ssid: "x", rssi: -60});
        assert.equal(C.parseLite(null), null);
        assert.equal(C.parseLite(msg("ok")), null);
        for (const lang of ["cs", "en"]) {
            const p = page({}, "#/sit");
            if (lang === "en") await p.K.act("lang-en");
            await p.K.refresh(true);
            const h = p.el.innerHTML, E = C.TXT[lang].si, R = C.TXT[lang].tip.r;
            const sec = h.split('<section class="pn').slice(1);
            assert.equal(sec.length, 2, lang + ": pool, Wi-Fi with its change (no summary above)");
            const pool = sec[0], wifi = sec[1];
            assert.ok(!/dBm|data-tip="[^"]*Wi-Fi/.test(pool.replace(/data-tip="[^"]*"/g, "")) && !/pwifi/.test(pool), lang + ": no signal in the pool card");
            assert.ok(wifi.indexOf(">" + C.esc(E.wifi) + "<") >= 0 && /-63 dBm/.test(wifi) && /color:#ffb000">47 %/.test(wifi), lang + ": signal");
            assert.ok(wifi.indexOf('data-tip="' + C.esc(E.tSsid) + '"><span>' + C.esc(E.ssid) + '</span><b style="color:#33d6ff">Domaci &quot;wifi&quot; &lt;5G&gt;</b>') >= 0, lang + ": SSID escaped");
            assert.ok(wifi.indexOf(C.esc(R.ip)) >= 0 && /192\.168\.1\.223/.test(wifi) && /AA:BB:CC:DD:EE:FF/.test(wifi) && /wlan0/.test(wifi), lang + ": IP, MAC, interface");
            assert.ok(wifi.indexOf(C.esc(R.dbm)) >= 0 && wifi.indexOf(C.esc(R.qual)) >= 0 && wifi.indexOf(C.esc(E.tMac)) >= 0, lang + ": help");
            assert.ok(/data-a="usb-reset"/.test(wifi));
        }
        const p = page({lite: null}, "#/sit");   /* litestats refused: dash, the Nano still answers */
        await p.K.refresh(true);
        assert.ok(/Síť \(SSID\)<\/span><b[^>]*>–</.test(p.el.innerHTML) && !/Nano neodpovídá/.test(p.el.innerHTML));
    });
    await check("help under the mouse: every window, light, LCD and MASTER has its text (CZ and EN)", async () => {
        for (const lang of ["cs", "en"]) {
            const p = page();
            if (lang === "en") await p.K.act("lang-en");
            await p.K.refresh(true);
            const h = p.el.innerHTML;
            /* the flags carry the language's own name (short on purpose) */
            const tips = (h.match(/data-tip="[^"]*"/g) || []).filter(x => !/^data-tip="(Čeština|English)"$/.test(x));
            assert.ok(tips.length >= 6 + 12 + 7 + 2 + 3 + 3 + 2 + 9, lang + ": " + tips.length);   /* 0.8.12: 7 LCDs, 9 rows of POOL and SÍŤ */
            tips.forEach(x => assert.ok(x.length > 20 && !/undefined|\{/.test(x), lang + ": " + x));
            assert.equal((h.match(/class="dp" aria-label="[^"]*" data-tip=/g) || []).length, 6, lang + ": every display");
            assert.equal((h.match(/class="lp" data-tip=/g) || []).length, 12, lang + ": every light");
        }
    });
    await check("Výkon page: tiles in the cockpit style and the widget in a panel; tiles follow new data", async () => {
        const p = page({}, "#/vykon");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/id="shc-vk"/.test(h) && /class="g6"/.test(h) && /BOD BOOSTU/.test(h) && /426 MHz/.test(h));
        assert.ok(/<section class="pn s12"><h2>REŽIM · BOOST · NOČNÍ REŽIM<\/h2><div id="shc-power">/.test(h));
    });
    await check("not logged in -> login link, no page", async () => {
        const p = page({login: true});
        await p.K.refresh(true);
        assert.ok(/login\.html/.test(p.el.innerHTML));
        assert.ok(!/class="row6"/.test(p.el.innerHTML));
    });
    const shw = p => p.n.writes().map(l => l.body ? l.body.command + " " + l.body.parameter : l.url); /* ADR-0047 */
    await check("MASTER lights and the alert page", async () => {
        const p = page({tune: TUNE.replace("LOW[0]", "LOW[20 stop]"), net: "IF[wlan0] QUAL[20] LEVEL[-80]"}, "#/vystrahy");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/ms w lit/.test(h) && /ms c lit/.test(h));
        assert.ok(/Profil stojí: čip měl třikrát 105 °C/.test(h));
        assert.ok(/Slabý signál Wi-Fi \(20 %\)/.test(h));
        await p.K.act("ack");
        assert.ok(!/ms w lit/.test(p.el.innerHTML) && !/ms c lit/.test(p.el.innerHTML), "acknowledged");
        assert.deepEqual(JSON.parse(p.store.sh_ack_w), ["fuse-stop"]);
        assert.deepEqual(shw(p).slice(-2), ["sh-light ack-w", "sh-light ack-c"], "ADR-0047: the Nano's light acknowledged too");
    });
    await check("krok 88: Výstrahy says in the colour of the light why it lights and what happened; a lit light opens it", async () => {
        const p = page({tune: TUNE.replace("LOW[0]", "LOW[20 stop]"), net: "IF[wlan0] QUAL[20] LEVEL[-80]"}, "#/vystrahy");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        const red = /<div class="al" style="color:(#[0-9a-f]+);[^"]*"><b>Profil stojí: čip měl třikrát 105 °C<\/b><span class="alw">Nejteplejší čip třikrát[^<]*<\/span><div class="bt">/.exec(h);
        const amb = /<div class="al" style="color:(#[0-9a-f]+);[^"]*"><b>Slabý signál Wi-Fi \(20 %\)<\/b><span class="alw">Signál Wi-Fi je slabý[^<]*<\/span><\/div>/.exec(h);
        assert.ok(red && amb && red[1] !== amb[1], "the fuse in red, the Wi-Fi in amber, each with what happened");
        const m = page({tune: TUNE.replace("LOW[0]", "LOW[20 stop]")}, "#/");
        await m.K.refresh(true);
        const hm = m.el.innerHTML;
        assert.ok(/<a href="#\/vystrahy" class="lp"[^>]*style="color:[^"]*">POJISTKA<\/a>/.test(hm), "the lit fuse light is a link to Výstrahy");
        assert.ok(/<span class="lp"[^>]*>POOL[^<]*<\/span>/.test(hm), "a light that is not amber or red stays a plain light");
        assert.equal(C.alertWhy("err4", CS), CS.ald.err);
        assert.equal(C.alertWhy("plast1766140000", CS), CS.ald.plast);
        const lo = C.lampsOnly({health: {kinds: {wifi: {today: 2}}}}, CS);
        assert.ok(lo.length === 1 && /RESTART WI-FI/.test(lo[0].text) && /\(2×\)/.test(lo[0].why), JSON.stringify(lo));
        assert.deepEqual(C.lampsOnly({health: {kinds: {wifi: {today: 0}}}}, CS), []);
    });
    await check("ADR-0047: older firmware without sh-light – POTVRDIT stays on the page only", async () => {
        const p = page({tune: TUNE.replace("LOW[0]", "LOW[20 stop]"), refuseRead: "sh-light"}, "#/vystrahy");
        await p.K.refresh(true);
        await p.K.act("ack");
        assert.deepEqual(shw(p).filter(x => /sh-light/.test(x)), [], "nothing sent");
        assert.ok(!/ms w lit/.test(p.el.innerHTML));
    });
    await check("ADR-0047: parseLight", () => {
        assert.deepEqual(C.parseLight(msg("LIGHT[on] STATE[caut] W[] C[err6,wifi]")), {on: true, state: "caut", w: [], c: ["err6", "wifi"], sch: null});
        assert.deepEqual(C.parseLight(msg("LIGHT[off] SCH[2230-0615 exc dark] STATE[warn] W[hot,plast1797596400] C[err1,err2,+]")),
            {on: false, state: "warn", w: ["hot", "plast1797596400"], c: ["err1", "err2", "+"], sch: {on: true, from: "22:30", to: "06:15", exc: true, dark: true}});
        assert.deepEqual(C.parseLight(msg("LIGHT[on] SCH[off] STATE[none] W[] C[]")).sch, {on: false, from: "", to: "", exc: false, dark: false});
        assert.equal(C.parseLight({STATUS: [{STATUS: "E", Msg: "command not allowed"}]}), null);
        assert.equal(C.parseLight(null), null);
        assert.equal(C.parseLight(msg("ok")), null);
    });
    await check("0.8.45: the light tile – what it shows, my colour, dark hours, sounds; the tuning violet", async () => {
        const tile = h => h.slice(h.indexOf('href="#/svetlo"'), h.indexOf('href="#/system"'));
        const p = page({light: "LIGHT[on] SCH[2200-0700] STATE[tune] W[] C[]", sound: "SOUND[on blk warn pov chg] BUZ[tone] OUT[tone 3]"}, "#/");
        await p.K.refresh(true);
        let h = tile(p.el.innerHTML);
        assert.ok(/Teď ukazuje<\/span><b><i class="ld" style="background:#a94bff"><\/i>LADĚNÍ ČIPŮ/.test(h), h);
        assert.ok(/Moje barva/.test(h) && /Zhasíná<\/span><b>22:00–07:00/.test(h) && /Zvuky<\/span><b>VÝSTRAHA, 155 W, ZMĚNY/.test(h), h);
        const q = page({light: "LIGHT[off] SCH[off] STATE[warn] W[hot] C[]", sound: "SOUND[off]"}, "#/");
        await q.K.refresh(true);
        h = tile(q.el.innerHTML);
        assert.ok(/JEN MOJI BARVU/.test(h) && /NEZHASÍNÁ/.test(h) && /VYPNUTÉ/.test(h), h);
        assert.ok(!/undefined|NaN/.test(h + p.el.innerHTML));
        /* the page's POZOR goes with the Nano's light */
        const err = s => keys(C.alerts(C.derive(raw(s)), CS).caut);
        assert.deepEqual(err({estats: RAWFIX, tune: TUNE.replace(/AUTO\[[^\]]*\]/, "AUTO[chip]")}).filter(k => /err/.test(k)), [], "no errors while tuning");
    });
    await check("ADR-0047: Světlo page – the status light on / off, what it shows now, the colours", async () => {
        const p = page({light: "LIGHT[on] STATE[caut] W[] C[err6]"}, "#/svetlo");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.deepEqual(bad(h), []);
        assert.ok(/SVĚTLO PODLE STAVU/.test(h) && !/přijde ve verzi/.test(h.slice(h.indexOf("SVĚTLO PODLE STAVU"), h.indexOf("ZVUKY"))), "no 'later' any more");
        assert.ok(/data-a="sl-on"[^>]*>ZAPNUTO/.test(h.replace(/class="b on"/g, "")) || /sl-on/.test(h), "switch");
        assert.ok(/Teď: POZOR – svítí oranžově/.test(h), "what lights now");
        assert.equal((h.match(/<li><i style="background:#/g) || []).length, 9, "nine states explained");
        assert.ok(/ladění čipů: dýchá fialově/.test(h));
        assert.ok(/odpočet 155 W potvrdit nejde/.test(h) && /V režimu Tma stavové světlo nesvítí/.test(h));
        await p.K.act("sl-off");
        assert.deepEqual(shw(p).slice(-1), ["sh-light off"]);
        await p.K.act("sl-on");
        assert.deepEqual(shw(p).slice(-1), ["sh-light on"]);
        const q = page({light: "LIGHT[off] STATE[warn] W[hot] C[]"}, "#/svetlo");
        await q.K.refresh(true);
        assert.ok(/Teď: vypnuto – svítí jen vaše barva/.test(q.el.innerHTML), "off: only the user's colour");
        const r = page({refuseRead: "sh-light"}, "#/svetlo");
        await r.K.refresh(true);
        assert.ok(/umí firmware od verze 0\.8\.14/.test(r.el.innerHTML), "older firmware");
        q.K.state.lang = "en"; q.K.render();
        assert.ok(/Now: off – only your colour/.test(q.el.innerHTML), "English");
    });
    await check("krok 95: the reason of a chip restart from asic_miner's log, in words", () => {
        const w = "fewer than 12 chips – restart 1/3 | enum 11 try 2 | crc c12x16 | ri c12";
        assert.equal(C.why(w, "cs", CS), " – méně než 12 čipů (při startu nalezeno 11 čipů, čip 12: 16× chyba spojení, čip 12: chyba registru)");
        assert.equal(C.why(w, "en", C.TXT.en), " – fewer than 12 chips – restart 1/3 (11 chips found at the start, chip 12: 16 link errors, chip 12: register error)");
        assert.equal(C.why("chip 12 gives no nonce – restart 2 of 3", "cs", CS), " – čip 12", "an old record as before");
    });
    await check("krok 92: Síť page – change of the Wi-Fi with the way back", async () => {
        assert.deepEqual(C.parseWnet({STATUS: [{STATUS: "I", Msg: "WNET[keep 97 192.168.1.57]"}]}), {state: "keep", s: 97, ip: "192.168.1.57", why: ""});
        assert.deepEqual(C.parseWnet({STATUS: [{STATUS: "I", Msg: "WNET[back time]"}]}), {state: "back", s: 0, ip: "", why: "time"});
        assert.equal(C.hexUtf8("Dům"), "44c5af6d");
        const p = page({}, "#/sit");
        await p.K.refresh(true);
        assert.ok(/id="shc-ws"/.test(p.el.innerHTML) && /do 2 min nepotvrdíte/.test(p.el.innerHTML), "the form and how it works");
        const wp = p.el.innerHTML.split("<section").filter(x => /id="shc-ws"/.test(x))[0];
        assert.ok(/data-a="usb-reset"/.test(wp) && /<h3 class="sub">ZMĚNIT WI-FI</.test(wp) && !/<h2>ZMĚNIT/.test(p.el.innerHTML), "0.8.52: in the Wi-Fi panel");
        p.inputs["shc-ws"] = {value: "Dům"}; p.inputs["shc-wp"] = {value: "kratke"};
        await p.K.act("wn-join");
        assert.ok(/Heslo: 8 až 63 znaků/.test(p.el.innerHTML) && !shw(p).some(x => /sh-wnet/.test(x)), "a short password: nothing sent");
        p.inputs["shc-wp"] = {value: "tajneheslo"};
        await p.K.act("wn-join");
        assert.deepEqual(shw(p).filter(x => /sh-wnet/.test(x)), ["sh-wnet join-44c5af6d-74616a6e65686573" + "6c6f"]);
        assert.equal(p.inputs["shc-wp"].value, "", "the password field emptied");
        const q = page({wnet: "WNET[keep 97 192.168.1.57]"}, "#/sit");
        await q.K.refresh(true);
        assert.ok(/s adresou 192\.168\.1\.57/.test(q.el.innerHTML) && /href="https:\/\/192\.168\.1\.57\/sh-cockpit\.html#\/sit"/.test(q.el.innerHTML), "the new address to open");
        await q.K.act("wn-keep");
        assert.deepEqual(shw(q).slice(-1), ["sh-wnet keep"]);
        const r = page({wnet: "WNET[back fail]"}, "#/sit");
        await r.K.refresh(true);
        assert.ok(/se do 45 s nepřipojila/.test(r.el.innerHTML), "failed: said why");
    });
    await check("krok 91: Světlo page – sounds all on / off, each, a test; quiet = the light's dark hours", async () => {
        assert.deepEqual(C.parseSound({STATUS: [{STATUS: "I", Msg: "SOUND[on blk warn pov]"}]}), {on: true, ev: {blk: true, warn: true, pov: true, caut: false, chg: null}, bell: null, out: null});
        assert.equal(C.parseSound({STATUS: [{STATUS: "E", Msg: "command not allowed"}]}), null);
        const p = page({light: "LIGHT[on] SCH[2200-0700] STATE[none] W[] C[]", sound: "SOUND[on blk warn pov]"}, "#/svetlo");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.ok(/Příkon nad 155 W/.test(h) && /VÝSTRAHA/.test(h) && !/so-caut|so-blk/.test(h), "krok 94: only VÝSTRAHA and 155 W");
        assert.ok(/Ticho ve stejných hodinách jako zhasnuté světlo: 22:00–07:00/.test(h), "quiet = the light's hours");
        await p.K.act("so-pov-off"); await p.K.act("so-off"); await p.K.act("so-test-warn");
        assert.deepEqual(shw(p).slice(-3), ["sh-sound pov-off", "sh-sound off", "sh-sound test-warn"]);
        const q = page({refuseRead: "sh-sound"}, "#/svetlo");
        await q.K.refresh(true);
        assert.ok(/ve verzi 0\.8\.18/.test(q.el.innerHTML), "older firmware: later");
    });
    await check("krok 110: a redraw keeps the page where it was scrolled (no jump down to Uložit profil)", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        const calls = [];
        let html = p.el.innerHTML;
        p.win.pageXOffset = 0; p.win.pageYOffset = 640;
        p.win.scrollTo = (x, y) => { calls.push([x, y]); p.win.pageXOffset = x; p.win.pageYOffset = y; };
        Object.defineProperty(p.el, "innerHTML", {get: () => html, set: v => { html = v; p.win.pageYOffset = 0; }, configurable: true});
        await p.K.refresh(true);
        assert.deepEqual(calls[calls.length - 1], [0, 640], "scrolled back to 640 after the redraw");
        assert.equal(p.win.pageYOffset, 640);
        calls.length = 0;
        Object.defineProperty(p.el, "innerHTML", {get: () => html, set: v => { html = v; }, configurable: true});
        await p.K.refresh(true);
        assert.equal(calls.length, 0, "nothing moved: no scrolling at all");
    });
    await check("krok 102: ZDROJ tile – volts in the dial (27–30 green, 12–27 amber, ≤12 red), watts in the bar (≤140 green, 141–150 amber, >150 red)", async () => {
        assert.equal(C.voltCol(27.34, true), C.voltCol(29, true), "27.34 V green like 29 V");
        assert.notEqual(C.voltCol(26.9, true), C.voltCol(27, true), "under 27 V amber");
        assert.equal(C.voltCol(12, true), C.voltCol(5, true), "12 V and less red");
        assert.notEqual(C.voltCol(12.1, true), C.voltCol(12, true), "over 12 V amber, not red");
        assert.equal(C.wattCol(140, true), C.wattCol(10, true), "140 W green");
        assert.equal(C.wattCol(141, true), C.wattCol(150, true), "141–150 W amber");
        assert.notEqual(C.wattCol(150, true), C.wattCol(151, true), "over 150 W red");
        assert.notEqual(C.wattCol(140, true), C.wattCol(141, true));
        const p = page({power: "PMW[152000] VIN[27340] GHSspd[6553.00] JTH[20.411]"}, "");
        await p.K.refresh(true);
        const h = p.el.innerHTML, z = h.slice(h.indexOf("ZDROJ"), h.indexOf("ZDROJ") + 6000);
        assert.ok(/class="gn gv"><b style="color:[^"]+">27,34<\/b><i>V VSTUP<\/i>/.test(z), "the volts in the dial, bigger");
        assert.ok(z.indexOf("class=\"zw\" style=\"color:" + C.wattCol(152, true) + "\">152 W</b><i>PŘÍKON</i>") > 0, "152 W in red under the bar, bigger");
        assert.equal(C.W_MAX, 170, "the bar up to 170 W");
        assert.equal((C.wattBarSvg(170, "W").match(/h20v5\.6h-20z/g) || []).length, 17, "17 segments of 10 W");
        assert.ok(!/<b>152<\/b><i>W<\/i>/.test(z), "no watts in the dial any more");
    });
    await check("krok 159: control from the phone app – switch on the System page, what was refused", async () => {
        const msg = (m) => ({STATUS: [{STATUS: "I", Msg: m}]});
        assert.deepEqual(C.parseApp(msg("ASC 0 set info: APP[off] SEEN[workmode fan-spd]")), {on: false, factory: false, seen: ["workmode", "fan-spd"]});
        assert.equal(C.parseApp(msg("Unknown option: sh-app")), null);
        const p = page({app: "APP[off] SEEN[workmode]"}, "#/system");
        await p.K.refresh(true);
        assert.ok(/APLIKACE V TELEFONU/.test(p.el.innerHTML) && /Odmítnuté příkazy[^<]*workmode/.test(p.el.innerHTML), "the panel");
        await p.K.act("app-on"); await p.K.act("app-off");
        assert.deepEqual(shw(p).slice(-2), ["sh-app on", "sh-app off"]);
        const q = page({}, "#/system");
        await q.K.refresh(true);
        assert.ok(!/APLIKACE V TELEFONU/.test(q.el.innerHTML), "an older firmware: no panel");
    });
    await check("ADR-0076: the factory password – every page shows only its change, then the login page", async () => {
        const m = x => ({STATUS: [{STATUS: "I", Msg: x}]});
        assert.deepEqual(C.parseApp(m("APP[on] PW[factory] SEEN[]")), {on: true, factory: true, seen: []});
        assert.equal(C.parseApp(m("APP[on] SEEN[]")).factory, false);
        for (const hash of ["", "#/system", "#/vykon", "#/cipy", "#/pooly"]) {
            const p = page({app: "APP[off] PW[factory] SEEN[]"}, hash);
            await p.K.refresh(true);
            const h = p.el.innerHTML;
            assert.ok(/NEJDŘÍV ZMĚŇTE HESLO/.test(h) && /data-a="pw-first"/.test(h), hash + ": the change");
            assert.ok(!/href="#\//.test(h) && !/data-a="(reboot|app-on|pw)"/.test(h) && !/id="shc-power"/.test(h), hash + ": and nothing else");
            assert.deepEqual(bad(h), [], hash);
        }
        const p = page({app: "APP[off] PW[factory] SEEN[]"}, "");
        await p.K.refresh(true);
        const pass = async (a, b) => { p.inputs["shc-p1"] = {value: a}; p.inputs["shc-p2"] = {value: b}; await p.K.act("pw-first"); };
        const sent = () => p.n.log.filter(l => l.url === "/api/v1/password");
        await pass("admin", "admin"); await pass("kratk", "kratk"); await pass("dlouhe-heslo", "jine-heslo"); await pass("s,carkou", "s,carkou");
        assert.equal(sent().length, 0, "nothing sent for a wrong one");
        assert.ok(/Heslo nesmí obsahovat čárku/.test(p.el.innerHTML), "and the reason is said");
        assert.equal(p.win.location.href, "");
        await pass("dlouhe-heslo", "dlouhe-heslo");
        assert.deepEqual(sent().map(l => l.body), [{command: "password", parameter: "admin,dlouhe-heslo"}]);
        assert.equal(p.win.location.href, "/login.html", "the new password is asked for");
        const en = page({app: "APP[off] PW[factory] SEEN[]"}, "");
        await en.K.refresh(true); await en.K.act("lang-en");
        assert.ok(/CHANGE THE PASSWORD FIRST/.test(en.el.innerHTML) && !/HESLO/.test(en.el.innerHTML), "English");
        const own = page({app: "APP[off] SEEN[]"}, "");
        await own.K.refresh(true);
        assert.ok(!/NEJDŘÍV ZMĚŇTE HESLO/.test(own.el.innerHTML), "an own password: the cockpit");
    });
    await check("ADR-0076: the activation comes back from the backup of the Nano, the file never leaves the browser", async () => {
        const MB = 1048576, file = (size, at, text) => {
            const b = Buffer.alloc(size, 0xff);
            if (text) b.write(text, at, "latin1");
            return new Blob([b]);
        };
        const steps = [];
        assert.equal(await C.findActivation(file(9 * MB, 6 * MB, "activation = 1\n"), x => steps.push(x)), true);
        assert.deepEqual(steps.length, 1);
        assert.equal(await C.findActivation(file(9 * MB, 4 * MB - 7, "activation = 1\n")), true, "over the edge of two pieces");
        assert.equal(await C.findActivation(file(9 * MB, 8 * MB, "activation=1\n")), true);
        assert.equal(await C.findActivation(file(9 * MB, 6 * MB, "activation = 0\n")), false);
        assert.equal(await C.findActivation(file(9 * MB, 6 * MB, "activation = 10\n")), false);
        assert.equal(await C.findActivation(file(5 * MB)), false);
        const e = act => { const x = JSON.parse(JSON.stringify(FIX)); x.STATS[0].MMID0Summary.Sysinfo.Activation = act; return x; };
        const p = page({app: "APP[off] SEEN[]", estats: e(0)}, "#/system");
        await p.K.refresh(true);
        assert.ok(/AKTIVACE/.test(p.el.innerHTML) && /id="shc-act"/.test(p.el.innerHTML), "offered when the Nano is not activated");
        await p.K.actFile(file(MB, 5, "activation = 0"));
        assert.ok(/V tomhle souboru aktivace není/.test(p.el.innerHTML), "a wrong backup is said");
        assert.ok(!shw(p).includes("sh-app restore-activation"), "and nothing is written");
        await p.K.actFile(file(MB, 5, "activation = 1\n"));
        assert.deepEqual(shw(p).slice(-1), ["sh-app restore-activation"]);
        assert.ok(p.n.log.every(l => (l.len || 0) < 200), "the backup itself is sent nowhere");
        assert.ok(/Aktivace je zapnutá/.test(p.el.innerHTML));
        const q = page({app: "APP[off] SEEN[]", estats: e(1)}, "#/system");
        await q.K.refresh(true);
        assert.ok(!/id="shc-act"/.test(q.el.innerHTML), "activated: no offer");
        assert.ok(!/act-self/.test(q.el.innerHTML), "activated: no button either");
    });
    await check("ADR-0087 (Libor 27. 12.): the owner turns the activation on himself, without a backup", async () => {
        const x = JSON.parse(JSON.stringify(FIX)); x.STATS[0].MMID0Summary.Sysinfo.Activation = 0;
        const p = page({app: "APP[off] SEEN[]", estats: x}, "#/system");
        await p.K.refresh(true);
        assert.ok(/data-a="act-self">ZAPNOUT AKTIVACI</.test(p.el.innerHTML) && /VYBRAT ZÁLOHU/.test(p.el.innerHTML), "both ways are offered");
        assert.ok(!shw(p).includes("sh-app restore-activation"), "nothing by itself");
        const done = p.K.act("act-self");
        assert.ok(/Zapisuji aktivaci do Nana…/.test(p.el.innerHTML) && /data-a="act-self" disabled/.test(p.el.innerHTML), "said while it runs");
        p.K.act("act-self");
        await done;
        assert.equal(shw(p).filter(c => c === "sh-app restore-activation").length, 1, "one click, one write");
        assert.ok(/Aktivace je zapnutá/.test(p.el.innerHTML), p.el.innerHTML.slice(-900));
    });
    await check("krok 157: the legend names the user's colour, 155 W says what happens, no running time in the System tile", async () => {
        const n = (rgb, effect) => C.colourName({effect, bright: 80, temp: 0, rgb});
        assert.deepEqual([n([0, 255, 0], 1), n([255, 0, 0], 1), n([255, 120, 0], 1), n([255, 220, 0], 1), n([0, 80, 255], 1), n([144, 0, 255], 1), n([255, 255, 255], 1), n([0, 255, 0], 0), n([1, 2, 3], 4), C.colourName(null)],
            ["green", "red", "orange", "yellow", "blue", "violet", "white", "off", "cycle", "unknown"]);
        const p = page({light: "LIGHT[on] SCH[off] STATE[none] W[] C[]"}, "#/svetlo");
        await p.K.refresh(true);
        assert.ok(/vše v pořádku: vaše barva \([^{}()]+\)/.test(p.el.innerHTML), "the colour by its name");
        assert.ok(/příkon nad 155 W: rychle bliká červeně, po 30 s se Nano restartuje/.test(p.el.innerHTML), "155 W");
    });
    await check("krok 100: a sound for every change – ZAP/VYP, ZKUSIT změna / uloženo / odmítnuto, no pitch tests (krok 157)", async () => {
        assert.deepEqual(C.parseSound({STATUS: [{STATUS: "I", Msg: "SOUND[on warn pov chg] BUZ[bell] OUT[tone 12]"}]}),
            {on: true, ev: {blk: false, warn: true, pov: true, caut: false, chg: true}, bell: true, out: {via: "tone", n: 12}});
        const p = page({light: "LIGHT[on] SCH[off] STATE[none] W[] C[]", sound: "SOUND[on blk warn pov caut chg] BUZ[tone] OUT[tone 3]"}, "#/svetlo");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/Každá změna/.test(h) && /ZKUSIT ULOŽENO/.test(h) && /ZKUSIT ODMÍTNUTO/.test(h) && !/so-hz-|VÝŠKA TÓNU|kHz|so-tone|so-bell/.test(h), "the rows are there");
        await p.K.act("so-chg-off"); await p.K.act("so-test-save"); await p.K.act("so-test-rej");
        assert.deepEqual(shw(p).slice(-3), ["sh-sound chg-off", "sh-sound test-save", "sh-sound test-rej"], "the sound tests");
        const q = page({light: "LIGHT[on] SCH[off] STATE[none] W[] C[]", sound: "SOUND[on blk warn pov caut]"}, "#/svetlo");
        await q.K.refresh(true);
        assert.ok(!/so-chg-on|so-hz-/.test(q.el.innerHTML), "0.8.19 firmware: no new rows");
    });
    await check("krok 75: Světlo page – dark at set hours, the exception for 155 W and a block", async () => {
        const p = page({light: "LIGHT[on] SCH[off] STATE[none] W[] C[]"}, "#/svetlo");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.ok(/Zhasínat v nastaveném čase/.test(h) && /value="22:00"/.test(h) && /value="07:00"/.test(h), "22:00-07:00 offered");
        assert.ok(/Světlo v noci samo nezhasíná/.test(h));
        p.inputs["shc-lf"] = {value: "22:30"}; p.inputs["shc-lt"] = {value: "06:15"};
        await p.K.act("sl-sched");
        assert.deepEqual(shw(p).slice(-1), ["sh-light sched-2230-0615"]);
        p.inputs["shc-lt"] = {value: "22:30"};
        await p.K.act("sl-sched");
        assert.deepEqual(shw(p).slice(-1), ["sh-light sched-2230-0615"], "from = to: nothing sent");
        assert.ok(/Čas zadejte jako HH:MM/.test(p.el.innerHTML));
        await p.K.act("sl-nosched"); await p.K.act("sl-exc-on"); await p.K.act("sl-exc-off");
        assert.deepEqual(shw(p).slice(-3), ["sh-light sched-off", "sh-light exc-on", "sh-light exc-off"]);
        const q = page({light: "LIGHT[on] SCH[2200-0700 dark] STATE[caut] W[] C[err6]"}, "#/svetlo");
        await q.K.refresh(true);
        h = q.el.innerHTML;
        assert.ok(/Teď: zhasnuto podle času \(22:00–07:00\)/.test(h) && /Zhasíná se 22:00–07:00 podle hodin Nana/.test(h), "dark now");
        const r = page({light: "LIGHT[on] SCH[2200-0700 exc dark] STATE[pover] W[] C[]"}, "#/svetlo");
        await r.K.refresh(true);
        assert.ok(/Teď: nad 155 W – rychle bliká červeně/.test(r.el.innerHTML), "the exception shows");
    });
    await check("Výkon page mounts the power widget", async () => {
        const p = page({}, "#/vykon");
        const pw = {className: "", innerHTML: "", ownerDocument: {getElementById: () => ({}), createElement: null}, addEventListener() {}};
        p.inputs["shc-power"] = pw;
        const vk = {innerHTML: ""}, hd = {innerHTML: ""};
        p.inputs["shc-vk"] = vk; p.inputs["shc-head"] = hd;
        await p.K.refresh(true);
        assert.ok(/id="shc-power"/.test(p.el.innerHTML));
        assert.ok(p.K.state.power, "mounted");
        assert.ok(/shp/.test(pw.className));
        await p.K.refresh(true);
        assert.ok(/VÝKON TĚŽBY/.test(vk.innerHTML) && /6,55/.test(vk.innerHTML), "tiles refreshed without re-mounting the widget");
    });

    console.log("== 3. controls");
    /* krok 76: the long names (sh-pname) are checked on their own; the older checks see sh-tune */
    const sent = p => p.n.writes().filter(l => !(l.body && l.body.command === "sh-pname")).map(l => l.method === "DELETE" ? "DELETE " + l.url : l.url === "/api/v1/system/reboot" ? "reboot" : l.body.command + " " + l.body.parameter);
    await check("chips: manual, +2 / −2, Apply sends only changed chips, Save, all 0", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        assert.deepEqual(p.K.state.chipSent, [0, 0, 0, 0, -20, 0, 4, 0, 0, 0, 0, 0], "starts from the running Boost");
        assert.ok(!/data-a="chip-0-2"/.test(p.el.innerHTML), "no +/- in automatic");
        await p.K.act("chips-manual");
        assert.ok(/data-a="chip-0-2"/.test(p.el.innerHTML));
        await p.K.act("chip-0-2"); await p.K.act("chip-0-2"); await p.K.act("chip-11--2");
        assert.ok(/Neaplikované posuny: 2/.test(p.el.innerHTML));
        await p.K.act("chips-apply");
        /* 0.8.5: manual tuning watches only 105 degC (Libor 11. 12.) */
        assert.deepEqual(sent(p), ["sh-tune chip-1-4", "sh-tune chip-12--2", "sh-tune guard-0"]);
        await p.K.act("chips-apply");
        assert.equal(sent(p).length, 3, "nothing more to send");
        await p.K.act("chips-reset"); await p.K.act("chips-apply");
        assert.deepEqual(sent(p).slice(3), ["sh-tune chip-all-0", "sh-tune guard-0"]);
    });
    await check("chips without the paid mode (ADR-0054): no manual tuning, says why; no manual profile is shown", async () => {
        const p = page({prof: profSets(3)}, "#/cipy");
        await p.K.refresh(true);
        p.K.state.locked = true;
        await p.K.act("chips-manual");
        const h = p.el.innerHTML;
        assert.ok(/Ruční ladění je v placeném režimu/.test(h), "why");
        assert.ok(!/data-a="chip-0-2"/.test(h) && !/data-a="chips-apply"/.test(h) && !/data-a="volt-26"/.test(h) && !/data-a="prof-new"/.test(h), "no controls");
        assert.ok(!/data-a="prof-/.test(h) && !/data-a="ptab-/.test(h), "0.8.33: no manual profile, no profile button");
        assert.ok(/AUTOMATICKÉ – NEJLEPŠÍ VÝSLEDKY NAJÍT BOOST/.test(h) && /data-a="auto-use-426-3730-95"/.test(h), "the Boost of the search stays");
        assert.equal(sent(p).length, 0);
        p.K.state.locked = false;
        await p.K.act("chips-manual");
        assert.ok(/data-a="chips-apply"/.test(p.el.innerHTML) && /data-a="prof-use-/.test(p.el.innerHTML), "paid: as before");
    });
    await check("0.8.33: the list of an unpaid Nano says locked – the page hides by it on its own", async () => {
        const pr = profSets(3);
        pr.locked = 1;
        assert.equal(C.parseProfiles(pr).locked, true);
        assert.equal(C.parseProfiles(profSets(3)).locked, false);
        const p = page({prof: pr}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        const h = p.el.innerHTML;
        assert.ok(/Ruční ladění je v placeném režimu/.test(h) && !/data-a="prof-/.test(h) && !/data-a="chips-apply"/.test(h));
    });
    await check("manual tuning: help box and help under the mouse on every control (Libor 11. 12.)", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        const h = p.el.innerHTML;
        assert.ok(/JAK FUNGUJE RUČNÍ LADĚNÍ/.test(h) && /jen čipu, kterému ho dáte/.test(h) && /po 15 min samo vrátí/.test(h) && /počkejte 5 min/.test(h));
        ["chips-auto", "chips-manual", "chips-apply", "chips-reset", "volt--26", "volt-26", "chips-all--2", "chips-all-2", "prof-new",
            "prof-use-1", "prof-edit-1", "prof-ren-1", "prof-drop-1"].forEach(a =>
            assert.ok(new RegExp('data-a="' + a + '"[^>]*data-tip="[^"]{20,}"').test(h), a));
        assert.equal((h.match(/data-a="chip-\d+--2"[^>]*data-tip=/g) || []).length, 12);
        assert.equal((h.match(/data-a="chip-\d+-2"[^>]*data-tip=/g) || []).length, 12);
        await p.K.act("chips-auto");
        assert.ok(!/JAK FUNGUJE RUČNÍ LADĚNÍ/.test(p.el.innerHTML), "help only in manual");
    });
    await check("manual tuning: the times are shown – settle 5 min, undone in 15 min, Boost 2 min later", async () => {
        let t = new Date(2026, 11, 11, 14, 0, 0).getTime();
        const p = page({now: () => new Date(t)}, "#/cipy");
        const cd = {innerHTML: ""};
        p.inputs["shc-cd"] = cd;
        await p.K.refresh(true);
        assert.ok(!/Ustálení|vrátí za/.test(p.el.innerHTML), "nothing before a change");
        await p.K.act("chips-manual"); await p.K.act("chip-2-2"); await p.K.act("chips-apply");
        let h = p.el.innerHTML;
        assert.ok(/Ustálení po změně: zbývá 5:00/.test(h) && /Neuložené posuny se vrátí za 15:00/.test(h), h.slice(h.indexOf("shc-cd"), h.indexOf("shc-cd") + 400));
        assert.equal(p.store.sh_chip_at, String(t));
        t += 61000; p.K.tick();
        assert.ok(/zbývá 3:59/.test(cd.innerHTML) && /vrátí za 13:59/.test(cd.innerHTML), "ticks every second without a page redraw: " + cd.innerHTML);
        t += 4 * 60000; p.K.tick();
        assert.ok(/Ustáleno – zkontrolujte chyby/.test(cd.innerHTML));
        /* extend: sh-tune ping, 15 min again */
        await p.K.act("chips-extend");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune ping"]);
        assert.ok(/vrátí za 15:00/.test(p.el.innerHTML) && /Prodlouženo/.test(p.el.innerHTML));
        t += 15 * 60000 + 1000; p.K.tick();
        assert.ok(/vypršely: Nano jede tovární nastavení, uložený profil režimu se nasadí asi za 1:59/.test(cd.innerHTML), cd.innerHTML);
        t += 2 * 60000; p.K.tick();
        assert.ok(/běží zase uložený profil režimu/.test(cd.innerHTML));
        t += 61000; p.K.tick();
        assert.equal(p.K.state.manualAt, 0, "cleared");
        assert.equal(p.K.state.chipMode, "auto", "back to automatic: the Nano runs the stored Boost again");
        await p.K.refresh(true);
        assert.deepEqual(p.K.state.chipSent, [0, 0, 0, 0, -20, 0, 4, 0, 0, 0, 0, 0], "shifts again from the stored Boost");
        assert.equal(p.store.sh_chip_at, "");
    });
    await check("krok 68: chip page – next measurement, values from before Apply dimmed, mixed, then clean; chip under the average voltage", async () => {
        let t = new Date(2026, 11, 17, 22, 0, 0).getTime();
        const est = JSON.parse(JSON.stringify(FIX)), hb = est.STATS[0].HBinfo.HB_0_Info;
        hb.PVT_V0[8] = 262; /* chip 9: about 25 mV under the others */
        const p = page({now: () => new Date(t), estats: est}, "#/cipy");
        const win = {innerHTML: ""};
        p.inputs["shc-win"] = win;
        const step = async ms => { t += ms; hb.C_00_00[0] += 1000; await p.K.refresh(true); };
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.deepEqual(bad(h), []);
        assert.ok(/zjišťuje, jak dlouho okno trvá/.test(h), "the length not known yet");
        assert.ok(/class="lv"[^>]*>napětí 2\d mV pod průměrem – uberte MHz/.test(h), "chip 9 warned");
        assert.equal((h.match(/class="lv"/g) || []).length, 1, "only chip 9");
        await step(10000); await step(60000);
        h = p.el.innerHTML;
        assert.ok(/Další měření čipů asi za 1:00 \(okno čipu trvá asi 1:00\)/.test(h), h.slice(h.indexOf("shc-win"), h.indexOf("shc-win") + 200));
        t += 20000; p.K.tick();
        assert.ok(/asi za 0:40/.test(win.innerHTML), "counts down every second: " + win.innerHTML);
        await p.K.act("chips-manual"); await p.K.act("chip-2-2"); await p.K.act("chips-apply");
        h = p.el.innerHTML;
        assert.ok(/ještě z doby před změnou\. Smíšené měření asi za 0:40, čisté s novým nastavením o 1:00 později/.test(h), "old");
        assert.ok(/class="tiles old"/.test(h), "old values dimmed");
        assert.ok(/odpočet je nad čipy/.test(h), "the Apply message points at the countdown");
        await step(40000);
        h = p.el.innerHTML;
        assert.ok(/Toto měření je smíšené/.test(h) && /class="tiles old"/.test(h), "mixed");
        await step(60000);
        h = p.el.innerHTML;
        assert.ok(/Čisté měření s novým nastavením je tady/.test(h) && /class="tiles"/.test(h), "clean");
        assert.deepEqual(bad(h), []);
        p.K.setLang ? p.K.setLang("en") : (p.K.state.lang = "en");
        p.K.render();
        assert.ok(/The clean measurement with the new settings is here/.test(p.el.innerHTML), "English");
    });
    await check("manual tuning: Save to Boost ends the countdown; a reloaded page keeps it", async () => {
        let t = new Date(2026, 11, 11, 14, 0, 0).getTime();
        const p = page({now: () => new Date(t)}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual"); await p.K.act("chip-3-2"); await p.K.act("chips-apply");
        const stored = Object.assign({}, p.store);
        /* reload 3 min later: same shifts, manual, countdown 12:00 */
        t += 180000;
        const n = nano();
        const el = {innerHTML: "", addEventListener() {}, ownerDocument: {getElementById: () => null}};
        const K2 = C.mount(el, {fetch: n.fetch, window: {location: {hash: "#/cipy"}, addEventListener() {}}, setTimeout: f => 0,
            storage: {getItem: k => stored[k] || null, setItem: (k, v) => { stored[k] = v; }}, now: () => new Date(t)});
        K2.state.view = "cipy";
        await K2.refresh(true);
        assert.equal(K2.state.chipMode, "manual");
        assert.equal(K2.state.chipSent[3], 2);
        assert.ok(/vrátí za 12:00/.test(el.innerHTML));
        await p.K.act("prof-new"); /* 0.8.5: saved as a profile = the Boost, no watchdog */
        assert.ok(!/vrátí za/.test(p.el.innerHTML) && p.K.state.manualAt === 0, "saved: no countdown");
    });
    await check("krok 68: chip measuring windows – length, countdown, old / mixed / clean; low chip voltage", () => {
        const ch = v => [{ghs: v, err: 1, mv: 280}, {ghs: 500, err: 2, mv: 280}];
        let w = C.winTrack(null, ch(400), 0);
        assert.deepEqual([w.at, w.len, w.n], [0, 0, 0]);
        assert.equal(C.winTrack(w, ch(400), 5000), w, "same values: same window");
        assert.equal(C.winTrack(w, [], 5000), w, "no chips: nothing changes");
        w = C.winTrack(w, ch(401), 10000);
        assert.deepEqual([w.at, w.len, w.n], [10000, 0, 1], "first new window: its start known, its length not");
        assert.equal(C.winLeft(w, 20000), null);
        w = C.winTrack(w, ch(402), 20000);
        assert.deepEqual([w.at, w.len, w.n], [10000, 0, 1], "a change 10 s later: the same window still read chip by chip");
        w = C.winTrack(w, ch(403), 70000);
        assert.deepEqual([w.at, w.len, w.n], [70000, 60000, 2], "60 s window");
        assert.equal(C.winLeft(w, 90000), 40000);
        assert.equal(C.winLeft(w, 200000), 0);
        assert.equal(C.winStage(w, 2), 0, "no new window since the change: old values");
        assert.equal(C.winStage(w, 1), 1, "one: mixed");
        assert.equal(C.winStage(w, 0), 2, "two: clean");
        assert.equal(C.winStage(w, -1), 2, "no change made");
        assert.equal(C.winTrack(w, ch(404), 70000 + 3600000).len, 60000, "a page asleep for an hour keeps the length");
        /* the screenshot of 17. 12. 22:57: chip 9 at +20 MHz had 249 mV */
        const mv = [266, 261, 281, 280, 249, 276, 272, 277].map(v => ({mv: v}));
        assert.equal(C.lowV(mv, 4), 21, "chip 9: 21 mV under the average 270.25");
        assert.equal(C.lowV(mv, 1), 0, "261 mV is 9 under: no warning");
        assert.equal(C.lowV([{mv: 0}, {mv: 280}], 0), 0, "no reading: no warning");
    });
    await check("mmss / manualClock", () => {
        assert.equal(C.mmss(0), "0:00"); assert.equal(C.mmss(61000), "1:01"); assert.equal(C.mmss(900000), "15:00"); assert.equal(C.mmss(-5), "0:00");
        assert.equal(C.manualClock(0, 5), null);
        assert.deepEqual(C.manualClock(1000, 1000), {state: "run", settle: 300000, revert: 900000});
        assert.equal(C.manualClock(0 + 1, 900001).state, "expired");
        assert.equal(C.manualClock(1, 1020001).state, "back");
        assert.equal(C.manualClock(1, 1080001).state, "gone");
    });
    console.log("== 0.8.5: Ruční Boost – rail voltage, five profiles (ADR-0034)");
    await check("profile names: UTF-8 hex for the firmware, 20 characters, no special characters", () => {
        assert.deepEqual(C.profName("Léto"), {hex: "4cc3a9746f", long: "4cc3a9746f", name: "Léto"});
        assert.deepEqual(C.profName("  A "), {hex: "41", long: "41", name: "A"});
        assert.deepEqual(C.profName(""), {hex: "", long: "", name: ""});
        assert.equal(C.profName("12345678901234567890").hex.length, 40);
        /* krok 76: up to 60 characters; mm_miner keeps the first 32 bytes, cut at a character */
        const l60 = "Noc 22–7, tichý ventilátor 55 %, čip 9 −10 MHz žluťoučký kůň";
        assert.equal(Array.from(l60).length, 60);
        const pn = C.profName(l60);
        assert.ok(!pn.err && pn.hex.length <= 64 && hexName(pn.long) === l60 && l60.indexOf(hexName(pn.hex)) === 0, "short = start of the long");
        assert.ok(C.profName("ěščřžýáíéůúěščřžýá").hex.length === 64, "16 accented letters = 32 bytes, the 17th cut");
        ["a\tb", "\u007f", "x".repeat(60)].forEach(n => assert.ok(C.profName("a" + n).err, JSON.stringify(n)));
        /* 0.8.6 (Libor 11. 12. 19:06): a comma and the rest are fine */
        assert.equal(hexName(C.profName("Léto, noc \"A\" 50%").hex), "Léto, noc \"A\" 50%");
        assert.equal(hexName(C.profName("Ruční léto").hex), "Ruční léto", "decodes back");
    });
    await check("sh-profiles.json: parsed, garbage refused; the Boost offsets come from it", async () => {
        const pp = C.parseProfiles(profFix());
        assert.equal(pp.active, 1); assert.equal(pp.slots[0].name, "Leto"); assert.equal(pp.slots[1], null);
        [null, {}, {slots: [1, 2]}, msg("ok"), {slots: [null, null, null, null, {off: [1]}]}].forEach(j => {
            const r = C.parseProfiles(j);
            assert.ok(r === null || r.slots[4] === null);
        });
        const p = page({prof: Object.assign(profFix(), {boost: {name: "", t: 1, mode: 2, v: 3730, f: 426, off: [22, 12, 6, -6, -8, 16, 16, 10, 8, -4, -4, 18]}}),
            tune: "PROFILE[mode 2 volt 3730 freq 426 n12 t s1] BOOST[on] CHIPS[ok] AUTO[idle]"}, "#/cipy");
        await p.K.refresh(true);
        assert.deepEqual(p.K.state.chipSent, [22, 12, 6, -6, -8, 16, 16, 10, 8, -4, -4, 18], "the 12 offsets of 11. 12. (the read has only n12)");
        assert.ok(p.n.log.some(l => l.runlog === "sh-profiles.json"));
    });
    await check("rail voltage: −26 / +26 mV, sent with Apply, then guard-0; the ramp is shown", async () => {
        let t = new Date(2026, 11, 11, 14, 0, 0).getTime();
        const p = page({now: () => new Date(t)}, "#/cipy");
        const cd = {innerHTML: ""};
        p.inputs["shc-cd"] = cd;
        await p.K.refresh(true);
        assert.ok(!/data-a="volt-26"/.test(p.el.innerHTML), "no voltage buttons in automatic");
        await p.K.act("chips-manual");
        const rail = p.K.state.s.rail;
        assert.ok(rail > 3000, "rail " + rail);
        await p.K.act("volt-26"); await p.K.act("volt-26");
        assert.ok(new RegExp((rail + 52) + " mV").test(p.el.innerHTML) && /Neaplikované posuny: 1/.test(p.el.innerHTML));
        await p.K.act("volt--26");
        await p.K.act("chips-apply");
        assert.deepEqual(sent(p), ["sh-tune volt-" + (rail + 26), "sh-tune guard-0"]);
        assert.ok(/Napětí stoupá po 26 mV každých 10 s: teď \d+ mV, cíl \d+ mV \(asi 0:10\)/.test(p.el.innerHTML), "ramp shown");
        for (let i = 0; i < 40; i++) await p.K.act("volt-26");
        await p.K.act("chips-apply");
        assert.deepEqual(sent(p).slice(-2), ["sh-tune volt-4000", "sh-tune guard-0"], "4000 mV at most: " + sent(p).slice(-2));
        for (let i = 0; i < 40; i++) await p.K.act("volt--26");
        await p.K.act("chips-apply");
        assert.deepEqual(sent(p).slice(-2), ["sh-tune volt-3200", "sh-tune guard-0"], "3200 mV at least");
    });
    await check("all chips ±2 MHz: every offset moves, only changed chips are sent", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        await p.K.act("chips-all-2");
        assert.deepEqual(p.K.state.chipWant, [2, 2, 2, 2, -18, 2, 6, 2, 2, 2, 2, 2]);
        await p.K.act("chips-all--2"); await p.K.act("chips-all--2");
        await p.K.act("chips-apply");
        assert.equal(sent(p).length, 13);
        assert.equal(sent(p)[4], "sh-tune chip-5--22");
    });
    await check("profiles: five rows with their values, the active one marked, warning in manual", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        p.K.state.s.rail = C.runProfile(p.K.state.s).v;
        p.K.render();
        let h = p.el.innerHTML;
        assert.ok(/PROFILY BOOSTU/.test(h) && /Leto/.test(h) && /426 MHz · 3730 mV · posuny 2 čipů · jen 105 °C/.test(h), "slot 1 values");
        assert.ok(/Profil 3/.test(h) && /420 MHz · 3700 mV · bez posunů · s hlídáním příkonu/.test(h), "slot 3 without a name");
        assert.equal((h.match(/prázdný/g) || []).length, 3);
        assert.ok(/AKTIVNÍ/.test(h));
        assert.ok(!/HLÍDÁ SE JEN TEPLOTA/.test(h), "the warning in manual tuning");
        await p.K.act("chips-manual");
        h = p.el.innerHTML;
        assert.ok(/HLÍDÁ SE JEN TEPLOTA/.test(h) && /žádný limit příkonu/.test(h) && /1,5 minuty/.test(h) && /vytáhnout a zapojit/.test(h));
        assert.ok(/ULOŽIT JAKO NOVÝ PROFIL/.test(h) && /id="shc-pn"/.test(h));
    });
    await check("save as a new profile: Apply first, then slot-store into the first free slot, it becomes the Boost", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        await p.K.act("chip-0-2"); await p.K.act("volt-26");
        p.inputs["shc-pn"] = {value: "Zima"};
        await p.K.act("prof-new");
        const rail = p.K.state.s.rail;
        assert.deepEqual(sent(p), ["sh-tune volt-" + (rail + 26), "sh-tune chip-1-2", "sh-tune guard-0", "sh-tune slot-store-2-t-5a696d61"]);
        assert.ok(/Uloženo do profilu 2 a běží jako Boost/.test(p.el.innerHTML));
        assert.equal(p.K.state.chipMode, "auto");
        assert.ok(/Zima/.test(p.el.innerHTML) && p.n.pr.active === 2);
        p.inputs["shc-pn"] = {value: "a\tb"};
        await p.K.act("chips-manual");
        await p.K.act("prof-new");
        assert.ok(/Jméno: nejvýš 60 znaků/.test(p.el.innerHTML) && sent(p).length === 4, "a bad name: nothing sent");
        assert.deepEqual(shw(p).filter(x => /sh-pname/.test(x)), ["sh-pname set-b2-5a696d61"], "krok 76: the long name beside it");
    });
    await check("krok 76: a 60-character name – the profile keeps 32 bytes, the page shows the long one; rename, delete", async () => {
        const l60 = "Noc 22–7, tichý ventilátor 55 %, čip 9 −10 MHz žluťoučký kůň", pn = C.profName(l60);
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        p.inputs["shc-pn"] = {value: l60};
        await p.K.act("prof-new");
        const w = shw(p);
        assert.ok(w.indexOf("sh-tune slot-store-2-t-" + pn.hex) >= 0 && w.indexOf("sh-pname set-b2-" + pn.long) >= 0, w.join(" | "));
        const q = page({pnames: {v: 1, n: {b1: l60}}}, "#/cipy");
        await q.K.refresh(true);
        assert.ok(q.el.innerHTML.indexOf(C.esc(l60)) >= 0, "the long name shown");
        await q.K.act("prof-ren-1");
        assert.ok(/id="shc-rn" maxlength="60" value="Noc 22–7/.test(q.el.innerHTML), "rename starts from the long name");
        q.inputs["shc-rn"] = {value: "Léto"};
        await q.K.act("prof-renok-1");
        assert.deepEqual(shw(q).slice(-2), ["sh-tune slot-name-1-4cc3a9746f", "sh-pname set-b1-4cc3a9746f"]);
        await q.K.act("prof-drop-3"); await q.K.act("prof-drop-3");
        assert.deepEqual(shw(q).slice(-2), ["sh-pname del-b3", "sh-pname del-b3t"]);
    });
    await check("Libor 24. 12. 10:48: System – a question by e-mail, the code of the Nano in the subject", async () => {
        const lic = m => ({STATUS: [{STATUS: "I", Msg: m}]});
        assert.deepEqual([C.nanoId(lic("LIC[on] STATE[paid] MIN[5000] ID[1a2b3c4d]")), C.nanoId(lic("LIC[off]")), C.nanoId(null), C.nanoId({STATUS: []})], ["1A2B3C4D", "", "", ""]);
        const p = page({}, "#/system");
        await p.K.refresh(true);
        assert.ok(/mailto:firmware@solarhash\.cz\?subject=%5BNano%5D%20SolarHash%20/.test(p.el.innerHTML) && /Kód Nana se nepodařilo přečíst/.test(p.el.innerHTML), "without the code it still works and says so");
        p.K.state.raw.lic = lic("LIC[on] STATE[paid] MIN[5000] ID[1a2b3c4d]");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(h.includes('href="mailto:firmware@solarhash.cz?subject=%5BNano%201A2B3C4D%5D%20SolarHash%20' + C.VERSION + '"'), h.match(/mailto[^"]*/)[0]);
        assert.ok(h.includes("[Nano 1A2B3C4D] SolarHash " + C.VERSION) && !/nepodařilo přečíst/.test(h));
        let got = "";
        p.win.navigator = {clipboard: {writeText: x => { got = x; return Promise.resolve(); }}};
        await p.K.act("mail-to"); assert.equal(got, "firmware@solarhash.cz"); assert.ok(/ZKOPÍROVÁNO/.test(p.el.innerHTML));
        await p.K.act("mail-sub"); assert.equal(got, "[Nano 1A2B3C4D] SolarHash " + C.VERSION);
    });
    await check("krok 210 (Libor 25. 12.: \"potřebuji vědět co se stalo\"): the black box on the System page", async () => {
        const HEAD = "t;up;W;VINmin;VINmax;Imax;n;rail;pll;Tmax;fan;state;age;THs;memkB;load";
        const line = (t, up, w, v, c, n) => [t, up, w, v, v + 5, 5700, n === undefined ? 10 : n, 3840, 504, c, 40, "prof", 1, "7.22", 73000, "0.10"].join(";");
        const T0 = Math.floor(new Date(2026, 11, 24, 19, 30).getTime() / 1000), many = f => Array.from({length: 240}, (x, i) => f(i));
        const wifi = ["BOOT;0x0B;0x00000000", HEAD].concat(many(i => line(100 + i, 100 + i, 150, 27900, 96, i === 5 ? 0 : 10)), ["K;330;3;rtl8723du 1-1:1.2: <b>failed</b>"]).join("\n") + "\n";
        const pow = ["BOOT;0x01;0x00000000", HEAD].concat(many(i => line(T0 + i, 7200 + i, 160, i > 235 ? 24100 : 27900, 97))).join("\n") + "\n";
        const d = C.parseCrash(wifi);
        assert.deepEqual([d.why, d.at, d.up, d.rows.length, d.rows[5].w, d.msgs.length], ["wifi", 0, 339, 240, null, 1], "no clock yet = no time; no sample = a gap");
        assert.deepEqual(C.crashSeen(d).map(x => x[0]), ["usb"]);
        assert.deepEqual(C.crashSeen(C.parseCrash(pow)), [["volt", {a: "27,9", b: "24,1"}]]);
        assert.deepEqual([[6, 0x155], [6, 0xF1], [6, 0xF3], [6, 11], [1, 0], [4, 0], [0x0C, 0]].map(x => C.crashWhy(x[0], x[1])), ["watts", "dog", "panic", "fault", "power", "dog", "other"]);
        assert.deepEqual([C.parseCrash(""), C.parseCrash("x\ny"), C.parseCrash("BOOT;0x01;0x0\n" + HEAD + "\n")], [null, null, null]);
        Object.keys(CS.sy.bb.why).forEach(k => assert.ok(CS.sy.bb.short[k] && C.TXT.en.sy.bb.why[k] && C.TXT.en.sy.bb.short[k], k));
        const crash = {"sh-crash-1798138506.csv": pow, "sh-crash-389.csv": wifi, "sh-crash-12.csv": "nothing"}, saved = [];
        const p = page({crash, save: (n, t) => saved.push([n, t])}, "#/system");
        await p.K.refresh(true); await p.K.crashLoad();
        let h = p.el.innerHTML;
        assert.ok(/ČERNÁ SKŘÍŇKA/.test(h) && /Přišlo o napájení nebo zamrzlo/.test(h) && /24\. 12\. 2026/.test(h) && /čas neznámý/.test(h) && /Záznam se nepodařilo přečíst/.test(h), h.slice(h.indexOf("ČERNÁ")).slice(0, 1500));
        assert.ok(!/CO SE STALO/.test(h), "closed at first");
        await p.K.act("crash-1798138506"); h = p.el.innerHTML;
        assert.ok(/CO SE STALO/.test(h) && /kleslo z 27,9 na 24,1 V/.test(h) && (h.match(/class="bbl"/g) || []).length === 3 && !/NaN|undefined|Infinity/.test(h));
        await p.K.act("crash-389"); h = p.el.innerHTML;
        assert.ok(/Zmizel Wi-Fi přijímač/.test(h) && h.includes("&lt;b&gt;failed") && !h.includes("<b>failed"), "the kernel's text is escaped");
        await p.K.act("crashget-389");
        assert.deepEqual(saved, [["SolarHash-cerna-skrinka-389.csv", wifi]]);
        const asked = () => p.n.log.filter(l => /^sh-crash/.test(l.runlog || "")).length, before = asked();
        await p.K.crashLoad(); assert.equal(asked(), before, "each record is read once");
        const e = page({}, "#/system"); await e.K.refresh(true); await e.K.crashLoad();
        assert.ok(/Žádný záznam/.test(e.el.innerHTML));
        const q = page({crash}, "#/vykon"); await q.K.refresh(true);
        assert.equal(q.n.log.filter(l => l.body && l.body.command === "sh-bbox").length, 0, "other pages do not ask");
    });
    await check("krok 211 (Libor 25. 12. 8:04): the diary – a day, a week, a month and what happened", async () => {
        const T0 = Math.floor(new Date(2026, 11, 11, 14, 0).getTime() / 1000), M = (b, t, up, w) => ["M", b, t, up, w, w + 4, 27900, 3840, 504, "7.22", 96, 45, 40, 120, 34, 0, 2, "prof", 0].join(";");
        const E = (b, t, up, k, d) => ["E", b, t, up, k, d].join(";"), mins = (b, from, n, w) => Array.from({length: n}, (x, i) => M(b, from + i * 60, 100 + i * 60, w));
        const f = {"sh-diary-7.csv": mins("aa", T0 - 9 * 86400, 60, 60).join("\n") + "\n", "sh-diary-8.csv": mins("bb", T0 - 3 * 86400, 60, 90).join("\n") + "\n",
            "sh-diary-9.csv": [E("cc", 0, 20, "start", "0x01.0 1.0.2"), M("cc", T0 - 7140, 60, 150)].concat(mins("cc", T0 - 7100, 118, 160), [E("cc", T0 - 3000, 4200, "caut", "wifi"), E("cc", T0 - 2900, 4300, "ok", "wifi"),
                E("cc", T0 - 2000, 5200, "set", "ok sh-tune slot-use-2"), E("cc", T0 - 1000, 6200, "pool", "2 stratum+tcp://x<b>:1"), "junk", "M;cc;1"]).join("\n") + "\n"};
        const d = C.parseDiary([f["sh-diary-9.csv"]]);
        assert.equal(d.e[d.e.length - 1].t, T0 - 7180, "the start before the clock was set gets its time from the same run");
        assert.deepEqual([d.m.length, d.m[0].w, d.m[0].w2, d.m[0].err], [119, 150, 154, 1.2]);
        const B = CS.sy.bb, ev = (k, x) => C.diaryEvent({kind: k, d: x}, B);
        assert.deepEqual([ev("start", "0x0D.0 1").text, ev("start", "0x0B.0 1").crash, ev("warn", "err7").text, ev("caut", "plast1766").col, ev("standby", "on").text, ev("mode", "0").text, ev("xyz", "q").text],
            ["Aktualizace firmwaru", true, "Čip 7 má moc chyb (nad 2,5 %)", "warn", "Pohotovost zapnutá", "Režim: Úsporný", "xyz q"]);
        const alKeys = fs.readFileSync(path.join(WEB, "..", "miner-plugin", "sh_light.c"), "utf8").match(/key_add\((?:warn|caut), "[a-z-]+/g).map(x => /"([a-z-]+)/.exec(x)[1]);
        assert.ok(alKeys.length > 10); alKeys.forEach(k => assert.ok(B.al[k] && C.TXT.en.sy.bb.al[k], "alert " + k));
        const kinds = ["sh_diary_core.c", "sh_plugin_mm.c"].map(n => fs.readFileSync(path.join(WEB, "..", "miner-plugin", n), "utf8")).join("").match(/sh_diary_event\("[a-z]+/g).map(x => /"([a-z]+)/.exec(x)[1]);
        kinds.concat(["chip", "gave", "wifi", "boot", "safety"]).forEach(k => assert.ok(B.ev[k] && C.TXT.en.sy.bb.ev[k], "event " + k));
        const saved = [], p = page({diary: f, save: (n, t) => saved.push([n, t])}, "#/system");
        await p.K.refresh(true); await p.K.diaryLoad(1);
        let h = p.el.innerHTML;
        assert.ok(/Neplánovaný restart: přišlo o napájení/.test(h) && /Slabý signál Wi-Fi/.test(h) && /Už je v pořádku, varování zhaslo: slabý signál/.test(h) && /Změna na přání: ladění nebo profil/.test(h), h.slice(h.indexOf("CO SE DĚLO"), h.indexOf("CO SE DĚLO") + 900));
        assert.ok(h.includes("Těží na poolu 2 x&lt;b&gt;:1") && !/NaN|undefined|Infinity/.test(h) && (h.match(/class="bbl"/g) || []).length === 6 && /150 až 164/.test(h), "six charts of the day");
        await p.K.act("dy-7"); assert.ok(/90 až 164/.test(p.el.innerHTML) && !/60 až 164/.test(p.el.innerHTML), "a week");
        await p.K.act("dy-30"); assert.ok(/60 až 164/.test(p.el.innerHTML), "a month");
        const asked = n => p.n.log.filter(l => l.runlog === "sh-diary-" + n + ".csv").length;
        assert.equal(asked(7), 1, "a full file is read once"); assert.ok(asked(9) > 1, "the newest one again");
        await p.K.act("dy-all"); assert.equal(saved.length, 1); assert.ok(saved[0][1].includes("M;aa;") && saved[0][1].includes("E;cc;"));
        const q = page({}, "#/system"); await q.K.refresh(true); await q.K.diaryLoad(1); assert.ok(/Zatím tu nic není/.test(q.el.innerHTML));
    });
    await check("ADR-0071 (Libor 24. 12. 10:12): every profile and tuned one shows what it really did, by its very settings", async () => {
        const o1 = Array(12).fill(48), o2 = o1.map((x, i) => i === 4 ? 30 : i === 5 ? 60 : x), at = 1798100000;
        const ps = C.parsePStat({v: 1, r: [[3, 455, 3834].concat(o1, [1587, 7270, 940, 97, 65, at]), [3, 455, 3834].concat(o2), "x", [3, 455, 3700].concat(o1, [0, 7000, 1, 90, 5, at])]});
        assert.deepEqual(Object.keys(ps).length, 1);
        assert.ok(C.pstatOf(ps, 3, 455, 3834, o1).ths === 7.27 && !C.pstatOf(ps, 2, 455, 3834, o1) && !C.pstatOf(ps, 3, 455, 3808, o1) && !C.pstatOf(null, 3, 455, 3834, o1));
        assert.deepEqual([C.parsePStat(null), C.parsePStat({v: 2, r: []})], [{}, {}]);
        const q = page({}, "#/cipy");
        await q.K.refresh(true);
        const pp = q.K.state.s.prof, a = pp.sets[3].active, pr = pp.sets[3].slots[a - 1];
        pp.tall = {["b" + a]: {i: 1, on: false, off: pr.off.slice(), mv: pr.v + 52}, ["b" + a + "-2"]: {i: 2, on: true, off: pr.off.map((x, i) => i === 4 ? x - 18 : i === 5 ? x + 12 : x), mv: pr.v}};
        assert.ok(!/změřeno|nezměřeno/.test(q.K.profHtml()), "an older firmware says nothing");
        q.K.state.raw.pstat = {v: 1, r: []};
        q.K.state.s.pstat = C.parsePStat({v: 1, r: [[3, pr.f, pr.v + 52].concat(pr.off, [1587, 7270, 940, 97, 65, at])]});
        const h = q.K.profHtml(), rows = h.match(/<div class="pr sub">.*?<div class="pb">/g);
        assert.ok(rows[0].includes("změřeno: 7,27 TH/s · 158,7 W · 21,8 J/TH · chyby 0,94 % · nejteplejší čip 97 °C"), rows[0]);
        assert.ok(rows[0].includes("MHz čipů stejné jako v profilu · " + (pr.v + 52) + " mV"), rows[0]);
        assert.ok(rows[1].includes("zatím nezměřeno") && rows[1].includes("proti profilu −18 až +12 MHz na čip"), rows[1]);
        assert.ok(!/undefined|NaN/.test(h) && (h.match(/zatím nezměřeno/g) || []).length >= 2, "the original without values says so too");
    });
    await check("ADR-0070 (Libor 24. 12. 9:57): over 140 W only after the owner confirms a stronger supply, with a warning", async () => {
        const mk = async strong => { const j = JSON.parse(JSON.stringify(profFix())); if (strong !== undefined) j.strong = strong; const q = page({prof: j}, "#/zdroj"); await q.K.refresh(true); return q; };
        let q = await mk();
        assert.ok(!/JAK SILNÝ MÁTE ZDROJ/.test(q.el.innerHTML), "an older firmware");
        q = await mk(0);
        assert.ok(/originální zdroj 140 W/.test(q.el.innerHTML) && /USB-C konektor i kabel jsou stavěné na 5 A/.test(q.el.innerHTML) && C.powerLimits(q.K.state.s).guarded);
        await q.K.act("supply-strong");
        assert.ok(!shw(q).some(x => /supply/.test(x)) && /berete přetížení USB-C konektoru na sebe/.test(q.el.innerHTML), "the first click only asks");
        await q.K.act("supply-no"); await q.K.act("supply-strong"); await q.K.act("supply-strong");
        assert.deepEqual(shw(q).slice(-1), ["sh-tune supply-strong"]);
        q = await mk(1);
        assert.ok(/Potvrzeno: silnější zdroj/.test(q.el.innerHTML) && /nejvýš na váš strop/.test(q.el.innerHTML) && !/172 W/.test(q.el.innerHTML));
        await q.K.act("supply-orig");
        assert.deepEqual(shw(q).slice(-1), ["sh-tune supply-orig"], "back at once");
        const c = page({prof: Object.assign(JSON.parse(JSON.stringify(profFix())), {strong: 0})}, "#/cipy");
        await c.K.refresh(true);
        assert.ok(/Silnější zdroj není potvrzený/.test(c.el.innerHTML) && /href="#\/zdroj"/.test(c.el.innerHTML), "the page of the profiles says why");
    });
    await check("ADR-0084 (Libor 27. 12.): the owner raises the limit of the Boost of the search himself, 2 W a click, saved by a click", async () => {
        const mk = async (o, h) => { const q = page({prof: Object.assign(JSON.parse(JSON.stringify(profFix())), o)}, h || "#/zdroj"); await q.K.refresh(true); return q; };
        for (const o of [{}, {strong: 1}, {strong: 0, lim: 140}]) assert.ok(!/STROP PŘÍKONU/.test((await mk(o)).el.innerHTML), "older firmware or the original supply: " + JSON.stringify(o));
        let q = await mk({strong: 1, lim: 140, locked: 1});
        assert.ok(/jen v placené verzi/.test(q.el.innerHTML) && !/lim-up/.test(q.el.innerHTML), "free: 140 W");
        q = await mk({strong: 1, lim: 140});
        assert.ok(/data-a="lim-up"/.test(q.el.innerHTML) && !/data-a="lim-(down|save)"/.test(q.el.innerHTML), "at the bottom only up");
        const n0 = shw(q).length;
        await q.K.act("lim-up"); await q.K.act("lim-up"); await q.K.act("lim-up");
        assert.equal(shw(q).length, n0, "nothing is sent by the steps");
        assert.ok(/ULOŽIT STROP 146 W/.test(q.el.innerHTML) && /až nové hledání/.test(q.el.innerHTML));
        await q.K.act("lim-down"); await q.K.act("lim-save");
        assert.deepEqual(shw(q).slice(-1), ["sh-tune limit-144"]);
        assert.ok(/je 144 W/.test(q.K.state.msg));
        await q.K.act("lim-up"); await q.K.act("lim-no");
        assert.ok(!/lim-save/.test(q.el.innerHTML), "cancelled");
        q = await mk({strong: 1, lim: 166});
        for (let i = 0; i < 5; i++) await q.K.act("lim-up");
        assert.ok(/ULOŽIT STROP 168 W/.test(q.el.innerHTML) && !/data-a="lim-up"/.test(q.el.innerHTML) && /nad 175 W/.test(q.el.innerHTML), "168 W is the top and it says why");
        const s = {power: "boost", tune: {profile: {}}, prof: {strong: 1, lim: 160}}, l = C.powerLimits(s);
        assert.ok(l.search && l.amber === 162 && l.red === 164);
        assert.equal(C.powerLimits({power: "boost", tune: {profile: {}}, prof: {strong: 1, lim: 140, tuned: {set: 3, slot: 0}}}).amber, 170, "ADR-0095: its tuned one goes over the owner's limit");
        assert.equal(C.powerLimits({power: "boost", tune: {profile: {}}, prof: {strong: 0, lim: 140, tuned: {set: 3, slot: 0}}}).amber, 142, "not on the original supply");
        assert.equal(C.powerLimits({power: "boost", tune: {profile: {}}, prof: {strong: 1, lim: null}}).amber, 142);
        /* ADR-0100: the 0.8 W are for the original supply only – the guard page of a stronger one */
        for (const [lim, a, b, c] of [[150, "151,4", "154,4", "149,4"], [140, "140,4", "143,4", "138,4"]]) {
            const g = await mk({strong: 1, lim});
            const h = g.el.innerHTML;
            assert.ok(h.includes("přejde " + a + " W") && h.includes("nad " + b + " W") && h.includes("na " + c + " W"), "stronger " + lim + " W: " + a + "/" + b + "/" + c);
        }
        assert.ok(!/undefined|NaN|\{\w\}/.test(q.el.innerHTML));
        const e = await mk({strong: 1, lim: 150}); await e.K.act("lang-en"); await e.K.act("lim-up");
        assert.ok(/SAVE THE LIMIT 152 W/.test(e.el.innerHTML));
    });
    await check("krok 178 (Libor 24. 12. 9:59): a tuned one can be renamed; its name shows, goes with it, an empty one brings Laděný back", async () => {
        const off = Array(12).fill(48), q = page({}, "#/cipy");
        await q.K.refresh(true);
        const a = q.K.state.s.prof.sets[3].active;
        const set = () => {
            q.K.state.s.prof.tall = {["b" + a]: {i: 1, on: false, off, mv: 3834}, ["b" + a + "-2"]: {i: 2, on: true, off, mv: 3808}};
            q.K.state.s.prof.hasSets = true;
            q.K.state.s.pnames = C.parsePNames({v: 1, n: {["b" + a + "t2"]: "Zima <tichý>", b9t1: "x", b1t6: "x"}});
        };
        set();
        assert.deepEqual(Object.keys(q.K.state.s.pnames), ["b" + a + "t2"]);
        let h = q.K.profHtml();
        assert.ok(h.includes("<strong>Laděný 1</strong>") && h.includes("<strong>Zima &lt;tichý&gt;</strong>") && h.includes(" · Zima &lt;tichý&gt;"), "both rows and the head");
        assert.ok(h.includes('data-a="prof-tren-' + a + '-1"') && h.includes('data-a="prof-tren-' + a + '-2"'), "PŘEJMENOVAT at both, on or off");
        await q.K.act("prof-tren-" + a + "-2");
        set();
        h = q.K.profHtml();
        assert.ok(/id="shc-rn" maxlength="60" value="Zima &lt;tich/.test(h) && h.includes('data-a="prof-trenok-' + a + '-2"'), "starts from its name");
        q.inputs["shc-rn"] = {value: "Léto"};
        await q.K.act("prof-trenok-" + a + "-2");
        assert.deepEqual(shw(q).slice(-1), ["sh-pname set-b" + a + "t2-4cc3a9746f"], "nothing but the name");
        q.inputs["shc-rn"] = {value: " "};
        await q.K.act("prof-trenok-" + a + "-2");
        assert.deepEqual(shw(q).slice(-1), ["sh-pname del-b" + a + "t2"]);
    });
    await check("0.8.48: the edit of a tuned profile starts with its tuned chips, all chips +2 keep them, saved as a new one", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        const off = [44, 37, 28, 16, 16, 40, 35, 34, 32, 20, 0, 36];
        p.K.state.s.prof.toff = {3: off};
        await p.K.act("prof-edit-3");
        assert.deepEqual(p.K.state.chipWant, off);
        p.n.run.off = off.slice(); /* what the firmware does */
        await p.K.act("chips-all-2");
        p.inputs["shc-pn"] = {value: "Noc"};
        const free = p.n.pr.slots.indexOf(null) + 1;
        await p.K.act("prof-new");
        assert.deepEqual(p.n.pr.slots[free - 1].off, off.map(o => o + 2));
        const j = {v: 1, active: 1, edit: 0, slots: [null, null, null, null, null], toff: {1: off, 9: off, 2: [1]}};
        assert.deepEqual(C.parseProfiles(j).toff, {1: off});
        assert.deepEqual(C.parseProfiles({v: 1, slots: [null, null, null, null, null]}).toff, {}, "an older firmware");
    });
    await check("0.8.51: during the supply test no profile is active, the tuned one can be switched, all of it violet", async () => {
        for (const lang of ["cs", "en"]) {
            const off = [15, 5, 38, 4, 7, 38, 26, 13, 12, 13, 10, 32], cs = lang === "cs";
            let now = Date.UTC(2026, 11, 23, 23, 0, 0);
            const src = {v: 1, state: "hold", mv: 27300, w: 152, min: 4, n: 2, s: 240, el: 60, m: [[110, 26900, 4080, 1], [152, 26500, 5700, 0]]};
            const p = page({source: src, now: () => new Date(now)}, "#/cipy");
            await p.K.refresh(true);
            if (!cs) await p.K.act("lang-en");
            const go = on => {
                const pp = p.K.state.s.prof, a = pp.sets[3].active;
                pp.hasSets = true; pp.run = 2; p.K.state.s.tune.boost = true;
                pp.tall = {["b" + a]: {i: 1, on, off, mv: 3756}};
                return a;
            };
            let a = go(true), h = p.K.profHtml();
            assert.ok(!/AKTIVNÍ|ACTIVE</.test(h) && (cs ? /Běží zkouška zdroje\. .*asi za 4 min\./ : /test of the supply runs\. .*about 4 min\./).test(h), h);
            assert.ok(/id="shc-psrc"><p class="nt" style="color:#bfa0ff"/.test(h) && new RegExp('tg v">' + (cs ? "PO ZKOUŠCE" : "AFTER THE TEST")).test(h), h);
            assert.ok(new RegExp('data-a="prof-edit-' + a + '" disabled').test(h) && h.includes('data-a="prof-toff-' + a + '-1"'), h);
            await p.K.act("prof-toff-" + a + "-1");
            assert.deepEqual(sent(p).slice(-1), ["sh-tune tuned-off-b" + a + "-1"]);
            assert.ok((cs ? /po zkoušce zdroje poběží původní profil/ : /after the test of the supply the original profile/).test(p.el.innerHTML), "says it waits");
            assert.ok(!p.K.state.sw && !p.K.state.cdAct, "no false countdown");
            /* 27 V and level 1 loading: both levels are ahead */
            p.K.state.raw.src = Object.assign({}, src, {state: "warm", n: 1, s: 180, el: 0});
            go(true); h = p.K.profHtml();
            assert.ok(!/NaN|undefined|\{[a-z]\}/.test(h), h);
        }
    });
    await check("ADR-0067: more tuned ones under one profile, each with its own buttons and number", async () => {
        const o1 = [15, 5, 38, 4, 7, 38, 26, 13, 12, 13, 10, 32], o2 = o1.map(x => x + 6);
        const pr = C.parseProfiles({v: 1, active: 1, slots: [null, null, null, null, null], tall: {b1: [0].concat(o1, 3730), "b1-2": [1].concat(o2, 3756), "b1-6": [1].concat(o2, 3756)}});
        assert.deepEqual(Object.keys(pr.tall), ["b1", "b1-2"]);
        assert.ok(pr.tall["b1-2"].i === 2 && pr.tall.b1.i === 1 && C.tunedOf(pr, 3, 1).i === 2 && C.tunedList(pr, 3, 1).length === 2);
        for (const lang of ["cs", "en"]) {
            const p = page({}, "#/cipy"), N = lang === "cs" ? "Laděný" : "Tuned";
            await p.K.refresh(true);
            if (lang === "en") await p.K.act("lang-en");
            const pp = p.K.state.s.prof, a = pp.sets[3].active;
            const set = () => { p.K.state.s.prof.tall = {["b" + a]: {i: 1, on: false, off: o1, mv: 3730}, ["b" + a + "-2"]: {i: 2, on: true, off: o2, mv: 3756}}; };
            set();
            p.K.state.s.rail = C.runProfile(p.K.state.s).v;
            let h = p.K.profHtml(), rows = h.match(/<div class="pr sub">.*?<div class="pb">.*?<\/div><\/div>/g);
            assert.equal(rows.length, 2);
            assert.ok(rows[0].includes("<strong>" + N + " 1<") && rows[0].includes('prof-ton-' + a + '-1"') && rows[0].includes('prof-tdrop-' + a + '-1"') && !/tg on/.test(rows[0]), rows[0]);
            assert.ok(rows[1].includes("<strong>" + N + " 2<") && rows[1].includes('prof-toff-' + a + '-2"') && /tg on/.test(rows[1]) && /3756 mV/.test(rows[1]), rows[1]);
            const f = p.K.state.s.freq;
            await p.K.act("prof-ton-" + a + "-1");
            assert.deepEqual(sent(p).slice(-1), ["sh-tune tuned-on-b" + a + "-1"]);
            assert.equal(p.K.state.sw.b, f - 6, "from the second to the first: 6 MHz down");
            assert.ok(p.el.innerHTML.includes(lang === "cs" ? "Přepínám na Laděný 1 pod profilem" : "Switching to Tuned 1 under profile"));
            set(); p.K.state.sw = null;
            await p.K.act("prof-tdrop-" + a + "-1");
            assert.equal(p.K.state.dropSure, "t" + a + "-1");
            h = p.K.profHtml();
            assert.equal((h.match(lang === "cs" ? /OPRAVDU SMAZAT/g : /REALLY DELETE/g) || []).length, 1, "asks for that one only");
            set();
            await p.K.act("prof-tdrop-" + a + "-1");
            assert.deepEqual(sent(p).slice(-1), ["sh-tune tuned-drop-b" + a + "-1"]);
            assert.ok(!p.K.state.sw, "what runs does not change");
            p.K.state.s.tune.auto = {state: "chip"}; set();
            h = p.K.profHtml();
            assert.ok(h.includes('tg v">' + (lang === "cs" ? "LADÍ SE" : "BEING TUNED")) && !/prof-t(on|off|drop)-/.test(h), "the tuning writes into the one that is on");
        }
    });
    await check("0.8.51: switching the tuned one shows frequency, voltage and time in violet until it is done", async () => {
        const off = [15, 5, 38, 4, 7, 38, 26, 13, 12, 13, 10, 32];
        let now = Date.UTC(2026, 11, 23, 23, 0, 0);
        const p = page({now: () => new Date(now)}, "#/cipy");
        await p.K.refresh(true);
        const s = p.K.state.s, a = s.prof.sets[3].active;
        s.prof.tall = {["b" + a]: {i: 1, on: true, off, mv: 0}};
        await p.K.act("prof-toff-" + a + "-1");
        const w = p.K.state.sw;
        assert.ok(w && w.b > 0 && w.w === s.prof.sets[3].slots[a - 1].v, JSON.stringify(w));
        w.b = 300; now += 65000; p.K.state.s.freq = 420; p.K.render();
        assert.ok(/class="cd v">Přepínám na původní profil \d: frekvence 420 MHz → 300 MHz, napětí \d+ mV → \d+ mV\. Běží 1:05/.test(p.el.innerHTML), p.el.innerHTML.slice(0, 3000));
        p.K.state.s.freq = 302; p.K.state.s.rail = w.w; p.K.render();
        assert.ok(/class="cd">Hotovo, běží původní profil/.test(p.el.innerHTML), "done is green");
        now += 61000; p.K.render();
        assert.ok(!p.K.state.sw, "and goes away");
    });
    await check("0.8.48: the tuned profile has its row under the profile: off, on, edit, save back, delete; the original stays", async () => {
        const off = [15, 5, 38, 4, 7, 38, 26, 13, 12, 13, 10, 32], row = h => (/<div class="pr sub">.*?<div class="pb">.*?<\/div><\/div>/.exec(h) || [""])[0];
        const mk = async (tall, more) => {
            const p = page({}, "#/cipy");
            await p.K.refresh(true);
            const pp = p.K.state.s.prof, rk = C.runSet(p.K.state.s);
            assert.equal(rk, 3);
            pp.tall = tall; if (more) more(pp, pp.sets[3], p);
            const n = pp.sets[3].active; pp.toff = tall["b" + n] && tall["b" + n].on ? {[n]: tall["b" + n].off} : {};
            p.K.state.s.rail = C.runProfile(p.K.state.s).v; /* it runs what is stored */
            p.h = () => p.K.profHtml();
            return p;
        };
        const p0 = await mk({}); assert.equal(row(p0.h()), "");
        const a = p0.K.state.s.prof.sets[3].active, o = p0.K.state.s.prof.sets[3].slots.map((x, i) => x && i + 1 !== a ? i + 1 : 0).filter(Boolean)[0];
        let p = await mk({["b" + a]: {i: 1, on: true, off}}), r = row(p.h());
        assert(/<strong>Laděný<\/strong><em class="tg on">AKTIVNÍ/.test(r) && /proti profilu [+−]?\d+ až [+−]?\d+ MHz na čip/.test(r), r);
        ["toff", "edit", "tdrop"].forEach(x => assert(r.includes('data-a="prof-' + x + "-" + a + (x === "edit" ? "" : "-1") + '"'), x + r));
        assert(!/prof-ton/.test(r));
        const tags = h => (h.match(/<em class="tg on">AKTIVNÍ/g) || []).length;
        assert(tags(p.h()) === 1 && /<em class="tg">původní, neběží</.test(p.h()), "one active: " + p.h());
        const useOff = (h, n) => new RegExp('data-a="prof-use-' + n + '" disabled').test(h);
        assert(useOff(p.h(), a) && (!o || !useOff(p.h(), o)), "the chosen one cannot be used again, the others can");
        p.K.state.chipMode = "manual"; assert(!useOff(p.h(), a), "manual tuning: it leads back"); p.K.state.chipMode = "auto";
        const withSets = q => { q.K.state.s.prof.hasSets = true; return q.h(); };
        assert(/Teď běží: Boost · \d [^<]* · Laděný\./.test(withSets(p)), withSets(p).slice(0, 900));
        await p.K.act("prof-toff-" + a + "-1"); assert.deepEqual(sent(p).slice(-1), ["sh-tune tuned-off-b" + a + "-1"]);
        p = await mk({["b" + a]: {i: 1, on: false, off}}); r = row(p.h());
        assert(tags(p.h()) === 1 && !/původní, neběží/.test(p.h()) && !/ · Laděný\./.test(withSets(p)), "the original runs");
        assert(/VYPNUTÝ/.test(r) && /prof-ton-/.test(r) && !/prof-edit/.test(r), r);
        await p.K.act("prof-ton-" + a + "-1"); assert.deepEqual(sent(p).slice(-1), ["sh-tune tuned-on-b" + a + "-1"]);
        p = await mk({["b" + a]: {i: 1, on: true, off}});
        await p.K.act("prof-tdrop-" + a + "-1"); assert.deepEqual(sent(p), [], "the first click only asks");
        assert(/OPRAVDU SMAZAT/.test(p.el.innerHTML) || p.K.state.dropSure === "t" + a + "-1");
        await p.K.act("prof-tdrop-" + a + "-1"); assert.deepEqual(sent(p), ["sh-tune tuned-drop-b" + a + "-1"]);
        if (o) {
            p = await mk({["b" + o]: {i: 1, on: true, off}}); r = row(p.h());
            assert(/zapne se s profilem/.test(r) && !/prof-t(on|off)-/.test(r), r);
            /* krok 219 */
            assert(r.includes('data-a="prof-tdrop-' + o + '-1"'), "deleted without running its profile first: " + r);
            await p.K.act("prof-tdrop-" + o + "-1"); assert.deepEqual(sent(p), [], "asks first");
            await p.K.act("prof-tdrop-" + o + "-1"); assert.deepEqual(sent(p), ["sh-tune tuned-drop-b" + o + "-1"]);
            assert(/smazaný\./.test(p.K.state.msg) && !/běží původní/.test(p.K.state.msg), p.K.state.msg);
        }
        /* edit and save back: only the changed chip goes out, then tuned-keep */
        p = await mk({["b" + a]: {i: 1, on: true, off}});
        await p.K.act("prof-edit-" + a);
        assert.deepEqual(p.K.state.chipWant, off);
        const put = () => { const q = p.K.state.s.prof; q.tall = {["b" + a]: {i: 1, on: true, off}}; q.sets[3].edit = a; };
        put(); await p.K.act("chip-11-2"); put(); await p.K.act("chip-11-2");
        assert(/ULOŽIT DO LADĚNÉHO/.test(p.el.innerHTML) && /Upravujete laděný pod profilem/.test(p.el.innerHTML), "the save button");
        await p.K.act("prof-tsave-" + a);
        assert.deepEqual(sent(p).slice(1), ["sh-tune chip-12-" + (off[11] + 4), "sh-tune guard-0", "sh-tune tuned-keep"]);
        const u = C.parseProfiles({v: 1, slots: [null, null, null, null, null], tall: {b1: [1].concat(off), m2: [0].concat(off), x1: [1].concat(off), b9: [1], l1: [1, 2]}}).tall;
        assert.deepEqual(u, {b1: {i: 1, on: true, mv: 0, off}, m2: {i: 1, on: false, mv: 0, off}});
        /* ADR-0064: a tuned one with a rail of its own */
        assert.equal(C.parseProfiles({v: 1, slots: [null, null, null, null, null], tall: {b1: [1].concat(off, [3834])}}).tall.b1.mv, 3834);
        p = await mk({["b" + a]: {on: true, mv: 3834, off}});
        assert(/ · 3834 mV</.test(row(p.h())), row(p.h()));
        await p.K.act("prof-edit-" + a); assert.equal(p.K.state.voltWant, 3834, "the edit begins with its rail");
        put(); p.K.state.voltWant = 3860; await p.K.act("chip-10-2"); await p.K.act("chip-10--2"); put();
        await p.K.act("prof-tsave-" + a);
        assert.deepEqual(sent(p).slice(1), ["sh-tune volt-3860", "sh-tune guard-0", "sh-tune tuned-keep"], "saved with another voltage");
        assert.deepEqual(C.parseProfiles({v: 1, slots: [null, null, null, null, null]}).tall, {}, "an older firmware");
    });
    await check("edit a profile: loaded into manual tuning, changed, saved back into the same slot", async () => {
        let t = new Date(2026, 11, 11, 14, 0, 0).getTime();
        const p = page({now: () => new Date(t)}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("prof-edit-3");
        assert.deepEqual(sent(p), ["sh-tune slot-edit-3"]);
        let h = p.el.innerHTML;
        assert.equal(p.K.state.chipMode, "manual");
        assert.ok(/Upravujete profil 3 – Profil 3/.test(h) && /ULOŽIT DO PROFILU 3/.test(h) && /ULOŽIT JAKO NOVÝ/.test(h) && /data-a="prof-cancel"/.test(h));
        assert.ok(/Upravujete profil 3: nic se samo nevrátí/.test(h) && !/vrátí za 15:00/.test(h), "krok 77: editing never runs out");
        t += 20 * 60000; p.K.tick(); await p.K.refresh(true);
        assert.equal(p.K.state.chipMode, "manual", "20 min later still editing");
        assert.deepEqual(p.K.state.chipSent, [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
        await p.K.act("chip-11-4");
        p.inputs["shc-pn"] = {value: "Noc"};
        await p.K.act("prof-save-3");
        assert.deepEqual(sent(p).slice(1), ["sh-tune chip-12-4", "sh-tune guard-0", "sh-tune slot-store-3-t-4e6f63"]);
        assert.equal(p.n.pr.slots[2].name, "Noc"); assert.equal(p.n.pr.slots[2].off[11], 4); assert.equal(p.n.pr.active, 3);
        assert.ok(/Uloženo do profilu 3/.test(p.el.innerHTML) && p.K.state.manualAt === 0);
        /* 0.8.15 (Libor 19. 12.): cancel an edit = the mode's own profile at once, no factory */
        await p.K.act("prof-edit-1");
        await p.K.act("prof-cancel");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-use-3"]);
        assert.equal(p.K.state.chipMode, "auto");
        assert.ok(/Neuložené zahozeno/.test(p.el.innerHTML) && /Profil 3 se nasazuje: 0:03/.test(p.el.innerHTML), p.el.innerHTML.match(/Neulo[^<]*|Profil 3[^<]*/g));
        const cd = {innerHTML: ""}; p.inputs["shc-cd"] = cd;
        t += 1000; p.K.tick();
        assert.ok(/Profil 3 se nasazuje: 0:02/.test(cd.innerHTML), "counts down every second: " + cd.innerHTML);
        t += 3000; p.K.tick();
        assert.ok(/Profil 3 nasazený, napětí a frekvence nahoru po krocích/.test(cd.innerHTML), cd.innerHTML);
    });
    await check("krok 78: the fan – Teploty only Použít (RAM), Čipy manual sends it with Použít, a profile keeps it", async () => {
        const SH = require(path.join(WEB, "sh-model.js"));
        assert.deepEqual(SH.parseFan(msg(FAN + " USE[2:65-def]")).use, {mode: 2, fixed: 65, target: 0});
        assert.deepEqual(SH.parseFan(msg(FAN + " USE[0:a-92]")).use, {mode: 0, fixed: 0, target: 92});
        assert.equal(SH.parseFan(msg(FAN)).use, null);
        const p = page({}, "#/teploty");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.ok(/data-a="fan-use"[^>]*>POUŽÍT/.test(h) && !/data-a="fan-save"/.test(h), "only POUŽÍT");
        assert.ok(/Natrvalo ho uloží profil na stránce Čipy/.test(h));
        p.inputs["shc-ft"] = {value: "92"}; p.inputs["shc-fd"] = {value: "0"};
        await p.K.act("fan-use");
        assert.deepEqual(shw(p).slice(-1), ["sh-fan use-auto-92"]);
        const q = page({fan: FAN + " USE[2:65-def]"}, "#/teploty");
        await q.K.refresh(true);
        assert.ok(/Teď použito: 65 %/.test(q.el.innerHTML), "what runs now");
        const c = page({}, "#/cipy");
        await c.K.refresh(true);
        await c.K.act("chips-manual");
        h = c.el.innerHTML;
        assert.ok(/id="shc-cft"/.test(h) && /id="shc-cfd"/.test(h), "fan in manual tuning");
        assert.ok(/id="shc-cft"[^>]*>[^]*?<option value="70"[^>]*>70 °C/.test(h), "krok 231: the chip target goes down to 70 °C");
        c.inputs["shc-cft"] = {value: "0"}; c.inputs["shc-cfd"] = {value: "60"};
        await c.K.act("chip-2-2"); await c.K.act("chips-apply");
        assert.equal(shw(c).filter(x => /^sh-fan/.test(x))[0], "sh-fan use-60-def", shw(c).join(" | "));
        assert.ok(shw(c).indexOf("sh-fan use-60-def") < shw(c).indexOf("sh-tune chip-3-2"), "the fan first");
    });
    await check("krok 246: a change of the fan alone starts the settling again, as the voltage or MHz do", async () => {
        const fan = (p, tg, fx) => { p.inputs["shc-cft"] = {value: String(tg)}; p.inputs["shc-cfd"] = {value: String(fx)}; };
        const mk = async (o, hash) => {
            const clk = {t: new Date(2026, 11, 30, 23, 0, 0).getTime()}, est = JSON.parse(JSON.stringify(FIX)), hb = est.STATS[0].HBinfo.HB_0_Info;
            const p = page(Object.assign({now: () => new Date(clk.t), estats: est}, o), hash || "#/cipy");
            p.clk = clk; p.cd = {innerHTML: ""}; p.inputs["shc-cd"] = p.cd;
            p.win = async ms => { clk.t += ms; hb.C_00_00[0] += 1000; await p.K.refresh(true); };
            await p.K.refresh(true);
            return p;
        };
        /* 1. nothing sent before: 5 min, nothing goes back by itself, no command to sh-tune */
        const a = await mk({});
        await a.win(10000); await a.win(300000); await a.win(300000);
        await a.K.act("chips-manual"); fan(a, 0, 60); await a.K.act("chips-apply");
        assert.deepEqual(shw(a).slice(-1), ["sh-fan use-60-def"]); assert.ok(!shw(a).some(x => /^sh-tune/.test(x)));
        assert.ok(/Ustálení po změně: zbývá 5:00/.test(a.el.innerHTML) && !/vrátí za/.test(a.el.innerHTML), "5 min, no 15 min that would not be true");
        assert.ok(/ještě z doby před změnou/.test(a.K.winHtml()) && /class="tiles old"/.test(a.el.innerHTML), "the values are from before the change");
        a.clk.t += 61000; a.K.tick(); assert.ok(/zbývá 3:59/.test(a.cd.innerHTML), "it ticks");
        a.clk.t += 240000; a.K.tick(); assert.ok(/Ustáleno/.test(a.cd.innerHTML));
        fan(a, 85, 0); await a.K.act("chips-apply"); assert.ok(/zbývá 5:00/.test(a.el.innerHTML), "another change of the fan: again");
        a.clk.t += 16 * 60000; a.K.tick(); assert.equal(a.cd.innerHTML, "", "after 15 min nothing");
        /* 2. unsaved shifts run: the ping, both times again */
        const b = await mk({});
        await b.K.act("chips-manual"); fan(b, 0, 0); await b.K.act("chip-2-2"); await b.K.act("chips-apply");
        const shifts = b.K.state.manualSent.slice();
        b.clk.t += 6 * 60000; b.K.tick(); assert.ok(/Ustáleno/.test(b.cd.innerHTML) && /vrátí za 9:00/.test(b.cd.innerHTML));
        fan(b, 0, 70); await b.K.act("chips-apply");
        assert.deepEqual(shw(b).slice(-2), ["sh-fan use-70-def", "sh-tune ping"], "the 15 min in the Nano too");
        assert.ok(/zbývá 5:00/.test(b.el.innerHTML) && /vrátí za 15:00/.test(b.el.innerHTML)); assert.deepEqual(b.K.state.manualSent, shifts, "the shifts stay");
        /* 3. nothing changed: no new start */
        const c = await mk({fan: FAN + " USE[2:70-def]"});
        await c.K.act("chips-manual"); fan(c, 0, 70); await c.K.act("chips-apply");
        assert.ok(!/Ustálení/.test(c.el.innerHTML) && !shw(c).length, "the same fan: nothing sent, nothing started");
        /* 4. the fan and a chip together: one start, no ping */
        const d = await mk({});
        await d.K.act("chips-manual"); fan(d, 0, 60); await d.K.act("chip-2-2"); await d.K.act("chips-apply");
        assert.ok(!sent(d).some(x => /ping/.test(x)) && /zbývá 5:00/.test(d.el.innerHTML) && /vrátí za 15:00/.test(d.el.innerHTML));
        /* 5. the Teploty page changes the same fan */
        const e = await mk({}, "#/teploty");
        e.inputs["shc-ft"] = {value: "92"}; e.inputs["shc-fd"] = {value: "0"}; await e.K.act("fan-use"); assert.ok(!e.K.state.fanAt, "92 degC runs already: no start");
        e.inputs["shc-ft"] = {value: "85"}; await e.K.act("fan-use");
        e.K.state.view = "cipy"; await e.K.refresh(true); assert.ok(/zbývá 5:00/.test(e.el.innerHTML));
        /* 6. the Nano refused the fan: nothing starts */
        const f = await mk({refuse: "use-60-def"});
        await f.K.act("chips-manual"); fan(f, 0, 60); await f.K.act("chips-apply"); assert.ok(!/Ustálení/.test(f.el.innerHTML) && !f.K.state.fanAt);
        /* 7. editing a stored profile: 5 min again, it still never runs out */
        const g = await mk({});
        await g.K.act("prof-edit-1"); await g.K.refresh(true); g.clk.t += 6 * 60000; fan(g, 0, 75); await g.K.act("chips-apply");
        assert.ok(/zbývá 5:00/.test(g.el.innerHTML) && !/vrátí za/.test(g.el.innerHTML), g.K.cdHtml());
        /* 8. a reload of the page keeps it; ZAHODIT / another profile ends it; English */
        const h = await mk({}); await h.K.act("chips-manual"); fan(h, 0, 60); await h.K.act("chips-apply");
        assert.equal(h.store.sh_fan_at, String(h.clk.t)); await h.K.act("lang-en"); assert.ok(/Settling after the change: 5:00 left/.test(h.el.innerHTML));
        await h.K.act("prof-use-3"); assert.equal(h.K.state.fanAt, 0); assert.equal(h.store.sh_fan_at, "");
    });
    await check("krok 77: ZAHODIT NEULOŽENÉ – the stored profile back at once, with a countdown", async () => {
        let t = new Date(2026, 11, 11, 14, 0, 0).getTime();
        const p = page({now: () => new Date(t)}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        assert.ok(!/chips-discard/.test(p.el.innerHTML), "nothing to discard yet");
        await p.K.act("chip-2-2"); await p.K.act("chips-apply");
        assert.ok(/data-a="chips-discard"[^>]*>ZAHODIT NEULOŽENÉ/.test(p.el.innerHTML));
        await p.K.act("chips-discard");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-use-1"], "the active Boost place 1");
        assert.equal(p.K.state.chipMode, "auto");
        assert.equal(p.K.state.manualAt, 0);
        assert.ok(/Neuložené zahozeno/.test(p.el.innerHTML) && /Profil 1 se nasazuje: 0:10/.test(p.el.innerHTML));
        const q = page({prof: null}, "#/cipy");
        await q.K.refresh(true);
        await q.K.act("chips-manual"); await q.K.act("chip-2-2"); await q.K.act("chips-apply");
        await q.K.act("chips-discard");
        assert.deepEqual(sent(q).slice(-1), ["sh-tune off"], "no stored profile: factory");
    });
    await check("use, rename, delete (twice), the active one with a warning", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("prof-use-3");
        assert.deepEqual(sent(p), ["sh-tune slot-use-3"]);
        assert.ok(/Profil 3 poslán/.test(p.el.innerHTML) && /Profil 3 se nasazuje: 0:10/.test(p.el.innerHTML) && p.n.pr.active === 3);
        await p.K.act("prof-ren-1");
        assert.ok(/id="shc-rn"[^>]*value="Leto"/.test(p.el.innerHTML));
        p.inputs["shc-rn"] = {value: "Léto 2"};
        await p.K.act("prof-renok-1");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-name-1-4cc3a9746f2032"]);
        assert.equal(p.n.pr.slots[0].name, "Léto 2");
        await p.K.act("prof-drop-3");
        assert.equal(sent(p).length, 2, "first click only asks");
        assert.ok(/OPRAVDU SMAZAT/.test(p.el.innerHTML) && /Profil 3 teď běží jako Boost; smazáním se vrátí tovární Vysoký/.test(p.el.innerHTML));
        await p.K.act("prof-drop-3");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-drop-3"]);
        assert.ok(/Profil 3 smazán/.test(p.el.innerHTML) && p.n.pr.slots[2] === null);
    });
    await check("all five used: no save as new, a note; the Boost from the search is named", async () => {
        const full = profFix();
        full.slots = full.slots.map((x, i) => x || {name: "P" + i, t: 1, mode: 2, v: 3700, f: 420, off: OFF0.slice()});
        full.active = 0;
        const p = page({prof: full}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        const h = p.el.innerHTML;
        assert.ok(!/data-a="prof-new"/.test(h) && /Všech 5 profilů je obsazeno/.test(h));
        assert.ok(/Boost z hledání: 426 MHz, 3730 mV/.test(h));
    });
    await check("English: the profiles and the warning in English", async () => {
        const p = page({}, "#/cipy");
        await p.K.act("lang-en");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        const h = p.el.innerHTML;
        assert.ok(/BOOST PROFILES/.test(h) && /ONLY THE TEMPERATURE IS WATCHED/.test(h) && /SAVE AS A NEW PROFILE/.test(h) && /only 105 °C/.test(h));
        assert.ok(!/PROFILY|Uložit|POUŽÍT|jen 105/.test(h));
    });
    await check("0.8.6: what is typed survives the 10 s redraw, the cursor too; a saved form is not brought back", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual");
        /* a browser: the redraw makes new inputs with the page's own values */
        const mk = () => ({id: "shc-pn", value: "", defaultValue: "", sel: null, focused: false,
            focus() { this.focused = true; p.doc.activeElement = this; }, setSelectionRange(a, b) { this.sel = [a, b]; }});
        let inp = mk();
        p.inputs["shc-pn"] = inp;
        p.el.querySelectorAll = () => [inp];
        Object.defineProperty(p.el, "innerHTML", {get() { return this._h; }, set(v) { this._h = v; inp = mk(); p.inputs["shc-pn"] = inp; }, configurable: true});
        inp.value = "Léto, noc"; inp.focus(); inp.selectionStart = 4; inp.selectionEnd = 4;
        await p.K.refresh(true);
        assert.equal(inp.value, "Léto, noc", "typed name kept");
        assert.ok(inp.focused && inp.sel[0] === 4, "cursor kept");
        await p.K.act("prof-new");
        assert.ok(/Uloženo do profilu 2/.test(p.el.innerHTML));
        assert.equal(p.n.pr.slots[1].name, "Léto, noc", "the comma went to the Nano");
        assert.equal(inp.value, "", "after the save the form is the page's again");
    });
    await check("Čipy page order (Libor 11. 12. 18:57): chips first, controls, profiles, descriptions last; no summary row", async () => {
        for (const mode of ["auto", "manual"]) {
            const p = page({}, "#/cipy");
            await p.K.refresh(true);
            if (mode === "manual") await p.K.act("chips-manual");
            const h = p.el.innerHTML, at = re => h.search(re);
            assert.ok(!/class="sum"/.test(h) && !/Celkový výkon/.test(h), mode + ": no summary row");
            const order = [at(/class="tiles"/), at(/Společné pro všech 12 čipů/), at(/PROFILY BOOSTU/), at(/Napětí je jedno společné/)];
            if (mode === "manual") order.splice(3, 0, at(/JAK FUNGUJE RUČNÍ LADĚNÍ/));
            assert.ok(order.every(x => x >= 0) && order.every((x, i) => !i || x > order[i - 1]), mode + ": " + order);
        }
    });
    /* ADR-0046 (Libor 17. 12.): profiles by mode */
    function profSets(run) {
        const pr = profFix();
        const noc = {name: "Noc", t: 0, mode: 0, v: 3320, f: 200, off: [0, 0, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0], fan: [40, 0]};
        pr.run = run; pr.eset = -1;
        pr.sets = [{active: 2, slots: [null, noc, null, null, null]}, {active: 0, slots: [null, null, null, null, null]},
            {active: 0, slots: [null, null, null, null, null]}];
        return pr;
    }
    await check("krok 126: the chip-by-chip tuning panel is on the Chips page", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        assert.ok(/id="shc-ct"/.test(p.el.innerHTML), "place for the panel");
        const at = x => p.el.innerHTML.indexOf(x);
        assert.ok(at('class="tiles') < at("Společné pro všech 12 čipů") && at("Společné pro všech 12 čipů") < at('id="shc-ct"') && at('id="shc-ct"') < at('class="pn pf"'),
            "the chips, the common controls, the tuning, the profiles");
        const q = page({}, "#/vykon");
        await q.K.refresh(true);
        assert.ok(!/id="shc-ct"/.test(q.el.innerHTML));
    });
    await check("ADR-0051: with the tuned chips on, the running profile carries their shifts", () => {
        const j = profSets(0), off = [0, -8, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0];
        const s = x => ({prof: C.parseProfiles(x), power: "low", tune: {auto: {state: "idle"}}});
        const plain = C.profSig(s(j));
        j.tuned = {set: 0, slot: 2, on: 1, off};
        assert.deepEqual(C.runProfile(s(j)).off, off);
        assert.notEqual(C.profSig(s(j)), plain, "the chip page starts over from the new shifts");
        assert.equal(C.parseProfiles(j).sets[0].slots[1].off[1], 0, "the stored profile is unchanged");
        j.tuned.on = 0;
        assert.equal(C.profSig(s(j)), plain);
        j.tuned = {set: 0, slot: 3, on: 1, off};
        assert.equal(C.profSig(s(j)), plain, "tuned chips of another place");
        assert.equal(C.profSig(Object.assign(s(j), {tune: {auto: {state: "chip"}}})), "job");
    });
    await check("ADR-0046: Čipy show the running mode (Low at night) with its own profiles, not the Boost's", async () => {
        const pp = C.parseProfiles(profSets(0));
        assert.equal(pp.run, 0); assert.equal(pp.sets[0].active, 2); assert.deepEqual(pp.sets[0].slots[1].fan, {fixed: 40, target: 0});
        assert.equal(pp.sets[3].active, 1, "the Boost = the 0.8.5 fields");
        assert.equal(C.parseProfiles(profFix()).run, -1, "older firmware: run not said");
        const p = page({prof: profSets(0)}, "#/cipy");
        await p.K.refresh(true);
        p.K.state.s.rail = 3320;
        p.K.render();
        let h = p.el.innerHTML;
        assert.deepEqual(bad(h), []);
        assert.ok(/PROFILY ÚSPORNÉHO/.test(h) && !/PROFILY BOOSTU/.test(h), "the running mode's profiles");
        assert.ok(/Teď běží: Úsporný · 2 Noc\./.test(h), "what runs");
        assert.ok(/ÚSPORNÝ ●/.test(h) && /data-a="ptab-3"/.test(h), "a tab per mode, the running one marked");
        assert.ok(/200 MHz · 3320 mV · posuny 1 čipů · s hlídáním příkonu · ventilátor 40 %/.test(h), "Low's profile with its fan");
        assert.ok(/řídí profil/.test(h) && !/řídí Boost/.test(h), "the chips: set by the profile, not by the Boost");
        assert.ok(/Frekvence profilu<\/span><b>200 MHz/.test(h) && /Ventilátor<\/span><b>ventilátor 40 %/.test(h));
        assert.deepEqual(p.K.state.chipSent, [0, 0, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0], "manual tuning starts from Low's profile");
        /* another mode's tab: use, no edit, a note */
        await p.K.act("ptab-3");
        h = p.el.innerHTML;
        assert.ok(/PROFILY BOOSTU/.test(h) && /Boost teď neběží; až poběží, použije: 1 Leto\./.test(h));
        assert.ok(!/data-a="prof-edit-/.test(h) && /Ladit a ukládat jde jen režim, který běží/.test(h));
        await p.K.act("prof-use-3");
        assert.deepEqual(sent(p), ["sh-tune slot-b-use-3"]);
        assert.ok(/Profil 3 je aktivní pro režim Boost; nasadí se, až ten režim poběží/.test(p.el.innerHTML));
        await p.K.act("prof-ren-1");
        p.inputs["shc-rn"] = {value: "A"};
        await p.K.act("prof-renok-1");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-b-name-1-41"]);
        /* the running mode: factory settings, no letter */
        await p.K.act("ptab-0");
        assert.ok(/ÚSPORNÝ: TOVÁRNÍ NASTAVENÍ/.test(p.el.innerHTML));
        await p.K.act("prof-factory");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-use-0"]);
        assert.ok(/Úsporný pojede tovární nastavení/.test(p.el.innerHTML));
        await p.K.act("prof-edit-2");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-edit-2"], "edit in the running mode");
    });
    await check(
            "krok 238: 'running now' says what really runs, not only what is stored (Libor 29. 12. 23:34)",
            async () => {
                const p = page({ prof : profSets(0) }, "#/cipy");
                await p.K.refresh(true);
                const S = p.K.state, see = (v, f, w) => {
                    S.s.rail = v;
                    S.s.freq = f;
                    S.s.w    = w;
                    p.K.render();
                    return p.el.innerHTML;
                };
                const on = h => (h.match(/<em class="tg on">AKTIVNÍ/g) || []).length;
                let   h       = see(3782, 476, 145);
                assert.ok(
                        /Úsporný · 2 Noc teď NEBĚŽÍ: má mít 3320 mV\. Skutečně teď: 3782 mV · 476 MHz · 145 W\./
                                        .test(h) &&
                                !/Teď běží:/.test(h),
                        "the Boost's point in Low");
                assert.ok(on(h) === 0 && /<em class="tg v">NEBĚŽÍ/.test(h),
                        "and the profile is not marked as running");
                assert.deepEqual(bad(h), []);
                h = see(3340, 213, 58);
                assert.ok(
                        /Teď běží: Úsporný · 2 Noc\. Skutečně teď: 3340 mV · 213 MHz · 58 W\./
                                        .test(h) &&
                                on(h) === 1,
                        "its own point");
                S.lang = "en";
                h      = see(3782, 476, 145);
                assert.ok(
                        /is NOT running now: it should have 3320 mV\. Really now: 3782 mV · 476 MHz · 145 W\./
                                .test(h) &&
                        /NOT RUNNING/.test(h));
                S.lang = "cs";
                h      = see(null, 476, 145);
                assert.ok(/Teď běží: Úsporný · 2 Noc\./.test(h) &&
                                !/NEBĚŽÍ|Skutečně/.test(h),
                        "rail not known: nothing claimed");
                S.chipMode = "manual";
                h          = see(3782, 476, 145);
                assert.ok(!/NEBĚŽÍ/.test(h), "manual tuning runs its own point on purpose");
                S.chipMode = "auto";
                await p.K.act("ptab-3");
                assert.ok(!/NEBĚŽÍ/.test(p.el.innerHTML) &&
                                /Boost teď neběží; až poběží/.test(p.el.innerHTML),
                        "another mode's tab as before");
            });
    await check("ADR-0046: another mode starts to run – the page follows, manual tuning starts from factory", async () => {
        const p = page({prof: profSets(0)}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("ptab-3");
        await p.K.act("chips-manual");
        p.n.pr.run = 2; /* 7:00: the time mode switches back to High (no profile) */
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.equal(p.K.state.chipMode, "auto", "manual tuning of Low dropped");
        assert.deepEqual(p.K.state.chipSent, [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0], "High has no profile: factory");
        assert.ok(/PROFILY VYSOKÉHO/.test(h) && /Teď běží: Vysoký · tovární nastavení\./.test(h) && /tovární<\/i>/.test(h));
        await p.K.act("chips-manual");
        await p.K.act("chip-0-2");
        p.inputs["shc-pn"] = {value: "Den"};
        await p.K.act("prof-new");
        assert.deepEqual(sent(p).slice(-1), ["sh-tune slot-store-1-t-44656e"], "saved into High's first free place");
        assert.ok(/Uloženo do profilu 1 a běží jako Vysoký/.test(p.el.innerHTML));
    });
    await check("ADR-0046: the Boost's five automatic profiles = the best results of the search; Použít from here", async () => {
        const a = C.bestPoints(require(path.join(WEB, "sh-power.js")).parseBoost(BOOSTFIX), 5);
        assert.deepEqual(a.map(q => q.key), ["426-3730-95", "418-3730-95", "422-3704-100", "414-3678-100", "410-3704-95"],
            "by verified TH/s, only passed, each setting once, five");
        assert.deepEqual(C.bestPoints(null, 5), []);
        const p = page({prof: profSets(3)}, "#/cipy");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.ok(/AUTOMATICKÉ – NEJLEPŠÍ VÝSLEDKY NAJÍT BOOST/.test(h) && (h.match(/Automatický \d/g) || []).length === 5);
        assert.ok(/čipy 486 MHz \(nastaveno 426\) · 3730 mV · ventilátor automatika · 95 °C · 6,520 TH\/s · 147,6 W · 22,64 J\/TH · chyby 1,20 %/.test(h), "values");
        /* krok 214 (Libor 25. 12. 9:04): 7,654 TH/s of a lucky 5 min window beside a real 6,72 */
        const PW = require(path.join(WEB, "sh-power.js")), pt = {ok: 1, k: "measure", f: 430, v: 3808, fan: 85, nv: 1, ths: 7.654, spd: 6.87, e: 1.41, w: 137.6, jth: 17.98};
        const near = C.bestPoints({points: [Object.assign({}, pt, {f: 398, v: 3782, fan: 95, ths: 6.987, spd: 6.95, e: 0.5}), pt]}, 5);
        assert.deepEqual(near.map(x => [x.key, x.ths.toFixed(2), x.jth.toFixed(1)]), [["398-3782-95", "6.92", "19.9"], ["430-3808-85", "6.77", "20.3"]]);
        assert.equal(PW.runningPoint(near, 426, 3808, 85).key, "430-3808-85", "Použít went 4 MHz lower: still that line");
        assert.deepEqual([PW.runningPoint(near, 405, 3808, 85), PW.runningPoint(near, 432, 3808, 85), PW.runningPoint(near, 426, 3808, 90)], [null, null, null]);
        const bf = Object.assign({}, BOOSTFIX, {best: null, points: [Object.assign({}, BOOSTFIX.points[0], {f: 430})]}), run4 = page({prof: profSets(3), boost: bf}, "#/cipy");
        await run4.K.refresh(true);
        const pr4 = run4.K.state.s.tune.profile, fan4 = run4.K.state.s.fan.target[2];
        bf.points = [Object.assign({}, bf.points[0], {f: pr4.freq + 4, v: pr4.volt, fan: fan4})];
        run4.K.state.raw.boost = bf; run4.K.state.s.autos = C.bestPoints(bf, 5);
        /* krok 220 (Libor 27. 12.: "proč mi ukazuje 2 aktivní body"): profile 4 was saved from the result, same MHz and mV */
        run4.K.state.s.prof.sets[3].active = 4; run4.K.render();
        assert.ok(!/Teď opravdu/.test(run4.el.innerHTML) && /data-a="auto-use-/.test(run4.el.innerHTML), "a numbered profile runs: the result does not");
        run4.K.state.s.prof.sets[3].active = 0; run4.K.render();
        assert.ok(new RegExp("AKTIVNÍ[^<]*" + pr4.freq + " MHz, o 4 níž", "i").test(run4.el.innerHTML) && /Teď opravdu: čipy 444 MHz, 6,55 TH\/s, 133,\d W, 20,41 J\/TH/.test(run4.el.innerHTML), run4.el.innerHTML.slice(run4.el.innerHTML.indexOf("Automatický 1"), run4.el.innerHTML.indexOf("Automatický 1") + 300));
        await p.K.act("auto-use-418-3730-95");
        assert.deepEqual(sent(p), ["sh-tune use-418-3730-95"]);
        assert.ok(/Použít běží, asi 10 minut/.test(p.el.innerHTML));
        /* Low runs: Použít not possible */
        const q = page({prof: profSets(0)}, "#/cipy");
        await q.K.refresh(true);
        await q.K.act("ptab-3");
        h = q.el.innerHTML;
        assert.ok(/data-a="auto-use-426-3730-95" disabled/.test(h) && /Použít jde jen v režimu Vysoký nebo Boost/.test(h));
        const r = page({prof: profSets(3), boost: null}, "#/cipy");
        await r.K.refresh(true);
        assert.ok(/Zatím žádné výsledky – spusťte Najít Boost/.test(r.el.innerHTML));
    });
    await check("ADR-0082: the tuned one of a search result stays under it and can be saved", async () => {
        const off = [14, 14, 14, -10, -10, 14, 14, 14, 14, -9, -10, 14];
        const prof = profSets(3), bf = Object.assign({}, BOOSTFIX, {best: null, points: [Object.assign({}, BOOSTFIX.points[0], {f: 430})]});
        const pt = C.bestPoints(bf, 5)[0];
        prof.boost = Object.assign({}, prof.boost, {v: pt.v, f: pt.f});
        prof.active = 0; if (prof.sets && prof.sets[3]) prof.sets[3].active = 0;
        prof.tauto = {"1": [1].concat(off, [pt.v, pt.v, pt.f]), "2": [0].concat(off, [pt.v, pt.v, pt.f - 100])};
        const p = page({prof: prof, boost: bf}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("ptab-3");
        let h = p.el.innerHTML;
        assert.ok(/Laděné z dřívějšího hledání/.test(h) && /zapne se, až tento bod dáte/.test(h), "the one of another point");
        assert.ok(/data-a="auto-toff-1"/.test(h) && !/data-a="auto-ton-2"/.test(h) && /data-a="auto-tdrop-2"/.test(h));
        await p.K.act("auto-toff-1");
        assert.deepEqual(sent(p), ["sh-tune tuned-off-b0-1"]);
        await p.K.act("auto-tdrop-2");
        assert.deepEqual(sent(p), ["sh-tune tuned-off-b0-1"], "the first click only asks");
        await p.K.act("auto-tdrop-2");
        assert.equal(sent(p)[1], "sh-tune tuned-drop-b0-2");
        assert.ok(!/undefined|NaN/.test(p.el.innerHTML));
    });
    await check("1.0.3: a record without a time says when the Nano came up again", () => {
        const r = C.parseCrash("BOOT;0x01;0x0\nt;up;n;W;VINmin;Tmax;THs\n5;707;1;80;27910;97;3.1\nB;1798354000\n");
        assert.deepEqual([r.at, r.boot, r.rows.length], [0, 1798354000, 1]);
    });
    await check("ADR-0046: English", async () => {
        const p = page({prof: profSets(1)}, "#/cipy");
        await p.K.act("lang-en");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/MID PROFILES/.test(h) && /Running now: Mid · factory settings\./.test(h) && /data-a="ptab-0"/.test(h));
    });
    await check("an older firmware without sh-profiles.json: the page works, offsets from the read", async () => {
        const p = page({prof: null}, "#/cipy");
        await p.K.refresh(true);
        assert.deepEqual(bad(p.el.innerHTML), []);
        assert.ok(!/PROFILY BOOSTU/.test(p.el.innerHTML));
        assert.deepEqual(p.K.state.chipSent, OFF0);
    });
    console.log("== 0.8.7: hashrate by the hour, the pool's own statistics (ADR-0035)");
    await check("hours: parsed, today's 24 hours, energy, average; garbage refused", () => {
        const hh = C.parseHist(histFix());
        assert.equal(hh.length, 16); assert.equal(hh[1].ths, 6.5); assert.equal(hh[1].w, 147); assert.equal(hh[1].wh, 147);
        const d = C.today(hh, new Date(2026, 11, 11, 14, 5).getTime());
        assert.equal(d.h.length, 24); assert.equal(d.n, 15); assert.equal(d.h[15], null);
        assert.ok(Math.abs(d.kwh - 2.0702) < 0.0001, d.kwh);
        [null, {}, {v: 2, h: []}, {v: 1, h: "x"}].forEach(j => assert.equal(C.parseHist(j), null));
        assert.deepEqual(C.parseHist({v: 1, h: [[0, 1, 1, 1, 1, 1], [5], "x"]}), []);
        const svg = C.histSvg(d, 14, CS.ped);
        assert.ok(/<title>14:00 Nano – 6,64 TH\/s, 147,0 W, 12 Wh, nejteplejší 97 °C<\/title>/.test(svg), svg.slice(-600));
        assert.ok(/<title>14:00 pool – 6,54 TH\/s \(přijatá práce\)<\/title>/.test(svg) && /pool \(přijatá práce\)/.test(svg));
        assert.ok(/class="hp"[^>]*fill="#6f8fff"/.test(svg) && /class="hp"[^>]*fill="#4169e1"/.test(svg) && /background:#4169e1/.test(svg), "0.8.9: royal blue");
        /* a file of 0.8.7: no pool bars */
        const old = C.today(C.parseHist({v: 1, h: [[HT(9), 60, 6500, 1470, 1470, 95]]}), new Date(2026, 11, 11, 14, 5).getTime());
        assert.ok(!/class="hp"/.test(C.histSvg(old, 14, CS.ped)) && old.pool === null);
        assert.ok(!/NaN|undefined/.test(svg));
    });
    await check("pool web: TH/s from ckpool units, big numbers, garbage", () => {
        assert.equal(C.rateTh("6.5T"), 6.5); assert.equal(C.rateTh("650G"), 0.65); assert.equal(C.rateTh("1.2P"), 1200);
        assert.equal(C.rateTh("x"), null); assert.equal(C.rateTh(null), null);
        assert.equal(C.big(98765432), "98,77 M"); assert.equal(C.big(999), "999"); assert.equal(C.big(0), "0");
        const w = C.parsePoolWeb(POOLWEB);
        assert.equal(w.d.h1, 6.52); assert.equal(w.d.best, 98765432); assert.equal(w.d.workers, 2);
        assert.equal(w.ws.length, 2); assert.equal(w.me.name, "NanoDoma_2"); assert.equal(w.me.h1, 6.41); assert.equal(w.ws[1].me, false);
        assert.equal(C.parsePoolWeb({v: 1, err: "not ckpool", data: null}).d, null);
        assert.equal(C.parsePoolWeb(null), null); assert.equal(C.parsePoolWeb({v: 9}), null);
    });
    await check("Síť: the pool's own statistics under the Nano's own", async () => {
        const p = page({}, "#/sit");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/STATISTIKY Z WEBU POOLU/.test(h));
        /* 0.8.9 (Libor 12. 12.): only this Nano's worker, never the whole address or the other workers */
        assert.ok(/TOTO NANO \(NanoDoma_2\)/.test(h) && !/CELÁ ADRESA/.test(h) && !/TĚŽAŘI NA ADRESE/.test(h) && !/S21/.test(h));
        assert.ok(/Výkon podle poolu \(1 h\)<\/span><b[^>]*>6,41 TH\/s/.test(h), "this Nano's 1 h");
        assert.ok(/Nejlepší výsledek vůbec<\/span><b>5,43 M/.test(h) && /Poslední výsledek u poolu<\/span><b[^>]*>před 20 s/.test(h));
        assert.ok(!/6,52 TH\/s/.test(h) && !/98,77 M/.test(h), "no numbers of the address");
        /* graphics on top of the pool panel: Nano × pool bars and the ring, then the rows */
        assert.ok(h.indexOf("VÝKON: NANO × POOL") < h.indexOf("Aktivní pool") && h.indexOf("PŘIJATO / ODMÍTNUTO") < h.indexOf("Aktivní pool"));
        assert.ok(/Pool za 1 h<\/span><div class="tr"><i style="width:\d+%;background:#4169e1/.test(h) && /99,2 %/.test(h), "royal blue bars and the accepted share");
        /* 0.8.9: the ring says what is what (legend + tip) and the pool's ping sits beside it */
        assert.ok(/<i style="background:#3ddc84"><\/i>přijato 120/.test(h) && /<i style="background:#ff5a4f"><\/i>odmítnuto 1/.test(h));
        assert.ok(/data-tip="Zeleně přijaté výsledky/.test(h) && /ODEZVA POOLU<\/h3><b style="color:#3ddc84">31<\/b><span>ms/.test(h));
        assert.ok(h.indexOf("ODEZVA POOLU") < h.indexOf("Aktivní pool") && !/<span>Odezva<\/span>/.test(h), "the ping beside the ring, not below");
        assert.ok(/Aktualizováno<\/span><b>před 3 min/.test(h) && /http:\/\/eusolo\.ckpool\.org\/users\//.test(h));
        assert.ok(p.n.log.some(l => l.runlog === "sh-pool.json") && p.n.log.some(l => l.runlog === "sh-hist.json"));
    });
    await check("pool web: not ckpool, nothing yet, a failed read with old data", async () => {
        let p = page({poolWeb: {v: 1, host: "eusolo.ckpool.org", user: "", at: 0, try: 1, err: "not ckpool", data: null}}, "#/pooly");
        await p.K.refresh(true);
        assert.ok(/jen pro ckpool/.test(p.el.innerHTML));
        p = page({poolWeb: null, hist: null}, "#/sit");
        await p.K.refresh(true);
        assert.ok(/zatím žádná data/.test(p.el.innerHTML));
        p = page({poolWeb: Object.assign({}, POOLWEB, {err: "dns"})}, "#/sit");
        await p.K.refresh(true);
        assert.ok(/Poslední čtení se nepovedlo \(dns\), ukazuji data z doby před 3 min/.test(p.el.innerHTML));
        p = page({hist: null}, "");
        await p.K.refresh(true);
        assert.ok(/Nano zatím sbírá data/.test(p.el.innerHTML) && !/class="hb"/.test(p.el.innerHTML));
    });
    await check("0.8.8/0.8.9: one worker or more – always only this Nano, the firmware knows which", async () => {
        const one = JSON.parse(JSON.stringify(POOLWEB));
        one.data.workers = 1; one.data.worker = one.data.worker.slice(0, 1);
        let p = page({poolWeb: one}, "#/sit");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.ok(/TOTO NANO \(NanoDoma_2\)/.test(h) && !/CELÁ ADRESA/.test(h) && !/TĚŽAŘI NA ADRESE/.test(h));
        /* a worker the pool does not list: the address with a note, no Nano × pool numbers */
        const miss = JSON.parse(JSON.stringify(POOLWEB));
        miss.worker = "bc1qtest.Jiny";
        p = page({poolWeb: miss}, "#/sit");
        await p.K.refresh(true);
        h = p.el.innerHTML;
        assert.ok(/Těžaře Jiny pool zatím v seznamu nemá/.test(h) && !/CELÁ ADRESA/.test(h) && !/6,52 TH\/s/.test(h));
        /* the old file of 0.8.7 (no worker, no list, one worker): as one Nano */
        const old = JSON.parse(JSON.stringify(POOLWEB));
        delete old.worker; delete old.data.worker; old.data.workers = 1;
        p = page({poolWeb: old}, "#/sit");
        await p.K.refresh(true);
        assert.ok(/TOTO NANO/.test(p.el.innerHTML) && /6,52 TH\/s/.test(p.el.innerHTML));
        assert.deepEqual(bad(p.el.innerHTML), []);
    });
    await check("English: hours and the pool's web in English", async () => {
        const p = page({}, "#/sit");
        await p.K.act("lang-en");
        await p.K.refresh(true);
        assert.ok(/STATISTICS FROM THE POOL/.test(p.el.innerHTML) && /6\.41 TH\/s/.test(p.el.innerHTML) && /POOL PING/.test(p.el.innerHTML));
        p.K.state.view = ""; p.K.render();
        assert.ok(/day average: Nano 6\.57 TH\/s · pool 6\.47 TH\/s/.test(p.el.innerHTML) && /2\.07 kWh/.test(p.el.innerHTML));
    });
    console.log("== 0.8.4: pools, the pool's view, the update on our pages");
    await check("pool block: connected, last share ago, accepted, hashrate since start", async () => {
        const p = page({}, "#/sit");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/SPOJENÍ S POOLEM/.test(h) && /připojeno/.test(h) && /pool\.example:3333/.test(h), "connected");
        assert.ok(/před 30 s/.test(h), "last share 30 s ago");
        assert.ok(/Přijaté výsledky<\/span><b[^>]*>120</.test(h));
        /* 1 200 000 diff in 360 000 s (fixture Elapsed) = 0.0143 TH/s */
        assert.ok(/Výkon podle poolu od startu<\/span><b[^>]*>0,01 TH\/s</.test(h), "since start");
        assert.ok(/počítám – po 5 min/.test(h), "window not ready yet");
        assert.ok(/Záložní pool 2<\/span><b>backup\.example:3333 · Alive</.test(h), "backup pool listed");
        assert.ok(/href="#\/pooly"/.test(h), "edit on our page");
    });
    await check("hashrate seen by the pool over the last minutes", async () => {
        let t = new Date(2026, 11, 11, 14, 0, 0).getTime(), da = 1e6;
        const mk = () => ({POOLS: [Object.assign({}, POOLS.POOLS[0], {"Difficulty Accepted": da})]});
        const p = page({now: () => new Date(t), pools: mk}, "#/sit");
        await p.K.refresh(true);
        t += 600000; da += 600 * 6.5e12 / 4294967296; /* 6.5 TH/s for 10 min */
        await p.K.refresh(true);
        assert.ok(/Výkon podle poolu \(posledních 10 min\)<\/span><b[^>]*>6,50 TH\/s</.test(p.el.innerHTML), p.K.poolHtml().slice(0, 900));
        assert.equal(C.poolThs(1, 0), null);
    });
    await check("0.9.0: the version on the page is the firmware's, on the main page, System and Update", async () => {
        const v = fs.readFileSync(path.join(__dirname, "..", "..", "VERSION"), "utf8").trim();
        assert.equal(C.VERSION, v);
        for (const h of ["#/", "#/system", "#/aktualizace"]) {
            const p = page({}, h);
            await p.K.refresh(true);
            assert.ok(p.el.innerHTML.indexOf("SolarHash " + v + "<") >= 0, h);
        }
    });
    await check("krok 205: the factory UTC becomes the zone of the browser, a zone already set stays", async () => {
        assert.equal(C.zoneFor("Etc/UTC", "Europe/Prague"), "Europe/Prague");
        for (const [n, b] of [["Europe/Berlin", "Europe/Prague"], ["", "Europe/Prague"], ["Etc/UTC", "UTC"], ["Etc/UTC", ""], ["Etc/UTC", undefined], ["Etc/UTC", "a b&c=d"]]) assert.equal(C.zoneFor(n, b), "", n + " " + b);
        const wait = async p => { await p.K.refresh(true); for (let i = 0; i < 40; i++) await Promise.resolve(); await p.K.refresh(true); return p.n.log.filter(x => x.url === "/api/v1/timezone" && x.method === "POST").map(x => x.form); };
        for (const lang of ["cs", "en"]) {
            const p = page({zoneNano: "Etc/UTC"}, "#/system"); if (lang === "en") await p.K.act("lang-en");
            assert.deepEqual(await wait(p), ["timezone=Europe%2FPrague"], "set once");
            assert.ok(p.el.innerHTML.includes(C.fill(C.TXT[lang].sy.zoneSet, {z: "Europe/Prague"})) && /· Europe\/Prague</.test(p.el.innerHTML), "said and shown by the clock");
        }
        assert.deepEqual(await wait(page({zoneNano: "America/New_York"}, "#/system")), [], "his own zone stays");
        assert.deepEqual(await wait(page({}, "#/system")), [], "an older firmware");
        assert.deepEqual(await wait(page({zoneNano: "Etc/UTC", login: true}, "#/system")), [], "not before the login");
        const f = page({zoneNano: "Etc/UTC", zoneFail: true}, "#/system"); await wait(f);
        assert.ok(!/Europe\/Prague/.test(f.el.innerHTML), "refused: nothing is claimed");
        const odd = "America/" + "x".repeat(26); assert.ok(("timezone=" + encodeURIComponent(odd)).length === 45);
        assert.ok((await wait(page({zoneNano: "Etc/UTC", zone: odd}, "#/system")))[0].length === 46, "never a body of 45 bytes");
    });
    await check("ADR-0068: the split – parsing, the id, the percents", () => {
        assert.deepEqual(C.parseSplit(msg("SPLIT[on] P[70 702 1 31,30 298 2 45,0 -1 0 0]")), {state: "on", p: [{pct: 70, real: 70.2, st: 1, ping: 31}, {pct: 30, real: 29.8, st: 2, ping: 45}, {pct: 0, real: null, st: 0, ping: 0}]});
        assert.equal(C.parseSplit(msg("Unknown option")), null);
        for (const c of [";", "?"]) assert.deepEqual(C.parseSplit(msg("SPLIT[on] P[80 744 1 1" + c + "20 256 1 31]")).p.map(x => x.pct), [80, 20], "as the Nano really sends it: " + c);
        assert.deepEqual(Object.keys(C.parseSv2(msg("SV2[5d367ad8 2 0 12 1 34255 -;00000001 0 6 0 0 0 -]"))), ["5d367ad8", "00000001"]);
        assert.deepEqual(C.parseSplit(msg("SPLIT[off] P[]")), {state: "off", p: []});
        assert.equal(C.splitId("stratum+tcp://pool.example:3333", "w1"), "ee3da2e3", "the same as sh_split_id (test_sh_split.c)");
        const a = {url: "a", user: "x", pct: 70}, b = {url: "b", user: "x", pct: 30}, z = {url: "c", user: "x", pct: 0};
        assert.equal(C.splitCmd([a, b, z]).cmd, "70-" + C.splitId("a", "x") + "-30-" + C.splitId("b", "x"));
        assert.equal(C.splitCmd([a, z]).e, "two");
        assert.equal(C.splitCmd([a, a]).e, "sum");
        assert.equal(C.splitCmd([a, {url: "b", user: "x", pct: 30.5}]).e, "num");
    });
    await check("ADR-0068: Pooly – switched to percents, wrong sums refused, only the percents apply at once; Síť shows both", async () => {
        for (const lang of ["cs", "en"]) {
            const p = page({split: "SPLIT[off] P[0 -1 1 31;0 -1 0 0]"}, "#/pooly"), cs = lang === "cs";
            await p.K.refresh(true);
            if (!cs) await p.K.act("lang-en");
            assert.ok(/data-a="pl-split"/.test(p.el.innerHTML) && !/id="shc-pc-/.test(p.el.innerHTML), "off: no percents");
            p.K.state.raw.dash = Object.assign({}, p.K.state.raw.dash, {passwd1: "x", passwd2: "x"});
            p.K.state.plist = null; p.K.state.plPct = null;
            p.K.plState(); p.K.state.plSeed = false;
            await p.K.act("pl-split");
            let h = p.el.innerHTML;
            assert.ok(/id="shc-pc-0" value="50"/.test(h) && /id="shc-pc-1" value="50"/.test(h) && h.includes(cs ? "Součet 100 %" : "Sum 100 %"), h.slice(0, 6000));
            p.inputs["shc-pc-0"] = {id: "shc-pc-0", value: "70"}; p.inputs["shc-pc-1"] = {id: "shc-pc-1", value: "20"};
            p.el.listeners.change({target: p.inputs["shc-pc-1"]});
            assert.ok(p.el.innerHTML.includes(cs ? "Součet je 90 %, musí být 100 %." : "The sum is 90 %"), "the sum is wrong");
            await p.K.act("pl-apply");
            assert.ok(p.K.state.msgErr && !p.n.log.some(x => x.body && x.body.command === "sh-split" && x.body.parameter), "not sent");
            p.inputs["shc-pc-1"].value = "30";
            await p.K.act("pl-apply");
            const w = p.n.log.filter(x => x.body && x.body.command === "sh-split" && x.body.parameter).map(x => x.body.parameter);
            assert.deepEqual(w, ["70-" + C.splitId("stratum+tcp://pool.example:3333", "w1") + "-30-" + C.splitId("stratum+tcp://backup.example:3333", "w1")]);
            assert.ok(!p.n.log.some(x => x.url === "/api/v1/pools" && x.form), "the pools are the same: not sent, no restart");
            assert.ok(p.el.innerHTML.includes(cs ? "platí hned" : "applies now"));
            const q = page({split: "SPLIT[on] P[70 702 1 31;30 298 1 45]"}, "#/sit");
            await q.K.refresh(true);
            if (!cs) await q.K.act("lang-en");
            h = q.el.innerHTML;
            assert.ok(h.includes(cs ? "ROZDĚLENÍ TĚŽBY" : "SPLIT AMONG POOLS") && (h.match(/class="spr"/g) || []).length === 2 && h.includes("4" + (cs ? "," : ".") + "60 TH/s") && /45 ms/.test(h) && !/NaN|undefined/.test(h), h.slice(0, 5000));
            const wt = page({split: "SPLIT[wait] P[70 -1 1 31;0 -1 0 0]"}, "#/sit"); await wt.K.refresh(true); if (!cs) await wt.K.act("lang-en");
            assert.ok(wt.el.innerHTML.includes(cs ? "začne platit po restartu" : "applies after the Nano restarts"), "0.10.5: set but not running is said on Síť too");
            const o = page({split: "SPLIT[on] P[70 702 1 31;30 298 1 45]"}, "#/pooly");
            await o.K.refresh(true);
            assert.ok(/id="shc-pc-\d" value="70"/.test(o.el.innerHTML) && /id="shc-pc-\d" value="30"/.test(o.el.innerHTML), "the page starts with what the Nano has");
            await o.K.act("pl-one");
            const old = page({}, "#/pooly");
            await old.K.refresh(true);
            assert.ok(!/pl-split/.test(old.el.innerHTML), "an older firmware: nothing about it");
        }
    });
    await check("krok 192: Pooly says how to switch to Stratum V2, with the names of its own buttons", async () => {
        assert.equal(C.v2Bad(C.V2_EXAMPLE), "", "the example is a good address, its key too");
        for (const lang of ["cs", "en"]) {
            const p = page({}, "#/pooly"); await p.K.refresh(true); if (lang === "en") await p.K.act("lang-en");
            const h = p.el.innerHTML, E = C.TXT[lang].po, g = /<ol class="v2g">(.*?)<\/ol>/.exec(h);
            assert.ok(g && h.includes(C.esc(E.v2T)) && h.includes(C.esc(E.v2Intro)), "it is there without a V2 pool, for who does not have one yet");
            assert.equal(g[1].split("<li>").length - 1, 5);
            assert.ok(g[1].includes("<code>" + C.V2_EXAMPLE + "</code>"));
            for (const b of [E.add, E.ok, E.colMain, E.colBack, E.apply, E.restartNow, C.TXT[lang].ps.title]) assert.ok(g[1].includes(C.esc(b)), b);
            assert.ok(!/[{}]|undefined/.test(g[1]), g[1]);
            assert.ok(h.indexOf('class="v2g"') > h.indexOf('data-a="pl-add"'), "under the list");
        }
    });
    await check("krok 190: the cockpit shows the real share of each pool", async () => {
        const P3 = [{n: 0, url: "stratum+tcp://eu.a.example:1", active: true}, {n: 1, url: "stratum+tcp://b.example:1", active: false}, {n: 2, url: "stratum+tcp://c.example:1", active: false}];
        const st = o => Object.assign({ok: true, ths: 7, pool: {addr: "stratum+tcp://eu.a.example:1"}, pools: P3, split: {state: "off", p: []}}, o);
        const sp = (...p) => ({split: {state: "on", p: p.map(x => ({pct: x[0], real: x[1], st: x[2]}))}});
        const rows = o => C.poolRowsNow(st(o)).map(x => x.name + " " + x.pct);
        const act = n => P3.map((x, i) => Object.assign({}, x, {active: i === n}));
        assert.deepEqual(rows(), ["a.example 100", "b.example 0"], "a backup on place 3 is not shown");
        assert.deepEqual(rows({pools: act(1)}), ["a.example 0", "b.example 100"], "it mines on the backup");
        assert.deepEqual(rows({pools: act(2)}), ["a.example 0", "b.example 0", "c.example 100"], "on the third one");
        assert.deepEqual(rows(sp([70, 70.2, 1], [30, 29.8, 1], [0, null, 0])), ["a.example 70", "b.example 30"]);
        assert.deepEqual(rows(sp([50, 50.4, 1], [30, 29.8, 1], [20, 19.8, 1])), ["a.example 50", "b.example 30", "c.example 20"]);
        assert.deepEqual(rows(sp([70, 100, 1], [30, 0, 2], [0, null, 0])), ["a.example 100", "b.example 0"], "the second one does not answer: what is real, not what was set");
        assert.deepEqual(rows(sp([70, null, 1], [30, null, 2], [0, null, 0])), ["a.example 70", "b.example 0"], "just started");
        assert.deepEqual(rows({split: {state: "wait", p: [{pct: 70, real: null, st: 0}, {pct: 30, real: null, st: 0}]}}), ["a.example 100", "b.example 0"], "the split waits");
        assert.deepEqual(rows({ths: 0}), ["a.example null", "b.example null"], "standby");
        assert.deepEqual(rows({ok: false}), ["a.example null", "b.example null"]);
        assert.deepEqual(rows({pools: [], split: null}), ["a.example 100", " null"], "the pools not read yet");
        assert.deepEqual(rows({pools: [P3[0]]}), ["a.example 100", " null"], "one pool only");
        assert.deepEqual(C.poolRowsNow(null).length, 2);
        for (const lang of ["cs", "en"]) {
            const p = page({split: "SPLIT[on] P[70 702 1 31;30 298 1 45]"}, "#/"); await p.K.refresh(true); if (lang === "en") await p.K.act("lang-en");
            const h = p.el.innerHTML.replace(/<\/?em>/g, ""), row = n => new RegExp("<span>POOL " + n + "</span><b([^>]*)>([^<]*)</b>").exec(h);
            assert.ok(row(1)[2] === "pool.example · 70 %" && row(2)[2] === "backup.example · 30 %" && !row(3), h.slice(0, 3000));
            assert.ok(/#33d6ff/.test(row(1)[1]) && /#33d6ff/.test(row(2)[1]), "both get work: the same colour");
            const o = page({}, "#/"); await o.K.refresh(true); if (lang === "en") await o.K.act("lang-en");
            assert.ok(/ data-tip="backup\.example – [^"]{40,}"><span>POOL 2<\/span><b class="cut"><em>backup\.example<\/em> · 0 %<\/b>/.test(o.el.innerHTML), "without work: no colour; the name whole in the help");
            assert.ok(!/připravuj|being prepared/.test(o.el.innerHTML));
        }
    });
    /* 0.10.0 (ADR-0072): Stratum V2 */
    const K1 = "9anrRNhBh7869XtNnFcCuGBRZP51E635qGbu457J5kHdszhfRc3", V2A = "stratum2+tcp://stratum.ckpool.org:3336/" + K1, V2B = "stratum2+tcp://v2.example/9by7QtsYS4wyPVoio43mbyo7P2FUEWmFHdKsuKEDFWcF6c9JibU";
    await check("ADR-0072: V2 addresses – the form, the checksum of the key, the short text", () => {
        assert.equal(Buffer.from(C.sha256(Array.from(Buffer.from("abc")))).toString("hex"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        for (const n of [0, 55, 56, 63, 64, 65, 200]) assert.equal(Buffer.from(C.sha256(Array(n).fill(7))).toString("hex"), require("crypto").createHash("sha256").update(Buffer.alloc(n, 7)).digest("hex"), "sha256 of " + n);
        assert.deepEqual(C.base58("11z"), [0, 0, 57]);
        assert.equal(C.v2Bad(V2A), ""); assert.equal(C.v2Bad(V2B), ""); assert.equal(C.v2Bad(V2A + "/"), "");
        for (const u of ["stratum2+tcp://a:1", "stratum2+tcp://a:1/", "stratum2+tcp:///" + K1, "stratum2+tcp://a:0/" + K1, "stratum2+tcp://a:70000/" + K1, "stratum2+tcp://a b/" + K1, V2A + "#x"])
            assert.equal(C.v2Bad(u), "v2", u);
        for (const u of ["stratum2+tcp://a:1/short", V2A.replace("9anr", "9bnr"), V2A.slice(0, -1), V2A.replace("Nh", "N0")]) assert.equal(C.v2Bad(u), "v2key", u);
        const e = u => C.poolForm([{url: u, worker: "w", pass: "x"}], []);
        assert.deepEqual(e(V2A), [{slot: 1, url: V2A, worker: "w", pass: "x"}]);
        assert.deepEqual(e("stratum2+tcp://a:1"), {e: "v2", n: 1}); assert.deepEqual(e(V2A + "1"), {e: "v2key", n: 1});
        assert.equal(C.poolText(V2A), "stratum.ckpool.org:3336/9anr…fRc3"); assert.equal(C.poolText(V2A, true), "stratum2+tcp://stratum.ckpool.org:3336/9anr…fRc3");
        assert.equal(C.poolText("stratum+tcp://stratum.ckpool.org:3333"), "stratum.ckpool.org:3333");
        assert.equal(C.poolShort(V2A), "ckpool.org");
        assert.deepEqual(C.parseSv2(msg("SV2[5d367ad8 2 0 12 1 34255 stale-share,00000001 0 6 0 0 0 -]")), {"5d367ad8": {st: 2, why: 0, ok: 12, bad: 1, code: "stale-share", ms: 0}, "00000001": {st: 0, why: 6, ok: 0, bad: 0, code: ""  , ms: 0}});
        assert.equal(C.parseSv2(msg("SV2[5d367ad8 2 0 12 1 34255 - 27]"))["5d367ad8"].ms, 27);
        assert.deepEqual(C.parseSv2(msg("SV2[]")), {}); assert.equal(C.parseSv2(msg("Unknown option")), null);
        assert.equal(CS.ps.v2.why.length, 10); assert.equal(C.TXT.en.ps.v2.why.length, 10);
    });
    await check("ADR-0072: Pooly – a V2 pool typed in, a mistyped key refused, the state and the reason shown", async () => {
        for (const lang of ["cs", "en"]) {
            const cs = lang === "cs", id = C.splitId(V2A, "w1");
            const pools = JSON.parse(JSON.stringify(POOLS)), dash = Object.assign({}, DASH, {pool1: V2A, address: V2A});
            pools.POOLS[0].URL = V2A;
            const open = async (sv2, hash) => { const p = page({pools, dash, sv2}, hash || "#/pooly"); await p.K.refresh(true); if (!cs) await p.K.act("lang-en"); return p; };
            const p = await open("SV2[" + id + " 2 0 57 1 34255 stale-share]"); let h = p.el.innerHTML;
            assert.ok(h.includes(cs ? "POOLY STRATUM V2" : "STRATUM V2 POOLS") && h.includes(cs ? "ŠIFROVANÉ" : "ENCRYPTED") && h.includes("57") && h.includes("(stale-share)"), h.slice(0, 5000));
            assert.ok(h.includes("9anr…fRc3") && h.includes(cs ? "V2 · ŠIFROVANĚ" : "V2 · ENCRYPTED") && !/undefined|NaN/.test(h));
            assert.ok(!/<b style="color:[^"]*">31<\/b><span>ms/.test(h) && h.includes(cs ? "Síťová odezva" : "Network answer time"), "the answer time of the program in the Nano is not the pool's");
            h = (await open("SV2[" + id + " 2 0 57 1 34255 - 27]")).el.innerHTML;
            assert.ok(/<b style="color:[^"]*">27<\/b><span>ms/.test(h), "Pools: the network answer time of the V2 pool");
            h = (await open("SV2[" + id + " 2 0 57 1 34255 - 27]", "#/")).el.innerHTML;
            assert.ok(h.includes("27 ms") && !/31 ms/.test(h), "the cockpit: the same");
            h = (await open("SV2[" + id + " 0 6 0 0 0 -]")).el.innerHTML;
            assert.ok(h.includes(cs ? "Klíč poolu nesedí." : "The key of the pool does not fit.") && h.includes(cs ? "Nano to zkouší dál." : "The Nano keeps trying."));
            h = (await open("SV2[" + id + " 0 7 0 0 0 invalid-username]")).el.innerHTML;
            assert.ok(h.includes(cs ? "Pool těžaře odmítl (invalid-username)." : "The pool refused the worker (invalid-username)."));
            h = (await open("SV2[" + id + " 1 0 0 0 0 -]")).el.innerHTML;
            assert.ok(h.includes(cs ? "PŘIPOJUJE SE" : "CONNECTING") && /class="v2s" style="color:#bfa0ff"/.test(h), "in progress: violet");
            assert.ok(!/POOLY STRATUM V2|STRATUM V2 POOLS/.test((await open(null)).el.innerHTML), "an older firmware: nothing about it");
            assert.ok(!/undefined|NaN/.test((await open("SV2[]")).el.innerHTML));
            assert.ok(!/31 ms/.test((await open("SV2[" + id + " 2 0 57 1 34255 -]", "#/")).el.innerHTML), "the cockpit: no answer time either");
            /* krok 187 (Libor 24. 12. 13:10): the pool display of the cockpit */
            const sign = /<div class="nip v2"[^>]*><b style="color:([^"]+)">STRATUM V2<\/b>/;
            h = (await open("SV2[" + id + " 2 0 57 1 23336 -]", "#/")).el.innerHTML;
            const col = new RegExp("<span>POOL 1</span><b style=\"color:([^\"]+)\"").exec(h);
            assert.ok(sign.test(h) && col && sign.exec(h)[1] === col[1], "big, in the colour of pool 1");
            assert.ok(h.indexOf('class="nip v2"') > h.indexOf("<span>" + (cs ? "ODEZVA" : "PING") + "</span>"), "under the answer time");
            const bk = JSON.parse(JSON.stringify(pools)); bk.POOLS[0]["Stratum Active"] = false; bk.POOLS[1]["Stratum Active"] = true;
            const b1 = page({pools: bk, dash, sv2: "SV2[" + id + " 0 4 0 0 0 -]"}, "#/"); await b1.K.refresh(true);
            assert.ok(!sign.test(b1.el.innerHTML), "it mines on the V1 backup: no sign");
            const p0 = page({}, "#/"); await p0.K.refresh(true); assert.ok(!sign.test(p0.el.innerHTML), "V1: no sign");
            for (const no of ["2 0 0 0 23336 -", "1 0 0 0 23336 -", "0 6 0 0 0 -"]) /* no share yet, connecting, a wrong key */
                assert.ok(!sign.test((await open("SV2[" + id + " " + no + "]", "#/")).el.innerHTML), "it has not mined by V2 yet: " + no);
            /* krok 193 (Libor 24. 12. 14:11): it stays when the connection drops, violet until it mines there again */
            for (const no of ["1 0 57 0 23336 -", "0 0 57 0 23336 -", "2 7 57 0 23336 x", "0 9 57 0 23336 -"]) { /* connecting, ended, refused, silent */
                h = (await open("SV2[" + id + " " + no + "]", "#/")).el.innerHTML;
                assert.ok(sign.test(h) && sign.exec(h)[1] === "#bfa0ff" && h.includes(C.esc(C.TXT[lang].tip.r.v2again)), "it comes back: " + no);
            }
            const b2 = page({pools: bk, dash, sv2: "SV2[" + id + " 0 4 57 0 0 -]"}, "#/"); await b2.K.refresh(true);
            assert.ok(sign.exec(b2.el.innerHTML)[1] === "#bfa0ff" && /<span>POOL 2<\/span><b style="color:#33d6ff" class="cut"><em>[^<]*<\/em> · 100 %/.test(b2.el.innerHTML), "the V1 backup mines meanwhile: violet, the shares say who has the work");
            const o3 = {pools, dash, sv2: "SV2[" + id + " 2 0 57 1 23336 -]"}, b3 = page(o3, "#/"); await b3.K.refresh(true);
            assert.equal(sign.exec(b3.el.innerHTML)[1], "#33d6ff");
            o3.refuseRead = "sh-sv2"; await b3.K.refresh(true);
            assert.equal(sign.exec(b3.el.innerHTML)[1], "#33d6ff", "one read without an answer: the last state stays");
            assert.ok(!sign.test((await open("SV2[]", "#/")).el.innerHTML) && !sign.test((await open(null, "#/")).el.innerHTML), "the state not known: no sign");
            const sp = (st, o) => Object.assign({ok: true, ths: 7, sv2: {[C.splitId(V2A, "w")]: {st: 2, why: 0, ok: 5, bad: 0, code: ""}},
                pools: [{n: 0, url: "stratum+tcp://a:1", user: "w", active: true}, {n: 1, url: V2A, user: "w", active: false}], split: {state: "on", p: [{pct: 70, st: 1}, {pct: 30, st}]}}, o);
            assert.ok(C.minesV2(sp(1)) && !C.minesV2(sp(2)) && !C.minesV2(null) && !C.minesV2({}), "the split: only a pool that has its share now");
            assert.ok(!C.minesV2(sp(1, {ths: 0})) && !C.minesV2(sp(1, {ok: false})), "the Nano does not mine or does not answer");
            assert.deepEqual([sp(1), sp(2), sp(1, {ths: 0}), sp(1, {softoff: 3}), sp(1, {ths: 0, softoff: 3}), null, {}].map(C.signV2), ["on", "again", "again", "on", "", "", ""], "standby: no sign");
            const wasV2 = {[C.splitId(V2A, "w")]: {st: 0, why: 4, ok: 5, bad: 0, code: ""}}, off = {state: "off", p: []}, at = (n, act) => ({ok: true, ths: 7, sv2: wasV2, split: off,
                pools: [{n: n, url: V2A, user: "w", active: false}, {n: 1 - n, url: "stratum+tcp://a:1", user: "w", active: act}]});
            assert.deepEqual([at(0, true), at(0, false), at(1, true)].map(C.signV2), ["again", "again", ""], "the main pool comes back; a V2 backup the Nano has left does not count");
            assert.equal(C.signV2(sp(2, {split: {state: "on", p: [{pct: 100, st: 1}, {pct: 0, st: 0}]}})), "", "no share of the split");
            const v1 = page({}, "#/pooly"); await v1.K.refresh(true);
            assert.ok(!v1.n.log.some(x => x.body && x.body.command === "sh-sv2"), "without a V2 pool the Nano is not asked");
            /* a new one into the list */
            const q = await open("SV2[]"); q.K.state.plSeed = false;
            await q.K.act("pl-add");
            q.inputs["shc-lu"] = {id: "shc-lu", value: V2B.replace("9by7", "9bz7")}; q.inputs["shc-lw"] = {id: "shc-lw", value: "bc1q.w"}; q.inputs["shc-lk"] = {id: "shc-lk", value: ""};
            await q.K.act("pl-ok");
            assert.ok(q.K.state.msgErr && q.el.innerHTML.includes(cs ? "klíč poolu je opsaný špatně" : "the key of the pool is mistyped"));
            q.inputs["shc-lu"].value = V2B;
            await q.K.act("pl-ok");
            assert.ok(q.n.log.some(x => x.body && x.body.command === "sh-pools" && x.body.parameter && x.body.parameter.includes(C.hexA(V2B))), "saved");
        }
    });
    await check("not connected / never: said so, in red", () => {
        const s = C.parsePools({POOLS: [{POOL: 0, URL: "x", "Stratum Active": false}]});
        assert.equal(s[0].active, false);
        assert.equal(C.agoText(30, CS.ps), "30 s"); assert.equal(C.agoText(600, CS.ps), "10 min"); assert.equal(C.agoText(7200, CS.ps), "2 h");
        assert.equal(C.agoText(null, CS.ps), "–");
    });
    await check("pool form: the Canaan rules, Czech messages", () => {
        const e = (rows, saved) => C.poolForm(rows, saved);
        const R = (u, w, k) => ({url: u, worker: w, pass: k || ""});
        assert.deepEqual(e([R(""), R(""), R("")]), {e: "empty", n: 1});
        assert.deepEqual(e([R("stratum+tcp://a:1", ""), R(""), R("")]), {e: "part", n: 1});
        assert.deepEqual(e([R("tcp://a:1", "w", "x"), R(""), R("")]), {e: "scheme", n: 1});
        assert.deepEqual(e([R("stratum+tls://a:1", "w", "x"), R(""), R("")]), {e: "tls", n: 1});
        assert.deepEqual(e([R("stratum+tcp://a:1", "w,1", "x"), R(""), R("")]), {e: "chars", n: 1});
        assert.deepEqual(e([R("stratum+tcp://a:1", "w", ""), R(""), R("")], [false]), {e: "pass", n: 1});
        assert.deepEqual(e([R("stratum+tcp://a:1", "w", ""), R(""), R("")], [true]), [{slot: 1, url: "stratum+tcp://a:1", worker: "w", pass: ""}], "saved pool keeps its password");
        assert.deepEqual(e([R("stratum+tcp://" + "a".repeat(250), "w", "x"), R(""), R("")]), {e: "long", n: 1});
        assert.equal(C.poolBody([{slot: 1, url: "stratum+tcp://a:1", worker: "bc1q.w", pass: ""}, {slot: 3, url: "stratum+tcp://c:3", worker: "w3", pass: "x y"}]),
            "pool1=stratum%2Btcp%3A%2F%2Fa%3A1&worker1=bc1q.w&passwd1=&pool2=&worker2=&passwd2=&pool3=stratum%2Btcp%3A%2F%2Fc%3A3&worker3=w3&passwd3=x%20y");
        Object.keys(CS.po.e).forEach(k => assert.ok(C.TXT.en.po.e[k], "en " + k));
    });
    await check("0.8.9 pool list: seeded from the Nano's pools, main and backups ticked, Save on top", async () => {
        const p = page({}, "#/pooly");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.ok(/SEZNAM POOLŮ \(2 z 8\)/.test(h) && /Seznam je zatím jen v této stránce/.test(h));
        assert.ok(h.indexOf('data-a="pl-apply"') < h.indexOf('data-a="pl-main-0"'), "the button on top");
        assert.ok(/data-a="pl-main-0"[^>]*>◉/.test(h) && /data-a="pl-back-1"[^>]*>☑/.test(h), "the Nano's choice ticked");
        assert.ok(/v Nanu: hlavní/.test(h) && /v Nanu: záložní 1/.test(h) && !/type="password" id="shc-lk" value="[^"]/.test(h));
        /* swap: the backup becomes the main one */
        await p.K.act("pl-main-1");
        h = p.el.innerHTML;
        assert.ok(/data-a="pl-main-1"[^>]*>◉/.test(h) && /data-a="pl-back-1"[^>]*>☐/.test(h), "a pool is never main and backup");
        await p.K.act("pl-back-0");
        await p.K.act("pl-apply");
        const sp = p.n.log.filter(l => l.body && l.body.command === "sh-pools").map(l => l.body.parameter);
        assert.equal(sp.length, 2, "the seeded list stored first");
        assert.ok(/^set-1-7374726174756d2b7463703a2f2f706f6f6c2e6578616d706c653a33333333-/.test(sp[0]));
        const w = p.n.log.filter(l => l.url === "/api/v1/pools" && l.method === "POST");
        assert.equal(w.length, 1);
        assert.ok(/^pool1=stratum%2Btcp%3A%2F%2Fbackup\.example%3A3333&worker1=w1&passwd1=[^&]+&pool2=stratum%2Btcp%3A%2F%2Fpool\.example%3A3333&worker2=/.test(w[0].form), w[0].form);
        assert.ok(/Pooly uloženy\. Platí po restartu Nana\./.test(p.el.innerHTML) && /data-a="reboot"/.test(p.el.innerHTML));
    });
    await check("0.8.9 pool list: more than 3, at most 2 backups, add, edit, delete", async () => {
        const L = {v: 1, p: [{url: "stratum+tcp://pool.example:3333", user: "w0", pass: "x"}, {url: "stratum+tcp://backup.example:3333", user: "w1", pass: "x"},
            {url: "stratum+tcp://c.example:3333", user: "w2", pass: "x"}, {url: "stratum+tcp://d.example:3333", user: "w3", pass: "x"}, null, null, null, null]};
        const p = page({plist: L}, "#/pooly");
        await p.K.refresh(true);
        let h = p.el.innerHTML;
        assert.ok(/SEZNAM POOLŮ \(4 z 8\)/.test(h) && !/Seznam je zatím jen/.test(h) && /d\.example/.test(h));
        await p.K.act("pl-back-2"); await p.K.act("pl-back-3");
        assert.ok(/nejvýš 2 záložní/.test(p.el.innerHTML), "a third backup refused");
        await p.K.act("pl-add");
        Object.assign(p.inputs, {"shc-lu": {value: "stratum+tcp://e.example:3333"}, "shc-lw": {value: "bc1q.nano"}, "shc-lk": {value: ""}});
        await p.K.act("pl-ok");
        let sp = p.n.log.filter(l => l.body && l.body.command === "sh-pools").map(l => l.body.parameter);
        assert.deepEqual(sp, ["set-5-" + C.hexA("stratum+tcp://e.example:3333") + "-" + C.hexA("bc1q.nano") + "-78"], "a new pool: password x");
        await p.K.act("pl-edit-2");
        Object.assign(p.inputs, {"shc-lu": {value: "stratum+tcp://c2.example:3333"}, "shc-lw": {value: "w2"}, "shc-lk": {value: ""}});
        await p.K.act("pl-ok");
        sp = p.n.log.filter(l => l.body && l.body.command === "sh-pools").map(l => l.body.parameter);
        assert.equal(sp[1], "set-3-" + C.hexA("stratum+tcp://c2.example:3333") + "-" + C.hexA("w2") + "-78", "edit keeps the stored password");
        Object.assign(p.inputs, {"shc-lu": {value: "stratum+tls://x:443"}, "shc-lw": {value: "w"}, "shc-lk": {value: "x"}});
        await p.K.act("pl-add"); await p.K.act("pl-ok");
        assert.ok(/stratum\+tls Nano neumí/.test(p.el.innerHTML) && p.n.log.filter(l => l.body && l.body.command === "sh-pools").length === 2);
        await p.K.act("pl-no");
        await p.K.act("pl-del-3");
        assert.ok(/OPRAVDU SMAZAT/.test(p.el.innerHTML));
        await p.K.act("pl-del-3");
        sp = p.n.log.filter(l => l.body && l.body.command === "sh-pools").map(l => l.body.parameter);
        assert.equal(sp[2], "del-4");
    });
    await check("0.8.9 pool list: no main pool chosen – nothing sent", async () => {
        const p = page({plist: {v: 1, p: [{url: "stratum+tcp://z.example:3333", user: "w", pass: "x"}, null, null, null, null, null, null, null]}}, "#/pooly");
        await p.K.refresh(true);
        await p.K.act("pl-apply");
        assert.ok(/Vyberte hlavní pool/.test(p.el.innerHTML));
        assert.equal(p.n.log.filter(l => l.url === "/api/v1/pools" && l.method === "POST").length, 0);
    });
    function fakeXHR(plan) {
        const made = [];
        function X() { made.push(this); this.upload = {}; }
        X.prototype.open = function (m, u) { this.m = m; this.u = u; };
        X.prototype.send = function (body) {
            this.body = body;
            const x = this;
            if (plan.lost) return x.onerror();
            x.upload.onprogress({lengthComputable: true, loaded: 50, total: 100});
            x.upload.onload();
            x.status = plan.status || 200;
            x.responseText = plan.text !== undefined ? plan.text : JSON.stringify({STATUS: [{STATUS: "I", Msg: "Upgrade ok(1), percent(100)"}]});
            x.onload();
        };
        X.made = made;
        return X;
    }
    function FD() { this.parts = []; } FD.prototype.append = function (k, v, n) { this.parts.push([k, n]); };
    async function upPage(plan, file) {
        const X = fakeXHR(plan);
        const est = JSON.parse(JSON.stringify(FIX));
        const n = nano({estats: est});
        const el = {innerHTML: "", listeners: {}, addEventListener(t, f) { this.listeners[t] = f; }, ownerDocument: {getElementById: () => null}};
        const K = C.mount(el, {fetch: n.fetch, window: {location: {hash: "#/aktualizace"}, addEventListener() {}}, setTimeout: f => 0, storage: null,
            xhr: X, formData: FD, now: () => new Date(2026, 11, 11, 14, 5)});
        K.state.view = "aktualizace";
        await K.refresh(true);
        el.listeners.change({target: {id: "shc-up", files: [file || {name: "solarhash_0.8.4.aup", size: 35497760}]}});
        return {K, el, X, est};
    }
    await check("update on our page: chosen file, second click, upload with progress, restart, new version", async () => {
        const u = await upPage({});
        assert.ok(/Vybráno: solarhash_0\.8\.4\.aup \(33,9 MB\)/.test(u.el.innerHTML));
        await u.K.act("up-send");
        assert.equal(u.X.made.length, 0, "first click only asks");
        assert.ok(/Opravdu nahrát solarhash_0\.8\.4\.aup do Nana\? Klikněte znovu\./.test(u.el.innerHTML));
        await u.K.act("up-send");
        assert.equal(u.X.made.length, 1);
        assert.equal(u.X.made[0].m + " " + u.X.made[0].u, "POST /api/v1/upgrade");
        assert.deepEqual(u.X.made[0].body.parts, [["file", "solarhash_0.8.4.aup"]]);
        assert.ok(/Firmware přijat\. Nano se restartuje\./.test(u.el.innerHTML) && /čekám na novou verzi/.test(u.el.innerHTML));
        assert.equal(u.K.state.up.phase, "restart");
        /* the same version while it restarts: still waiting; then the Nano answers with another one */
        await u.K.refresh(true);
        assert.equal(u.K.state.up.phase, "restart");
        u.est.STATS[0].MMID0Summary.Sysinfo.Ver = "Nano3s-26121201_0900_aaaa";
        await u.K.refresh(true);
        assert.equal(u.K.state.up.phase, "done");
        assert.ok(/Hotovo – v Nanu běží Nano3s-26121201_0900_aaaa\./.test(u.el.innerHTML));
    });
    await check("update: the firmware's refusal in Czech, a lost upload, a wrong file", async () => {
        let u = await upPage({status: 200, text: JSON.stringify({STATUS: [{STATUS: "E", Msg: "Upgrade failed(-4), percent(12)"}]})});
        await u.K.act("up-send"); await u.K.act("up-send");
        assert.ok(/Nano firmware nepřijalo: podpis nesouhlasí \(není od SolarHash\)/.test(u.el.innerHTML), u.el.innerHTML.slice(-400));
        assert.equal(u.K.state.up, null);
        u = await upPage({lost: true});
        await u.K.act("up-send"); await u.K.act("up-send");
        assert.ok(/Nahrávání se do Nana nedostalo/.test(u.el.innerHTML));
        u = await upPage({}, {name: "obrazek.png", size: 10});
        await u.K.act("up-send");
        assert.ok(/Nahrát jde jen soubor \.zip nebo \.aup\./.test(u.el.innerHTML) && u.X.made.length === 0);
        u = await upPage({status: 202, text: "{}"});
        await u.K.act("up-send"); await u.K.act("up-send");
        assert.ok(/Nenahrávejte znovu/.test(u.el.innerHTML) && u.K.state.up.phase === "restart");
    });
    await check("ADR-0085: on the page – choose the ZIP, two clicks, only the .aup goes to the Nano", async () => {
        const real = C.zipAup, zip = {name: "c.zip", size: 9};
        let give = () => Promise.resolve({name: "a.aup", size: 300000});
        C.zipAup = f => { assert.equal(f, zip); return give(); };
        try {
            const u = await upPage({}, {name: "jiny.aup", size: 1}), done = u.K.upPick(zip);
            assert.ok(/Hledám firmware v souboru c\.zip/.test(u.el.innerHTML) && /data-a="up-send" disabled/.test(u.el.innerHTML));
            await done;
            assert.ok(/Vybráno: a\.aup \(0,3 MB\)\. Firmware nalezený v souboru c\.zip/.test(u.el.innerHTML), u.el.innerHTML.slice(-900));
            await u.K.act("up-send"); await u.K.act("up-send");
            assert.deepEqual(u.X.made[0].body.parts, [["file", "a.aup"]]);
            for (const [e, t] of [["no", /není firmware/], ["many", /víc souborů \.aup/], ["bad", /nestáhl celý/]]) {
                give = () => Promise.reject(e);
                await u.K.upPick(zip);
                assert.ok(t.test(u.el.innerHTML) && !u.K.state.upFile, e);
            }
            give = () => Promise.resolve({name: "a.aup", size: 300000});
            const slow = u.K.upPick(zip); u.K.upPick({name: "jiny.aup", size: 1}); await slow;
            assert.equal(u.K.state.upFile.name, "jiny.aup", "the later choice holds");
        } finally { C.zipAup = real; }
    });
    await check("everything on our pages: no link to the Canaan pages anywhere", async () => {
        for (const v of [""].concat(C.DETAIL)) {
            const p = page({}, v ? "#/" + v : "");
            await p.K.refresh(true);
            assert.ok(!/href="\/(upgrade|pools|dashboard)\.html"/.test(p.el.innerHTML), v);
        }
        const p = page({}, "#/system");
        await p.K.refresh(true);
        assert.ok(/href="#\/aktualizace"/.test(p.el.innerHTML));
        /* 0.8.33: the contribution – a QR code of the LNURL-pay address, and it unlocks nothing */
        const don = p.el.innerHTML.match(/<div class="don">.*?<\/div>(<p class="nt">[^<]*<\/p>){2}<\/div>/)[0];
        assert.ok(/PODPOŘIT VÝVOJ/.test(don) && /<svg /.test(don) && /nic neodemyká/.test(don) && don.includes("lsanek@coinos.io"), don);
        /* a computer without a wallet: the lightning: link does nothing there (Libor 22. 12.) */
        assert.ok(don.includes('href="https://coinos.io/lsanek" target="_blank"'), don);
        const lnurl = don.match(/href="lightning:(LNURL1[0-9A-Z]+)"/)[1];
        const five = [...lnurl.slice(6, -6).toLowerCase()].map(c => "qpzry9x8gf2tvdw0s3jn54khce6mua7l".indexOf(c));
        const bytes = [];
        let acc = 0, bits = 0;
        for (const x of five) {
            acc = ((acc << 5) | x) & 0xfff;
            bits += 5;
            if (bits >= 8) bytes.push((acc >> (bits -= 8)) & 0xff);
        }
        assert.equal(Buffer.from(bytes).toString(), "https://coinos.io/.well-known/lnurlp/lsanek");
        p.K.state.lang = "en";
        await p.K.refresh(true);
        assert.ok(/SUPPORT THE DEVELOPMENT/.test(p.el.innerHTML) && /unlocks nothing/.test(p.el.innerHTML));
        const q = page({}, "#/sit");   /* 0.8.12: the pools from the Síť page, not from Systém */
        await q.K.refresh(true);
        assert.ok(/href="#\/pooly"/.test(q.el.innerHTML));
    });
    await check("one power widget for the whole visit (0.8.3 mounted one per visit)", async () => {
        const P = require(path.join(WEB, "sh-power.js")), orig = P.mount;
        let mounts = 0;
        P.mount = () => { mounts++; return {refresh() {}}; };
        try {
            const p = page({}, "#/vykon");
            const slot = {parentNode: {replaceChild() {}}};
            p.el.ownerDocument.getElementById = id => id === "shc-power" ? slot : null;
            p.el.ownerDocument.createElement = () => ({});
            await p.K.refresh(true);
            for (const v of ["", "vykon", "cipy", "vykon", "vykon"]) { p.K.state.view = v; p.K.render(); }
            assert.equal(mounts, 1);
        } finally { P.mount = orig; }
    });
    await check("chips: offset limited to ±100 MHz", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        for (let i = 0; i < 60; i++) await p.K.act("chip-1-2");
        assert.equal(p.K.state.chipWant[1], 100);
        for (let i = 0; i < 120; i++) await p.K.act("chip-1--2");
        assert.equal(p.K.state.chipWant[1], -100);
    });
    await check("chips: a refusal is shown and the offsets count as not sent", async () => {
        const p = page({refuse: "chip-1-2"}, "#/cipy");
        await p.K.refresh(true);
        await p.K.act("chips-manual"); await p.K.act("chip-0-2"); await p.K.act("chips-apply");
        assert.ok(/class="msg err"/.test(p.el.innerHTML), p.el.innerHTML.slice(0, 0));
        assert.equal(p.K.state.chipSent[0], 0);
    });
    await check("fan: target and fixed duty through sh-fan", async () => {
        const p = page({}, "#/teploty");
        await p.K.refresh(true);
        /* 0.8.12: the fixed duty in 5 % steps, 40 – 100 % */
        const sel = p.el.innerHTML.slice(p.el.innerHTML.indexOf('id="shc-fd"'));
        const opts = [...sel.slice(0, sel.indexOf("</select>")).matchAll(/<option value="(\d+)"/g)].map(m => +m[1]);
        assert.deepEqual(opts, [0, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100]);
        p.inputs["shc-ft"] = {value: "95"}; p.inputs["shc-fd"] = {value: "0"};
        await p.K.act("fan-save");
        assert.deepEqual(sent(p), ["sh-fan target-2-95"]);
        p.inputs["shc-ft"] = {value: "95"}; p.inputs["shc-fd"] = {value: "60"};
        await p.K.act("fan-save");
        /* the stub Nano still reads target 92, so the target goes again with the duty */
        assert.deepEqual(sent(p).slice(1), ["sh-fan target-2-95", "sh-fan fixed-60"]);
    });
    await check("health clear: needs a second click", async () => {
        const p = page({}, "#/den");
        await p.K.refresh(true);
        await p.K.act("health-clear");
        assert.deepEqual(sent(p), []);
        assert.ok(/Opravdu vymazat/.test(p.el.innerHTML));
        await p.K.act("health-clear");
        assert.deepEqual(sent(p), ["sh-health clear"]);
    });
    await check("Wi-Fi dongle restart", async () => {
        const p = page({}, "#/sit");
        await p.K.refresh(true);
        assert.ok(/AA:BB:CC:DD:EE:FF/.test(p.el.innerHTML) && /192\.168\.1\.223/.test(p.el.innerHTML));
        await p.K.act("usb-reset");
        assert.deepEqual(sent(p), ["sh-wifi usb-reset"]);
    });
    await check("light: mode, colour, lamp", async () => {
        const p = page({}, "#/svetlo");
        await p.K.refresh(true);
        await p.K.act("led-dark");
        await p.K.act("lamp-60");
        await p.K.act("lamp-0");
        await p.K.act("col-ffb000");
        p.inputs["shc-col"] = {value: "#ffb000"}; p.inputs["shc-le"] = {value: "1"}; p.inputs["shc-lb"] = {value: "50"};
        await p.K.act("led-save");
        assert.deepEqual(sent(p), ["ledmode 1", "nightlamp 1-60", "nightlamp 0-0", "ledset 1-50-0-128-88-0"]);
        assert.ok(p.n.writes().every(l => l.url === "/api/v1/led"));
    });
    await check("krok 120: RESTART NANA gets through (Libor 21. 12.)", async () => {
        const p = page({}, "#/system");
        await p.K.refresh(true);
        await p.K.act("reboot");
        await p.K.act("reboot");
        assert.equal(p.n.writes().filter(l => l.url === "/api/v1/system/reboot").length, 1);
        assert.equal(p.K.state.msgErr, false, p.K.state.msg);
    });
    await check("krok 120: another profile of the same mode shows its own chip shifts (Libor 21. 12.)", async () => {
        const p = page({}, "#/cipy");
        await p.K.refresh(true);
        p.n.pr.boost.off = [22, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 18];
        await p.K.refresh(true);
        assert.deepEqual(p.K.state.chipSent.slice(0, 2), [22, 12]);
        p.n.pr.boost.off = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]; /* the automatic Boost took over */
        p.n.pr.boost.f = 412;
        await p.K.refresh(true);
        assert.deepEqual(p.K.state.chipSent, [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
        assert.deepEqual(p.K.state.chipWant, [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
    });
    await check("krok 120: a rail that does not move is said so, not \"asi 0:10\"", async () => {
        let t = new Date(2026, 11, 21, 7, 5).getTime();
        const p = page({now: () => new Date(t)}, "#/cipy");
        await p.K.refresh(true);
        p.K.state.voltTarget = p.K.state.s.rail + 26;
        assert.ok(/Napětí stoupá/.test(p.K.cdHtml()));
        t += 60000;
        p.K.state.s.w = 156;
        assert.ok(/Další krok přijde, až se čipy ustálí/.test(p.K.cdHtml()) && !/asi 0:/.test(p.K.cdHtml()));
        p.K.state.s.w = 120;
        assert.ok(/nejdřív se srovnává frekvence/.test(p.K.cdHtml()));
        assert.deepEqual(bad(p.K.cdHtml()), []);
    });
    await check("reboot: second click, one POST without retry", async () => {
        const p = page({rebootFail: true}, "#/system");
        await p.K.refresh(true);
        await p.K.act("reboot");
        assert.deepEqual(sent(p), []);
        await p.K.act("reboot");
        assert.deepEqual(sent(p), ["reboot"], "a failed reboot is not sent again");
    });
    await check("password: checked first, sent as old,new; wrong old password reported", async () => {
        const p = page({}, "#/system");
        await p.K.refresh(true);
        Object.assign(p.inputs, {"shc-p0": {value: "stare1"}, "shc-p1": {value: "noveheslo"}, "shc-p2": {value: "noveheslx"}});
        await p.K.act("pw");
        assert.deepEqual(sent(p), []);
        assert.ok(/Nová hesla se neshodují/.test(p.el.innerHTML));
        p.inputs["shc-p2"] = {value: "noveheslo"};
        await p.K.act("pw");
        assert.deepEqual(sent(p), ["password stare1,noveheslo"]);
        assert.ok(/Heslo změněno/.test(p.el.innerHTML));
        assert.equal(p.n.writes()[0].url, "/api/v1/password");
        Object.assign(p.inputs, {"shc-p0": {value: "bad"}, "shc-p1": {value: "noveheslo"}, "shc-p2": {value: "noveheslo"}});
        await p.K.act("pw");
        assert.ok(/Nano heslo nezměnilo/.test(p.el.innerHTML));
    });
    await check("log out: DELETE session, then the login page", async () => {
        const p = page();
        await p.K.refresh(true);
        await p.K.act("logout");
        assert.deepEqual(sent(p), ["DELETE /api/v1/session"]);
        assert.equal(p.win.location.href, "/login.html");
    });
    await check("every data-a in every page has a handler", async () => {
        const known = /^(logout|mail-(to|sub)|dy-(1|7|30|all|more)|crash(get)?-\d+|supply-(strong|orig|no)|lim-(up|down|save|no)|lang-(cs|en)|chips-(auto|manual|apply|reset|extend|discard|all--?2)|volt--?26|prof-(new|cancel|(use|edit|ren|renok|renno|drop|save)-[1-5])|pl-(add|ok|no|apply|(main|back|edit|del)-[0-7])|up-send|chip-\d+--?\d+|fan-save|fan-use|health-clear|usb-reset|ack|sg-(copy|pick|save|edit|back|del|test|on|off|(end|heat|stop|chips|pool|guard|boot|block|err)-(on|off))|sl-(on|off|sched|nosched|exc-on|exc-off)|so-(on|off|test-(blk|warn|pov|caut)|(blk|warn|pov|caut)-(on|off))|wn-(join|keep|back)|led-(day|dark|save)|col-[0-9a-f]{6}|lamp-\d+|reboot|pw)$/;
        for (const v of [""].concat(C.DETAIL)) {
            const p = page({}, v ? "#/" + v : "");
            await p.K.refresh(true);
            if (v === "cipy") await p.K.act("chips-manual");
            const ids = (p.el.innerHTML.match(/data-a="([^"]+)"/g) || []).map(x => x.slice(8, -1));
            ids.forEach(id => assert.ok(known.test(id), v + ": " + id));
        }
    });
    await check("writes: 45-byte bodies are retried 1 byte longer (ADR-0022)", async () => {
        let n = 0;
        const el = {innerHTML: "", addEventListener() {}, ownerDocument: {getElementById: () => null}};
        const lens = [];
        const fetch = (url, o) => {
            o = o || {};
            if (url === "/runlog") return Promise.resolve({status: 404, ok: false, json: () => Promise.reject(new Error("404"))});
            if (o.body && JSON.parse(o.body).parameter === "clear") {
                lens.push(o.body.length);
                if (n++ === 0) return Promise.reject(new Error("timeout"));
            }
            return Promise.resolve({status: 200, ok: true, json: () => Promise.resolve(msg("ok"))});
        };
        const K = C.mount(el, {fetch, window: {location: {hash: "#/den"}, addEventListener() {}}, setTimeout: f => { f(); return 0; }, storage: null});
        K.state.view = "den";
        await K.act("health-clear"); await K.act("health-clear");
        assert.deepEqual(lens, [lens[0], lens[0] + 1]);
    });

    console.log("== 4. served files");
    const HTML = fs.readFileSync(path.join(WEB, "sh-cockpit.html"), "utf8");
    const GLUE = fs.readFileSync(path.join(ROOT, "apps", "miner-web", "web", "civetweb_glue.c"), "utf8");
    const BB = fs.readFileSync(path.join(ROOT, "product", "k230", "miner", "common", "recipes-apps", "miner-web", "miner-web_0.1.bb"), "utf8");
    const FILES = ["sh-cockpit.html", "sh-cockpit.js", "sh-model.js", "IBMPlexSansCondensed-Regular.woff2", "IBMPlexSansCondensed-SemiBold.woff2",
        "IBMPlexMono-Regular.woff2", "IBMPlexMono-SemiBold.woff2", "IBMPlex-OFL.txt"];
    await check("every referenced file exists, is served and installed", () => {
        const refs = (HTML.match(/(?:src|url)\(?=?"([^"]+)"/g) || []).map(x => x.replace(/^.*"([^"]+)"$/, "$1"));
        refs.forEach(f => assert.ok(fs.existsSync(path.join(WEB, f)), "exists " + f));
        FILES.concat(["sh-power.js"]).forEach(f => {
            assert.ok(fs.existsSync(path.join(WEB, f)), "exists " + f);
            assert.ok(GLUE.indexOf("\"/" + f + "\"") >= 0, "civetweb_glue.c serves /" + f);
            const loop = /for f in ([^;]*); do\s*\n\s*install -m 0644 \$\{CANAAN_SDK_ROOT\}\/solarhash\/web\/\$f /.exec(BB);
            assert.ok(BB.indexOf("solarhash/web/" + f) >= 0 || (loop && loop[1].split(/[\s\\]+/).indexOf(f) >= 0), "recipe installs " + f);
        });
    });
    await check("fonts are the unmodified IBM Plex woff2 with the OFL licence", () => {
        const crypto = require("crypto");
        const want = {
            "IBMPlexMono-Regular.woff2": "ba204497f16b6d334cee9d1e963a831b73e3a56e1d6300a8489d18df7214b350",
            "IBMPlexMono-SemiBold.woff2": "6a825b4824c01cbb401e829e5a066a1818411bcb3538b5a5792c5ca9b82343c3",
            "IBMPlexSansCondensed-Regular.woff2": "efe7e16b2a89d28de137cfbc3ee6288defe2e2ac71529e77ddcd6411d690046e",
            "IBMPlexSansCondensed-SemiBold.woff2": "cb14cbbfc9bf49f56d440c482ab14c3f4da0d0ba89ebf98f83f49d150032d12d"
        };
        Object.keys(want).forEach(f => assert.equal(crypto.createHash("sha256").update(fs.readFileSync(path.join(WEB, f))).digest("hex"), want[f], f));
        const lic = fs.readFileSync(path.join(WEB, "IBMPlex-OFL.txt"), "utf8");
        assert.ok(/SIL Open Font License, Version 1\.1/.test(lic) && /Reserved Font Name "Plex"/.test(lic));
    });
    await check("krok 218 (ADR-0083): the stamps in the page are those of the files, the server keeps connections and has .gz", () => {
        const crypto = require("crypto"), l = HTML.match(/\["[\w.-]+\.(?:js|woff2)", "[0-9a-f]{8}", (?:"[^"]*"|\d+)/g) || [];
        assert.equal(l.length, 7);
        l.forEach(x => {
            const m = /\["([^"]+)", "([0-9a-f]{8})", (.*)$/.exec(x), b = fs.readFileSync(path.join(WEB, m[1]));
            assert.equal(m[2], crypto.createHash("sha256").update(b).digest("hex").slice(0, 8), m[1] + ": run solarhash/tools/sh_web_stamp.py");
            if (/^\d+$/.test(m[3])) assert.equal(+m[3], b.length, m[1] + ": size, run solarhash/tools/sh_web_stamp.py");
        });
        assert.ok(/"enable_keep_alive", "yes"/.test(GLUE), "keep-alive");
        assert.ok(/\$f > \$\{D\}\$\{datadir\}\/miner-web\/www\/\$f\.gz/.test(BB), "recipe makes the .gz");
    });
    await check("the page loads the model and the widget before the cockpit", () => {
        const a = HTML.indexOf("sh-model.js"), b = HTML.indexOf("sh-power.js"), c = HTML.indexOf("sh-cockpit.js");
        assert.ok(a > 0 && a < b && b < c);
    });

    console.log("== 5. language: Czech in Czech, English in English (Libor 11. 12., 0.8.2)");
    /* kept in both languages: units, numbers and these names */
    const KEEP = /\b(Wi-Fi|WI-FI|Boost|BOOST|Boostu|Boostem|SolarHash|Canaan|Canaanu|Nano|Nana|Nanu|NANO|NANA|LED|USB-C|USB|MAC|IP|TH\/s|GH\/s|MH\/s|J\/TH|MHz|mV|W|V|A|INA226|F5|MAX|min|s|h|pool|POOL|poolu|poolů|POOLY|pooly|firmware|firmwaru|FIRMWARE|Firmware)\b/g;
    const BAN = /\b(master|warn|caut|low|mid|high|stby|standby|shares?|worker|dongle|fw|hashrate|ping|reset|online|offline|ok|nonces?|pass|fail|ghsspd|smartspeed|pvt|default|power|fan|chips?|mode|profile|watchdog|sh-[a-z]+|auto|run|search|fuse|guard|log|out|lights?|on|off|softoff|dongle\w*|flash)\b/i;
    const CZCH = /[áčďéěíňóřšťúůýžÁČĎÉĚÍŇÓŘŠŤÚŮÝŽ]/;
    const { walk } = { walk: function w(o, p, out) { for (const k in o) { const v = o[k]; if (typeof v === "string") out.push([p + k, v]); else if (v && typeof v === "object") w(v, p + k + ".", out); } return out; } };
    const clean = v => v.replace(/\{\w+\}/g, " ").replace(KEEP, " ");
    function dictCheck(name, T) {
        const cs = walk(T.cs, "", []), en = walk(T.en, "", []);
        const ck = cs.map(x => x[0]).sort(), ek = en.map(x => x[0]).sort();
        assert.deepEqual(ek.filter(k => ck.indexOf(k) < 0).concat(ck.filter(k => ek.indexOf(k) < 0)), [], name + ": same keys in cs and en");
        const badCs = cs.filter(x => BAN.test(clean(x[1]))).map(x => x[0] + ": " + x[1].slice(0, 80));
        assert.deepEqual(badCs, [], name + ": English in the Czech texts: " + badCs.join(" | "));
        const badEn = en.filter(x => CZCH.test(x[1])).map(x => x[0] + ": " + x[1].slice(0, 80));
        assert.deepEqual(badEn, [], name + ": Czech in the English texts: " + badEn.join(" | "));
        const csMap = {}; cs.forEach(x => { csMap[x[0]] = x[1]; });
        const same = en.filter(x => x[1] === csMap[x[0]] && /[a-z]{3}/i.test(clean(x[1]))).map(x => x[0] + ": " + x[1]);
        assert.deepEqual(same, [], name + ": English text left in Czech (the same in both): " + same.join(" | "));
    }
    await check("cockpit dictionary: same keys, no mixing", () => dictCheck("sh-cockpit.js", C.TXT));
    await check("power widget dictionary (Výkon page, chip page): same keys, no mixing", () => dictCheck("sh-power.js", require(path.join(WEB, "sh-power.js")).TXT));
    await check("chip page dictionary: same keys, no mixing", () => {
        const H = fs.readFileSync(path.join(WEB, "sh-chips.html"), "utf8");
        dictCheck("sh-chips.html", vm.runInNewContext("(" + /var TXT = (\{[\s\S]*?\n    \});/.exec(H)[1] + ")"));
    });
    const shown = h => (h.replace(/<svg[\s\S]*?<\/svg>/g, " ").replace(/<[^>]*>/g, " ") + " " +
        (h.match(/(data-tip|aria-label)="[^"]*"/g) || []).join(" ")).replace(/&[a-z#0-9]+;/g, " ");
    await check("every page as shown: Czech without English, English without Czech", async () => {
        for (const lang of ["cs", "en"]) for (const v of [""].concat(C.DETAIL)) {
            const p = page({tune: TUNE.replace("LOW[0]", "LOW[12]"), net: "IF[wlan0] QUAL[20] LEVEL[-80]"}, v ? "#/" + v : "");
            if (lang === "en") await p.K.act("lang-en");
            await p.K.refresh(true);
            if (v === "cipy") await p.K.act("chips-manual");
            let t = shown(p.el.innerHTML).replace(/Čeština|English|ČEŠTINA|ENGLISH/g, " ");
            /* data from the Nano is not text of the page: pool address, worker, MAC, version */
            t = t.replace(/stratum\+tcp:\/\/\S+|AA:BB:CC:DD:EE:FF|Nano3s-\S+|wlan0|\bw1\b/g, " ");
            if (lang === "cs") { const m = BAN.exec(clean(t)); assert.ok(!m, "cs " + (v || "kokpit") + ": „" + (m && m[0]) + "“ in …" + (m ? clean(t).slice(Math.max(0, m.index - 60), m.index + 40) : "")); }
            else { const m = CZCH.exec(t); assert.ok(!m, "en " + (v || "cockpit") + ": „" + (m && m[0]) + "“ in …" + (m ? t.slice(Math.max(0, m.index - 60), m.index + 40) : "")); }
        }
    });
    await check("English numbers with a decimal point, Czech with a comma", async () => {
        const p = page();
        await p.K.refresh(true);
        assert.ok(/6,55/.test(p.el.innerHTML));
        await p.K.act("lang-en");
        assert.ok(/6\.55/.test(p.el.innerHTML) && !/6,55/.test(p.el.innerHTML));
        await p.K.act("lang-cs");
    });
    await check("flags next to ODHLÁSIT switch the language and remember it", async () => {
        const p = page();
        await p.K.refresh(true);
        const head = p.el.innerHTML.slice(p.el.innerHTML.indexOf("<header"), p.el.innerHTML.indexOf("</header>"));
        assert.ok(/data-a="lang-cs"[^>]*>\s*<svg/.test(head) && /data-a="lang-en"[^>]*>\s*<svg/.test(head), "two flags in the header");
        assert.ok(head.indexOf('data-a="lang-en"') < head.indexOf('data-a="logout"') && head.indexOf("class=\"fls\"") > head.indexOf("class=\"gap\""), "right before ODHLÁSIT");
        assert.ok(/class="fl on" data-a="lang-cs"/.test(head));
        await p.K.act("lang-en");
        assert.equal(p.store.sh_lang, "en");
        assert.ok(/LOG OUT/.test(p.el.innerHTML) && /class="fl on" data-a="lang-en"/.test(p.el.innerHTML));
    });

    await check("0.8.11: chip stats – average errors, best and worst chip (ties: the lower number)", async () => {
        const r = C.chipStats([{n: 1, err: 1.5}, {n: 2, err: 0.5}, {n: 3, err: 2.9}, {n: 4, err: 0.5}, {n: 5, err: NaN}, {n: 6}]);
        assert.ok(Math.abs(r.avg - 1.35) < 1e-9 && r.best.n === 2 && r.worst.n === 3, JSON.stringify(r));
        assert.equal(C.chipStats([]), null);
        assert.equal(C.chipStats([{n: 1}]), null);
    });
    await check("0.8.11: main page Čipy card: chips at the top, under them errors Ø, best and worst", async () => {
        const p = page();
        await p.K.refresh(true);
        const h = p.el.innerHTML, card = h.slice(h.indexOf('href="#/cipy"'), h.indexOf('href="#/sit"'));
        const cs = C.chipStats(p.K.state.s.chips);
        assert.ok(cs && /class="sq top"/.test(card), "the card is anchored at the top");
        assert.ok(card.indexOf("ČIP 12") < card.indexOf("CHYBY Ø") && card.indexOf("CHYBY Ø") < card.indexOf("NEJLEPŠÍ") &&
            card.indexOf("NEJLEPŠÍ") < card.indexOf("NEJHORŠÍ"), "order: chips, Ø, best, worst");
        assert.ok(card.indexOf(C.fmt(cs.avg, 2) + " %") > 0 && card.indexOf("č. " + cs.best.n + " · ") > 0 && card.indexOf("č. " + cs.worst.n + " · " + C.fmt(cs.worst.err, 2) + " %") > 0, card);
        assert.deepEqual(bad(card), []);
    });
    await check("0.8.11/0.8.12: pool page – the pool's ping coloured with a tip; the Wi-Fi signal moved to the Wi-Fi card (0.8.12)", async () => {
        const p = page({dash: Object.assign({}, DASH, {ping: 31})}, "#/sit");
        await p.K.refresh(true);
        const h = p.el.innerHTML;
        assert.ok(/ODEZVA POOLU<\/h3><b style="color:#3ddc84">31<\/b><span>ms<\/span><\/div><\/div><\/div>/.test(h), "the ping, nothing under it");
        assert.ok(!/pwifi/.test(h));
    });
    await check("0.8.11: the day strip names a High or Standby night", async () => {
        for (const [m, word] of [["2", "VYSOKÝ"], ["3", "POHOTOVOST"]]) {
            const p = page({fan: FAN.replace("NMODE[0 22-7]", "NMODE[" + m + " 22-7]")});
            await p.K.refresh(true);
            assert.ok(new RegExp("NOC " + word + " 22–7").test(p.el.innerHTML), word);
        }
    });
    await check("ring: 100 accepted / 1 rejected is 99 % even when the API sends text (0.8.10)", async () => {
        const E = {rAcc: "přijato", rRej: "odmítnuto"};
        for (const [a, r] of [[100, 1], ["100", "1"]]) {
            const g = C.ring(a, r, "x", E);
            assert.ok(/>99[,.]0 %</.test(g), String([a, r]) + " " + g.match(/<text[^>]*>[^<]*/)[0]);
            assert.ok(/přijato 100</.test(g) && /odmítnuto 1</.test(g));
        }
        assert.ok(/>–</.test(C.ring("", undefined, "x", E)), "nothing yet");
    });

    await check("krok 231 (ADR-0097): every message of the plugin has its Czech text, the black box says it", () => {
        const dir = path.join(WEB, "..", "miner-plugin");
        const lit = /"SolarHash[^"\\]*(?:\\.[^"\\]*)*"(?:\s*"(?:\\.|[^"\\])*")*/g;
        const spec = /%%|%(?:\.\*|\.\d+|0\d)?l?[sduf]/g;
        const have = new Map(C.LOG_CS.map((r) => [r[0], r[1]]));
        let n = 0;
        for (const file of fs.readdirSync(dir).filter((x) => /^sh_.*\.c$/.test(x))) {
            for (const m of fs.readFileSync(path.join(dir, file), "utf8").match(lit) || []) {
                const fmt = m.match(/"(?:\\.|[^"\\])*"/g).map((x) => x.slice(1, -1)).join("");
                if (fmt === "SolarHash" || !/^SolarHash /.test(fmt)) continue;
                const key = fmt.slice(10);
                assert.ok(have.has(key), file + ": no Czech text for \"" + key + "\"");
                const args = (key.match(spec) || []).filter((x) => x !== "%%").length;
                const used = new Set((have.get(key).match(/\{\d+\}/g) || []));
                assert.equal(used.size, args, file + ": the values of \"" + key + "\"");
                const en = C.diaryEvent({kind: "msg", d: fmt}, C.TXT.en.sy.bb).text;
                assert.ok(!/[ěščřžýáíéúůďťňóĚŠČŘŽÝÁÍÉÚŮĎŤŇÓ]|degC|^SolarHash /.test(en) && en.charAt(0) === en.charAt(0).toUpperCase(), file + ": English of \"" + key + "\"");
                n++;
            }
        }
        assert.ok(n > 180, "read " + n + " messages");
        assert.equal(C.logText("SolarHash fan: used in work mode 2 – fixed 80 %, target 91 degC (not stored; a profile keeps it)"),
            "Ventilátor: POUŽÍT v režimu 2 – pevně 80 %, cíl 91 °C (neuloženo, platí do restartu nebo změny profilu)");
        assert.equal(C.logText("SolarHash fan: your APPLY setting (fixed 70 %, target 91 degC) is dropped, a profile is applied again – now automatic, default target"),
            "Ventilátor: vaše nastavení z POUŽÍT (pevně 70 %, cíl 91 °C) se zrušilo, protože se znovu použil profil – teď platí automatika, výchozí cíl");
        assert.equal(C.logText("SolarHash tune: factory behaviour back (boost off)"), "Ladění: zpátky tovární nastavení (Boost vypnut)");
        assert.equal(C.logText("SolarHash autotest: Boost 410 MHz / 3730 mV tried again 1 MHz lower"),
            "Použít: Boost 410 MHz / 3730 mV se zkouší znovu o 1 MHz níž");
        assert.equal(C.cmdWords("sh-fan", "use-80-91", true), "POUŽÍT pevně 80 %, cíl 91 °C");
        assert.equal(C.cmdWords("sh-tune", "slot-use-2", false), "use stored profile no. 2");
        const B = C.TXT.cs.sy.bb;
        assert.equal(C.diaryEvent({kind: "set", d: "ok sh-fan use-70-91"}, B).text, "Změna na přání: ventilátor: POUŽÍT pevně 70 %, cíl 91 °C");
        assert.equal(C.diaryEvent({kind: "chip", d: "chip 12 no nonce   restart 1/3"}, B).text,
            "Hlídač čipů restartoval čipy – čip 12 nepočítal (pokus 1 z 3)");
        assert.equal(C.diaryEvent({kind: "msg", d: "SolarHash chip tuning: started"}, B).text, "Ladění po čipech začalo");
        assert.equal(C.diaryEvent({kind: "msg", d: "SolarHash chip tuning: started"}, C.TXT.en.sy.bb).text, "Chip tuning: started");
    });

    await check("krok 232: the messages of Canaan's programs in the black box, in both languages", () => {
        assert.ok(C.CANAAN_CS.length > 450, "rules: " + C.CANAAN_CS.length);
        const spec = /%%|%(?:\.\*|\.\d+|0?\d+)?(?:ll|l|z|h)?[sduxXfg]/g;
        for (const [fmt, cz] of C.CANAAN_CS) {
            const line = "[OP] mm_miner: " + fmt.replace(/;/g, " ").replace(spec, (x) => x === "%%" ? "%" : "7");
            const got = C.canaan(line, true).text;
            assert.ok(got.startsWith("Řízení Nana: ") && !/\{\d\}/.test(got), fmt + " -> " + got);
            assert.equal(C.canaan(line, false).text, "Control: " + line.slice(15));
        }
        const B = C.TXT.cs.sy.bb;
        assert.deepEqual(C.diaryEvent({kind: "log", d: "[WARN] core_miner: cannot connect to pool 0 (pool.example:3333): Connection refused  retrying"}, B),
            {text: "Těžba: Nejde se připojit k poolu 0 (pool.example:3333): Connection refused; zkouší se znovu", col: "warn"});
        assert.equal(C.canaan("[OP] core_miner: API setting sh-fan accepted (code 0: ok)", true).text, "Těžba: Nastavení sh-fan: přijato (kód 0: v pořádku)");
        assert.equal(C.canaan("[INFO] asic_miner: board 0 asic 3: set PLL freq 462/462/462/462", true).text, "Čipy: Deska 0, čip 3: nastavena frekvence 462/462/462/462 MHz");
        assert.equal(C.canaan("[WARN] miner_web: REST /api/v1/solarhash refused: not logged in", true).text, "Stránka Nana: Požadavek /api/v1/solarhash odmítnut: nepřihlášeno");
        assert.equal(C.canaan("[INFO] miner_web: REST workmode requested from /api/v1/mode", true).text, "Stránka Nana: Povel ze stránky: workmode");
        assert.equal(C.canaan("[INFO] miner_web: web login", false).text, "Web page: web login");
        /* krok 241: the reads of an open page are gone, also from the records of 1.0.7 and 1.0.8 */
        const L = ["REST sh-sv2 requested from /api/v1/solarhash", "REST sh-tune requested from /api/v1/solarhash", "file sh-pool.json downloaded from the web page", "file sh-diary-12.csv downloaded from the web page",
            "REST workmode requested from /api/v1/mode", "file miner.log downloaded from the web page", "web login"].map((x, i) => "E;aa;" + (1798000000 + i) + ";" + (100 + i) + ";log;[INFO] miner_web: " + x);
        L.push("E;aa;1798000009;109;set;ok sh-tune boost-on");
        const dd = C.parseDiary([L.join("\n") + "\n"]);
        assert.deepEqual(dd.e.map(x => x.kind + x.d.replace(/^.*miner_web: /, " ")).sort(), ["log REST workmode requested from /api/v1/mode", "log file miner.log downloaded from the web page", "log web login", "setok sh-tune boost-on"]);
        assert.ok(C.dropReads(L.join("\n")).split("\n").length === 4 && C.dropReads("a\nb\n") === "a\nb\n", "the saved file too");
        assert.deepEqual(C.canaan("[ERR] mm_miner: something new 5", true), {text: "Řízení Nana (anglicky): something new 5", col: "bad"});
        assert.equal(C.canaan("=== avalon-miner start ===", true).text, "Nano (anglicky): === avalon-miner start ===");
    });

    await check("krok 242 (ADR-0103): messages to Signal – setup in three steps, the choice, the result", async () => {
        const NEW = "SIGNAL[off] TO[] EV[7f] END[1] LAST[- 0] NAME[]", SET = "SIGNAL[on] TO[222] EV[7e] END[1] LAST[ok 1796994000] NAME[Dilna]";
        assert.equal(C.parseSignal({STATUS: [{STATUS: "E", Msg: "unknown"}]}), null);
        const g = C.parseSignal({STATUS: [{STATUS: "I", Msg: SET}]});
        assert.deepEqual([g.on, g.to, g.ev.heat, g.ev.stop, g.ev.block, g.ev.err, g.end, g.last, g.at, g.name], [true, "222", false, true, true, false, true, "ok", 1796994000, "Dilna"]);
        assert.equal(C.parseSignal({STATUS: [{STATUS: "I", Msg: "SIGNAL[on] TO[222] EV[ff] END[0] LAST[no answer 5] NAME[]"}]}).last, "no answer");
        /* what the bot can answer */
        [["1234567", "1234567"], ["  abC123 ", "abC123"], ["API Activated for your phone number. Your APIKEY is 123456", "123456"], ["Your apikey is: 987654.", "987654"],
            ["API key = 55512", "55512"], ["You can now send messages using the API.\nhttps://signal.callmebot.com/signal/send.php?phone=+420777111222&apikey=445566&text=This+is+a+test", "445566"],
            ["hello", ""], ["", ""], ["Your apikey is", ""], ["I allow callmebot to send me messages", ""]].forEach(x => assert.equal(C.sigKey(x[0]), x[1], x[0]));
        [["+420 777 111 222", "+420777111222"], ["00420777111222", "+420777111222"], ["+44 (7700) 900-123", "+447700900123"], ["777111222", ""], ["+420", ""], ["abc", ""],
            ["25A7D32B-0c51-44d8-b11b-c5bc73294abc", "25a7d32b-0c51-44d8-b11b-c5bc73294abc"]].forEach(x => assert.equal(C.sigTo(x[0]), x[1], x[0]));
        assert.equal(C.sigToIn("send.php?phone=+420777111222&apikey=1"), "+420777111222");
        assert.equal(C.sigToIn("send.php?phone=25a7d32b-0c51-44d8-b11b-c5bc73294abc&apikey=1"), "25a7d32b-0c51-44d8-b11b-c5bc73294abc");
        assert.equal(C.sigToIn("Your apikey is 123456. Use 25A7D32B-0c51-44d8-b11b-c5bc73294abc instead of the phone."), "25a7d32b-0c51-44d8-b11b-c5bc73294abc", "krok 244: the code of the account anywhere");
        assert.equal(C.sigToIn("Your apikey is 123456"), "");
        assert.equal(C.sigName(" Dílna č. 1 <b> "), "Dilna c. 1 b");
        /* an older firmware: nothing */
        const old = page({}, "#/system"); await old.K.refresh(true);
        assert.ok(!/SIGNAL/.test(old.el.innerHTML));
        /* not set yet */
        const p = page({signal: NEW}, "#/system"); await p.K.refresh(true);
        assert.ok(/NENASTAVENO/.test(p.el.innerHTML) && /data-a="sg-edit"[^>]*>NASTAVIT</.test(p.el.innerHTML) && !/Naskenujte/.test(p.el.innerHTML), "krok 245: closed, a button opens it");
        assert.ok(p.el.innerHTML.indexOf("NAPIŠTE NÁM") > 0 && p.el.innerHTML.indexOf("NAPIŠTE NÁM") < p.el.innerHTML.indexOf("ZPRÁVY NA SIGNAL"), "under the e-mail");
        await p.K.act("sg-edit");
        const h = p.el.innerHTML;
        assert.ok(/1\. Naskenujte/.test(h) && /2\. Pošlete/.test(h) && /3\. Vložte/.test(h) && /<svg[^>]*aria-label="QR"/.test(h) && /I allow callmebot to send me messages/.test(h), "three steps");
        assert.ok(/href="https:\/\/signal\.me\/#p\/\+34644527488"/.test(h) && /\+34 644 52 74 88/.test(h) && !bad(h).length);
        const inp = (q, k, t, n) => { q.inputs["shc-gk"] = {value: k}; q.inputs["shc-gt"] = {value: t}; q.inputs["shc-gn"] = {value: n}; };
        inp(p, "ahoj", "+420777111222", ""); await p.K.act("sg-save");
        assert.ok(/není klíč/.test(p.el.innerHTML) && !p.n.writes().length, "no key: said, nothing sent");
        inp(p, "Your APIKEY is 123456", "777111222", ""); await p.K.act("sg-save");
        assert.ok(/i s předvolbou, třeba/.test(p.el.innerHTML) && !p.n.writes().length, "no country code");
        inp(p, "Your APIKEY is 123456", "+420 777 111 222", "Dílna"); await p.K.act("sg-save");
        const hex = x => Buffer.from(x).toString("hex");
        assert.deepEqual(shw(p).filter(x => /sh-signal/.test(x)), ["sh-signal set-cs-" + hex("+420777111222") + "-" + hex("123456") + "-" + hex("Dilna")]);
        /* the number from the pasted link, in English */
        const e = page({signal: NEW}, "#/system"); e.K.state.lang = "en"; await e.K.refresh(true); await e.K.act("sg-edit");
        assert.ok(/Scan the code/.test(e.el.innerHTML) && !bad(e.el.innerHTML).length);
        inp(e, "https://signal.callmebot.com/signal/send.php?phone=+447700900123&apikey=445566&text=x", "", ""); await e.K.act("sg-save");
        assert.deepEqual(shw(e).filter(x => /sh-signal/.test(x)), ["sh-signal set-en-" + hex("+447700900123") + "-" + hex("445566") + "-"]);
        /* krok 244: the number hidden in Signal – the code, the number never typed */
        const u = page({signal: NEW}, "#/system"); await u.K.refresh(true); await u.K.act("sg-edit");
        assert.ok(/nechte v Signalu skryté/.test(u.el.innerHTML));
        inp(u, "Your APIKEY is 123456 and your ID is 25a7d32b-0c51-44d8-b11b-c5bc73294abc", "", ""); await u.K.act("sg-save");
        assert.deepEqual(shw(u).filter(x => /sh-signal/.test(x)), ["sh-signal set-cs-" + hex("25a7d32b-0c51-44d8-b11b-c5bc73294abc") + "-" + hex("123456") + "-"]);
        /* set: the choice */
        const q = page({signal: SET, now: () => new Date(1796994000000 + 60000)}, "#/system"); await q.K.refresh(true);
        assert.ok(!/sg-heat-/.test(q.el.innerHTML)); await q.K.act("sg-pick");
        const s = q.el.innerHTML;
        assert.ok(/končí na 222/.test(s) && /Poslední zpráva odešla v \d\d:\d\d\./.test(s) && !/Naskenujte/.test(s) && !bad(s).length);
        assert.ok(/class="b on" data-a="sg-heat-off"/.test(s) && /class="b on" data-a="sg-pool-on"/.test(s) && /class="b on" data-a="sg-err-off"/.test(s) && /class="b on" data-a="sg-end-on"/.test(s));
        for (const k of C.SIG.concat("end")) for (const v of ["on", "off"]) await q.K.act("sg-" + k + "-" + v);
        await q.K.act("sg-off"); await q.K.act("sg-on");
        assert.deepEqual(shw(q).filter(x => /sh-signal/.test(x)), [].concat(...C.SIG.concat("end").map(k => ["sh-signal " + k + "-on", "sh-signal " + k + "-off"]), ["sh-signal off", "sh-signal on"]));
        await q.K.act("sg-del");
        assert.ok(/Opravdu smazat/.test(q.el.innerHTML) && !shw(q).some(x => /signal del/.test(x)), "asked first");
        await q.K.act("sg-del");
        assert.equal(shw(q).slice(-1)[0], "sh-signal del");
        await q.K.act("sg-edit");
        assert.ok(/Naskenujte/.test(q.el.innerHTML) && /data-a="sg-back"/.test(q.el.innerHTML) && /zůstane uložené/.test(q.el.innerHTML));
        inp(q, "", "", "Sklep"); await q.K.act("sg-save");
        assert.equal(shw(q).slice(-1)[0], "sh-signal set-cs---" + hex("Sklep"), "only the name");
        assert.ok(/data-a="sg-heat-on"/.test(q.el.innerHTML), "after the setup the choice is open");
        /* the message once, where the click was */
        const twice = x => (x.match(/class="msg/g) || []).length;
        inp(p, "ahoj", "", ""); await p.K.act("sg-save"); assert.equal(twice(p.el.innerHTML), 1);
        /* the main page: the state */
        for (const [m, w] of [[NEW, "NENASTAVENO"], [SET, "ZAPNUTO"], [SET.replace("[on]", "[off]"), "VYPNUTO"], [SET.replace("ok 1", "refused 1"), "NEODCHÁZEJÍ"], [SET.replace("ok 1", "wait 1"), "ZAPNUTO"]]) {
            const y = page({signal: m}, ""); await y.K.refresh(true);
            const tile = y.el.innerHTML.slice(y.el.innerHTML.indexOf('href="#/system"'));
            assert.ok(new RegExp("Zprávy na Signal</span><b[^>]*>" + w + "<").test(tile), w);
        }
        assert.ok(!/Zprávy na Signal/.test(await (async () => { const y = page({}, ""); await y.K.refresh(true); return y.el.innerHTML; })()), "an older firmware: no line");
        const al = page({signal: SET}, "#/vystrahy"); await al.K.refresh(true); assert.ok(!/SIGNAL/.test(al.el.innerHTML), "not among the alerts any more");
        /* the test and its result */
        let n = 0;
        const w = page({signal: SET, signalNow: () => SET.replace("ok 1796994000", n++ < 3 ? "wait 0" : "refused 1796994000"), now: () => new Date(1796994000000 + 60000)}, "#/system");
        await w.K.refresh(true); await w.K.act("sg-test"); await settle();
        for (let i = 0; i < 20; i++) await settle();
        assert.equal(shw(w).slice(-1)[0], "sh-signal test");
        assert.ok(/CallMeBot zprávu odmítl/.test(w.el.innerHTML) && w.K.state.sigN === 0 && !w.K.state.sigEnd, "read until the result is known");
        const v = page({signal: SET.replace("ok 1796994000", "wait 0"), now: () => new Date(1796994000000)}, "#/system");
        await v.K.refresh(true); v.K.state.sigEnd = 1796994000000 + 30000; await v.K.refresh(true);
        assert.ok(/Posílám zprávu na Signal, nejdéle 0:30/.test(v.el.innerHTML), "counts down");
        for (const [x, t] of [["connect", /nedostalo na internet/], ["dns", /nedostalo na internet/], ["tls verify", /spojení s CallMeBot se nepovedlo/], ["no answer", /mohla přijít/], ["busy", /přetížený/], ["-", /Zatím se nic/]]) {
            const y = page({signal: SET.replace("ok 1796994000", x + " 1796994000")}, "#/system"); await y.K.refresh(true);
            assert.ok(t.test(y.el.innerHTML), x);
        }
        assert.equal(C.logText("SolarHash signal: message not sent (refused)"), "Signal: zpráva neodeslána (odmítnuto)");
        assert.equal(C.logText("SolarHash signal: message not sent (tls verify)"), "Signal: zpráva neodeslána (neověřený certifikát)");
        assert.equal(C.logText("SolarHash signal: message sent"), "Signal: zpráva odeslána");
    });

    console.log((fails ? "test_sh_cockpit: " + fails + " FAIL" : "test_sh_cockpit: 0 FAIL") + " (" + oks + " ok)");
    process.exit(fails ? 1 : 0);
})();
