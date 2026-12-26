// SPDX-License-Identifier: Elastic-2.0
// SolarHash firmware for the Avalon Nano 3S – tests of web/sh-chips.html.
// Copyright (c) 2026, Libor Šaněk / SolarHash.
// CZ: Test stránky čipů v náhradním prohlížeči (12 čipů, CZ/EN, chyby sítě).
//
// 1. model: per-chip values computed from a real estats|all reply produced by
//    the SDK's own mc_api_stats_() (estats_all.fixture.json, gen_estats_fixture.c)
// 2. page: the whole page runs in a stub DOM with stub fetch – 12 rows, no NaN,
//    CZ/EN switch, login and network errors.
"use strict";
const fs = require("fs");
const vm = require("vm");
const path = require("path");
const assert = require("assert");

const HTML = fs.readFileSync(path.join(__dirname, "..", "sh-chips.html"), "utf8");
const SCRIPT = /<script>([\s\S]*?)<\/script>/.exec(HTML)[1];
const MODEL = fs.readFileSync(path.join(__dirname, "..", "sh-model.js"), "utf8");
const FIX = JSON.parse(fs.readFileSync(path.join(__dirname, "estats_all.fixture.json"), "utf8"));
let fails = 0, oks = 0;
function check(name, fn) {
    try { fn(); oks++; console.log("  ok: " + name); }
    catch (e) { fails++; console.log("  FAIL: " + name + "\n        " + e.message); }
}
const near = (a, b, eps, what) => assert(Math.abs(a - b) <= eps, `${what}: ${a} vs ${b}`);

// ---- 1. model --------------------------------------------------------------
const mod = {exports: {}};
{
    const c0 = vm.createContext({module: mod, console, JSON, Math, Date, String, parseInt, isNaN, localStorage: undefined});
    vm.runInContext(MODEL.replace("module.exports = SHModel", "void 0"), c0);
    vm.runInContext(SCRIPT, c0);
}
const SH = mod.exports;
const GHS = [560, 549, 539, 538, 531, 551, 554, 551, 557, 532, 540, 551];
const ERR = [1.89, 1.96, 2.05, 3.61, 2.76, 2.04, 2.10, 2.69, 3.34, 2.30, 3.37, 2.23];
const m = SH.model(FIX, 133750);

console.log("== model");
check("12 chips from HB_0_Info", () => assert.equal(m.chips.length, 12));
check("temperature and voltage taken as is", () => {
    assert.deepEqual(m.chips.map(c => c.temp), [80, 87, 94, 92, 99, 95, 80, 77, 100, 95, 94, 81]);
    assert.equal(m.chips[0].mv, 296);
});
check("chip hashrate = PASS × 0.256 MH/s", () => m.chips.forEach((c, i) => near(c.ghs, GHS[i], 0.001, "chip " + c.n)));
check("chip errors = FAIL/(PASS+FAIL), matches firmware ERATIO0", () => m.chips.forEach((c, i) => {
    near(c.err, ERR[i], 0.005, "chip " + c.n);
    near(c.err, FIX.STATS[0].HBinfo.HB_0_Info.ERATIO0[i], 0.005, "ERATIO chip " + c.n);
}));
check("total hashrate = firmware GHSspd", () => near(m.ghs, FIX.STATS[0].MMID0Summary.Hashinfo.GHSspd, 0.05, "GHSspd"));
check("weighted core frequency", () => near(m.chips[0].mhz, (2 * 396 + 10 * 415 + 40 * 435 + 100 * 456) / 152, 1e-9, "mhz"));
check("frequency mix sums to 1", () => m.chips.forEach(c => near(c.mix.reduce((a, b) => a + b, 0), 1, 1e-9, "mix")));
check("estimated chip power sums to board power", () => near(m.chips.reduce((a, c) => a + c.w, 0), 133.75, 1e-9, "W"));
check("board J/TH = 133.75 W / 6.553 TH/s", () => near(m.jth, 133.75 / 6.553, 0.001, "J/TH"));
check("rail voltage and sum of chips", () => { assert.equal(m.railMv, 3450); assert.equal(m.sumMv, 3452); });
check("no power -> no estimates, no NaN", () => {
    const n = SH.model(FIX, null);
    assert.equal(n.powerW, null); assert.equal(n.jth, null);
    n.chips.forEach(c => { assert.equal(c.w, null); assert.equal(c.jth, null); });
});
check("low-hashrate flag below 95 % of median", () => {
    const f = JSON.parse(JSON.stringify(FIX));
    f.STATS[0].HBinfo.HB_0_Info.C_00_00[4] = Math.round(480 * 1000 / 0.256);
    const x = SH.model(f, 133750);
    assert.equal(x.chips[4].lowHash, true);
    assert.equal(x.chips.filter(c => c.lowHash).length, 1);
    assert.equal(m.chips.filter(c => c.lowHash).length, 0);
});
check("parsePower", () => {
    assert.equal(SH.parsePower({STATUS: [{STATUS: "I", Msg: "PMW[133797] VIN[27440] GHSspd[6410.00] JTH[20.873]"}]}), 133797);
    assert.equal(SH.parsePower({STATUS: [{STATUS: "E", Msg: "Unknown option: sh-power"}]}), null);
    assert.equal(SH.parsePower(null), null);
});
check("parseFan", () => {
    assert.deepEqual(SH.parseFan({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:85 2:92] RANGE[70-95] DUTY[25-100]"}]}),
        {fixed: 0, target: [0, 85, 92], night: {cap: 0, from: 22, to: 7}, nightKnown: false, clock: null, use: null});
    assert.deepEqual(SH.parseFan({STATUS: [{STATUS: "I", Msg: "FIXED[40] TARGET[0:80 1:80 2:80] RANGE[70-95] DUTY[25-100]"}]}),
        {fixed: 40, target: [80, 80, 80], night: {cap: 0, from: 22, to: 7}, nightKnown: false, clock: null, use: null});
    assert.deepEqual(SH.parseFan({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:90] NIGHT[35 22-7] RANGE[70-105] DUTY[25-100] CLOCK[23:05]"}]}),
        {fixed: 0, target: [0, 0, 90], night: {cap: 35, from: 22, to: 7}, nightKnown: true, clock: {h: 23, m: 5}, use: null});
    assert.deepEqual(SH.parseFan({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:def] NIGHT[off] RANGE[70-105] DUTY[25-100] CLOCK[?]"}]}).night,
        {cap: 0, from: 22, to: 7});
    /* krok 78: the fan used now in a work mode */
    assert.deepEqual(SH.parseFan({STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:90] NIGHT[0 22-7] NMODE[0 22-7] USE[2:65-def] CLOCK[23:05]"}]}).use,
        {mode: 2, fixed: 65, target: 0});
    assert.equal(SH.parseFan({STATUS: [{STATUS: "E", Msg: "Unknown option: sh-fan"}]}), null);
    assert.equal(SH.parseFan(null), null);
});
check("night window = firmware rule (22-7 over midnight, 1-5 inside a day)", () => {
    const n = {cap: 35, from: 22, to: 7};
    assert.deepEqual([21, 22, 23, 0, 6, 7, 12].map(h => SH.isNight(n, h)), [false, true, true, true, true, false, false]);
    assert.deepEqual([0, 1, 4, 5].map(h => SH.isNight({cap: 35, from: 1, to: 5}, h)), [false, true, true, false]);
    assert.equal(SH.isNight({cap: 0, from: 22, to: 7}, 23), false);
});
check("fanControl at night: quiet night line with the cap, by the Nano's clock", () => {
    const mm = {workmode: 2, tart: 90}, n = {cap: 35, from: 22, to: 7};
    assert.deepEqual(SH.fanControl(mm, {fixed: 0, target: [0, 0, 0], night: n, clock: {h: 23, m: 0}}),
        {own: true, night: true, cap: 35, t: 100});
    assert.deepEqual(SH.fanControl(mm, {fixed: 0, target: [0, 0, 88], night: n, clock: {h: 2, m: 0}}),
        {own: true, night: true, cap: 35, t: 88});
    assert.deepEqual(SH.fanControl(mm, {fixed: 0, target: [0, 0, 0], night: n, clock: {h: 12, m: 0}}), {own: false, t: 90});
    assert.deepEqual(SH.fanControl(mm, {fixed: 0, target: [0, 0, 0], night: n, clock: null}), {own: false, t: 90},
        "clock unknown -> not night (firmware does the same)");
});
check("fanCommands: night on / changed / off", () => {
    const have = {fixed: 0, target: [0, 0, 0], night: {cap: 0, from: 22, to: 7}};
    assert.deepEqual(SH.fanCommands(have, {fixed: 0, target: [0, 0, 0], night: {cap: 35, from: 22, to: 7}}), ["night-35-22-7"]);
    assert.deepEqual(SH.fanCommands(have, {fixed: 0, target: [0, 0, 0], night: {cap: 0, from: 21, to: 6}}), [],
        "window change while off is not sent");
    const on = {fixed: 0, target: [0, 0, 0], night: {cap: 35, from: 22, to: 7}};
    assert.deepEqual(SH.fanCommands(on, {fixed: 0, target: [0, 0, 0], night: {cap: 35, from: 23, to: 6}}), ["night-35-23-6"]);
    assert.deepEqual(SH.fanCommands(on, {fixed: 0, target: [0, 0, 0], night: {cap: 0, from: 22, to: 7}}), ["night-off"]);
    assert.deepEqual(SH.fanCommands(on, {fixed: 0, target: [0, 0, 0], night: null}), [], "old firmware: no night command");
});
check("fanCommands: only what changed, one command for all modes when equal", () => {
    const have = {fixed: 0, target: [0, 0, 0]};
    assert.deepEqual(SH.fanCommands(have, {fixed: 0, target: [0, 0, 0]}), []);
    assert.deepEqual(SH.fanCommands(have, {fixed: 0, target: [85, 85, 85]}), ["target-all-85"]);
    assert.deepEqual(SH.fanCommands(have, {fixed: 0, target: [0, 0, 92]}), ["target-2-92"]);
    assert.deepEqual(SH.fanCommands(have, {fixed: 40, target: [0, 0, 0]}), ["fixed-40"]);
    assert.deepEqual(SH.fanCommands({fixed: 40, target: [85, 85, 85]}, {fixed: 0, target: [0, 0, 0]}),
        ["target-all-0", "fixed-auto"]);
});
check("fanTarget: stored target of the running mode, else calibration TarT", () => {
    const mm = {workmode: 2, tart: 90};
    assert.equal(SH.fanTarget(mm, {fixed: 0, target: [0, 0, 0]}), 90);
    assert.equal(SH.fanTarget(mm, {fixed: 0, target: [0, 0, 86]}), 86);
    assert.equal(SH.fanTarget(mm, {fixed: 0, target: [80, 80, 0]}), 90);
    assert.equal(SH.fanTarget(mm, null), 90);
    assert.equal(m.workmode, FIX.STATS[0].MMID0Summary.Hashinfo.WORKMODE);
});
check("fanControl: own control with a target or a fixed duty, else factory on the average", () => {
    const mm = {workmode: 2, tart: 90};
    assert.deepEqual(SH.fanControl(mm, {fixed: 0, target: [0, 0, 0]}), {own: false, t: 90});
    assert.deepEqual(SH.fanControl(mm, {fixed: 0, target: [0, 0, 97]}), {own: true, t: 97});
    assert.deepEqual(SH.fanControl(mm, {fixed: 40, target: [0, 0, 0]}), {own: true, t: 102});
    assert.deepEqual(SH.fanControl(mm, {fixed: 40, target: [0, 0, 88]}), {own: true, t: 88});
    assert.deepEqual(SH.fanControl(mm, null), {own: false, t: 90});
});
check("colour thresholds", () => {
    assert.equal(SH.tempClass(94), ""); assert.equal(SH.tempClass(95), "w"); assert.equal(SH.tempClass(105), "b");
    assert.equal(SH.errClass(2.99), ""); assert.equal(SH.errClass(3), "w"); assert.equal(SH.errClass(5), "b");
});

// ---- 2. page in a stub DOM -------------------------------------------------
function page(fetchImpl, storedLang) {
    const nodes = {}, store = {sh_lang: storedLang};
    const el = () => ({textContent: "", innerHTML: "", className: "", listeners: {},
        addEventListener(t, f) { this.listeners[t] = f; }});
    const document = {documentElement: {}, hidden: false, addEventListener() {},
        getElementById: id => nodes[id] || (nodes[id] = el())};
    const ctx = {document, console, JSON, Math, Date, String, parseInt, isNaN, Promise,
        fetch: fetchImpl, setTimeout: () => 0, clearTimeout: () => {},
        localStorage: {getItem: k => store[k] || null, setItem: (k, v) => { store[k] = v; }}};
    vm.createContext(ctx);
    vm.runInContext(MODEL.replace("module.exports = SHModel", "void 0"), ctx);
    vm.runInContext(SCRIPT, ctx);
    return {nodes, store, ctx};
}
const resp = (status, body) => Promise.resolve({status, ok: status < 300, json: () => Promise.resolve(body)});
const FAN_MSG = {STATUS: [{STATUS: "I", Msg: "FIXED[auto] TARGET[0:def 1:def 2:def] RANGE[70-95] DUTY[25-100]"}]};
const shCmd = opt => { try { return JSON.parse(opt.body); } catch (e) { return {}; } };
const okFetch = (url, opt) => url.indexOf("estats") >= 0 ? resp(200, FIX)
    : opt && shCmd(opt).command === "sh-fan" ? resp(200, FAN_MSG)
    : resp(200, {STATUS: [{STATUS: "I", Msg: "PMW[133750] VIN[27440] GHSspd[6553.00] JTH[20.411]"}]});
const tick = () => new Promise(r => setImmediate(r));

(async () => {
    console.log("== page");
    let p = page(okFetch);
    await tick(); await tick(); await tick();
    check("12 table rows, values, no NaN", () => {
        const rows = p.nodes.tbody.innerHTML.match(/<tr>/g) || [];
        assert.equal(rows.length, 12);
        assert(!/NaN|undefined/.test(p.nodes.tbody.innerHTML + p.nodes.cards.innerHTML));
        assert(/133,75 W/.test(p.nodes.cards.innerHTML), p.nodes.cards.innerHTML.slice(0, 200));
    });
    check("Czech by default, every column has a description", () => {
        assert.equal(p.nodes.t_title.textContent, "čipy");
        const th = p.nodes.thead.innerHTML.match(/<th title="[^"]{20,}">/g) || [];
        assert.equal(th.length, 9);
    });
    check("switch to English is remembered", () => {
        p.nodes.b_en.listeners.click();
        assert.equal(p.nodes.t_title.textContent, "chips");
        assert.equal(p.store.sh_lang, "en");
        assert(/133\.75 W/.test(p.nodes.cards.innerHTML));
        assert(/^updated /.test(p.nodes.status.textContent), p.nodes.status.textContent);
    });
    p = page(url => url.indexOf("estats") >= 0 ? resp(200, FIX) : resp(400, {}));
    await tick(); await tick(); await tick();
    check("old firmware without sh-power: chips shown, power marked unavailable", () => {
        assert.equal((p.nodes.tbody.innerHTML.match(/<tr>/g) || []).length, 12);
        assert(/starší firmware bez měření příkonu/.test(p.nodes.cards.innerHTML)); // 0.8.2: Czech in Czech
    });
    p = page(() => resp(401, {}));
    await tick(); await tick(); await tick();
    check("not logged in -> login hint", () => {
        assert(/přihlaste/.test(p.nodes.status.textContent));
        assert(/err/.test(p.nodes.status.className));
    });
    p = page(() => Promise.reject(new Error("Failed to fetch")));
    await tick(); await tick(); await tick();
    check("Nano offline -> error status, no crash", () => assert(/neodpovídá/.test(p.nodes.status.textContent)));
    {
        let posts = 0;
        const counting = (url, opt) => {
            if (opt && opt.method === "POST" && shCmd(opt).command === "sh-power") posts++;
            return okFetch(url, opt);
        };
        let now = 1e12;
        p = page(counting);
        p.ctx.Date.now = () => now;
        await tick(); await tick(); await tick();
        for (let i = 0; i < 5; i++) {      // 5 more refreshes within 50 s
            now += 10000;
            await vm.runInContext("refresh()", vm.createContext(p.ctx)).catch(() => {});
        }
        check("sh-power (logged POST) at most once a minute", () => assert(posts <= 1, "POST " + posts + "×"));
    }
    check("page uses only the two documented endpoints (power: sh-power.js, own test)", () => {
        const urls = Array.from(new Set(SCRIPT.match(/"\/api\/v1\/[^"]+"/g)));
        assert.deepEqual(urls.sort(), ['"/api/v1/estats?parameter=all"', '"/api/v1/solarhash"']);
        assert(/<script src="sh-power.js"><\/script>/.test(HTML) && /<section id="pw"><\/section>/.test(HTML));
    });
    const setSel = (p, t0, t1, t2, f) => {
        const g = id => p.ctx.document.getElementById(id);
        g("fan_t0").value = t0; g("fan_t1").value = t1; g("fan_t2").value = t2; g("fan_f").value = f;
    };
    {
        const sent = [];
        let stored = {fixed: 0, target: [0, 0, 0]};
        const fanFetch = (url, opt) => {
            const b = opt ? shCmd(opt) : {};
            if (b.command === "sh-fan") {
                if (b.parameter) {
                    sent.push(b.parameter);
                    const m = /^target-(all|\d)-(\d+)$/.exec(b.parameter), f = /^fixed-(auto|\d+)$/.exec(b.parameter);
                    if (m) [0, 1, 2].forEach(i => { if (m[1] === "all" || +m[1] === i) stored.target[i] = +m[2]; });
                    if (f) stored.fixed = f[1] === "auto" ? 0 : +f[1];
                    return resp(200, {STATUS: [{STATUS: "S", Msg: "ok"}]});
                }
                const t = stored.target.map(x => x || "def");
                return resp(200, {STATUS: [{STATUS: "I", Msg: `FIXED[${stored.fixed || "auto"}] TARGET[0:${t[0]} 1:${t[1]} 2:${t[2]}] RANGE[70-95] DUTY[25-100]`}]});
            }
            return okFetch(url, opt);
        };
        p = page(fanFetch);
        await tick(); await tick(); await tick(); await tick();
        check("fan panel: state + control line, 3 target selects + duty (0.6.4: no quiet night), Czech help and risk", () => {
            const g = p.nodes.fan_grid.innerHTML;
            assert.equal((g.match(/<select/g) || []).length, 4);
            assert.equal((g.match(/<option value="\d+">\d+ °C/g) || []).length, 3 * 36);
            assert.equal((g.match(/<option value="\d+">\d+ %/g) || []).length, 76, "duty 25..100 by 1 %");
            assert(!/nejvýš \d+ %|Noční tichý režim|fan_nc/.test(g), "0.6.4: no quiet night fan");
            assert(/tovární/.test(g) && /automaticky/.test(g) && /Nejteplejší čip/.test(g));
            assert(/^Teď: ventilátor \d+ % · [\d\s\u00a0]+ ot\..*průměr \d+ °C$/.test(p.nodes.fan_now.textContent), p.nodes.fan_now.textContent);
            assert.equal(p.nodes.fan_ctl.textContent, "Řízení: tovární (Canaan) – průměr čipů na 90 °C");
            assert(/113 °C/.test(p.nodes.fan_risk.textContent));
            assert(!/NaN|undefined/.test(g + p.nodes.fan_now.textContent));
        });
        setSel(p, "85", "85", "85", "40");
        p.nodes.b_fan_save.listeners.click();
        for (let i = 0; i < 12; i++) await tick();
        check("save sends only the changes, in order, then shows saved; now-line says own control", () => {
            assert.equal(p.nodes.fan_ctl.textContent, "Řízení: SolarHash – nejteplejší čip na 85 °C");
            assert.deepEqual(sent, ["target-all-85", "fixed-40"]);
            assert.equal(p.nodes.fan_status.textContent, "uloženo");
            assert(/<option value="85" selected>/.test(p.nodes.fan_grid.innerHTML));
            assert(/<option value="40" selected>/.test(p.nodes.fan_grid.innerHTML));
        });
        sent.length = 0;
        setSel(p, "85", "85", "85", "40");
        p.nodes.b_fan_save.listeners.click();
        for (let i = 0; i < 6; i++) await tick();
        check("save without a change sends nothing", () => {
            assert.equal(sent.length, 0);
            assert.equal(p.nodes.fan_status.textContent, "beze změny");
        });
    }
    p = page((url, opt) => opt && shCmd(opt).command === "sh-fan" ? resp(200, {STATUS: [{STATUS: "E", Msg: "Unknown option: sh-fan"}]}) : okFetch(url, opt));
    await tick(); await tick(); await tick(); await tick();
    {
        // flaky Wi-Fi: the first two sh-fan requests are lost, the third gets through
        let lost = 0;
        p = page((url, opt) => {
            if (opt && shCmd(opt).command === "sh-fan" && lost < 2) { lost++; return Promise.reject(new TypeError("Failed to fetch")); }
            return okFetch(url, opt);
        });
        p.ctx.retryWait = () => Promise.resolve();
        for (let i = 0; i < 12; i++) await tick();
        check("lost sh-fan requests are retried at once (Wi-Fi), panel loads without a reload", () => {
            assert.equal(lost, 2);
            assert.equal((p.nodes.fan_grid.innerHTML.match(/<select/g) || []).length, 4);
        });
    }
    {
        let calls = 0;
        p = page((url, opt) => {
            if (opt && shCmd(opt).command === "sh-fan") { calls++; return resp(401, {}); }
            return okFetch(url, opt);
        });
        p.ctx.retryWait = () => Promise.resolve();
        for (let i = 0; i < 8; i++) await tick();
        check("an answer (401) is not retried", () => assert.equal(calls, 1));
    }
    check("firmware without sh-fan: panel says so, no selects, chips still shown", () => {
        assert.equal(p.nodes.fan_grid.innerHTML, "");
        assert(/starší firmware/.test(p.nodes.fan_status.textContent)); // 0.8.2: Czech in Czech
        assert.equal((p.nodes.tbody.innerHTML.match(/<tr>/g) || []).length, 12);
    });
    {
        // Nano still starting when the page opened: first sh-fan read fails, a later refresh retries
        let fanUp = false, now = Date.now() + 1e6;
        p = page((url, opt) => opt && shCmd(opt).command === "sh-fan" ?
            (fanUp ? resp(200, FAN_MSG) : resp(504, {})) : okFetch(url, opt));
        p.ctx.Date.now = () => now;
        await tick(); await tick(); await tick(); await tick();
        const failed = p.nodes.fan_grid.innerHTML === "";
        const loadingShown = /načítám|nelze načíst/.test(p.nodes.fan_status.textContent);
        fanUp = true;
        now += 5000;
        await vm.runInContext("refresh()", vm.createContext(p.ctx)).catch(() => {});
        await tick(); await tick();
        const tooEarly = p.nodes.fan_grid.innerHTML === "";
        now += 6000;
        await vm.runInContext("refresh()", vm.createContext(p.ctx)).catch(() => {});
        for (let i = 0; i < 6; i++) await tick();
        check("0.6.3: fan settings unreadable at start are retried after 10 s (not a minute), user sees why", () => {
            assert(failed, "first read should fail");
            assert(loadingShown, "status says loading / cannot read: " + p.nodes.fan_status.textContent);
            assert(tooEarly, "no retry within 5 s");
            assert.equal((p.nodes.fan_grid.innerHTML.match(/<select/g) || []).length, 4);
            assert.equal(p.nodes.fan_status.textContent, "");
        });
    }
    {
        // 0.4.1: settings re-read once a minute; a lost read keeps the form; a change
        // made elsewhere shows up; night saved; firmware version change -> reload banner
        let msg = "FIXED[auto] TARGET[0:def 1:def 2:90] NIGHT[off] RANGE[70-105] DUTY[25-100] CLOCK[12:00]";
        let down = false, now = Date.now() + 2e6, ver = "25120101_0.4.1";
        const sent = [];
        const est = () => { const f = JSON.parse(JSON.stringify(FIX)); f.STATS[0].MMID0Summary.Sysinfo.Ver = ver; return f; };
        p = page((url, opt) => {
            if (url.indexOf("estats") >= 0) return resp(200, est());
            const b = opt ? shCmd(opt) : {};
            if (b.command === "sh-fan") {
                if (down) return Promise.reject(new TypeError("Failed to fetch"));
                if (b.parameter) {
                    sent.push(b.parameter);
                    const n = /^night-(\d+)-(\d+)-(\d+)$/.exec(b.parameter);
                    if (n) msg = msg.replace(/NIGHT\[[^\]]*\]/, `NIGHT[${n[1]} ${n[2]}-${n[3]}]`);
                    return resp(200, {STATUS: [{STATUS: "S", Msg: "ok"}]});
                }
                return resp(200, {STATUS: [{STATUS: "I", Msg: msg}]});
            }
            return okFetch(url, opt);
        });
        p.ctx.Date.now = () => now;
        p.ctx.retryWait = () => Promise.resolve();
        for (let i = 0; i < 8; i++) await tick();
        const g = id => p.ctx.document.getElementById(id);
        const selsOf = html => (html.match(/<select/g) || []).length;
        // fill the stub "form" with what the page rendered
        const syncForm = () => {
            const h = p.nodes.fan_grid.innerHTML;
            ["fan_t0", "fan_t1", "fan_t2", "fan_f"].forEach(id => {
                const sec = h.split('id="' + id + '"')[1] || "";
                const sel = /<option value="(\d+)" selected>/.exec(sec.split("</select>")[0]);
                g(id).value = sel ? sel[1] : "0";
            });
        };
        syncForm();
        check("0.6.4 panel: 4 selects enabled, no quiet night", () => {
            assert.equal(selsOf(p.nodes.fan_grid.innerHTML), 4);
            assert(!/disabled/.test(p.nodes.fan_grid.innerHTML));
            assert(!/fan_nc|Noční tichý/.test(p.nodes.fan_grid.innerHTML));
        });
        down = true;
        now += 61000;
        await vm.runInContext("refresh()", vm.createContext(p.ctx)).catch(() => {});
        for (let i = 0; i < 10; i++) await tick();
        check("a lost periodic read keeps the form and says it is not checked", () => {
            assert.equal(selsOf(p.nodes.fan_grid.innerHTML), 4);
            assert(/nepodařilo ověřit/.test(p.nodes.fan_status.textContent), p.nodes.fan_status.textContent);
            assert.equal(p.nodes.fan_ctl.textContent, "Řízení: SolarHash – nejteplejší čip na 90 °C");
        });
        down = false;
        msg = msg.replace("2:90", "2:86");   // changed elsewhere (another tab)
        now += 61000;
        await vm.runInContext("refresh()", vm.createContext(p.ctx)).catch(() => {});
        for (let i = 0; i < 10; i++) await tick();
        check("a change made elsewhere appears within a minute, form updated", () => {
            assert.equal(p.nodes.fan_ctl.textContent, "Řízení: SolarHash – nejteplejší čip na 86 °C");
            assert(/změnilo/.test(p.nodes.fan_status.textContent), p.nodes.fan_status.textContent);
            assert(/<option value="86" selected>/.test(p.nodes.fan_grid.innerHTML));
        });
        syncForm();
        p.nodes.b_fan_save.listeners.click();
        for (let i = 0; i < 8; i++) await tick();
        check("0.6.4: saving the fan form never sends a quiet night command", () => {
            assert(!sent.some(c => /^night-/.test(c)), sent.join(","));
        });
        syncForm();
        g("fan_t2").value = "80";          // user is editing ...
        msg = msg.replace("2:86", "2:84");
        now += 61000;
        await vm.runInContext("refresh()", vm.createContext(p.ctx)).catch(() => {});
        for (let i = 0; i < 10; i++) await tick();
        check("a periodic read never overwrites what the user is editing", () => {
            assert.equal(g("fan_t2").value, "80");
            assert(/<option value="86" selected>/.test(p.nodes.fan_grid.innerHTML), "form not re-rendered");
        });
        check("no version banner while the firmware stays the same", () => assert.notEqual(p.nodes.verbanner.hidden, false));
        ver = "25120101_0.4.2";
        now += 10000;
        await vm.runInContext("refresh()", vm.createContext(p.ctx)).catch(() => {});
        for (let i = 0; i < 4; i++) await tick();
        check("firmware version change -> banner asks for F5", () => {
            assert.equal(p.nodes.verbanner.hidden, false);
            assert(/0\.4\.1 → 25120101_0\.4\.2|0\.4\.1 → .*0\.4\.2/.test(p.nodes.verbanner.textContent), p.nodes.verbanner.textContent);
            assert(/F5/.test(p.nodes.verbanner.textContent));
        });
    }
    console.log("test_sh_chips: " + fails + " FAIL (" + oks + " ok)");
    process.exit(fails ? 1 : 0);
})();
