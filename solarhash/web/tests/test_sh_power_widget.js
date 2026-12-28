// SPDX-License-Identifier: Elastic-2.0
// SolarHash firmware for the Avalon Nano 3S – tests of web/sh-power.js (power widget).
// Copyright (c) 2026, Libor Šaněk / SolarHash.
// CZ: Test panelu Výkon: přepínání, noc, Boost, Světlo, hlídač čipů, stránky.
//
// 1. pure functions (state, commands, parsers)
// 2. the widget against a stub Nano: switching, standby, night power, a stalled write
// 3. the pages: only the chip page loads it (0.7.2, Libor 3. 12.), the main page keeps the look
"use strict";
const fs = require("fs");
const path = require("path");
const assert = require("assert");

const P = require(path.join(__dirname, "..", "sh-power.js"));
const DASH = fs.readFileSync(path.join(__dirname, "..", "..", "..", "apps", "miner-web", "assets", "dashboard.html"), "utf8");
const CHIPS = fs.readFileSync(path.join(__dirname, "..", "sh-chips.html"), "utf8");
let fails = 0, oks = 0;
async function check(name, fn) {
    try { await fn(); oks++; console.log("  ok: " + name); }
    catch (e) { fails++; console.log("  FAIL: " + name + "\n        " + e.message); }
}

(async () => {
    console.log("== pure functions");
    const t = {profile: {mode: 2, volt: 3756, freq: 422}, boost: true};
    await check("powerState", () => {
        assert.equal(P.powerState({workmode: 2, softoff: 0}, t), "boost");
        assert.equal(P.powerState({workmode: 2, softoff: 0}, Object.assign({}, t, {boost: false})), "high");
        assert.equal(P.powerState({workmode: 2, softoff: 0}, null), "high");
        assert.equal(P.powerState({workmode: 1, softoff: 0}, t), "mid");
        assert.equal(P.powerState({workmode: 0, softoff: 0}, t), "low");
        assert.equal(P.powerState({workmode: 2, softoff: 4}, t), "standby");
        assert.equal(P.powerState({workmode: 2, softoff: 3}, t), "stopped");
    });
    await check("powerCommands: order softon -> boost -> workmode; nothing for the running mode", () => {
        const s = l => l.map(c => c.body.parameter === "now" ? c.body.command : c.body.parameter);
        assert.deepEqual(s(P.powerCommands("standby", t, "boost", false)), ["softon", "boost-on", "2"]);
        assert.deepEqual(s(P.powerCommands("boost", t, "high", true)), ["boost-off"]);
        assert.deepEqual(s(P.powerCommands("boost", t, "mid", true)), ["1"]);
        assert.deepEqual(s(P.powerCommands("mid", t, "standby", false)), ["softoff"]);
        assert.deepEqual(s(P.powerCommands("boost", t, "boost", true)), []);
        assert.deepEqual(s(P.powerCommands("boost", t, "boost", false)), ["boost-on"], "suspended Boost is re-armed");
        assert.deepEqual(s(P.powerCommands("stopped", t, "low", false)), ["softon", "0"]);
        assert.deepEqual(s(P.powerCommands("high", null, "high", false)), []);
    });
    await check("parsers", () => {
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[mode 2 volt 3756 freq 422 off] BOOST[off]"}]}),
            {profile: {mode: 2, volt: 3756, freq: 422, unguarded: false, slot: 0}, boost: false, boostKnown: true, auto: null, chips: null, low: null}); /* 0.8.12: unguarded (ADR-0041) */
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[run 3/16]"}]}).auto, {state: "run", i: 3, n: 16});
        /* 0.8.5: a search running, the read without PROFILE (whole parts, 111 characters) */
        const job = P.parseTune({STATUS: [{STATUS: "I", Msg: "BOOST[on] AUTO[run 7] ETA[3600] PH[measure] AT[432 3782 90] STEP[3782 7] WIN[0] LOW[0 ramp]"}]});
        assert.ok(job && job.profile === null && job.boost === true && job.auto.state === "run" && job.auto.i === 7 && job.low.state === "ramp");
        assert.equal(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[mode 2 volt 3730 freq 426 n12 t s3] BOOST[on]"}]}).profile.freq, 426);
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[run 7] ETA[3600] PH[check] AT[432 3782 90] RAIL[3808] STEP[3782 7] WIN[0]"}]}).auto,
            {state: "run", i: 7, eta: 3600, ph: "check", at: {f: 432, v: 3782, fan: 90}, step: {to: 3782, s: 7}, win: 0}, "0.7.2 line");
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[use] AT[432 3808 85] RAIL[3756] STEP[3782 4] WIN[0]"}]}).auto,
            {state: "use", at: {f: 432, v: 3808, fan: 85}, step: {to: 3782, s: 4}, win: 0}, "0.7.2 use");
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle]"}]}).auto, {state: "idle"});
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle] CHIPS[ok]"}]}).chips, {state: "ok"});
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle] CHIPS[restart 2 chip 12]"}]}).chips,
            {state: "restart", n: 2, chip: 12});
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle] CHIPS[gave-up chip 0]"}]}).chips,
            {state: "gave-up", chip: 0});
        assert.equal(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle]"}]}).chips, null, "0.7.1 firmware");
        assert.equal(P.parseBoost("{\"state\":\"done\",\"points\":[]}").state, "done");
        assert.equal(P.parseBoost("{\"state\":\"done\",\"points\":[]}").old, true, "a file without v 4: old");
        assert.equal(P.parseBoost("{\"v\":2,\"state\":\"done\",\"best\":{\"f\":432},\"points\":[]}").old, true,
            "0.7.2 counted differently from the main page: old");
        assert.equal(P.parseBoost("{\"v\":2,\"state\":\"done\",\"best\":{\"f\":432},\"points\":[]}").best, null);
        assert.equal(P.parseBoost("{\"v\":3,\"state\":\"done\",\"best\":{\"f\":466},\"points\":[]}").old, true,
            "0.7.3-0.7.5 ranked by GHSspd (4. 12.: 466 MHz with 20 % fewer verified hashes): old");
        assert.equal(P.parseBoost("{\"v\":4,\"state\":\"done\",\"best\":null,\"points\":[]}").old, false);
        assert.equal(P.useArg({f: 432, v: 3808, fan: 85}), "432-3808-85");
        assert.equal(P.useArg({f: 432, v: 3808}), "432-3808");
        assert.equal(P.parseBoost("nonsense"), null);
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on]"}]}).profile, null);
        assert.equal(P.parseTune({STATUS: [{STATUS: "E", Msg: "Unknown option: sh-tune"}]}), null);
        assert.deepEqual(P.parseNight({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:95] NIGHT[35 22-7] NMODE[1 22-7] RANGE[70-105] DUTY[25-100]"}]}),
            {mode: 1, from: 22, to: 7, known: true});
        assert.deepEqual(P.parseNight({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:95] NIGHT[35 21-6] NMODE[off 1-5] RANGE[70-105]"}]}),
            {mode: -1, from: 1, to: 5, known: true}, "0.6.2: own hours, not the fan's");
        assert.deepEqual(P.parseNight({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:95] NIGHT[35 21-6] NMODE[off] RANGE[70-105]"}]}),
            {mode: -1, from: 22, to: 7, known: true}, "0.6.1 reply without hours");
        assert.equal(P.nightArg(-1, 22, 7), "off");
        assert.equal(P.nightArg(1, 23, 6), "1-23-6");
        assert.equal(P.parseNight({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:95] NIGHT[off] RANGE[70-105]"}]}).known, false, "0.6.0 firmware: no night power");
        assert.equal(P.inWindow(23, 22, 7) && P.inWindow(6, 22, 7) && !P.inWindow(7, 22, 7) && P.inWindow(2, 1, 5), true);
    });

    console.log("== widget against a stub Nano");
    const nano = {wm: 2, soft: 0, boost: "on", nmode: "off", sent: [], stall: 0};
    const resp = (status, body) => Promise.resolve({status, ok: status < 300, json: () => Promise.resolve(body),
        text: () => Promise.resolve(typeof body === "string" ? body : JSON.stringify(body))});
    nano.auto = "idle";
    nano.led = {mode: 0, user: "1-100-50-0-0-255"}; /* Libor's Nano 26. 11.: steady blue */
    const OLD_FILE = {state: "aborted", when: "28.11. 13:41", i: 12, n: 16, eta_s: 0, fan: 90, points: [
        {f: 422, v: 3764, w: 141.3, ths: 6.70, jth: 21.09, t: 90, e: 2.8, c: 4}]};
    /* 0.7.6 ("v":4): ths verified nonces, spd GHSspd (main page), fr real MHz, ew the worst judged chip */
    const BEST_CHIPS = [[640, 1.1, 88, 315, 477], [631, 1.38, 89, 315, 477], [645, 1.57, 90, 315, 477], [612, 2.82, 90, 315, 476],
        [640, 1.94, 91, 316, 477], [600, 0.84, 88, 315, 477], [655, 1.32, 89, 315, 478], [633, 1.55, 90, 315, 477],
        [641, 1.26, 90, 315, 477], [520, 1.72, 91, 315, 477], [622, 2.07, 90, 315, 477], [612, 1.33, 89, 315, 477]];
    const PT = {w: 148.8, ths: 7.451, eths: 7.451, spd: 6.855, nv: 1, fr: 477, jth: 19.97, t: 91, ta: 90, e: 1.58, ew: 2.07, c: 11,
        weak: [{c: 4, e: 2.8}], chips: BEST_CHIPS};
    const BEST = Object.assign({f: 438, v: 3808, fan: 85, n: 2}, PT);
    const NEW_FILE = {v: 4, state: "done", why: "ok", when: "4.12. 14:05", i: 40, eta_s: 0, ph: "-", now: {f: 438, v: 3808, fan: 85}, start: 3704,
        best: BEST, points: [
            {f: 456, v: 3704, fan: 90, w: 148.6, ths: 5.72, eths: 5.72, spd: 6.73, nv: 1, fr: 498, jth: 25.98, t: 91, ta: 91, e: 15, ew: 15, c: 3, k: "measure", ok: 0, why: "errors", weak: []},
            {f: 434, v: 3808, fan: 90, w: 148.9, ths: 7.38, eths: 7.38, spd: 6.86, nv: 0, fr: 478, jth: 20.18, t: 92, ta: 91, e: 0.97, ew: 0.8, c: 2, k: "measure", ok: 1, why: "kept", weak: [{c: 4, e: 2.8}]},
            Object.assign({f: 438, v: 3808, fan: 85, k: "measure", ok: 1, why: "kept"}, PT),
            Object.assign({f: 438, v: 3808, fan: 85, k: "final", ok: 1, why: "kept"}, PT),
            Object.assign({f: 422, v: 3808, fan: 85, k: "down", ok: 0, why: "lost"}, PT)]};
    nano.boostFile = NEW_FILE;
    const ok = () => resp(200, {STATUS: [{STATUS: "S", Msg: "ASC 0 set OK"}]});
    const fetch = (url, opt) => {
        if (url === "/runlog") return opt.body === "sh-boost.json" ? resp(200, nano.boostFile) :
            opt.body === "sh-chiptune.json" && nano.ct ? resp(200, nano.ct) :
            opt.body === "sh-profiles.json" && nano.profiles ? resp(200, nano.profiles) :
            opt.body === "sh-learn.json" && nano.learn ? resp(200, nano.learn) :
            opt.body === "sh-lic.json" && nano.lic ? resp(200, nano.lic.file) :
            opt.body === "sh-source.json" && nano.source ? resp(200, nano.source) : resp(404, "Not found");
        const b = opt && opt.body ? JSON.parse(opt.body) : {};
        if (url.indexOf("estats") >= 0)
            return resp(200, {STATS: [{MMID0Summary: {Hashinfo: {WORKMODE: nano.wm},
                Sysinfo: {SoftOFF: nano.soft, PS: [0, 0, 27400, 5, 0, nano.boost === "on" && nano.wm === 2 && !nano.soft ? 3756 : 3632, 140],
                    LED: nano.led.mode + "-" + (nano.led.mode ? 0 : nano.led.user.split("-")[0]), LEDUser: nano.led.user}}}]});
        if (url === "/api/v1/led") {
            nano.sent.push(b.command + " " + b.parameter);
            if (b.command === "ledmode") { nano.led.mode = +b.parameter; return ok(); }
            if (b.command === "ledset") {
                if (nano.led.mode) return resp(200, {STATUS: [{STATUS: "I", Msg: "not in (day)mode now"}]});
                nano.led.user = b.parameter; return resp(200, {STATUS: [{STATUS: "I", Msg: "led set ok"}]});
            }
            if (b.command === "nightlamp")
                return nano.led.mode ? resp(200, {STATUS: [{STATUS: "I", Msg: "success set:" + b.parameter.replace("-", " ")}]}) :
                    resp(200, {STATUS: [{STATUS: "E", Msg: "not in (dark)mode now"}]});
        }
        if (nano.stall > 0 && opt && opt.method === "POST" && b.parameter) { nano.stall--; return Promise.reject(new Error("The operation was aborted")); }
        /* 4. 12.: a request of one exact length never reached the Nano (the page gave up after 8 s) */
        if (nano.stallLen && opt && opt.method === "POST" && opt.body.length === nano.stallLen) { nano.stallHits++; return Promise.reject(new Error("The operation was aborted")); }
        if (url === "/api/v1/mode") { nano.sent.push("workmode-" + b.parameter); nano.wm = +b.parameter; return ok(); }
        if (url === "/api/v1/system") { nano.sent.push(b.command); nano.soft = b.command === "softoff" ? 4 : 0; return ok(); }
        if (b.command === "sh-lic") { /* 0.8.32 (ADR-0054): without nano.lic an older firmware */
            if (!nano.lic) return resp(200, {STATUS: [{STATUS: "E", Msg: "Unknown option: sh-lic"}]});
            if (b.parameter) {
                nano.sent.push("lic " + b.parameter);
                /* paid already: the firmware only fetches the license, the state stays */
                if (nano.lic.state !== "temp" && nano.lic.state !== "owed")
                    nano.lic.state = b.parameter === "cancel" ? "idle" : "asking";
                return ok();
            }
            return resp(200, {STATUS: [{STATUS: "I", Msg: "LIC[" + (nano.lic.on ? "on" : "off") + "] STATE[" + nano.lic.state + "] MIN[5000]" + (nano.lic.id ? " ID[" + nano.lic.id + "]" : "")}]});
        }
        if (b.command === "sh-tune") {
            if (b.parameter) {
                nano.sent.push(b.parameter);
                if (/^boost-/.test(b.parameter)) nano.boost = b.parameter === "boost-on" ? "on" : "off";
                if (b.parameter === "autotest-start") nano.auto = nano.autoNext || "run 0/16";
                if (b.parameter === "autotest-stop") nano.auto = "idle";
                if (/^chiptune-start(-\d+)?$/.test(b.parameter)) nano.auto = "chip";
                const u = /^use-(\d+)-(\d+)(?:-(\d+))?$/.exec(b.parameter);
                if (u) { nano.prof = [u[1], u[2]]; nano.boost = "on"; if (u[3]) nano.fan2 = +u[3]; }
                const d = /^pt-drop-(\d+)-(\d+)-(\d+)$/.exec(b.parameter); /* 0.8.11 */
                if (d) {
                    nano.boostFile = Object.assign({}, nano.boostFile, {points: nano.boostFile.points.filter(function (q) {
                        return !(q.f === +d[1] && q.v === +d[2] && q.fan === +d[3]);
                    })});
                }
                return ok();
            }
            const pr = nano.prof || ["422", "3756"];
            return resp(200, {STATUS: [{STATUS: "I", Msg: `PROFILE[mode 2 volt ${pr[1]} freq ${pr[0]} off] BOOST[${nano.boost}] AUTO[${nano.auto}]`}]});
        }
        if (b.command === "sh-health") { /* 0.7.3 (ADR-0021) */
            if (b.parameter) { nano.sent.push("health-" + b.parameter); nano.health = null; return ok(); }
            return resp(200, {STATUS: [{STATUS: "I", Msg: nano.health ||
                " HEALTH[start 0/0 unclean 0/0 chip 0/0 gave 0/0 wifi 0/0 boot 0/0 safety 0/0]"}]});
        }
        if (b.command === "sh-fan") {
            if (b.parameter) { nano.sent.push(b.parameter); nano.nmode = b.parameter.slice(10); return ok(); }
            const p = nano.nmode.split("-"), nm = p[0] === "off" ? "off 22-7" : p[0] + " " + p[1] + "-" + p[2];
            return resp(200, {STATUS: [{STATUS: "I", Msg: `FIXED[auto] TARGET[0:def 1:def 2:${nano.fan2 || 95}] NIGHT[35 22-7] NMODE[${nm}] RANGE[70-105] DUTY[25-100]`}]});
        }
        return resp(404, {});
    };
    const el = {className: "", innerHTML: "", addEventListener() {}};
    let hour = 12;
    const w = P.mount(el, {fetch, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; },
        now: () => ({getHours: () => hour})});
    await w.refresh();
    const on = k => new RegExp(`data-k="${k}" class="on"`).test(el.innerHTML);
    await check("starts: 5 buttons, Boost (profile) on, night select, profile in the hint", () => {
        assert.equal((el.innerHTML.match(/<button type="button" data-k=/g) || []).length, 5);
        assert(on("boost"), el.innerHTML.slice(0, 400));
        assert(/Teď: Boost \(váš profil\)/.test(el.innerHTML));
        assert(/<select id="shp-nm">/.test(el.innerHTML) && /Noční režim/.test(el.innerHTML), "night mode select");
        assert(/<select id="shp-nf">[\s\S]*<option value="22" selected>22:00/.test(el.innerHTML), "from 22:00");
        assert(/<select id="shp-nt">[\s\S]*<option value="7" selected>07:00/.test(el.innerHTML), "until 07:00");
        assert(/Nezávisí na ventilátoru/.test(el.innerHTML));
        assert(/422 MHz \/ 3756 mV/.test(el.innerHTML) && !/NaN|undefined/.test(el.innerHTML));
    });
    await w.set("high");
    await check("High: boost-off only, then High shown", () => { assert.deepEqual(nano.sent, ["boost-off"]); assert(on("high")); assert(/Nano přijalo/.test(el.innerHTML)); });
    nano.sent.length = 0;
    await w.set("mid");
    await check("Mid: workmode 1", () => { assert.deepEqual(nano.sent, ["workmode-1"]); assert(on("mid")); });
    nano.sent.length = 0;
    await w.set("standby");
    await check("Standby: Canaan softoff, shown as not mining", () => { assert.deepEqual(nano.sent, ["softoff"]); assert(/Pohotovost \(netěží, v síti\)/.test(el.innerHTML)); });
    nano.sent.length = 0;
    nano.stall = 2;
    await w.set("boost");
    await check("Boost from standby with two stalled writes: repeated, softon, boost-on, workmode 2", () => {
        assert.deepEqual(nano.sent, ["softon", "boost-on", "workmode-2"]);
        assert(on("boost"));
    });
    nano.sent.length = 0;
    nano.stallLen = JSON.stringify({command: "sh-tune", parameter: "boost-off"}).length;
    nano.stallHits = 0;
    await w.set("high");
    await check("krok 97: a 45-byte write goes out 46 B at once – no stall, no retry (ADR-0022)", () => {
        assert.equal(nano.stallLen, 45, "boost-off is 45 B like the writes that hung on 4. 12.");
        assert.equal(nano.stallHits, 0);
        assert.deepEqual(nano.sent, ["boost-off"]);
        assert(on("high"));
    });
    nano.stallLen = 0;
    await w.set("boost");
    nano.sent.length = 0;
    await w.setNight(1, 23, 6);
    await check("night mode Mid 23-6: sh-fan nightmode-1-23-6, form shows it", () => {
        assert.deepEqual(nano.sent, ["nightmode-1-23-6"]);
        assert(/<option value="1" selected>Střední</.test(el.innerHTML));
        assert(/<select id="shp-nf">[\s\S]*<option value="23" selected>/.test(el.innerHTML));
    });
    await check("0.8.11: the night mode offers Úsporný, Střední, Vysoký and Pohotovost in firmware order", () => {
        const sel = el.innerHTML.slice(el.innerHTML.indexOf('<select id="shp-nm">'));
        assert(/<option value="-1">vypnutý<\/option><option value="0">Úsporný<\/option><option value="1" selected>Střední<\/option><option value="2">Vysoký<\/option><option value="3">Pohotovost<\/option><\/select>/.test(sel), sel.slice(0, 400));
    });
    nano.sent.length = 0;
    await w.setNight(3, 1, 5);
    await check("0.8.11: Pohotovost 1-5: sh-fan nightmode-3-1-5, shown selected", () => {
        assert.deepEqual(nano.sent, ["nightmode-3-1-5"]);
        assert(/<option value="3" selected>Pohotovost</.test(el.innerHTML));
    });
    await w.setNight(1, 23, 6);
    nano.sent.length = 0;
    await w.setNight(0, 5, 5);
    await check("an empty window is not sent", () => assert.deepEqual(nano.sent, []));
    hour = 23;
    w.render();
    await check("at 23 h the line says night power until 6", () => assert(/noční výkon: Střední do 6:00, pak zpět/.test(el.innerHTML)));

    {
        // 0.6.3: on the chip page the widget is fed – it must not read estats or sh-fan itself
        const seen = [];
        const fed = P.mount({className: "", innerHTML: "", addEventListener() {}}, {fed: true,
            fetch: (url, opt) => { seen.push(url.indexOf("estats") >= 0 ? "estats" : url === "/runlog" ? "runlog" : JSON.parse(opt.body).command); return fetch(url, opt); },
            setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
        await new Promise(r => setImmediate(r)); await new Promise(r => setImmediate(r));
        fed.feed({STATS: [{MMID0Summary: {Hashinfo: {WORKMODE: 1}, Sysinfo: {SoftOFF: 0, PS: [0, 0, 0, 0, 0, 3446, 93]}}}]});
        fed.feedFan({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:95] NIGHT[off] NMODE[1 22-7]"}]});
        await check("fed widget (chip page): only sh-tune and the Boost and tuning files of its own, state from the page", () => {
            /* runlog: sh-boost.json, sh-chiptune.json, sh-profiles.json, after sh-health sh-source.json */
            assert.deepEqual(seen.map(x => x || "runlog"), ["sh-tune", "runlog", "runlog", "runlog", "sh-lic", "sh-health", "runlog"]);
            assert.equal(fed.state.est.workmode, 1);
            assert.equal(fed.state.night.mode, 1);
        });
    }
    console.log("== 0.8.32 paid mode (ADR-0054)");
    {
        const PR = "lnbc50u1p" + "qpzry9x8gf2tvdw0s3jn54khce6mua7l".repeat(9);
        const tick = () => new Promise(r => setImmediate(r));
        const timers = [], inputs = {"shp-lamount": {value: "5000"}};
        const told = [];
        const el3 = {className: "", innerHTML: "", addEventListener() {}};
        nano.wm = 2; nano.soft = 0; nano.auto = null; nano.sent.length = 0;
        nano.lic = {on: false, state: "idle", id: "1a2b3c4d", file: {v: 1, unlocked: false, state: "idle", min: 5000, sats: 0, left: 0, err: "", pr: ""}};
        const w3 = P.mount(el3, {fetch, autoRefreshMs: 0, only: "chiptune", fed: true,
            document: null, setTimeout: (fn, ms) => { if (ms === 3000) timers.push(fn); else if (ms < 1000) setImmediate(fn); return 0; },
            onLic: u => told.push(u), now: () => ({getHours: () => 12})});
        for (let i = 0; i < 30; i++) await tick();
        await check("locked: no start of the chip tuning, the price text and the pay button", () => {
            const h = el3.innerHTML;
            assert(!/id="shp-cstart"/.test(h), h);
            assert(/Placená verze se odemkne příspěvkem od 5 000 sats\. Kolik přidáte navíc, je dobrovolné a jde to na další vylepšování firmwaru\. Děkujeme\./.test(h), h);
            assert(/id="shp-lpay"/.test(h) && /value="5000"/.test(h));
            assert(/Kód tohoto Nana \(uveďte ho při reklamaci\): 1a2b3c4d/.test(h), h);
            assert.deepEqual(told, [false]);
        });
        await check("under 5 000 sats nothing is sent", async () => {
            await w3.licBuy("4999");
            assert.deepEqual(nano.sent, []);
            assert(/Nejméně 5 000 sats\./.test(el3.innerHTML));
        });
        await check("pay: buy-<sats> goes to the Nano; asking, then the QR code of the invoice", async () => {
            w3.licBuy("21000");
            for (let i = 0; i < 30; i++) await tick();
            assert.deepEqual(nano.sent, ["lic buy-21000"]);
            assert(/Nano se spojuje se serverem/.test(el3.innerHTML), el3.innerHTML);
            nano.lic.state = "wait";
            nano.lic.file = {v: 1, unlocked: false, state: "wait", min: 5000, sats: 21000, left: 3590, err: "", pr: PR};
            timers.shift()();
            for (let i = 0; i < 30; i++) await tick();
            const h = el3.innerHTML;
            assert(h.indexOf(P.qrSvg(PR.toUpperCase())) >= 0, "the QR code");
            assert(h.indexOf("href=\"lightning:" + PR + "\"") >= 0 && />" *zaplaťte 21 000 sats|zaplaťte 21 000 sats/.test(h), h.slice(0, 600));
            assert(/id="shp-lcancel"/.test(h) && /id="shp-lcopy"/.test(h) && /Faktura platí ještě/.test(h));
            assert.equal(timers.length, 1, "asks again");
        });
        await check("paid: the panel goes, the start of the tuning comes back", async () => {
            nano.lic.on = true; nano.lic.state = "paid";
            timers.shift()();
            for (let i = 0; i < 30; i++) await tick();
            assert(/id="shp-cstart"/.test(el3.innerHTML) && !/id="shp-lpay"/.test(el3.innerHTML), el3.innerHTML);
            assert(/Placený režim je odemčený/.test(el3.innerHTML));
            assert(/Kód tohoto Nana[^<]*1a2b3c4d/.test(el3.innerHTML), el3.innerHTML);
            assert.deepEqual(told, [false, true]);
            assert.equal(timers.length, 0, "no more asking");
        });
        await check("solarhash.cz away: said so, nothing to pay (Libor 22. 12.)", () => {
            w3.state.lic = {unlocked: false, state: "error", err: "server", min: 5000};
            w3.render();
            const h = el3.innerHTML;
            assert(/solarhash\.cz teď neodpovídá/.test(h) && /Nic neplaťte/.test(h) && !/shp-qr/.test(h), h);
            assert(/id="shp-lrestore"/.test(h) && />Už jsem zaplatil – obnovit</.test(h));
        });
        await check("restore: sent to the Nano; none found: said so", async () => {
            nano.sent.length = 0;
            nano.lic.on = false; nano.lic.state = "idle";
            w3.licRestore();
            for (let i = 0; i < 30; i++) await tick();
            assert.deepEqual(nano.sent, ["lic restore"]);
            nano.lic.state = "error";
            nano.lic.file = {v: 1, unlocked: false, state: "error", min: 5000, sats: 0, left: 0, err: "none", pr: ""};
            timers.shift()();
            for (let i = 0; i < 30; i++) await tick();
            assert(/K tomuto Nanu zatím žádná platba není\./.test(el3.innerHTML), el3.innerHTML);
            assert.equal(timers.length, 0);
        });
        await check("paid, no license yet: unlocked, the time left and a retry button", async () => {
            nano.lic.on = true; nano.lic.state = "temp";
            nano.lic.file = {v: 1, unlocked: true, state: "temp", min: 5000, sats: 0, left: 86400, err: "server", pr: ""};
            nano.sent.length = 0;
            await w3.licRestore();
            for (let i = 0; i < 30; i++) await tick();
            const h = el3.innerHTML;
            assert(/odemčené ještě (24:00:00|23:59:5\d)/.test(h) && /id="shp-lrestore"/.test(h) && !/id="shp-lpay"/.test(h), h);
            assert(/id="shp-cstart"/.test(h), "the tuning is open");
            assert.deepEqual(nano.sent, ["lic restore"]);
        });
        await check("the retry button asks again a few times, then stops", async () => {
            nano.sent.length = 0;
            w3.licRestore();
            for (let i = 0; i < 30; i++) await tick();
            let n = 0;
            while (timers.length && n < 10) {
                n++;
                timers.shift()();
                for (let i = 0; i < 30; i++) await tick();
            }
            assert(n >= 1 && n < 10 && timers.length === 0, "it stops by itself, reads: " + n);
        });
        await check("the 24 hours are over: locked, do not pay again", async () => {
            nano.lic.on = false; nano.lic.state = "owed";
            nano.lic.file = {v: 1, unlocked: false, state: "owed", min: 5000, sats: 0, left: 0, err: "server", pr: ""};
            w3.licRestore();
            for (let i = 0; i < 30; i++) await tick();
            const h = el3.innerHTML;
            assert(/Neplaťte znovu/.test(h) && !/id="shp-lpay"/.test(h) && !/id="shp-cstart"/.test(h), h);
            while (timers.length) { timers.shift()(); for (let i = 0; i < 30; i++) await tick(); }
        });
        await check("English, and an error in words", () => {
            w3.state.lic = {unlocked: false, state: "error", err: "dns", min: 5000};
            w3.render();
            assert(/Nano se nedostalo na coinos\.io \(dns\)/.test(el3.innerHTML));
        });
        nano.lic = null;
    }
    console.log("== 0.7.2 Boost found by the firmware (ADR-0017)");
    {
        nano.wm = 2; nano.soft = 0; nano.boost = "on"; nano.sent.length = 0; nano.prof = null; nano.fan2 = 0;
        const el2 = {className: "", innerHTML: "", addEventListener() {}};
        const w2 = P.mount(el2, {fetch, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
        await w2.refresh();
        const box = () => el2.innerHTML.slice(el2.innerHTML.indexOf("shp-boost"));
        await check("one Boost point with its fan target and Použít; values in Czech format", () => {
            const h = box();
            assert(/Boost: 438 MHz \/ 3808 mV, ventilátor 85 °C<\/b>/.test(h), h.slice(0, 500));
            assert(/data-use="438-3808-85"/.test(h));
            assert(/148,8 W · 6,747 TH\/s · 22,06 J\/TH · chyby 1,58 % · nejteplejší čip 91 °C \(průměr 90 °C\)/.test(h), h.slice(0, 900));
            assert(/Hlavní stránka ukazuje 6,855 TH\/s, tedy i s chybami. Čipy jedou v průměru 477 MHz \(zadané 438 MHz je základ\). Nejhorší posuzovaný čip 11: 2,07 % chyb./.test(h), h.slice(0, 1400));
            assert(/Hledání hotové 4.12. 14:05/.test(h));
            assert(/id="shp-bmeasure"/.test(h) && !/id="shp-bmeasure"[^>]*disabled/.test(h) && />Najít Boost</.test(h));
        });
        await check("the weak chip and how to tune it by hand (Libor 4. 12.)", () => {
            const h = box();
            assert(/Čip 4 má 2,8 % chyb – při hledání vynechán/.test(h));
            assert(/snižte frekvenci o 10 MHz, počkejte 5 min a opakujte, dokud chyby neklesnou pod 1 %/.test(h));
        });
        await check("the chips of the best point folded, a chip under 90 % of the average in yellow (0.7.6, Libor 5. 12.)", () => {
            const h = box();
            assert(/<details class="shp-det shp-chips"><summary>Čipy v nejlepším bodě \(průměr finálových měření\)<\/summary>/.test(h), h.slice(0, 2000));
            assert(/<th>čip<\/th><th>TH\/s ověř.<\/th><th>proti průměru<\/th><th>chyby<\/th><th>°C<\/th><th>mV<\/th><th>MHz skut.<\/th>/.test(h));
            assert(/<tr class="low"><td>10<\/td><td>0,520<\/td><td>84 %<\/td><td>1,72 %<\/td><td>91<\/td><td>315<\/td><td>477<\/td><\/tr>/.test(h), h);
            assert((h.match(/<tr class="low">/g) || []).length === 1, "only chip 10 is low");
            assert(/Ručně ho doladíte v kokpitu na stránce Čipy/.test(h)); // 0.8.2: manual tuning is there since 0.8.0
        });
        await check("the steps of the search folded under Podrobnosti, the kept ones marked", () => {
            const h = box();
            assert(/<details class="shp-det"><summary>Profily Boostu – všech 5 měření, u každého Použít<\/summary>/.test(h));
            assert((h.match(/<tr class="ok">/g) || []).length === 3, "3 kept");
            assert(/<td>456<\/td><td>498<\/td><td>3704<\/td><td>90<\/td><td>148,6<\/td><td>5,72[01]<\/td><td>25,98<\/td><td>15,00 %<\/td><td>91 \/ 91<\/td><td>3: 15,00 %<\/td><td>6,730<\/td><td>měření<\/td><td>chyby<\/td>/.test(h), h);
            assert(!/<td>7,/.test(h.slice(h.indexOf("Profily Boostu"))), "krok 214: no TH/s above what the chips run at");
            assert(/<td>finále<\/td><td>v pořádku<\/td>/.test(h));
            assert(/<td>níž<\/td><td>ztrácí výpočty<\/td>/.test(h), "0.7.7: a step down, a point losing hashes");
            assert(/<th>MHz<\/th><th>MHz skut.<\/th><th>mV<\/th><th>vent. °C<\/th><th>W<\/th><th>TH\/s<\/th><th>J\/TH<\/th><th>chyby<\/th><th>°C max \/ prům.<\/th><th>nejhorší čip<\/th><th>TH\/s hl. str.<\/th>/.test(h));
        });
        await check("0.7.10: Použít at every measurement that passed, once per setting; how-to folded", () => {
            const h = box(), det = h.slice(h.indexOf("Profily Boostu – všech"));
            const uses = det.match(/data-use="[^"]+"/g) || [];
            const kept = NEW_FILE.points.filter(function (q) { return q.ok && (q.k === "measure" || q.k === "final"); })
                .map(function (q) { return P.useArg(q); }).filter(function (k, i, a) { return a.indexOf(k) === i; });
            assert.equal(uses.length, kept.length, uses.join(" ") + " / " + kept.join(" "));
            assert(/<details class="shp-det shp-how"><summary>Jak Najít Boost a Použít fungují<\/summary><ul class="shp-how"><li>Najít Boost začne od továrního režimu Vysoký/.test(h));
            assert(/Použít: 1\. ventilátor 50 % na 1 min schladí čipy/.test(h));
            assert(!/Firmware začne od napětí/.test(h), "the long text is gone");
        });
        await w2.use("438-3808-85");
        await check("Použít: sh-tune use-438-3808-85, then \"teď Boost\" (profile and fan target match)", () => {
            assert.deepEqual(nano.sent, ["use-438-3808-85"]);
            assert(/<span class="shp-cur">teď Boost<\/span>/.test(box()), box().slice(0, 400));
        });
        await check("0.8.11: Smazat at every setting except the Boost running now; red, with the hint", () => {
            const h = box(), det = h.slice(h.indexOf("Profily Boostu – všech"));
            assert(!/data-drop="438-3808-85"/.test(det), "the Boost now cannot be deleted");
            assert(/data-drop="456-3704-90">Smazat</.test(det) && /data-drop="434-3808-90">Smazat</.test(det), det.slice(0, 300));
            assert(/Smazat jde, když hledání neběží/.test(det));
        });
        nano.sent.length = 0;
        await w2.drop("456-3704-90");
        await check("0.8.11: the first click only asks (Opravdu smazat?), nothing sent", () => {
            assert.deepEqual(nano.sent, []);
            assert(/data-drop="456-3704-90">Opravdu smazat\?</.test(box()));
        });
        await w2.drop("456-3704-90");
        await check("0.8.11: the second click sends pt-drop-456-3704-90 and the table is read again without it", () => {
            assert.deepEqual(nano.sent, ["pt-drop-456-3704-90"]);
            assert(!/<td>456<\/td>/.test(box()), "456 gone");
            assert(/Profily Boostu – všech 4 měření/.test(box()), (box().match(/Profily Boostu – všech \d+/) || [""])[0]);
        });
        nano.sent.length = 0;
        await w2.drop("bad");
        await check("0.8.11: a malformed setting sends nothing", () => assert.deepEqual(nano.sent, []));
        /* 0.7.9 (ADR-0026): Použít held the point only 4 MHz lower (8. 12.: more W than in the search) */
        nano.prof = ["434", "3808"];
        w2.state.readAt = 0;
        await w2.refresh();
        await check("0.7.9: Použít saved 4 MHz lower: \"teď Boost o 4 MHz níž\", no Použít button", () => {
            const h = box();
            assert(/<span class="shp-cur">teď Boost o 4 MHz níž \(434 MHz\) – při Použít bral bod víc W než při hledání<\/span>/.test(h), h.slice(0, 600));
            const card = h.slice(h.indexOf('class="shp-best"'), h.indexOf("<details", h.indexOf('class="shp-best"')));
            assert(!/data-use="438-3808-85"/.test(card), "the result itself offers no Použít");
        });
        nano.prof = ["438", "3808"];
        w2.state.readAt = 0;
        await w2.refresh();
        nano.sent.length = 0;
        await w2.measure();
        await check("Najít asks first (a second click within 8 s), sends nothing yet", () => {
            assert.deepEqual(nano.sent, []);
            assert(/Opravdu\? Hledání trvá asi 5,5 h/.test(el2.innerHTML));
        });
        nano.autoNext = "run 0] ETA[10800] PH[fill] AT[400 3704 90] RAIL[3704] STEP[3704 7] WIN[0";
        await w2.measure();
        await check("second click: autotest-start; what it does now, the countdown, a stop button, Použít disabled", () => {
            const h = box();
            assert.deepEqual(nano.sent, ["autotest-start"]);
            assert(/Hledám Boost – dorovnávám frekvenci pod strop 140 W a hranici chyb 400 MHz \/ 3704 mV, ventilátor 90 °C \(krok 1\). Zbývá asi 180 min./.test(h), h.slice(0, 400));
            assert(/id="shp-live">Do konce hledání asi 3:00:00\. Napětí: další krok na 3704 mV za 7 s.</.test(h), "krok 85: the time left every second");
            assert(/id="shp-bstop"/.test(h));
            assert(/data-use="438-3808-85" disabled/.test(h) || /teď Boost/.test(h));
            assert(/Teď: Vysoký – probíhá hledání Boostu/.test(el2.innerHTML) || /Teď: Boost/.test(el2.innerHTML));
        });
        w2.state.etaAt -= 5000;
        w2.render();
        await check("the countdown runs between reads (5 s later: 2 s)", () => assert(/za 2 s/.test(box())));
        w2.state.etaAt -= 5000;
        nano.auto = "run 3] ETA[4000] PH[measure] AT[422 3782 90] RAIL[3782] STEP[0 0] WIN[300";
        w2.state.readAt = 0;
        await w2.refresh();
        await check("measuring: the window countdown instead", () => {
            assert(/měřím 5 min 422 MHz \/ 3782 mV/.test(box()) && /id="shp-live">Do konce hledání asi 1:06:40\. Tento krok ještě 300 s.</.test(box()));
        });
        nano.sent.length = 0;
        await w2.stopMeasure();
        await check("stop: autotest-stop", () => assert.deepEqual(nano.sent, ["autotest-stop"]));
        /* 0.7.8 (ADR-0025): a search that was cut goes on; the limit lowered by the adapter */
        nano.auto = "idle";
        nano.boostFile = Object.assign({}, NEW_FILE, {state: "run", why: "ok", when: "5.12. 11:29", i: 18, go: 1, cap: 146.6, cut: 148.6,
            best: null, points: NEW_FILE.points.slice(0, 3)});
        w2.state.readAt = 0; w2.state.boostAt = 0;
        await w2.refresh();
        await check("0.7.8: cut by a power loss: said, the lowered limit, Pokračovat and Začít od nuly", () => {
            const h = box();
            assert(/Hledání přerušil restart nebo výpadek napájení Nana \(5.12. 11:29\)/.test(h), h.slice(0, 600));
            assert(/Adaptér vypnul Nano u kroku odhadem 148,6 W – strop hledání je teď 146,6 W./.test(h), h.slice(0, 800));
            assert(/Hledání není dokončené \(3 bodů změřeno, krok 18\)/.test(h));
            assert(/id="shp-bmeasure"[^>]*>Pokračovat v hledání \(3 bodů změřeno\)</.test(h), h.slice(0, 1200));
            assert(/id="shp-bnew"[^>]*>Začít od nuly</.test(h));
        });
        nano.sent.length = 0;
        await w2.measureNew();
        await check("0.7.8: Začít od nuly asks first", () => {
            assert.deepEqual(nano.sent, []);
            assert(/Opravdu zahodit změřené body a začít od nuly\?/.test(box()));
        });
        await w2.measureNew();
        await check("0.7.8: second click: autotest-new", () => assert.deepEqual(nano.sent, ["autotest-new"]));
        nano.sent.length = 0;
        await w2.measure();
        await w2.measure();
        await check("0.7.8: Pokračovat: autotest-start (the firmware takes the kept search up)", () =>
            assert.deepEqual(nano.sent, ["autotest-start"]));
        await check("0.7.8: canGoOn – only a search of this firmware that is not done", () => {
            assert.equal(P.canGoOn({go: 1, state: "stopped"}), true);
            assert.equal(P.canGoOn({go: 1, state: "done"}), false);
            assert.equal(P.canGoOn({go: 0, state: "aborted"}), false);
            assert.equal(P.canGoOn({go: 1, state: "run", old: true}), false);
            assert.equal(P.canGoOn(null), false);
        });
        nano.boostFile = NEW_FILE;
        nano.auto = "idle";
        nano.wm = 1; nano.sent.length = 0;
        w2.state.readAt = 0; w2.state.boostAt = 0;
        await w2.refresh();
        await check("in Mid: searching and Použít disabled, the reason shown", () => {
            assert(/id="shp-bmeasure"[^>]*disabled/.test(el2.innerHTML));
            assert(/jen v režimu Vysoký nebo Boost/.test(el2.innerHTML));
        });
        nano.wm = 2;
    }
    console.log("== 0.7.3 Nano health (ADR-0021)");
    await check("parser: counts today/total and the last events", () => {
        const h = P.parseHealth({STATUS: [{STATUS: "I", Msg: " HEALTH[start 1/5 unclean 0/1 chip 2/3 gave 0/0 wifi 1/7 boot 0/0 safety 0/1] " +
            "LAST[chip 1796388000 chip 12 gives no nonce – restart 2 of 3] LAST[wifi 1796387000 no wlan0 – dongle reset]"}]});
        assert.deepEqual(h.kinds.chip, {today: 2, total: 3});
        assert.deepEqual(h.kinds.wifi, {today: 1, total: 7});
        assert.equal(h.last.length, 2);
        assert.deepEqual(h.last[0], {kind: "chip", t: 1796388000, why: "chip 12 gives no nonce – restart 2 of 3"});
        assert.equal(P.parseHealth({STATUS: [{STATUS: "E", Msg: "Unknown option: sh-health"}]}), null, "0.7.2 firmware");
    });
    {
        nano.wm = 2; nano.soft = 0; nano.sent.length = 0; nano.auto = "idle"; nano.health = null;
        const el4 = {className: "", innerHTML: "", addEventListener() {}};
        const w4 = P.mount(el4, {fetch, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
        await w4.refresh();
        await check("a healthy Nano: one folded line \"dnes bez potíží\"", () => {
            assert(/id="shp-htoggle"[^>]*>Zdraví Nana: dnes bez potíží ▸</.test(el4.innerHTML), el4.innerHTML.slice(0, 300));
            assert(!/class="shp-hl warn"/.test(el4.innerHTML));
        });
        nano.health = " HEALTH[start 2/9 unclean 1/1 chip 3/3 gave 1/1 wifi 0/4 boot 0/0 safety 0/0] " +
            "LAST[gave 1796388600 a chip still gives no nonce after 3 restarts] LAST[chip 1796388000 chip 12 gives no nonce – restart 3 of 3] " +
            "LAST[start 100 mm_miner started]";
        w4.state.readAt = 0;
        await w4.refresh();
        await check("trouble today is said even folded, in orange", () => {
            assert(/class="shp-hl warn"/.test(el4.innerHTML));
            assert(/Zdraví Nana: dnes: 1× konec bez vypnutí \(výpadek proudu, pád\), 3× restarty čipů, 1× hlídač čipů to vzdal ▸/.test(el4.innerHTML),
                el4.innerHTML.slice(el4.innerHTML.indexOf("shp-hl"), el4.innerHTML.indexOf("shp-hl") + 300));
        });
        w4.state.hlOpen = true;
        w4.render();
        await check("opened: table today / total, the last events with time and reason, time unknown before the clock", () => {
            const h = el4.innerHTML;
            assert(/<tr class="on"><td>restarty čipů<\/td><td>3<\/td><td>3<\/td><\/tr>/.test(h));
            assert(/<tr><td>starty<\/td><td>2<\/td><td>9<\/td><\/tr>/.test(h), "starts never orange");
            assert(/– hlídač čipů to vzdal: a chip still gives no nonce after 3 restarts/.test(h));
            assert(/čas neznámý \(hodiny Nana ještě nebyly nastavené\) – starty: mm_miner started/.test(h));
            assert(/12× za den/.test(h));
        });
        nano.sent.length = 0;
        await w4.clearHealth();
        await check("Vynulovat asks first (a second click within 8 s)", () => {
            assert.deepEqual(nano.sent, []);
            assert(/Opravdu vynulovat\? Klepněte znovu./.test(el4.innerHTML));
        });
        await w4.clearHealth();
        await check("second click: sh-health clear, then read again: healthy", () => {
            assert.deepEqual(nano.sent, ["health-clear"]);
            assert(/Zdraví Nana: dnes bez potíží/.test(el4.innerHTML));
        });
    }
    console.log("== 0.7.1/0.7.2 reasons, old table, night warning");
    await check("parsers: ETA, LAST, fan target of mode 2", () => {
        const a = P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[run 3/16] ETA[3600]"}]}).auto;
        assert.deepEqual(a, {state: "run", i: 3, n: 16, eta: 3600});
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle] LAST[use:limit]"}]}).auto,
            {state: "idle", last: {job: "use", why: "limit"}});
        assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle] LAST[test:none]"}]}).auto,
            {state: "idle", last: {job: "test", why: "none"}});
        assert.equal(P.parseFan2({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:98] NMODE[off]"}]}), 98);
        assert.equal(P.parseFan2({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:85 1:def 2:def]"}]}), null);
        const B = P.TXT.cs.bt;
        assert.equal(P.leftText(3600, B), "60 min");
        assert.equal(P.leftText(61, B), "minuta");
    });
    {
        nano.wm = 2; nano.soft = 0; nano.sent.length = 0; nano.prof = null; nano.boost = "on"; nano.fan2 = 0;
        nano.auto = "idle";
        const el3 = {className: "", innerHTML: "", addEventListener() {}};
        let hour3 = 12;
        const w3 = P.mount(el3, {fetch, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => hour3})});
        nano.boostFile = OLD_FILE;
        await w3.refresh();
        await check("Libor's 0.7.0 table of 28. 11.: said it is old, no Použít from it", () => {
            assert(/Výsledek je ze starého hledání \(do 0.7.5\) – to řadilo body podle rychlosti čipů/.test(el3.innerHTML));
            assert(!/data-use=/.test(el3.innerHTML) && !/<summary>Profily Boostu – všech/.test(el3.innerHTML));
        });
        nano.boostFile = Object.assign({}, NEW_FILE, {state: "aborted", why: "mode", when: "4.12. 19:10", best: null});
        w3.state.readAt = 0; w3.state.boostAt = 0;
        await w3.refresh();
        await check("aborted by a mode change: the reason in words", () => {
            assert(/Hledání přerušeno 4.12. 19:10: změnil se režim \(ručně nebo nočním režimem\)/.test(el3.innerHTML));
        });
        nano.boostFile = Object.assign({}, NEW_FILE, {state: "run", why: "ok", best: null});
        nano.auto = "run 1] ETA[100";
        w3.state.readAt = 0;
        await w3.refresh();
        nano.auto = "idle";
        w3.state.readAt = 0;
        await w3.refresh();
        await check("file still \"run\" but nothing runs: interrupted by a restart of the Nano", () =>
            assert(/Hledání přerušil restart nebo výpadek napájení Nana/.test(el3.innerHTML)));
        nano.boostFile = NEW_FILE;
        nano.auto = "idle] LAST[use:limit";
        w3.state.readAt = 0; w3.state.boostAt = 0;
        await w3.refresh();
        await check("Použít over the limit: Boost unchanged, said why", () =>
            assert(/Boost nezměněn: bod se nevešel do stropu Boostu a 103 °C ani o 20 MHz níž/.test(el3.innerHTML)));
        nano.auto = "idle";
        nano.nmode = "1-14-6";
        hour3 = 12;
        w3.state.readAt = 0;
        await w3.refresh();
        await w3.measure();
        await check("night mode at 14:00, now 12 h: the confirmation warns", () =>
            assert(/v 14:00 začíná noční režim a hledání ukončí/.test(el3.innerHTML)));
        w3.state.sure = 0;
        nano.nmode = "off";
        nano.sent.length = 0;
        nano.auto = "use] PH[ramp] ETA[200] AT[432 3808 85] STEP[3782 4] WIN[0";
        await w3.use("432-3808-85");
        await check("Použít: what it does (step 2/4), time left, the step countdown (0.7.10)", () => {
            assert.deepEqual(nano.sent, ["use-432-3808-85"]);
            const h = el3.innerHTML;
            assert(/Nastavuji Boost 432 MHz \/ 3808 mV, ventilátor 85 °C\./.test(h), h.slice(h.indexOf("shp-boost"), h.indexOf("shp-boost") + 300));
            assert(/Krok 2\/4: zvyšuji napětí po 26 mV každých 10 s\.</.test(h), h.slice(h.indexOf("shp-boost"), h.indexOf("shp-boost") + 500));
            assert(/id="shp-live">Do konce Použít 3:20\. /.test(h), "krok 85: Použít counts down every second");
            assert(/další krok na 3782 mV za 4 s/.test(h));
            assert(/Teď: Vysoký – nastavuji Boost/.test(h) || /Teď: Boost/.test(h));
        });
        nano.auto = "use] PH[warm] ETA[95] AT[432 3808 85] STEP[0 0] WIN[0] TRY[428";
        w3.state.readAt = 0;
        await w3.refresh();
        await check("0.7.10: Použít warming the fan up, a try 4 MHz lower said", () => {
            const h = el3.innerHTML;
            assert(/Krok 3\/4: ventilátor postupně na 85 °C, čekám, až se teplota ustálí\.</.test(h), h.slice(h.indexOf("shp-boost"), h.indexOf("shp-boost") + 600));
            assert(/id="shp-live">Do konce Použít 1:35\.</.test(h));
            assert(/Bod bral víc W, než smí – zkouším o 4 MHz níž \(428 MHz\)\./.test(h));
        });
        nano.auto = "idle] LAST[test:none";
        nano.boostFile = Object.assign({}, NEW_FILE, {why: "none", best: null, when: "4.12. 20:00",
            points: NEW_FILE.points.map(function (q) { return Object.assign({}, q, {ok: false}); })});
        w3.state.readAt = 0;
        w3.state.boostAt = 0; /* a new file (only a job writes it on the Nano) */
        await w3.refresh();
        await check("finished without a point: said so, no Použít", () => {
            assert(/Žádné nastavení neprošlo/.test(el3.innerHTML));
            assert(!/data-use=/.test(el3.innerHTML));
        });
        nano.auto = "idle";
        nano.boostFile = NEW_FILE;
    }
    console.log("== 0.7.2 hash chip watchdog (ADR-0018)");
    {
        nano.wm = 2; nano.soft = 0; nano.sent.length = 0; nano.prof = null; nano.boost = "on";
        const el5 = {className: "", innerHTML: "", addEventListener() {}};
        const w5 = P.mount(el5, {fetch, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
        nano.auto = "idle] CHIPS[restart 1 chip 12";
        await w5.refresh();
        await check("a restart by the watchdog is said", () =>
            assert(/Hlídač čipů: čip 12 nedával výsledky – těžba restartována \(Pohotovost a zpět\), pokus 1 ze 3./.test(el5.innerHTML)));
        nano.auto = "idle] CHIPS[gave-up chip 0";
        w5.state.readAt = 0;
        await w5.refresh();
        await check("given up: unplug the Nano, in red", () =>
            assert(/class="shp-chipwd err">Nano našlo méně než 12 čipů ani po 3 restartech těžby. Odpojte Nano ze zásuvky na 10 s/.test(el5.innerHTML)));
        nano.auto = "idle] CHIPS[ok";
        w5.state.readAt = 0;
        await w5.refresh();
        await check("all chips fine: nothing shown", () => assert(!/shp-chipwd/.test(el5.innerHTML)));
        console.log("== 0.7.11 power guard of the running Boost (ADR-0028)");
        nano.prof = ["426", "3730"];
        nano.auto = "idle] CHIPS[ok] LOW[6";
        w5.state.readAt = 0;
        await w5.refresh();
        await check("guard: Boost runs 6 MHz lower (420 MHz), said in words, not red", () =>
            assert(/class="shp-chipwd">Hlídání příkonu: Boost jede o 6 MHz níž \(420 MHz\), aby nepřekročil mez příkonu\. Když bude rezerva, vrátí se sám\./.test(el5.innerHTML)));
        nano.auto = "idle] CHIPS[ok] LOW[10 wait 9";
        w5.state.readAt = 0;
        await w5.refresh();
        await check("after a trip: comes back in 9 min, 10 MHz lower, in red; the main line says the same", () => {
            assert(/class="shp-chipwd err">Pojistka příkonu vrátila Vysoký\. Boost se vrátí sám za 9:00, o 10 MHz níž \(416 MHz\)\./.test(el5.innerHTML));
            assert(/id="shp-now">[^<]*Boost po zásahu pojistky příkonu čeká – vrátí se sám za 9:00/.test(el5.innerHTML));
            assert(!/profil se použije asi 2 min/.test(el5.innerHTML));
        });
        nano.auto = "idle] CHIPS[ok] LOW[20 stop";
        w5.state.readAt = 0;
        await w5.refresh();
        await check("stopped: switch it on with the Boost button (main line too)", () => {
            assert(/Boost stojí: nejteplejší čip měl třikrát 105 °C\. Zapnete ho tlačítkem Boost\./.test(el5.innerHTML));
            assert(/Boost stojí: čip měl třikrát 105 °C – zapnete ho tlačítkem Boost/.test(el5.innerHTML));
        });
        await check("stopped: the Boost button sends boost-on", async () => {
            nano.sent.length = 0;
            await w5.set("boost");
            assert(nano.sent.some((x) => /boost-on/.test(x)), JSON.stringify(nano.sent));
        });
        nano.auto = "idle] CHIPS[ok] LOW[0 ramp";
        w5.state.readAt = 0;
        await w5.refresh();
        await check("rail being raised: said on the main line, no guard line", () => {
            assert(/Boost se nasazuje – napětí po krocích 26 mV/.test(el5.innerHTML));
            assert(!/Hlídání příkonu/.test(el5.innerHTML));
        });
        nano.boost = "off";
        nano.auto = "idle] CHIPS[ok] LOW[6";
        w5.state.readAt = 0;
        await w5.refresh();
        await check("Boost off (High chosen): the guard is not mentioned", () => assert(!/Hlídání příkonu/.test(el5.innerHTML)));
        await check("parser: LOW[..] of a truncated read is ignored", () => {
            assert.equal(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] AUTO[idle] LOW[4"}]}).low, null);
            assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] LOW[4]"}]}).low, {n: 4, state: "run", m: 0, s: 0});
            assert.deepEqual(P.parseTune({STATUS: [{STATUS: "I", Msg: "PROFILE[off] BOOST[on] LOW[4 wait 9 521]"}]}).low, {n: 4, state: "wait", m: 9, s: 521},
                "0.8.16 krok 85: the seconds of the wait");
            assert.equal(P.clock(521), "8:41"); assert.equal(P.clock(3725), "1:02:05"); assert.equal(P.clock(-3), "0:00");
        });
        nano.boost = "on";
        nano.prof = null;
        nano.auto = "idle";
    }
    console.log("== 0.7.1 light panel (Canaan ledmode / ledset / nightlamp)");
    await check("parsers: estats LED, the colour darkened by the brightness and back", () => {
        assert.deepEqual(P.parseLed("0-1", "1-100-50-0-0-255"), {mode: 0, run: 1, effect: 1, bright: 100, temper: 50, rgb: [0, 0, 255]});
        assert.equal(P.parseLed("0-1", "x"), null);
        assert.equal(P.parseEstats({STATS: [{MMID0Summary: {Hashinfo: {WORKMODE: 2}, Sysinfo: {SoftOFF: 0, LED: "1-0", LEDUser: "3-40-50-102-0-0"}}}]}).led.mode, 1);
        assert.equal(P.ledArg(1, 100, 50, "#0000ff"), "1-100-50-0-0-255");
        assert.equal(P.ledArg(3, 40, 50, "#ff8000"), "3-40-50-102-51-0", "40 %: the colour itself darkened");
        assert.equal(P.ledArg(5, 40, 50, "#ff8000"), null, "effect 5 is not for users");
        assert.equal(P.ledArg(1, 40, 50, "red"), null);
        assert.equal(P.ledArg(undefined, 40, 50, "#ff0000"), null, "no effect: nothing sent (not 0 = LED off)");
        assert.equal(P.ledArg(1.5, 40, 50, "#ff0000"), null);
        assert.equal(P.ledShown({bright: 40, rgb: [102, 51, 0]}), "#ff8000", "shown at full brightness again");
        assert.equal(P.ledShown({bright: 0, rgb: [0, 0, 255]}), "#0000ff");
    });
    {
        nano.sent.length = 0;
        const el4 = {className: "", innerHTML: "", addEventListener() {}};
        const w4 = P.mount(el4, {fetch, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
        await w4.refresh();
        await check("folded at first: only the button", () => {
            assert(/id="shp-ltoggle"[^>]*>Světlo \(LED\) ▸/.test(el4.innerHTML));
            assert(!/shp-lfx/.test(el4.innerHTML));
        });
        w4.state.ledOpen = true;
        w4.render();
        await check("opened: Day on, Steady, colour blue, 100 %", () => {
            const h = el4.innerHTML;
            assert(/data-lmode="0" class="on"/.test(h));
            assert(/<option value="1" selected>Svítí/.test(h));
            assert(/id="shp-lcol" value="#0000ff"/.test(h) && /id="shp-lbr"[^>]*value="100"/.test(h));
        });
        await w4.ledSet(3, "#ff8000", 40);
        await check("save: ledset 3-40-50-102-51-0 (breathe, orange, 40 %), read back as chosen", () => {
            assert.deepEqual(nano.sent, ["ledset 3-40-50-102-51-0"]);
            assert(/<option value="3" selected>Dýchá/.test(el4.innerHTML) && /value="#ff8000"/.test(el4.innerHTML));
        });
        nano.sent.length = 0;
        w4.state.ledDraft = {effect: 2, hex: "#00ff00", bright: 70};
        await w4.refresh();
        await check("a choice not saved yet survives the refresh every 15 s", () =>
            assert(/<option value="2" selected>Bliká/.test(el4.innerHTML) && /value="#00ff00"/.test(el4.innerHTML)));
        await w4.ledMode(1);
        await check("Dark: ledmode 1, the lamp buttons instead of the colour", () => {
            assert.deepEqual(nano.sent, ["ledmode 1"]);
            assert(/data-lmode="1" class="on"/.test(el4.innerHTML) && /data-lamp="180"/.test(el4.innerHTML) && !/shp-lfx/.test(el4.innerHTML));
        });
        nano.sent.length = 0;
        await w4.ledSet(1, "#ffffff", 100);
        await check("in Dark a colour is not sent (the SDK would only answer \"not in (day)mode\")", () => assert.deepEqual(nano.sent, []));
        await w4.lamp(600);
        await w4.lamp(0);
        await check("lamp for 10 min and off: nightlamp 1-600, 0-0", () => assert.deepEqual(nano.sent, ["nightlamp 1-600", "nightlamp 0-0"]));
        nano.sent.length = 0;
        await w4.ledMode(0);
        await w4.ledSet(1, "#102030", 5);
        await check("a dark colour at 5 %: the exact chosen colour is shown again, not a rounded one", () =>
            assert(/value="#102030"/.test(el4.innerHTML) && nano.led.user === "1-5-50-1-2-2", nano.led.user));
        nano.sent.length = 0;
        await w4.ledMode(1);
        nano.sent.length = 0;
        await w4.ledMode(0);
        await check("Day again: ledmode 0, the saved colour is back", () => {
            assert.deepEqual(nano.sent, ["ledmode 0"]);
            assert(/value="#102030"/.test(el4.innerHTML));
        });
    }
    console.log("== pages");
    await check("main page (dashboard.html): no power panel any more (0.7.2, Libor 3. 12.: chip page only)", () => {
        assert(!/sh-power/.test(DASH) && !/SHPower/.test(DASH), "dashboard.html still loads it");
    });
    await check("main page has the SolarHash look (sh-theme.css after Canaan styles, brand in the header)", () => {
        assert(DASH.indexOf('<link rel="stylesheet" href="sh-theme.css">') > DASH.lastIndexOf("</style>") - 1);
        assert(/<span class="sh-brand">SolarHash<\/span>/.test(DASH));
        const css = fs.readFileSync(path.join(__dirname, "..", "sh-theme.css"), "utf8");
        assert(/--sh-bg: #040705/.test(css) && /--sh-accent: #3ddc84/.test(css), "same colours as the chip page");
        assert(/--bg: #040705/.test(CHIPS) && /--accent: #3ddc84/.test(CHIPS));
    });
    await check("chip page loads the same widget", () => assert(/<script src="sh-power.js"><\/script>/.test(CHIPS) && /SHPower\.mount\(/.test(CHIPS)));

    console.log("== chip-by-chip tuning (ADR-0051)");
    nano.auto = "idle"; nano.wm = 2; nano.soft = 0; nano.boost = "on"; nano.stall = 0; nano.stallLen = 0;
    const el9 = {className: "", innerHTML: "", addEventListener() {}};
    const w9 = P.mount(el9, {fetch, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
    await check("start takes two clicks, then the running status with the chip and the time left", async () => {
        await w9.refresh();
        w9.setKind("least");
        assert(/id="shp-cstart" class="shp-small">Ladit čipy</.test(el9.innerHTML), "start button");
        nano.sent = [];
        await w9.chipStart();
        assert(/potrvá asi 3 až 6 hodin/.test(el9.innerHTML) && nano.sent.length === 0, "asks first");
        nano.ct = {v: 1, state: "wait", phase: "down", stage: 1, set: 3, slot: 0, chip: 6, kept: 3, eta_s: 7200, win_s: 300,
            start: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0], conf: [0, -8, 0, 0, 0, -4, 0, 0, 0, 0, 0, 0], now: [0, -8, 0, 0, 0, -14, 0, 0, 0, 0, 0, 0],
            err0: [1500, 1380, 1600, 2380, 1960, 970, 1260, 1500, 1360, 1720, 2080, 1270],
            err: [1500, 380, 1600, 2380, 1960, 720, 1260, 1500, 1360, 1720, 2080, 1270], res: [0, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0], w0: 1517, w1: 0};
        await w9.chipStart();
        assert.deepEqual(nano.sent, ["chiptune-start-8"]);
        assert(/Etapa 1 ze 3 – po jednom na 1 %\. Čip 6: teď ubírám 10 MHz, celkem 14 MHz\./.test(el9.innerHTML), el9.innerHTML);
        assert(/Potvrzených změn: 3\. čip 2: −8 MHz, čip 6: −4 MHz/.test(el9.innerHTML), "confirmed changes");
        assert(/před laděním 1,58 %, teď 1,48 %\. Pod 0,5 % je 1 z 12 čipů/.test(el9.innerHTML) && /čip 2: 1,38 → 0,38 %/.test(el9.innerHTML) &&
            /čip 5: 1,96 → 1,96 % – ubírání mu nepomáhá/.test(el9.innerHTML) && !/Příkon: před/.test(el9.innerHTML), el9.innerHTML);
        assert(/id="shp-cstop"/.test(el9.innerHTML) && /Teď: ladím čipy/.test(el9.innerHTML));
    });
    await check("krok 191: the journal of the tuning as a file for a spreadsheet, CZ and EN", async () => {
        const t0 = Math.floor(new Date(2026, 11, 24, 11, 5, 9).getTime() / 1000), T12 = f => Array.from({length: 12}, (_, i) => f(i)).join(",");
        /* as sh_ct_run.c journal() writes it */
        const line = (dt, ph, chip, w, res, blind) => [t0 + dt, ph, chip, w, T12(i => i ? -4 : 8), T12(i => blind ? "0.00000" : (0.0143 - i / 1000).toFixed(5)), T12(i => blind ? 0 : 90 + i), T12(i => blind ? 0 : 310 + i), res].join(",");
        const raw = [line(0, "base", 0, 1604, "ok-3782"), line(420, "volt", 0, 1612, "keep-3808"), line(840, "move", 0, 0, "err-7", true), line(1260, "down", 3, 1500, "ok"),
            line(1680, "down", 4, 1500, "flat"), line(2100, "all", 0, 1500, "ok"), line(2520, "check", 0, 1500, "hot", true), "1766570000,move,0,16", ""].join("\n");
        const LOG = l => P.TXT[l].ct.log;
        const cz = P.ctCsv(raw, false, LOG("cs")), en = P.ctCsv(raw, true, LOG("en"));
        assert.equal(cz.n, 7, "a line cut by a restart is left out"); assert.equal(cz.name, "SolarHash-ladeni-cipu-2026-12-24-1105.csv"); assert.equal(en.name, "SolarHash-chip-tuning-2026-12-24-1105.csv");
        assert.equal(cz.csv[0], "\ufeff", "a spreadsheet reads the accents right");
        const rows = (f, sep) => f.csv.slice(1).trim().split("\r\n").map(l => l.match(new RegExp('("[^"]*"|[^' + sep + ']*)(' + sep + '|$)', "g")).slice(0, 54).map(x => x.replace(new RegExp(sep + "$"), "").replace(/^"|"$/g, "")));
        const c = rows(cz, ";"), e = rows(en, ",");
        for (const f of [c, e]) f.forEach(r => assert.equal(r.length, 54, r.join("|")));
        assert.deepEqual([c[0][0], c[0][4], c[0][15], c[0][16], c[0][28], c[0][40], c[0][52], c[0][53]], ["Čas", "Čip 1 změna MHz", "Čip 12 změna MHz", "Čip 1 chyby %", "Čip 1 °C", "Čip 1 mV", "Větev mV", "Výsledek"]);
        assert.deepEqual([...c[1].slice(0, 6), c[1][16], c[1][27], c[1][28], c[1][40], c[1][52], c[1][53]], ["24.12.2026 11:05:09", "výchozí měření", "", "160,4", "8", "-4", "1,430", "0,330", "90", "310", "3782", "změřeno"]);
        assert.deepEqual([...e[1].slice(0, 6), e[1][16], e[1][52], e[1][53]], ["2026-12-24 11:05:09", "first measurement", "", "160.4", "8", "-4", "1.430", "3782", "measured"]);
        assert.deepEqual([c[2][1], c[2][52], c[2][53]], ["napětí větve", "3808", "lepší, necháno"]);
        assert.deepEqual([c[3][3], c[3][4], c[3][16], c[3][28], c[3][40], c[3][52], c[3][53]], ["", "8", "", "", "", "", "pojistka: moc chyb, čip 7"], "a safety: nothing was measured");
        assert.equal(e[3][53], "safety: too many errors, chip 7");
        assert.deepEqual([c[4][2], c[4][53], c[5][53], c[6][53], c[7][53]], ["3", "čip je pod cílem", "ubírání nepomáhá", "změřeno", "pojistka: horko"]);
        assert.equal(P.ctCsv("", false, LOG("cs")), null); assert.equal(P.ctCsv("Not found", false, LOG("cs")), null);
        for (const l of ["cs", "en"]) {
            const files = {}, asked = [], saved = [], el = {className: "", innerHTML: "", addEventListener() {}};
            const f = (url, o) => { if (url !== "/runlog" || !/csv$/.test(o.body)) return fetch(url, o); asked.push(o.body); const v = files[o.body]; return Promise.resolve({ok: !!v && !+v, status: +v || (v ? 200 : 404), text: async () => v}); };
            const w = P.mount(el, {fetch: f, lang: () => l, only: "chiptune", autoRefreshMs: 0, save: (n, t) => saved.push([n, t]), setTimeout: (g) => { setImmediate(g); return 0; }, now: () => ({getHours: () => 12})});
            await w.refresh();
            assert(el.innerHTML.includes('id="shp-clog"') && el.innerHTML.includes(LOG(l).btn), el.innerHTML);
            await w.chipLog(); assert(el.innerHTML.includes(LOG(l).none) && !saved.length, "never tuned");
            files["sh-ct-prev.csv"] = raw; await w.chipLog();
            assert.deepEqual(asked, ["sh-chiptune.csv", "sh-ct-prev.csv", "sh-chiptune.csv", "sh-ct-prev.csv"]); assert.equal(saved.length, 1, "the new one has nothing yet: the one before");
            files["sh-chiptune.csv"] = raw.split("\n").slice(0, 2).join("\n"); await w.chipLog();
            assert.equal(asked.length, 5); assert.equal(saved[1][0], (l === "cs" ? cz : en).name); assert(el.innerHTML.includes(LOG(l).ok.replace("{n}", 2)) && !/id="shp-clog"[^>]*disabled/.test(el.innerHTML));
            files["sh-chiptune.csv"] = "401"; await w.chipLog(); assert(el.innerHTML.includes(P.TXT[l].login));
            files["sh-chiptune.csv"] = "500"; await w.chipLog(); assert(el.innerHTML.includes(LOG(l).fail + " (HTTP 500)") && saved.length === 2, el.innerHTML);
        }
    });
    await check("krok 213 (Libor 25. 12. 8:53): Použít and the search show their steps and the time left on the Chips page too", async () => {
        const was = nano.auto, lic = nano.lic;
        for (const l of ["cs", "en"]) for (const paid of [true, false]) {
            nano.lic = {on: paid, state: paid ? "paid" : "idle", id: "1a2b3c4d", file: {v: 1, unlocked: paid, state: paid ? "paid" : "idle", min: 5000, sats: 0, left: 0, err: "", pr: ""}};
            nano.auto = "idle"; nano.sent = [];
            const el = {className: "", innerHTML: "", addEventListener() {}}, wait = async () => { for (let i = 0; i < 40; i++) await new Promise(r => setImmediate(r)); };
            const w = P.mount(el, {fetch, only: "chiptune", lang: () => l, autoRefreshMs: 0, setTimeout: f => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
            await w.refresh(); await wait();
            assert(!/shp-job/.test(el.innerHTML), "nothing runs");
            nano.auto = "use] PH[ramp] ETA[200] AT[438 3808 85] STEP[3782 4] WIN[0";
            await w.again(); await wait();
            const B = P.TXT[l].bt, h = el.innerHTML;
            assert(h.includes(B.usePh.ramp) && h.includes("438 MHz / 3808 mV") && /shp-go" id="shp-live">[^<]*3:20/.test(h) && h.includes("3782 mV"), h.slice(0, 900));
            assert(!/undefined|NaN|\{[a-z]+\}/.test(h.slice(0, h.indexOf("</div></div>"))), h.slice(0, 900));
            nano.auto = "use] PH[warm] ETA[0] AT[430 3808 85] STEP[0 0] WIN[0] TRY[426";
            await w.again(); await wait();
            assert(!/0:00/.test(el.innerHTML) && el.innerHTML.includes(B.overS.split("{t}")[0]), "krok 214: never 0:00, how long it runs instead: " + el.innerHTML.slice(0, 600));
            nano.auto = "run 7] ETA[4000] PH[measure] AT[422 3782 90] STEP[0 0] WIN[300";
            await w.again(); await wait();
            assert(el.innerHTML.includes(B.ph.measure) && /id="shp-bstop"/.test(el.innerHTML), el.innerHTML.slice(0, 700));
        }
        nano.auto = was; nano.lic = lic;
    });
    await check("ADR-0063: the user reads before, during and after why the tuning ends", async () => {
        const show = async (auto, ct) => {
            nano.auto = auto; nano.sent = [];
            nano.ct = Object.assign({v: 1, set: 3, slot: 0, chip: 0, kept: 9, eta_s: 360, win_s: 300, wait_s: 240, sample_s: 120, el_s: 60, run_s: 9000, stage: 3, tol: 5,
                stall_max: 1800, start: Array(12).fill(0), conf: Array(12).fill(-9), now: Array(12).fill(-9), err0: Array(12).fill(1300), err: [1710].concat(Array(11).fill(430)), res: Array(12).fill(1), w0: 1528, w1: 1420}, ct);
            const el = {className: "", innerHTML: "", addEventListener() {}};
            const w = P.mount(el, {fetch, only: "chiptune", autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
            w.setKind("least");
            await w.refresh();
            for (let i = 0; i < 40; i++) await new Promise(r => setImmediate(r));
            assert(!/undefined|NaN|\{[a-z]\}/.test(el.innerHTML), el.innerHTML);
            return el.innerHTML;
        };
        let h = await show("", {state: "done", phase: "done", why: 1, stall_s: 1800});
        assert(/Skončí samo: buď je hotovo/.test(h) && /Uloží vždycky nejlepší naměřený stav/.test(h), "before");
        assert(/Skončilo samo, protože se výsledek 30 min nezlepšil\. Uložil se nejlepší naměřený stav\./.test(h) && /Čipy, které zůstaly nad 0,5 %: 1\./.test(h), "after");
        h = await show("chip", {state: "wait", phase: "down", chip: 5, why: 0, stall_s: 1080});
        assert(/Výsledek se nezlepšil už 18 min z 30 min\. Když to tak zůstane, ladění samo skončí/.test(h), "during");
        h = await show("chip", {state: "wait", phase: "down", chip: 5, why: 0, stall_s: 360});
        assert(!/nezlepšil už/.test(h), "one window says nothing yet");
        h = await show("chip", {state: "wait", phase: "check", why: 1, stall_s: 1800});
        assert(/Výsledek se 30 min nezlepšil, další ladění by nepomohlo\. Vracím nejlepší/.test(h), "the last measurement");
        h = await show("", {state: "stopped", phase: "all", why: 2});
        assert(/Ladění čipů zastaveno, potvrzené změny zůstaly\. Uložil se nejlepší naměřený stav, poslední kroky byly horší\./.test(h), "stopped");
        h = await show("", {state: "done", phase: "done", why: 0, err: Array(12).fill(400)});
        assert(/Ladění čipů hotové\.</.test(h) && !/zůstaly nad/.test(h), "a plain end");
    });
    await check("ADR-0091 (Libor 27. 12.): a new installation calibrates for 70 min, both pages say so", async () => {
        assert.deepEqual([0, 10, 17, 45, 73, 80].map(P.caliLeft), [70, 55, 50, 30, 10, 5]);
        const raw = require("fs").readFileSync(require("path").join(__dirname, "estats_all.fixture.json"), "utf8");
        const E = (adj, bar) => { const x = JSON.parse(raw); Object.assign(x.STATS[0].MMID0Summary.Hashinfo, {ADJ: adj}, bar === undefined ? {} : {BAR: bar}); return x; };
        assert.deepEqual([P.parseEstats(E(0, 17)).cali, P.parseEstats(E(1)).cali, P.parseEstats(E(2, 100)).cali], [17, null, null]);
        for (const [only, lang, re] of [["power", "cs", /Trvá to asi 70 minut, zbývá asi 50 min\. .*Nevypínejte ho a nerestartujte/], ["chiptune", "cs", /zbývá asi 50 min/], ["power", "en", /about 70 minutes, about 50 min left/]]) {
            const el = {className: "", innerHTML: "", addEventListener() {}};
            const w = P.mount(el, {fetch, only, lang: () => lang, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
            await w.refresh();
            w.feed(E(0, 17)); assert(re.test(el.innerHTML), only + lang + el.innerHTML.slice(0, 900));
            w.feed(E(1)); assert(!/70 min/.test(el.innerHTML), "calibrated: nothing");
        }
    });
    await check("ADR-0064: two kinds of tuning, the same hash rate first; what it does and what it brought", async () => {
        const show = async (auto, ct, lang) => {
            nano.auto = auto; nano.sent = [];
            nano.ct = ct && Object.assign({v: 1, set: 3, slot: 1, chip: 0, kept: 2, eta_s: 1500, win_s: 300, wait_s: 240, sample_s: 120, el_s: 60, run_s: 900, stage: 0, tol: 5, why: 0, stall_s: 0,
                stall_max: 1800, hold: 1, mv0: 3782, mv: 3808, mvt: 3834, th0: 7100, th1: 7118, start: Array(12).fill(48), conf: Array(12).fill(48), now: Array(12).fill(48),
                err0: Array(12).fill(1300), err: Array(12).fill(820), res: Array(12).fill(0), w0: 1526, w1: 1568}, ct);
            const el = {className: "", innerHTML: "", addEventListener() {}};
            const w = P.mount(el, {fetch, only: "chiptune", lang: () => lang || "cs", autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
            await w.refresh();
            for (let i = 0; i < 40; i++) await new Promise(r => setImmediate(r));
            assert(!/undefined|NaN|\{[a-z]\}/.test(el.innerHTML), el.innerHTML);
            return {w, el, h: el.innerHTML};
        };
        let p = await show("", null);
        assert(/<option value="hold" selected>Stejný výkon, méně chyb<.*<option value="more">Víc TH\/s, vyšší příkon<.*<option value="least">Nejméně chyb, nižší výkon</.test(p.h) && /TH\/s i příkon zůstanou/.test(p.h) && !/shp-ctol/.test(p.h), p.h);
        await p.w.chipStart(); assert(/potrvá asi půl hodiny/.test(p.el.innerHTML) && !nano.sent.length, "asks first");
        await p.w.chipStart(); assert.deepEqual(nano.sent, ["chiptune-start-hold"]);
        p = await show("", null); p.w.setKind("nonsense"); assert(/value="hold" selected/.test(p.el.innerHTML));
        p.w.setKind("least"); assert(/value="least" selected/.test(p.el.innerHTML) && /shp-ctol/.test(p.el.innerHTML));
        p = await show("chip", {state: "wait", phase: "volt"});
        assert(/Krok 1 ze 2 – napětí\. Zkouším 3834 mV, profil má 3782 mV\./.test(p.h) && /Výkon: před laděním 7,10 TH\/s, teď 7,12 TH\/s\./.test(p.h) &&
            /Napětí: v profilu 3782 mV, teď 3808 mV\./.test(p.h) && /před laděním 1,30 %, teď 0,82 %\./.test(p.h) && !/12 čipů\./.test(p.h), p.h);
        p = await show("chip", {state: "wait", phase: "move", now: [42, 54].concat(Array(10).fill(48))});
        assert(/vyrovnávám chybovost čipů, součet MHz zůstává: 1: −6, 2: \+6 MHz\./.test(p.h), p.h);
        p = await show("chip", {state: "measure", phase: "check"}); assert(/Závěrečné měření výsledku\./.test(p.h));
        p = await show("", {state: "done", phase: "done"});
        assert(/Ladění čipů hotové\./.test(p.h) && /Příkon: před laděním 152,6 W, po ladění 156,8 W\./.test(p.h) && !/zůstaly nad/.test(p.h), p.h);
        p = await show("", {state: "done", phase: "done", why: 3}); assert(/Nic lepšího se nenašlo, všechno zůstalo jako před laděním\./.test(p.h));
        /* ADR-0075 (Libor 24. 12. 14:36): the same power never touches the voltage; more TH/s is a kind of its own */
        const F = Array(12).fill(50), N2 = [44, 56].concat(Array(10).fill(50));
        p = await show("chip", {hold: 2, state: "wait", phase: "move", mv0: 3860, mv: 3860, mvt: 3860, from: F, conf: F, now: N2});
        assert(/Vyrovnávám chybovost čipů, součet MHz i napětí zůstávají: 1: −6, 2: \+6 MHz\./.test(p.h) && !/Napětí:/.test(p.h) && !/Krok 2 ze 2/.test(p.h), p.h);
        assert(/Potvrzených změn: 2\. </.test(p.h), "compared with the start of this tuning, not with the profile: " + p.h);
        p = await show("chip", {hold: 3, state: "wait", phase: "up", wlim: 1720, from: F, conf: F, now: Array(12).fill(58)});
        assert(/Přidávám MHz: 1: \+8, .*12: \+8 MHz\./.test(p.h) && /Napětí: na začátku 3782 mV, teď 3808 mV\./.test(p.h) && /Příkon smí jít nejvýš na 172 W\./.test(p.h), p.h);
        p = await show("chip", {hold: 3, state: "wait", phase: "volt", wlim: 1720}); assert(/Zvedám napětí: zkouším 3834 mV, na začátku bylo 3782 mV\./.test(p.h), p.h);
        p = await show("", {hold: 3, state: "done", phase: "done", wlim: 1720, why: 0, th1: 7650}); assert(/Výkon: před laděním 7,10 TH\/s, teď 7,65 TH\/s\./.test(p.h));
        p = await show("", {hold: 3, state: "done", phase: "done", wlim: 1380, why: 3, w0: 1365}); assert(/Už na začátku byl příkon skoro na mezi 138 W/.test(p.h) && /Nic lepšího se nenašlo/.test(p.h), p.h);
        for (const lang of ["cs", "en"]) {
            p = await show("", null, lang); p.w.setKind("more");
            assert(/value="more" selected/.test(p.el.innerHTML) && !/shp-ctol/.test(p.el.innerHTML) && (lang === "cs" ? /Přidá TH\/s za cenu vyššího příkonu/ : /Adds TH\/s for more power/).test(p.el.innerHTML));
            await p.w.chipStart(); assert((lang === "cs" ? /nejvýš o 2 W, potrvá asi 20 až 60 minut\. Klepněte znovu/ : /by 2 W at most and takes about 20 to 60 minutes\. Tap again/).test(p.el.innerHTML) && !nano.sent.length, "asks first");
            await p.w.chipStart(); assert.deepEqual(nano.sent, ["chiptune-start-more-2"]);
        }
        /* ADR-0089 (Libor 27. 12. 19:00: "když zapnu víc TH/s, tak max o 2 W") */
        p = await show("", {hold: 3, state: "done", phase: "done", kept: 1, why: 0, w0: 1385, w1: 1402, wlim: 1400, top: 1680});
        assert(/Přidáno 1,7 W, teď 140,2 W\. Samo dál nepřidá\. Další watty přidáte tak, že vyberete kolik a ladění spustíte znovu\./.test(p.h) && /id="shp-cstart"[^>]*>Ladit čipy</.test(p.h) && /value="more" selected/.test(p.h) && !/Dál už to nejde/.test(p.h), p.h);
        await p.w.chipStart(); assert(!nano.sent.length, "asks first"); await p.w.chipStart(); assert.deepEqual(nano.sent, ["chiptune-start-more-2"]);
        /* ADR-0094 (Libor 28. 12. 8:23): the owner picks 1 to 10 W */
        p = await show("", {hold: 3, state: "done", phase: "done", kept: 1, why: 0, w0: 1385, w1: 1430, wlim: 1430, top: 1720, add: 5});
        assert.equal((p.h.match(/<select id="shp-cadd">.*?<\/select>/)[0].match(/<option/g) || []).length, 10);
        assert(/<option value="5" selected>5 W</.test(p.h), "as the last time");
        p.w.setAdd(11); p.w.setAdd(0); assert(/value="5" selected>5 W/.test(p.el.innerHTML), "only 1 to 10");
        p.w.setAdd(7); assert(/<option value="7" selected>7 W</.test(p.el.innerHTML) && /\(teď 7 W\)/.test(p.el.innerHTML));
        await p.w.chipStart(); assert(/nejvýš o 7 W/.test(p.el.innerHTML)); await p.w.chipStart(); assert.deepEqual(nano.sent, ["chiptune-start-more-7"]);
        p.w.setKind("hold"); assert(!/shp-cadd/.test(p.el.innerHTML), "only for more TH/s");
        p = await show("", {hold: 3, state: "done", phase: "done", kept: 0, why: 3, w0: 1390, w1: 1390, wlim: 1400, top: 1400}); assert(/skoro na mezi 140 W.*který potvrdíte na stránce Zdroj/.test(p.h), p.h);
        p = await show("", {hold: 3, state: "done", phase: "done", kept: 1, why: 0, w0: 1660, w1: 1675, wlim: 1675, top: 1680}); assert(/Dál už to nejde, 168 W je nejvyšší mez\./.test(p.h));
        p = await show("", {hold: 3, state: "done", phase: "done", kept: 0, why: 3, w0: 1402, w1: 1402, wlim: 1417, top: 1680}); assert(!/Přidáno/.test(p.h) && /Nic lepšího se nenašlo/.test(p.h) && !/skoro na mezi/.test(p.h), p.h);
        p = await show("", {state: "stopped", phase: "volt", why: 3}); assert(/zastaveno dřív, než něco přineslo/.test(p.h) && !/potvrzené změny zůstaly/.test(p.h));
        p = await show("chip", {state: "wait", phase: "volt"}, "en"); assert(/Trying 3834 mV, the profile has 3782 mV/.test(p.h));
    });
    await check("ADR-0062: the tolerated errors: 0,5 to 1,5 %, the start sends them, the texts follow", async () => {
        nano.auto = ""; nano.ct = null; nano.sent = [];
        const el = {className: "", innerHTML: "", addEventListener() {}};
        const w = P.mount(el, {fetch, only: "chiptune", autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
        await w.refresh();
        w.setKind("least");
        assert.equal((el.innerHTML.match(/<option value="(5|6|7|8|9|10|11|12|13|14|15)"/g) || []).length, 11, el.innerHTML);
        assert(/<option value="8" selected>0,8 %</.test(el.innerHTML) && /chybami každého čipu pod 0,8 %/.test(el.innerHTML) && !/0,5 %[^<]/.test(el.innerHTML), "0,8 % unless picked");
        assert(/<option value="5">0,5 %</.test(el.innerHTML) && /<option value="15">1,5 %</.test(el.innerHTML));
        w.setTol(12);
        assert(/<option value="12" selected>1,2 %</.test(el.innerHTML) && /chybami každého čipu pod 1,2 %/.test(el.innerHTML) && /po jednom na 1,4 %/.test(el.innerHTML), el.innerHTML);
        w.setTol(99);
        await w.chipStart(); await w.chipStart();
        assert.deepEqual(nano.sent, ["chiptune-start-12"]);
    });
    await check("0.8.38: every step of the tuning shows its running time", async () => {
        let el;
        const lines = () => (/id="shp-ctlive">([^<]*)</.exec(el.innerHTML) || [])[1];
        const set = async o => {
            nano.auto = "chip";
            nano.ct = Object.assign({v: 1, state: "wait", phase: "base", set: 3, slot: 0, chip: 0, from: 0, kept: 0, eta_s: 60000,
                win_s: 408, wait_s: 480, sample_s: 120, el_s: 192, run_s: 192, start: [], conf: [], now: []}, o);
            el = {className: "", innerHTML: "", addEventListener() {}};
            const w = P.mount(el, {fetch, only: "chiptune", autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
            await w.refresh();
            for (let i = 0; i < 40; i++) await new Promise(r => setImmediate(r));
            return lines();
        };
        let t = await set({});
        assert(/Měřím výchozí chybovost\./.test(el.innerHTML), el.innerHTML);
        assert(/Ustálení po změně: běží 3:1[23] z 8:00, zbývá 4:4[78]\./.test(t), t);
        assert(/Další krok za (6:4[78])\./.test(t) && /Celé ladění běží 3:1[23]\. Zbývá asi 16:(40:00|39:5\d)\./.test(t), t);
        await set({phase: "all", stage: 2, start: Array(12).fill(0), conf: [-14, -10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0], now: [-24, -15, 0, 0, 0, 0, 6, 0, 0, 0, 0, 0]});
        assert(/Etapa 2 ze 3 – všechny najednou k 0,5 %\. Teď měním najednou: 1: −10, 2: −5, 7: \+6 MHz\./.test(el.innerHTML), el.innerHTML);
        await set({phase: "all", stage: 2, tol: 12, start: Array(12).fill(0), conf: Array(12).fill(0), now: Array(12).fill(-4)});
        assert(/všechny najednou k 1,2 %/.test(el.innerHTML) && !/0,5 %/.test(el.innerHTML), "the tolerance that runs");
        await set({phase: "down", chip: 3});
        assert(/Ladím čip 3\./.test(el.innerHTML) && !/NaN|undefined/.test(el.innerHTML), "without numbers: no nonsense");
        t = await set({state: "measure", win_s: 60, el_s: 540, run_s: 540});
        assert(/Měření chyb čipů: běží (1:00|1:01) z 2:00, zbývá (1:00|0:59)\./.test(t), t);
        t = await set({state: "pause", win_s: 600, el_s: 75, run_s: 900});
        assert(/Pozastaveno už 1:1[56]\./.test(t) && !/Další krok/.test(t) && /Zbývá asi 16:40:00\./.test(t), t);
        /* at night it says when it goes on; the line ticks by itself */
        nano.auto = "chip";
        const box = {textContent: ""}, timers = [];
        const nel = {className: "", innerHTML: "", addEventListener() {}};
        nel.ownerDocument = {getElementById: id => id === "shp-ctlive" ? box : null};
        const nw = P.mount(nel, {fetch, only: "chiptune", fed: true, autoRefreshMs: 0,
            setTimeout: (f, ms) => { if (ms === 1000) timers.push(f); else setImmediate(f); return 0; }, now: () => ({getHours: () => 23})});
        await nw.refresh();
        for (let i = 0; i < 40; i++) await new Promise(r => setImmediate(r));
        nw.feedFan({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:95] NIGHT[off] NMODE[0 22-7]"}]});
        assert(/Noční režim: ladění bude pokračovat samo v 7:00, za 8:00:00\./.test(nel.innerHTML), nel.innerHTML);
        assert(timers.length >= 1, "a ticker runs");
        timers.shift()();
        assert(/Pozastaveno už 1:1[5-9]\./.test(box.textContent) && /Noční režim/.test(box.textContent), box.textContent);
        nano.auto = "idle"; nano.ct = null;
    });
    await check("stop, then the tuned chips: switch off, delete with two clicks", async () => {
        nano.ct = Object.assign({}, nano.ct, {state: "stopped"});
        nano.profiles = {tuned: {set: 3, slot: 0, on: 1, off: [0, -8, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0]}};
        nano.sent = [];
        await w9.chipStop();
        await w9.refresh();
        assert(/„Laděný“ pod tímto profilem: zapnutý/.test(el9.innerHTML), el9.innerHTML);
        await w9.tunedToggle();
        await w9.tunedDrop();
        assert.deepEqual(nano.sent, ["autotest-stop", "tuned-off"]);
        await w9.tunedDrop();
        assert.deepEqual(nano.sent, ["autotest-stop", "tuned-off", "tuned-drop"]);
    });
    await check("ADR-0067: the number of the tuned one; with 5 of them no tuning starts and it says why", async () => {
        const off = [0, -8, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0], one = [0].concat(off, 3730);
        nano.profiles = {tuned: {set: 3, slot: 1, nth: 2, on: 1, off}, tall: {b1: one, "b1-2": one, b2: one}};
        nano.sent = [];
        const w = P.mount(el9, {fetch, only: "chiptune", autoRefreshMs: 0, now: () => ({getHours: () => 12})});
        await w.refresh(); await w.refresh();
        assert(/„Laděný 2“ pod tímto profilem: zapnutý/.test(el9.innerHTML), el9.innerHTML);
        assert(!/už je 5 Laděných/.test(el9.innerHTML) && !/id="shp-cstart"[^>]* disabled/.test(el9.innerHTML), el9.innerHTML);
        nano.profiles.tall = {b1: one, "b1-2": one, "b1-3": one, "b1-4": one, "b1-5": one};
        const v = P.mount(el9, {fetch, only: "chiptune", autoRefreshMs: 0, now: () => ({getHours: () => 12})});
        await v.refresh(); await v.refresh();
        assert(/už je 5 Laděných/.test(el9.innerHTML) && /id="shp-cstart"[^>]* disabled/.test(el9.innerHTML), el9.innerHTML);
        nano.profiles = {tuned: {set: 3, slot: 0, on: 1, off}};
    });

    console.log("== the curves of the chips (ADR-0059)");
    await check("one chip: the mean of repeated points, a curve that never falls, the MHz for 0.5 %", () => {
        const c = P.curve([{f: 450, e: 1.6, n: 9, t: 90}, {f: 429, e: 0.45, n: 5, t: 90}, {f: 433, e: 0.7, n: 5, t: 90}, {f: 445, e: 1.7, n: 1, t: 90}]);
        assert.equal(c.st, "ok");
        assert(c.goal >= 429 && c.goal < 433, "goal " + c.goal);
        for (let i = 1; i < c.line.length; i++) assert(c.line[i].e >= c.line[i - 1].e && c.line[i].f > c.line[i - 1].f, "never falls");
        assert.equal(P.curveAt(c, 460), null);
        assert(Math.abs(P.curveAt(c, 431) - 0.575) < 0.001, "between two points");
    });
    await check("the estimate: tune, no reaction, too far, one point only", () => {
        const pt = (f, e) => ({f, e, n: 5, t: 90});
        const t = P.curve([pt(441, 2.38), pt(445, 2.62)]);
        assert.equal(t.st, "tune");
        assert(t.goal > 405 && t.goal < 410, "goal " + t.goal);
        assert.equal(P.curve([pt(450, 1.96), pt(465, 2.04)]).st, "flat");
        /* ADR-0062: with more errors allowed the goal is at more MHz */
        const w = [pt(429, 0.45), pt(440, 0.9), pt(450, 1.6)];
        assert(P.curve(w).goal < P.curve(w, 0, 1).goal && P.curve(w, 0, 1).goal < P.curve(w, 0, 1.5).goal);
        const far = P.curve([pt(450, 2.0), pt(460, 2.2)]);
        assert(far.goal === null && far.st === "far" && Math.abs(far.far - 0.84) < 0.01, "far " + far.far);
        /* chip 1 of Libor's Nano: 23 MHz less took 0.4 pp, that is not "no reaction" */
        const c1 = [pt(459, 1.47), pt(482, 1.83)];
        assert.equal(P.curve(c1).st, "far");
        assert(P.curve(c1, 459).far < P.curve(c1).far, "68 MHz from where the tuning began");
        assert.equal(P.curve([pt(450, 2.0)]).st, "few");
        assert.equal(P.curve([]).st, "few");
        assert.equal(P.curves({v: 1, mv: 0, mhz: [], pts: []}), null);
        assert.equal(P.curves({v: 2, pts: [[1, 1, 1, 1, 1, 1]]}), null);
    });
    await check("the panel: averages, rails, the picked chip, both languages", async () => {
        nano.auto = "idle"; nano.ct = null; nano.profiles = null; nano.lic = null;
        const pts = [];
        for (let c = 1; c <= 12; c++) pts.push([3782, c, 450, c === 6 ? 400 : 1500, 10, 94], [3782, c, 446, c === 6 ? 300 : 1400, 5, 93], [3834, c, 450, 1100, 3, 95]);
        nano.learn = {v: 1, mv: 3782, mhz: Array(12).fill(450), pts};
        for (const lang of ["cs", "en"]) {
            const el = {className: "", innerHTML: "", addEventListener() {}};
            const w = P.mount(el, {fetch, only: "chiptune", lang: () => lang, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})});
            await w.refresh();
            let h = el.innerHTML;
            const cs = lang === "cs";
            assert((cs ? /Průměr teď<\/small><b[^>]*>1,41 %/ : /Average now<\/small><b[^>]*>1\.41 %/).test(h), h.slice(0, 3000));
            assert((cs ? />1 z 12</ : />1 of 12</).test(h), "one below the goal");
            assert(/data-lmv="3782">3782 mV · (teď|now)</.test(h) && /data-lmv="3834">3834 mV</.test(h), "both rails");
            assert.equal((h.match(/data-lchip="/g) || []).length, 12);
            assert(!/undefined|NaN|Infinity/.test(h), "no nonsense");
            assert(!/>3834 mV<\/text>/.test(h), "ADR-0082: only the chosen rail is drawn");
            assert((cs ? /fill="#33d6ff" stroke="#08100b" stroke-width="2.5"><title>teď 450 MHz</ : /><title>now 450 MHz</).test(h) && /fill="#33d6ff"/.test(h), "krok 220: where the chip runs now is light blue");
            if (process.env.SVG_OUT && cs) fs.writeFileSync(process.env.SVG_OUT, h);
            nano.learn.mhz = Array(12).fill(448);
            const e2 = {className: "", innerHTML: "", addEventListener() {}};
            await P.mount(e2, {fetch, only: "chiptune", lang: () => lang, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})}).refresh();
            assert((cs ? /fill="#08100b" stroke="#33d6ff" stroke-width="2.5"><title>teď 448 MHz</ : /><title>now 448 MHz</).test(e2.innerHTML), "between two points: an empty dot on the line");
            nano.learn.mhz = Array(12).fill(450);
            w.lcPick(5);
            h = el.innerHTML;
            assert((cs ? /<h4>Čip 6 <i[^>]*>pod cílem</ : /<h4>Chip 6 <i[^>]*>below goal</).test(h), "picked");
            assert((cs ? /Při 3834 mV má u 450 MHz o 0,70 p\. b\. víc chyb než při 3782 mV/ : /At 3834 mV and 450 MHz it has 0\.70 pp more errors than at 3782 mV/).test(h), "what the rail did");
            w.lcRail(3834);
            assert(/class="shp-small on" aria-pressed="true" data-lmv="3834"/.test(el.innerHTML) && !/NaN|undefined/.test(el.innerHTML));
        }
        /* krok 220 (Libor 27. 12.): after a restart the file has no rail yet; the page shows the running one */
        const est = (mv, f) => ({STATS: [{MMID0Summary: {Sysinfo: {PS: [0, 0, 0, 0, 0, mv]}}, HBinfo: {HB_0_Info: {CF0_0: Array(12).fill(f)}}}]});
        nano.learn = {v: 1, mv: 0, mhz: Array(12).fill(0), pts};
        for (const lang of ["cs", "en"]) {
            const f = {className: "", innerHTML: "", addEventListener() {}};
            const v = P.mount(f, {fetch, only: "chiptune", lang: () => lang, autoRefreshMs: 0, setTimeout: (g) => { setImmediate(g); return 0; }, now: () => ({getHours: () => 12})});
            await v.refresh();
            const on = () => (/aria-pressed="true" data-lmv="(\d+)"/.exec(f.innerHTML) || [])[1];
            v.feed(est(3834, 450));
            assert.equal(on(), "3834", "3834 mV runs and is shown, not 3782 mV that was measured more");
            assert(/fill="#33d6ff"/.test(f.innerHTML));
            v.lcRail(3782); assert.equal(on(), "3782", "picked by hand");
            v.feed(est(3836, 450)); assert.equal(on(), "3782", "stays while the same rail runs");
            v.feed(est(3782, 450)); v.feed(est(3834, 450)); assert.equal(on(), "3834", "the Nano went to another: what runs again");
            v.feed(est(3808, 430)); assert.equal(on(), "3808", "a rail never measured is there too");
            assert((lang === "cs" ? /Teď běží 3808 mV\. Na tomhle napětí ještě není nic změřeno/ : /It runs at 3808 mV now/).test(f.innerHTML) && !/NaN|undefined/.test(f.innerHTML), f.innerHTML.slice(-900));
        }
        nano.learn = {v: 1, mv: 0, mhz: [], pts: []};
        const el = {className: "", innerHTML: "", addEventListener() {}};
        await P.mount(el, {fetch, only: "chiptune", autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})}).refresh();
        assert(/Zatím žádná data/.test(el.innerHTML), "nothing learned yet");
        nano.learn = null;
    });

    await check("krok 126: the Power page has no tuning, the Chips page has only the tuning", async () => {
        nano.auto = "idle"; nano.ct = null; nano.profiles = null;
        const mk = only => { const el = {className: "", innerHTML: "", addEventListener() {}};
            return {el, w: P.mount(el, {fetch, only, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})})}; };
        const pw = mk("power"), ct = mk("chiptune");
        await pw.w.refresh(); await ct.w.refresh();
        assert(/shp-btns/.test(pw.el.innerHTML) && !/shp-cstart|Ladění po čipech/.test(pw.el.innerHTML), "power page");
        assert(/Ladění po čipech/.test(ct.el.innerHTML) && /id="shp-cstart" class="shp-small">/.test(ct.el.innerHTML), ct.el.innerHTML);
        assert(!/shp-btns|shp-night|data-k=/.test(ct.el.innerHTML), "nothing else on the chips panel");
    });

    console.log("== ADR-0056 supply without PD");
    {
        nano.auto = "idle"; nano.wm = 0; nano.soft = 0; nano.boost = "off"; nano.lic = null; nano.sent = [];
        const mk = (lang, only) => { const el = {className: "", innerHTML: "", addEventListener() {}};
            return {el, w: P.mount(el, {fetch, only, lang: () => lang, autoRefreshMs: 0, setTimeout: (f) => { setImmediate(f); return 0; }, now: () => ({getHours: () => 12})})}; };
        const off = k => m => new RegExp(`data-k="${k}"[^>]*disabled`).test(m);
        nano.source = null;
        const pd = mk("cs");
        await pd.w.refresh();
        await check("PD supply: no line about the supply, High free", () => {
            assert(!/shp-src/.test(pd.el.innerHTML) && !off("high")(pd.el.innerHTML), pd.el.innerHTML);
        });
        await check("0.8.37: nothing about the supply on the Power page, only the buttons stay off and say why", async () => {
            for (const s of ["warm", "settle", "load", "hold", "full", "mid", "low", "weak", "aborted"]) {
                for (const lang of ["cs", "en"]) {
                    nano.source = {v: 1, state: s, mv: 27300, w: 104, min: 3, n: 1};
                    const x = mk(lang);
                    await x.w.refresh();
                    const h = x.el.innerHTML;
                    assert(!/shp-src|srcagain/.test(h), s + " " + lang);
                    assert.equal(off("high")(h), s !== "full", s + ": High only after the whole test");
                    assert.equal(off("mid")(h), s !== "mid" && s !== "full", s + ": Mid after its level");
                    assert(!off("low")(h) && !off("standby")(h), s);
                    assert.equal(/title="(Zdroj bez PD tohle|The supply without PD has not)/.test(h), s !== "full", s + " " + lang);
                }
            }
        });
        const ct = mk("cs", "chiptune");
        await ct.w.refresh();
        await check("the Chips page tuning panel says nothing about the supply", () => assert(!/shp-src/.test(ct.el.innerHTML)));
        nano.source = null;
    }

    console.log(`test_sh_power_widget: ${fails} FAIL (${oks} ok)`);
    process.exit(fails ? 1 : 0);
})();
