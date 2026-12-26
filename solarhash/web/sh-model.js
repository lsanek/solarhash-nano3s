/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware for the Avalon Nano 3S – chip and fan model shared by the chip page
 * (sh-chips.html) and the cockpit (sh-cockpit.html, 0.8.0 ADR-0029). Pure functions only,
 * tested by solarhash/web/tests. Moved unchanged out of sh-chips.html.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Model čipů a ventilátoru pro stránku čipů i kokpit (jen výpočty, bez stránky).
 */
var SHModel = (function () {
    "use strict";
    var SH = {
        MHS_PER_PASS: 0.256,

        median: function (a) {
            var s = a.slice().sort(function (x, y) { return x - y; });
            if (!s.length) return 0;
            var m = s.length >> 1;
            return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2;
        },

        /* sh-power Msg "PMW[133750] VIN[27440] GHSspd[6553.00] JTH[20.411]" -> mW or null */
        parsePower: function (resp) {
            var st = resp && resp.STATUS, i, m;
            for (i = 0; st && i < st.length; i++) {
                m = /PMW\[(\d+)\]/.exec(String(st[i].Msg || ""));
                if (m) return parseInt(m[1], 10);
            }
            return null;
        },

        FAN_T_MIN: 70, FAN_T_MAX: 105, FAN_D_MIN: 25, FAN_D_MAX: 100, FAN_FIXED_TMAX: 102, FAN_NIGHT_T: 100,

        /* sh-fan Msg "FIXED[auto] TARGET[0:def 1:85 2:92] ..." -> {fixed: 0|pct, target: [0|degC x3]} or null */
        parseFan: function (resp) {
            var st = resp && resp.STATUS, i, m, t;
            for (i = 0; st && i < st.length; i++) {
                var msg = String(st[i].Msg || "");
                m = /FIXED\[(auto|\d+)\]/.exec(msg);
                t = /TARGET\[0:(def|\d+) 1:(def|\d+) 2:(def|\d+)\]/.exec(msg);
                if (m && t) {
                    var n = /NIGHT\[(off|(\d+) (\d+)-(\d+))\]/.exec(msg), c = /CLOCK\[(\d+):(\d+)\]/.exec(msg);
                    return {
                        fixed: m[1] === "auto" ? 0 : parseInt(m[1], 10),
                        target: [t[1], t[2], t[3]].map(function (x) { return x === "def" ? 0 : parseInt(x, 10); }),
                        /* 0.4.0 firmware has no NIGHT[]: night off, default window */
                        night: n && n[2] ? {cap: parseInt(n[2], 10), from: parseInt(n[3], 10), to: parseInt(n[4], 10)} :
                            {cap: 0, from: 22, to: 7},
                        nightKnown: !!n,
                        clock: c ? {h: parseInt(c[1], 10), m: parseInt(c[2], 10)} : null,
                        /* krok 78: the fan used now in a work mode (Použít / a profile's), RAM: USE[2:65-def] */
                        use: (function (u) {
                            return u ? {mode: +u[1], fixed: u[2] === "a" ? 0 : +u[2], target: u[3] === "def" ? 0 : +u[3]} : null;
                        })(/USE\[(\d):(a|\d+)-(def|\d+)\]/.exec(msg))
                    };
                }
            }
            return null;
        },

        /* who drives the fan (ADR-0008): {own: true, t: hottest-chip target} when the
           running mode has a user target or a fixed duty is set, else the factory PID
           {own: false, t: calibration target on the AVERAGE chip (estats TarT)} */
        fanControl: function (m, fan) {
            var wm = m && m.workmode, t = fan && wm >= 0 && wm < 3 ? fan.target[wm] : 0;
            var night = fan && fan.night && fan.night.cap && fan.clock && SH.isNight(fan.night, fan.clock.h);
            if (night) return {own: true, night: true, cap: fan.night.cap, t: t || SH.FAN_NIGHT_T};
            if (fan && t) return {own: true, t: t};
            if (fan && fan.fixed) return {own: true, t: SH.FAN_FIXED_TMAX};
            return {own: false, t: m ? m.tart : null};
        },
        /* same window rule as the firmware (sh_fan_is_night): [from, to), over midnight */
        isNight: function (n, h) {
            if (!n || !n.cap || n.from === n.to || h < 0 || h > 23) return false;
            return n.from < n.to ? h >= n.from && h < n.to : h >= n.from || h < n.to;
        },
        /* same as the stored settings? (form vs Nano) */
        fanSame: function (a, b) {
            return !!a && !!b && a.fixed === b.fixed && a.target.join() === b.target.join() &&
                a.night.cap === b.night.cap && (!a.night.cap || (a.night.from === b.night.from && a.night.to === b.night.to));
        },
        /* (kept for older tests) target number shown */
        fanTarget: function (m, fan) { return SH.fanControl(m, fan).t; },

        /* stored -> wanted settings: sh-fan arguments to send, in order */
        fanCommands: function (have, want) {
            var out = [], same = want.target[0] === want.target[1] && want.target[1] === want.target[2], i;
            if (same && (have.target[0] !== want.target[0] || have.target[1] !== want.target[1] ||
                    have.target[2] !== want.target[2]))
                out.push("target-all-" + want.target[0]);
            else if (!same)
                for (i = 0; i < 3; i++)
                    if (have.target[i] !== want.target[i]) out.push("target-" + i + "-" + want.target[i]);
            if (have.fixed !== want.fixed) out.push(want.fixed ? "fixed-" + want.fixed : "fixed-auto");
            if (want.night) {
                var hn = have.night || {cap: 0, from: 22, to: 7}, wn = want.night;
                if (!wn.cap && hn.cap) out.push("night-off");
                else if (wn.cap && (wn.cap !== hn.cap || wn.from !== hn.from || wn.to !== hn.to))
                    out.push("night-" + wn.cap + "-" + wn.from + "-" + wn.to);
            }
            return out;
        },

        /* estats|all JSON + board power (mW or null) -> page model */
        model: function (estats, pmw) {
            var rec = estats.STATS[0];
            var sys = rec.MMID0Summary.Sysinfo, hi = rec.MMID0Summary.Hashinfo;
            var hb = rec.HBinfo.HB_0_Info;
            var n = hb.PVT_T0.length, chips = [], i, l;
            var sumV = 0, sumGhs = 0, sumPass = 0, sumFail = 0;
            for (i = 0; i < n; i++) {
                var pass = hb.C_00_00[i], fail = hb.C_00_01[i];
                var cores = 0, fw = 0, mix = [];
                for (l = 0; l < 4; l++) {
                    var cnt = hb["PLLCNT0_" + l][i], f = hb["CF0_" + l][i];
                    cores += cnt;
                    fw += cnt * f;
                    mix.push(cnt);
                }
                var c = {
                    n: i + 1,
                    temp: hb.PVT_T0[i],
                    mv: hb.PVT_V0[i],
                    ghs: pass * SH.MHS_PER_PASS / 1000,
                    err: pass + fail > 0 ? fail * 100 / (pass + fail) : 0,
                    mhz: cores ? fw / cores : 0,
                    mix: mix.map(function (x) { return cores ? x / cores : 0; }),
                    mw: hb.MW0[i]
                };
                sumV += c.mv;
                sumGhs += c.ghs;
                sumPass += pass;
                sumFail += fail;
                chips.push(c);
            }
            var med = SH.median(chips.map(function (c) { return c.ghs; }));
            chips.forEach(function (c) {
                c.w = pmw && sumV ? pmw / 1000 * c.mv / sumV : null;
                c.jth = c.w !== null && c.ghs > 0 ? c.w / (c.ghs / 1000) : null;
                c.lowHash = med > 0 && c.ghs < med * 0.95;
            });
            return {
                chips: chips,
                powerW: pmw ? pmw / 1000 : null,
                ghs: sumGhs,
                jth: pmw && sumGhs ? (pmw / 1000) / (sumGhs / 1000) : null,
                tmax: hi.TMax,
                tavg: hi.TAvg,
                sumMv: sumV,
                railMv: sys.PS && sys.PS[5] ? sys.PS[5] : null,
                err: sumPass + sumFail > 0 ? sumFail * 100 / (sumPass + sumFail) : 0,
                fanPct: sys.FanR, fanRpm: sys.Fan1, tart: hi.TarT, workmode: hi.WORKMODE,
                ver: sys.Ver
            };
        },

        tempClass: function (t) { return t >= 105 ? "b" : t >= 95 ? "w" : ""; },
        errClass: function (e) { return e >= 5 ? "b" : e >= 3 ? "w" : ""; }
    };
    return SH;
})();
if (typeof module !== "undefined" && module.exports) module.exports = SHModel;
