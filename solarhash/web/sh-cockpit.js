/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware for the Avalon Nano 3S – the cockpit: the main page and its detail pages
 * (0.8.0, ADR-0029, design approved by Libor 11. 12. 2026, canvas "SolarHash kokpit").
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Kokpit – hlavní stránka a podstránky (jen čte a posílá příkazy, které firmware má).
 *
 * One page (sh-cockpit.html), the detail pages are views of it (#/vykon, #/cipy ...).
 * It only reads what the firmware already serves and only sends commands that exist:
 *   reads  GET  /api/v1/estats?parameter=all, /api/v1/dashboard
 *          POST /api/v1/solarhash sh-power, sh-tune, sh-fan, sh-health, sh-net, sh-flash
 *          POST /runlog "sh-profiles.json" (0.8.5, the five Boost profiles)
 *          POST /runlog "sh-hist.json", "sh-pool.json" (0.8.7, hours and the pool's web, ADR-0035)
 *          POST /runlog "sh-pools.json" (0.8.9, the pool list, ADR-0036); writes sh-pools set/del
 *   writes sh-fan target/fixed, sh-tune chip-N-±MHz / chip-all-0 / volt-mV / guard-0 /
 *          slot-store|use|edit|name|drop (0.8.5, ADR-0034), sh-health clear,
 *          sh-wifi usb-reset, /api/v1/led, /api/v1/password, /api/v1/system/reboot,
 *          DELETE /api/v1/session (log out)
 * Power, Boost and night mode are the tested power widget (sh-power.js) mounted on the
 * Výkon page. What the firmware cannot do yet the page says in words ("přijde ve verzi
 * 0.8.x") and shows no made-up numbers. Manual chip offsets are not stored: the firmware
 * watchdog returns the Boost profile 15 min after the last command unless saved.
 *
 * The pure functions (C.derive, C.alerts, C.dayBands, ...) are tested by
 * solarhash/web/tests/test_sh_cockpit.js; the view runs there against a stub Nano.
 */
(function (root) {
    "use strict";
    var SH = root.SHModel || (typeof require === "function" ? require("./sh-model.js") : null);
    var P = root.SHPower || (typeof require === "function" ? require("./sh-power.js") : null);
    var DONATE_ADDR = "lsanek@coinos.io",
        SUPPORT_MAIL = "firmware@solarhash.cz", /* Libor 24. 12. 10:48 */
        DONATE_WEB = "https://coinos.io/lsanek",
        DONATE_LNURL = "LNURL1DP68GURN8GHJ7CM0D9HX7UEWD9HJ7TNHV4KXCTTTDEHHWM30D3H82UNVWQHKCUMPDEJKK3A93AQ";

    /* ---- texts ---------------------------------------------------------------------- */
    /* 0.8.2 (Libor 11. 12.): Czech entirely in Czech, English entirely in English – no word of
       the other language (tests/test_sh_cockpit.js checks both dictionaries and every page).
       Kept in both: units, Wi-Fi, pool, Boost (the name of Libor's mode), Nano, Canaan,
       SolarHash, firmware, LED, USB, MAC, IP. */
    var TXT = {
        cs: {
            back: "‹ KOKPIT", logout: "ODHLÁSIT", updated: "aktualizováno", stale: "Nano neodpovídá – údaje jsou z {t}",
            login: "Nejste přihlášeni.", loginBtn: "Přihlásit se", neterr: "Nano neodpovídá", loading: "Načítám údaje z Nana: {n} z {all}, běží {t} s", oldVals: "Hodnoty jsou z {at}, čerstvé se načítají: {n} z {all}, běží {t} s",
            later: "Přijde ve verzi {v}.", ok: "Nano příkaz přijalo.", err: "Nano příkaz nepřijalo",
            pages: {vykon: "VÝKON", teploty: "TEPLOTY · VENTILÁTOR", cipy: "ČIPY", zdroj: "ZDROJ", sit: "SÍŤ · POOL",
                den: "DEN · ZDRAVÍ", vystrahy: "VÝSTRAHY", svetlo: "SVĚTLO · ZVUKY", system: "SYSTÉM",
                pooly: "POOLY", aktualizace: "AKTUALIZACE FIRMWARU"},
            modes: {low: "ÚSPORNÝ", mid: "STŘEDNÍ", high: "VYSOKÝ", boost: "BOOST", standby: "POHOTOVOST", stopped: "STOJÍ"},
            modeName: {low: "Úsporný", mid: "Střední", high: "Vysoký", standby: "Pohotovost"},
            lcd: {ths: "TH/s", mhz: "MHz", jth: "J/TH", w: "W", tmax: "°C MAX", err: "CHYBY Ø %", rej: "ODMÍT. %"},
            warn: "VÝSTRAHA", caut: "POZOR",
            chip: "ČIP ", chipT: "Čip ", rpm: "ot./min", gauge: "Výkon těžby",
            /* 0.8.1 (Libor 11. 12.): every window explains itself under the mouse */
            tip: {
                warn: "VÝSTRAHA – červeně: něco vážného (pojistka vypnula Boost, čip na 105 °C, těžba stojí, chybí čip). Klikněte pro výstrahy.",
                caut: "POZOR – oranžově: hlídání ubralo přes 10 MHz, čip s chybami nad 2,5 %, restart čipů, pool nebo slabá Wi-Fi. Klikněte pro výstrahy.",
                ths: "Výkon těžby teď v TH/s (měření Nana).", mhz: "Průměrná skutečná frekvence 12 čipů teď (měří čipy). Mění se s režimem, Boostem, hlídáním příkonu i ručním laděním.",
                w: "Příkon desky teď. Originální zdroj: nad 140,8 W (průměr za 15 s) Nano samo ubírá po 1 MHz. Silnější zdroj: Boost z hledání drží strop ze stránky Zdroj, jeho Laděný nejvýš 168 W, ruční profily hlídají jen teplotu 105 °C. Bez profilu nad 155 W varování a po 30 s restart Nana. Vždy: nad 175 W (3 měření za sebou) Canaan vypne napájení čipů.", tmax: "Nejteplejší čip. Ochrana čipů 105 °C.",
                jth: "Účinnost teď: příkon desky / výkon těžby, v J/TH. Čím méně, tím lépe.",
                err: "Průměrná chybovost všech čipů. Oranžově nad 2,5 %. Podrobnosti na stránce Čipy.",
                rej: "Podíl výsledků, které pool odmítl.", modes: "Režim, ve kterém Nano teď jede. Klikněte pro přepnutí na stránce Výkon.",
                logout: "Odhlásit z webu Nana.", lang: "Jazyk stránek",
                vykon: "Výkon těžby teď, průměr od startu, frekvence, napětí společné větve čipů (mV) a účinnost J/TH. Klikněte: režimy, Boost, noční režim.",
                teploty: "Nejteplejší čip, průměr čipů a otáčky ventilátoru. Klikněte: cíl teploty a otáčky.",
                zdroj: "Budík: napětí adaptéru – zelená 27–30 V, oranžová 12–27 V, červená 12 V a méně. Sloupec: příkon desky – zelená do 140 W, oranžová 141–150 W, červená nad 150 W. Pod tím hlídání (kdy Nano ubírá) nebo ochrana 155 W (30 s, pak restart Nana). Klikněte: hlídání a pojistky.",
                cipy: "Teplota každého z 12 čipů; oranžově čip od 99 °C nebo s chybami nad 2,5 %. Klikněte: výkon po čipech a ruční ladění.",
                sit: "Wi-Fi: síla signálu, kvalita spojení a IP adresa Nana. Klikněte: MAC adresa, restart Wi-Fi.",
                pool: "Pool, kam Nano těží: zkrácený název, podíl výkonu, nejlepší výsledek, přijato, odmítnuto a odezva. Klikněte: seznam poolů a statistiky.",
                r: {poolN: "kolik procent práce pool opravdu dostává. Když je těžba rozdělená, je to podíl za posledních 10 minut. Jinak má všechno pool, na kterém se právě těží.",
                    best: "Nejlepší výsledek od startu Nana: jeho obtížnost. k = tisíce, M = miliony, G = miliardy, T = biliony. Čím vyšší, tím blíž byl k nalezení bloku.",
                    acc: "Výsledky, které pool od startu Nana přijal.", rej: "Výsledky, které pool od startu Nana odmítl (např. přišly pozdě).",
                    ping: "Odezva poolu v milisekundách: Nano → pool → zpět. Čím méně, tím lépe.",
                    v2: "Nano právě těží přes Stratum V2: spojení je šifrované a pool přes něj už přijal výsledek. Když tu nápis není, přes V2 netěží.",
                    v2again: "Stratum V2 se vrací: spojení na chvíli vypadlo a Nano se připojuje znovu samo. Kdo má práci teď, ukazují podíly poolů nahoře, důvod výpadku je na stránce Pooly.",
                    dbm: "Síla signálu Wi-Fi v dBm. Je to záporné číslo – čím blíž k 0, tím lépe: kolem −50 výborný, −67 dobrý, −75 slabý, pod −80 spojení vypadává.",
                    qual: "Kvalita spojení Wi-Fi podle ovladače, 0–100 %. Zeleně od 60 %, oranžově od 35 %, pod tím červeně.",
                    ip: "Adresa Nana v domácí síti – na ní se otevírá tento web."},
                den: "Hodiny Nana, průběh dne (modře noční režim) a zásahy pojistky dnes. Klikněte: zdraví Nana.",
                lamps: "Kontrolky: zeleně v pořádku, oranžově pozor, červeně zásah, šedě neplatí. Najeďte na kontrolku pro vysvětlení.",
                hist: "Průměrný výkon těžby v každé hodině dneška (Nano měří každou minutu). Najeďte na sloupec pro hodnoty.",
                stat: "Jak dlouho Nano běží, energie a restarty za dnešek, tento týden a tento měsíc.",
                st: {elapsed: "Jak dlouho Nano těží od posledního startu.",
                    eDay: "Energie, kterou Nano dnes odebralo ze zdroje (měření na vstupu, i s ventilátorem).",
                    eWeek: "Energie od pondělí tohoto týdne. Dny se ukládají od verze 0.8.12.",
                    eMonth: "Energie od 1. dne tohoto měsíce. Dny se ukládají od verze 0.8.12.",
                    rDay: "Kolikrát se dnes těžba spustila: zapnutí, restart Nana nebo těžby, aktualizace. 0 = dnes bez restartu.",
                    rWeek: "Spuštění těžby od pondělí tohoto týdne. Počítá se od verze 0.8.12.",
                    rMonth: "Spuštění těžby od 1. dne tohoto měsíce. Počítá se od verze 0.8.12."},
                plight: "Co světlo právě ukazuje, vaše barva, kdy zhasíná a které zvuky jsou zapnuté. Klikněte: nastavení světla a zvuků.",
                psys: "Verze firmwaru. Klikněte: restart, heslo, jazyk, odhlášení.",
                l: {pool: "Pool odpovídá a přijímá práci.", wifi: "Signál Wi-Fi aspoň 30 %.", chips: "Všech 12 čipů těží.",
                    boost: "Běží Boost (uložený bod).", guard: "Hlídání příkonu Boostu; číslo = o kolik MHz teď jede níž.",
                    fan: "Ventilátor řídí automatika (ne pevné otáčky).", night: "Noční režim zapnutý (od–do).",
                    chipErr: "Některý čip má chyby nad 2,5 %.", fuse: "Pojistka příkonu vypnula nebo odložila Boost.",
                    standby: "Nano je v pohotovosti: netěží, je v síti.", search: "Běží Najít Boost nebo Použít.",
                    wifiReset: "Dnes se restartoval Wi-Fi adaptér (výpadek Wi-Fi)."}
            },
            d: {vykon: "VÝKON", teploty: "TEPLOTY · VENTILÁTOR", zdroj: "ZDROJ", cipy: "ČIPY", sit: "SÍŤ", den: "DEN · ZDRAVÍ",
                poolN: "POOL {n}", bestSh: "NEJLEPŠÍ", ip: "IP ADRESA", poolCap: "POOL",
                avg: "průměr", target: "cíl", max: "MAX", mean: "PRŮMĚR", vent: "VENT.", vin: "VSTUP", pwr: "PŘÍKON",
                guard: "hlídání 148,5 · pojistka 150", guardS: "hlídání 140 · adaptér 140 W", guardL: "hlídání {g} · strop {l} W", guardOff: "ochrana 155 W · 30 s", guardFree: "nad 155 W vypne", protect: "cíl {t} °C · ochrana 105 °C", fanRpm: "{r} ot./min",
                adapter: "USB-C {w} W · ≈ {a} A", wifi: "WI-FI", pool: "POOL", acc: "PŘIJATO", rej: "ODMÍTNUTO",
                ping: "ODEZVA", night: "NOC {m} {f}–{t}", nightOff: "NOČNÍ REŽIM VYPNUTÝ", now: "TEĎ", health0: "0 ZÁSAHŮ POJISTKY", wear: "OPOTŘEBENÍ PAMĚTI", wearRo: "NEZAPISUJE",
                wearTip: "Opotřebení paměti Nana: {p} %. Nejpoužívanější blok byl smazán {n}×, počítáme s životností {l} smazání. Vadných bloků: {b} (několik od výroby je normální). Počítá se od instalace firmwaru přes USB.", wearRoTip: "Nano po chybě paměti přestalo zapisovat. Nastavení se teď neuloží. Restartujte Nano; když se to vrátí, paměť je vadná.",
                healthN: "{n}× ZÁSAH POJISTKY", chipsOk: "{n}/12 v práci",
                /* 0.8.11 (Libor 12. 12.): errors of all chips, the best and the worst chip */
                errAvg: "CHYBY Ø", best: "NEJLEPŠÍ", worst: "NEJHORŠÍ", chipShort: "č. {c}"},
            ped: {lamps: "KONTROLKY", hist: "VÝKON TĚŽBY DNES · TH/s", stat: "STATISTIKA", sys: "SYSTÉM", log: "ZÁZNAM",
                light: "SVĚTLO · ZVUKY", histNone: "Nano zatím sbírá data – první hodina za minutu.",
                histAvg: "průměr dne: Nano {v} TH/s · pool {p} TH/s", histHour: "{h}:00 Nano – {v} TH/s, {w} W, {e} Wh, nejteplejší {c} °C",
                histPool: "{h}:00 pool – {v} TH/s (přijatá práce)", legNano: "Nano (měří samo)", legPool: "pool (přijatá práce)",
                elapsed: "Běží", eDay: "Energie dnes", eWeek: "Energie týden", eMonth: "Energie měsíc",
                rDay: "Restarty dnes", rWeek: "Restarty týden", rMonth: "Restarty měsíc",
                boost: "Boost", fw: "Firmware"},
            lamps: {pool: "POOL", wifi: "SIGNÁL WI-FI", chips: "12 ČIPŮ", boost: "BOOST", guard: "HLÍDÁNÍ", fan: "VENT. AUTOMAT.",
                night: "NOC", chipErr: "CHYBY ČIPU", fuse: "POJISTKA", standby: "POHOTOVOST", search: "HLEDÁNÍ", wifiReset: "RESTART WI-FI"},
            /* krok 88 (Libor 19. 12. 15:59): on Výstrahy each lit item says what happened and what to do */
            ald: {pover: "Příkon je nad 155 W. Do 30 s ho snižte (Boost nebo profil), jinak se Nano restartuje.",
                plast: "Nano se samo restartovalo kvůli příkonu nad 155 W. Snižte profil nebo Boost (stránka Výkon nebo Čipy).",
                "fuse-stop": "Nejteplejší čip třikrát dosáhl 105 °C, Nano proto profil dál nenasazuje. Přidejte ventilátor nebo uberte a profil zapněte znovu.",
                "fuse-wait": "Příkon byl nad pojistkou, Nano vrátilo tovární nastavení. Boost se vrátí sám o 4 MHz níž.",
                hot: "Nejteplejší čip dosáhl 105 °C, Nano vrátilo tovární nastavení. Přidejte ventilátor nebo uberte frekvenci.",
                stopped: "Nano netěží (není to Pohotovost). Zkontrolujte pool a Wi-Fi, případně Nano restartujte.",
                chips: "Některý čip se nerozběhl. Hlídač čipů sám restartuje těžbu; když to nepomůže, odpojte Nano na 10 s.",
                gave: "Ani 3 restarty těžby nepomohly. Odpojte Nano ze zásuvky na 10 s.",
                low: "Hlídání příkonu ubralo frekvenci, aby příkon nepřekročil mez (stránka Zdroj). Bod profilu je na tento zdroj vysoko.",
                err: "Čip počítá s chybami. Na stránce Čipy mu uberte 2–4 MHz a po 5 min zkontrolujte chyby.",
                restart: "Čip přestal dávat výsledky, hlídač restartoval těžbu. Když se to opakuje, uberte čipu frekvenci.",
                pool: "Pool neodpovídá nebo odmítá spojení. Zkontrolujte pool na stránce Síť a pool.",
                wifi: "Signál Wi-Fi je slabý, Nano může vypadávat. Přibližte Nano k routeru.",
                wifiReset: "Dnes vypadla Wi-Fi a Nano restartovalo Wi-Fi adaptér ({n}×). Když se to opakuje, zkontrolujte signál."},
            lampLit: "Kontrolka {l} svítí",
            al: {
                fuseStop: "Profil stojí: čip měl třikrát 105 °C", reapply: "NASADIT ZNOVU", reapplied: "Profil se nasadí do 10 s.", fuseWait: "Pojistka příkonu – Boost se vrátí za {t}",
                hot: "Čip {c} má {t} °C (ochrana 105 °C)", stopped: "Těžba stojí", chips: "V práci jen {n} z 12 čipů",
                low: "Hlídání ubralo {n} MHz", chipErr: "Čip {c} má {e} % chyb", chipRestart: "Hlídač restartoval těžbu (čip {c})",
                chipGave: "Čip {c} nedává výsledky ani po 3 restartech", pool: "Pool neodpovídá", wifi: "Slabý signál Wi-Fi ({q} %)",
                /* ADR-0045 (Libor 17. 12.) */
                pover: "Pozor, výkon dosáhl limitu 155 W. Pokud se výkon nesníží pod tuto hranici, miner bude restartován.",
                poverLeft: "Restart za {s} s", poverNow: "Restartuje se…",
                plast: "Nano se {t} restartovalo: příkon byl 30 s nad 155 W ({w} W). Nastavení zůstalo stejné – změňte ho (snižte Boost nebo profil), jinak se restart bude opakovat.",
                plastLink: "Nastavit výkon"},
            vy: {warnT: "VÝSTRAHA – rozsvítí se červeně", cautT: "POZOR – rozsvítí se oranžově", now: "TEĎ SVÍTÍ",
                none: "Nic nesvítí – vše v pořádku.", ack: "POTVRDIT", acked: "Potvrzeno – kontrolka zhasne, dokud se neobjeví něco nového.",
                rulesW: ["Pojistka příkonu odložila Boost", "Profil stojí: čip měl třikrát 105 °C", "Příkon nad 155 W – odpočet 30 s do restartu", "Nano se za posledních 24 h restartovalo kvůli příkonu nad 155 W", "Čip na 105 °C a víc", "Těžba stojí", "Méně než 12 čipů v práci", "Čip nedává výsledky ani po 3 restartech"],
                rulesC: ["Hlídání příkonu ubralo víc než 10 MHz", "Čip s chybami nad 2,5 %", "Hlídač restartoval těžbu kvůli čipu", "Pool neodpovídá", "Signál Wi-Fi pod 30 %"],
                log: "ZÁZNAM UDÁLOSTÍ", logNone: "Žádné události.", chipN: "čip {c}",
                fewer: "méně než 12 čipů", enumN: "při startu nalezeno {n} čipů", crcN: "čip {c}: {n}× chyba spojení", riN: "čip {c}: chyba registru"},
            /* krok 242 (ADR-0103, Libor 30. 12.) */
            sg: {title: "ZPRÁVY NA SIGNAL", intro: "Nano vám napíše na telefon, když se něco stane. Nastavení zabere asi 2 minuty.",
                s1: "1. Naskenujte kód telefonem", s1t: "V Signalu se otevře robot CallMeBot ({n}). Když máte tuto stránku otevřenou v telefonu, stačí tlačítko.", open: "OTEVŘÍT V SIGNALU",
                s2: "2. Pošlete mu tuto zprávu", s2t: "Musí být přesně takto, anglicky.", hide: "Číslo nechte v Signalu skryté (nastavení soukromí, od začátku skryté je). Robot vám pak místo čísla dá kód a vaše číslo nebude znát robot ani Nano.", copy: "KOPÍROVAT", copied: "ZKOPÍROVÁNO",
                s3: "3. Vložte jeho odpověď", s3t: "Do pár minut vám robot pošle klíč (apikey). Vložte sem celou jeho odpověď, stránka si klíč najde sama.",
                key: "Odpověď robota nebo klíč", to: "Vaše číslo s předvolbou – jen když v odpovědi není kód", name: "Jméno Nana ve zprávě (nemusí být)", save: "ULOŽIT A POSLAT ZKOUŠKU",
                badKey: "V odpovědi robota není klíč. Hledejte slovo apikey a za ním číslo.", badTo: "V odpovědi není kód účtu. Napište číslo i s předvolbou, třeba +420 777 123 456.",
                help: "Robot neodpovídá? Číslo se občas mění, platné je vždy na", web: "stránce CallMeBot",
                row: "Zprávy na Signal", state: "Stav", none: "NENASTAVENO", fail: "NEODCHÁZEJÍ", set: "NASTAVIT",
                on: "ZAPNUTO", off: "VYPNUTO", offNote: "Zprávy jsou vypnuté.", to3: "Chodí na účet v Signalu", ends: "končí na {n}",
                pick: "CO MÁ CHODIT", pickHide: "SKRÝT VÝBĚR", yes: "ANO", no: "NE", test: "POSLAT ZKOUŠKU", change: "ZMĚNIT ČÍSLO NEBO KLÍČ", back: "ZPĚT", del: "SMAZAT", sure: "Opravdu smazat účet i klíč z Nana? Klikněte znovu.",
                kinds: {heat: "Přehřátí: čip má 105 °C nebo víc", stop: "Těžba stojí déle než 2 minuty", chips: "Nepracují všechny čipy (10 minut)", pool: "Pool neodpovídá (3 minuty)",
                    guard: "Zásah ochrany: Boost vypnutý nebo restart kvůli příkonu", boot: "Nano znovu běží po výpadku proudu nebo pádu", block: "Nalezený blok", err: "Čip má moc chyb (10 minut)"},
                end: "Napsat i to, že je problém pryč", keepNote: "Co necháte prázdné, zůstane uložené.",
                last: {"-": "Zatím se nic neposílalo.", ok: "Poslední zpráva odešla v {t}.", refused: "CallMeBot zprávu odmítl ({t}). Zkontrolujte číslo a klíč.", busy: "CallMeBot je přetížený ({t}), Nano to zkusí znovu.",
                    "no answer": "CallMeBot neodpověděl ({t}). Zpráva mohla přijít, podívejte se do Signalu.", net: "Nano se nedostalo na internet ({t}), zkusí to znovu.", tls: "Zabezpečené spojení s CallMeBot se nepovedlo ({t}), Nano to zkusí znovu."},
                wait: "Posílám zprávu na Signal, nejdéle {t}", waitLong: "Zpráva čeká na odeslání.",
                note: "Zprávy posílá služba CallMeBot. Je zdarma, není naše, vidí text zpráv (a číslo, když ho v Signalu nemáte skryté) a může mít výpadek. Když robota v Signalu zablokujete, uložený klíč už nikomu nebude k ničemu. Bez proudu nebo Wi-Fi Nano psát nemůže, ozve se, až zase poběží."},
            hk: {start: "Start Nana", unclean: "Konec bez vypnutí", chip: "Restart čipů", gave: "Čip vzdán", wifi: "Restart Wi-Fi adaptéru",
                boot: "Oprava startu", safety: "Zásah pojistky"},
            hd: {start: "Nano naběhlo.", unclean: "Nano skončilo bez řádného vypnutí (výpadek proudu, pád nebo aktualizace).",
                chip: "Hlídač restartoval těžbu, protože čip nedával výsledky.", gave: "Ani 3 restarty nepomohly.",
                wifi: "Wi-Fi vypadla a Nano restartovalo jen Wi-Fi adaptér.", boot: "Nano opravilo chybu při startu.",
                safety: "Příkon nad pojistkou nebo čip nad 105 °C – vrátilo se tovární nastavení; příkon 30 s nad 155 W – restart Nana."},
            te: {now: "TEĎ", hot: "NEJTEPLEJŠÍ ČIP", avg: "PRŮMĚR ČIPŮ", board: "DESKA", fan: "VENTILÁTOR", set: "VENTILÁTOR – NASTAVENÍ",
                target: "Cíl teploty", targetHint: "Ventilátor drží nejteplejší čip na cíli. Vyšší cíl = tišší a víc tepla.",
                duty: "Otáčky", auto: "Automaticky", fixed: "Pevně {p} %", save: "ULOŽIT", prot: "OCHRANY",
                /* krok 78 (Libor 18. 12.): here only Použít; the profile on the Čipy page keeps the fan */
                use: "POUŽÍT", useFor: "Platí pro režim, který běží ({m}), do restartu Nana nebo do změny profilu či režimu. Natrvalo ho uloží profil na stránce Čipy (Ruční → Uložit).",
                useNow: "Teď použito: {f} – nastaveno Použít nebo profilem.", useDone: "Použito pro režim {m}.",
                pr: [["Ochrana čipů", "105 °C → tovární nastavení"], ["Zastavení těžby", "113 °C"], ["Pojistka příkonu", "150 W / 10 s, se stropem nad 140 W 172 W"]],
                chips: "TEPLOTY ČIPŮ", def: "výchozí ({t} °C)"},
            ci: {title: "Čipy", sub: "Skutečná data z Nana, každých 10 s.", auto: "Automatika", manual: "Ruční",
                total: "Celkový výkon", power: "Příkon", eff: "Účinnost", hot: "Nejteplejší čip", fan: "Ventilátor",
                common: "Společné pro všech 12 čipů", volt: "Napětí větve", base: "Frekvence profilu", temp: "Cílová teplota", fanL: "Ventilátor",
                commonNote: "Napětí je jedno společné pro všech 12 čipů (čipy jsou za sebou na jednom měniči) – po čipech jde měnit jen frekvence. Nahoru jde napětí po krocích 26 mV každých 10 s, dolů hned.",
                apply: "Použít", reset: "Vše na 0", errors: "chyby {e} %", vsAvg: "{d} % od průměru",
                shift: "posun {o} MHz", byBoost: "řídí Boost",
                /* ADR-0046 (Libor 17. 12.): profiles by mode */
                byProfile: "řídí profil", byFactory: "tovární", factory: "tovární nastavení", fanAuto: "automatika",
                fanP: "ventilátor {f}", fanNone: "ventilátor podle Teploty", searchName: "Boost z hledání",
                fanDef: "cíl tovární", tFan: "Ventilátor režimu, který běží: pošle se tlačítkem Použít a uložený profil si ho pamatuje.",
                mn: ["Úsporný", "Střední", "Vysoký", "Boost"],
                profTs: ["PROFILY ÚSPORNÉHO", "PROFILY STŘEDNÍHO", "PROFILY VYSOKÉHO", "PROFILY BOOSTU"],
                runHead: "Teď běží: {m} · {p}.", runReal: "Skutečně teď: {v} mV · {f} MHz · {w} W.", runNot: "{m} · {p} teď NEBĚŽÍ: má mít {t} mV. Skutečně teď: {v} mV · {f} MHz · {w} W.", notYet: "NEBĚŽÍ", otherHead: "{m} teď neběží; až poběží, použije: {p}.",
                tTabRun: "Režim, který teď běží: tady se ladí a ukládá.",
                tTabOther: "Profily jiného režimu: můžete je zapnout pro ten režim, přejmenovat nebo smazat; ladit jdou, až ten režim poběží.",
                tUseOther: "Profil bude aktivní pro režim {m}; nasadí se, až ten režim poběží.",
                dropActiveM: "Profil {n} je aktivní pro režim {m}; smazáním pojede {m} tovární nastavení.",
                pFactory: "{m}: TOVÁRNÍ NASTAVENÍ", tFactory: "Režim pojede bez profilu, s továrním nastavením; uložené profily zůstanou.",
                pFactoryDone: "{m} pojede tovární nastavení.",
                onlyRun: "Ladit a ukládat jde jen režim, který běží. Přepněte na {m} na stránce Výkon, nebo počkejte na časový režim.",
                saveIn: "Uloží se do profilů režimu {m} (ten teď běží), i s ventilátorem, jak teď jede.",
                pUsedOther: "Profil {n} je aktivní pro režim {m}; nasadí se, až ten režim poběží.",
                autoT: "AUTOMATICKÉ – NEJLEPŠÍ VÝSLEDKY NAJÍT BOOST", autoName: "Automatický {n}",
                autoNone: "Zatím žádné výsledky – spusťte Najít Boost na stránce Výkon.",
                autoOld: "Laděné z dřívějšího hledání:", autoTunAfter: "zapne se, až tento bod dáte tlačítkem POUŽÍT", autoKeep: "ULOŽIT DO PROFILŮ", tAutoKeep: "Uloží to, co teď běží (bod hledání i posuny čipů), do volného místa mezi vašimi profily Boostu.", autoKept: "Automatický {n} laděný",
                autoTunDone: {ton: "Laděný zapnutý.", toff: "Laděný vypnutý.", tdrop: "Laděný smazaný."},
                autoNeedHigh: "Použít jde jen v režimu Vysoký nebo Boost, když Nano těží a neběží hledání.",
                runLow: "{f} MHz, o {d} níž kvůli příkonu", autoMhz: "čipy {r} MHz (nastaveno {f})", autoNow: "Teď opravdu: čipy {r} MHz, {t} TH/s, {w} W, {j} J/TH. Hodnoty nahoře jsou z hledání.", autoJob: "Běží hledání, Použít nebo ladění čipů. Průběh je fialově nad tímto seznamem.",
                tAutoUse: "Vyzkouší toto nastavení (asi 10 min, průběh vidíte tady i na stránce Výkon) a když drží meze, uloží ho jako Boost s hlídáním příkonu (nad stropem z hledání ubírá frekvenci). Posuny čipů z ručního profilu se nepoužijí.",
                autoStarted: "Použít běží, asi 10 minut. Každý krok a zbývající čas vidíte fialově níž.",
                stAuto: "Automatika: frekvenci a napětí řídí profil režimu, který běží (bez profilu tovární nastavení).",
                stManual: "Ruční: napětí větve a posun frekvence každého čipu ±100 MHz. Neuložené nastavení se po 15 minutách vrátí.",
                stPending: "Neaplikované posuny: {n}. Klikněte Použít.",
                sent: "Posuny poslány. Čisté měření čipů přijde po 2 oknech čipu – odpočet je nad čipy.",
                /* krok 68 (Libor 17. 12.: "první reakce čipů se projeví až za 1,5 minuty"): the chip measures in windows */
                winWait: "TH/s a chyby měří každý čip sám v oknech; stránka teď zjišťuje, jak dlouho okno trvá.",
                winNext: "Další měření čipů asi za {t} (okno čipu trvá asi {l}).",
                winSoon: "Další měření čipů každou chvíli (okno čipu trvá asi {l}).",
                winOld: "TH/s a chyby jsou ještě z doby před změnou. Smíšené měření asi za {t}, čisté s novým nastavením o {l} později.",
                winOldU: "TH/s a chyby jsou ještě z doby před změnou. Čisté měření s novým nastavením přijde po 2 oknech čipu.",
                winMixed: "Toto měření je smíšené (část okna běžela před změnou). Čisté s novým nastavením asi za {t}.",
                winMixedU: "Toto měření je smíšené (část okna běžela před změnou). Čisté přijde s dalším oknem čipu.",
                winClean: "Čisté měření s novým nastavením je tady – teď hodnoťte chyby a TH/s.",
                lowV: "napětí {d} mV pod průměrem – uberte MHz",
                tLowV: "Čipy jsou za sebou: čip s vyšší frekvencí si bere víc proudu a napětí mu klesne, ostatním stoupne. Čip o 15 mV a víc pod průměrem bývá přetažený – uberte mu pár MHz.",
                /* 0.8.5 Ruční Boost (ADR-0034, Libor 11. 12.) */
                voltNow: "teď {v} mV", voltWant: "nastavit {v} mV", allChips: "Všem čipům",
                ramp: "Napětí stoupá po 26 mV každých 10 s: teď {n} mV, cíl {t} mV (asi {s}).",
                rampW: "Napětí je na {n} mV (cíl {t} mV), příkon {w} W. Další krok přijde, až se čipy ustálí, nejpozději za 1,5 minuty.",
                rampF: "Napětí zůstává na {n} mV (cíl {t} mV), nejdřív se srovnává frekvence čipů.",
                warnT: "POZOR – HLÍDÁ SE JEN TEPLOTA",
                warn: "Se silnějším zdrojem hlídají ruční ladění a ruční profily jen teplotu 105 °C, žádný limit příkonu ani restart při 155 W. S originálním zdrojem Nano nad 140 W samo ubírá. Nahoru jdou po krocích; od 147 W čeká každý krok napětí 1,5 minuty, až se čipy ustálí, aby příkon nevyskočil. Nad 175 W 3× za sebou Canaan vypne napájení čipů a pomůže jen vytáhnout a zapojit napájení.",
                profT: "PROFILY BOOSTU", empty: "prázdný", running: "AKTIVNÍ", editing: "UPRAVUJETE", offN: "posuny {n} čipů", offNone: "bez posunů",
                srcHead: "Běží zkouška zdroje. Žádný profil teď neběží, nasadí se sám po ní, asi za {t} min.", tagAfter: "PO ZKOUŠCE", tSrc: "Počkejte, až skončí zkouška zdroje.",
                tunLater: "Uloženo: po zkoušce zdroje poběží {p}.", tunSaved2: "Uloženo pro profil {n}.",
                sw: "Přepínám na {p}: frekvence {a} MHz → {b} MHz, napětí {v} mV → {w} mV. Běží {t}, obvykle do 5 minut.", swDone: "Hotovo, běží {p}.", swP: ["původní profil {n}", "Laděný{i} pod profilem {n}"],
                boot: "Nano se nedávno spustilo: nejdřív 2 minuty těží v továrním nastavení, pak se profil nasadí (zbývá {t}).",
                tun: "Laděný", tunOrig: "původní, neběží", tUseTun: "Běží jeho Laděný. Na původní profil přepnete tlačítkem VYPNOUT u Laděného.", tUseRun: "Tenhle profil už je vybraný.", tunSame: "z ladění čipů · MHz čipů stejné jako v profilu", tunRange: "z ladění čipů · proti profilu {a} až {b} MHz na čip",
                meas: "změřeno: {t} TH/s · {w} W · {j} J/TH · chyby {e} % · nejteplejší čip {c} °C", measNone: "zatím nezměřeno, hodnoty se ukážou asi po 10 minutách běhu",
                tMeas: "Průměr z poslední hodiny, kdy na tomto Nanu běžel. Měřeno celkem {m} min, naposledy {d}.",
                weak: "Silnější zdroj není potvrzený: každý profil jede nejvýš kolem 140 W. Potvrdíte ho na stránce Zdroj.",
                tunOff: "VYPNUTÝ", tunWith: "zapne se s profilem",
                tunOnB: "ZAPNOUT", tunOffB: "VYPNOUT", tunSave: "ULOŽIT DO LADĚNÉHO", tunSaved: "Uloženo do laděného pod profilem {n}. Původní profil zůstal.",
                tunSet: "Laděný{i} pod profilem {n}: {s}.", tunS: ["vypnutý, běží původní profil", "zapnutý", "smazaný, běží původní profil", "smazaný"], tagTun: "LADÍ SE",
                tunEdit: "Upravujete laděný pod profilem {n}. Uložit do laděného změní jeho MHz čipů i napětí, původní profil nechá. Uložit do profilu {n} by původní přepsalo a všechny jeho laděné smazalo.",
                tTunRen: "Změní jen jméno tohoto laděného. Prázdné jméno vrátí Laděný.", tunRenamed: "Laděný přejmenován.",
                tTunEdit: "Nahraje laděné MHz a napětí do ručního ladění. Pak uložte do laděného, nebo jako nový profil.",
                tTunSave: "Uloží MHz čipů a napětí do laděného. Ventilátor a původní profil nemění.", tTunOn: "Profil poběží s laděnými čipy.",
                tTunOff: "Profil poběží tak, jak byl uložený. Laděný zůstane a jde znovu zapnout.", tTunDrop: "Smaže jen laděný, původní profil zůstane. Klikněte dvakrát.",
                onlyT: "jen 105 °C", withG: "s hlídáním příkonu", withO: "nejvýš 140 W", searchBoost: "Boost z hledání: {f} MHz, {v} mV, hlídání od {g} W.",
                pUse: "POUŽÍT", pEdit: "UPRAVIT", pRen: "PŘEJMENOVAT", pDrop: "SMAZAT", pDropSure: "OPRAVDU SMAZAT", pRenOk: "ULOŽIT JMÉNO", cancel: "ZRUŠIT",
                name: "Jméno profilu", saveNew: "ULOŽIT JAKO NOVÝ PROFIL", saveTo: "ULOŽIT DO PROFILU {n}", saveAsNew: "ULOŽIT JAKO NOVÝ",
                editHead: "Upravujete profil {n} – {name}. Změňte napětí nebo posuny, Použít, a pak uložte.",
                full: "Všech 5 profilů je obsazeno – jeden smažte, nebo upravte a uložte zpět.",
                dropActive: "Profil {n} teď běží jako Boost; smazáním se vrátí tovární Vysoký.",
                profDef: "Profil {n}",
                nameErr: "Jméno: nejvýš 60 znaků, bez řídicích znaků.",
                pSaved: "Uloženo do profilu {n} a běží jako {m} – bez hlídacího času.",
                pUsed: "Profil {n} poslán – odpočet je pod tlačítky.", pEdited: "Profil {n} nahraný do ručního ladění – upravte a uložte.",
                pRenamed: "Profil {n} přejmenován.", pDropped: "Profil {n} smazán.",
                pCancel: "Úprava zrušena: tovární nastavení, profil režimu {m} – odpočet je pod tlačítky.",
                tVoltM: "Snížit napětí větve o 26 mV (jeden krok měniče). Pošle se tlačítkem Použít.",
                tVoltP: "Zvýšit napětí větve o 26 mV. Nahoru jde po krocích 26 mV každých 10 s. Pošle se tlačítkem Použít.",
                tAllM: "Ubrat všem 12 čipům 2 MHz. Pošle se tlačítkem Použít.", tAllP: "Přidat všem 12 čipům 2 MHz. Pošle se tlačítkem Použít.",
                tUse: "Profil bude aktivní pro režim, který běží: nasadí se do 10 s, napětí nahoru po krocích.",
                tEdit: "Nahraje profil do ručního ladění (hlídací čas 15 min). Upravte a uložte zpět do profilu.",
                tRen: "Změní jméno profilu; nastavení zůstane.", tDrop: "Smaže profil. Klikněte dvakrát.",
                tSaveNew: "Uloží napětí, frekvenci, posuny a ventilátor přesně tak, jak teď běží, do prvního volného profilu režimu, který běží, a spustí ho.",
                tSaveTo: "Přepíše profil tím, co teď běží (i ventilátor), a spustí ho.",
                tCancel: "Zahodí úpravu: hned zase běží uložený profil režimu, bez továrního nastavení mezi tím (tovární jen u režimu bez profilu).",
                /* 0.8.2 (Libor 11. 12.): how manual tuning works, and the times shown */
                manHelpT: "JAK FUNGUJE RUČNÍ LADĚNÍ",
                manHelp: ["Posun mění frekvenci jen čipu, kterému ho dáte; ostatní čipy jedou dál na své.",
                    "Čipy jsou zapojené za sebou: čip s vyšší frekvencí má o pár mV nižší napětí, ostatním trochu stoupne. Roste příkon desky i teplota sousedů.",
                    "Čip s napětím o 15 mV a víc pod průměrem je přetažený: uberte mu MHz a napětí se mu vrátí. Cíl je vyrovnané napětí čipů a chyby pod 2,5 %.",
                    "TH/s a chyby měří čip sám v oknech; stránka ukazuje poslední celé okno. Okno, ve kterém změna přišla, je smíšené, čisté je až to další – proto první jasná reakce za 1–2 min. Odpočet je nad čipy.",
                    "Při ručním ladění se hlídá jen teplota 105 °C (pak tovární nastavení a asi za 2 min zase uložený profil režimu); příkon si hlídáte sami, jen s originálním zdrojem Nano nad 140 W samo ubere frekvenci.",
                    "Neuložené nastavení se po 15 min samo vrátí na uložený profil režimu. Natrvalo ho zapíše Uložit jako nový profil (nebo Uložit do profilu).",
                    "Měňte po 2–4 MHz, po každé změně počkejte 5 min a zkontrolujte chyby čipu (pod 2,5 %) a příkon (pod 175 W).",
                    /* 0.8.5 (Libor 11. 12. 17:14: "přidám všem 2 MHz – zvedne se napětí? výkon se moc nemění") */
                    "Napětí větve zůstává stejné, i když přidáte všem čipům: posun mění jen frekvenci. Když přidáte všem stejně, napětí jednotlivých čipů se skoro nezmění.",
                    "2 MHz je asi 0,5 % frekvence: výkon těžby +0,03 TH/s, příkon +0,6 W. To je méně, než kolik výkon sám kolísá – změnu poznáte až za 5–10 min, nebo z výkonu podle poolu za hodinu.",
                    "Boost z hledání už jede těsně pod svým stropem (stránka Zdroj) a jeho hlídání by přidané watty zase ubralo; ruční profil jede přesně tak, jak ho uložíte. Na čip s chybami pomůže zpomalit ho o pár MHz.",
                    "Riziko je malé: napětí posun nezvyšuje, teplotu hlídá ochrana 105 °C; přehnaná frekvence se projeví hlavně chybami čipu. Vyšší napětí ale zvedá příkon nejvíc – sledujte watty.",
                    "Napětí větve měňte po jednom kroku 26 mV (asi +3–4 W). Vyšší napětí má smysl, jen když čipy při vyšší frekvenci dělají chyby nad 2,5 %."],
                cdSettle: "Ustálení po změně: zbývá {t}", cdSettled: "Ustáleno – zkontrolujte chyby čipů (pod 2,5 %) a příkon (pod 175 W).",
                cdRevert: "Neuložené posuny se vrátí za {t}.", cdExpired: "Ruční posuny vypršely: Nano jede tovární nastavení, uložený profil režimu se nasadí asi za {t}.",
                cdBack: "Ruční posuny vypršely, běží zase uložený profil režimu.", extend: "PRODLOUŽIT O 15 MIN", extended: "Prodlouženo – posuny vydrží dalších 15 min.",
                paidOnly: "Ruční ladění je v placeném režimu. Odemknete ho na této stránce pod čipy.", 
                tAuto: "Automatika: frekvenci a napětí řídí profil režimu, který běží (bez profilu tovární nastavení).", tManual: "Ruční ladění: napětí větve a posun frekvence jednotlivých čipů. Neuložené nastavení se po 15 min vrátí.",
                tMinus: "Ubrat tomuto čipu 2 MHz; ostatní čipy se nemění. Do Nana se pošle tlačítkem Použít.",
                tPlus: "Přidat tomuto čipu 2 MHz; ostatní čipy se nemění. Do Nana se pošle tlačítkem Použít.",
                tApply: "Pošle napětí, posuny a ventilátor do Nana (hlídá se jen 105 °C). Pak počkejte 5 min na ustálení.",
                tReset: "Nastaví posuny všech čipů na 0; do Nana se pošlou tlačítkem Použít.",
                tExtend: "Řekne Nanu, že ladíte dál: posuny vydrží dalších 15 min.",
                /* krok 77 (Libor 18. 12. 20:02–20:03): editing never runs out, discard at once, a live countdown for every action */
                cdEdit: "Upravujete profil {n}: nic se samo nevrátí – uložte, nebo zahoďte.",
                discard: "ZAHODIT NEULOŽENÉ", tDiscard: "Hned zahodí neuložené posuny a napětí: vrátí se uložený profil režimu (nebo tovární nastavení), nečeká se na limit.",
                discarded: "Neuložené zahozeno.",
                cdUse: "Profil {n} se nasazuje: {t}", cdUsed: "Profil {n} nasazený, napětí a frekvence nahoru po krocích.",
                cdProf: "Profil režimu {m} se nasadí za {t}", cdProfDone: "Profil režimu {m} by už měl běžet.",
                cdFactory: "Tovární nastavení se nasazuje: {t}", cdFactoryDone: "Běží tovární nastavení."},
            src: {
                    warm: "Zdroj bez PD: zkouška začne po 3 minutách těžby v Úsporném (zbývá {t}).",
                    settle: "Zdroj bez PD: zkouším, jestli utáhne {n} – čekám na ustálení (zbývá {t}). Pak zvednu zátěž.",
                    load: "Zdroj bez PD: zkouším {n}, zvedám zátěž – teď {w} W, běží {t}.",
                    hold: "Zdroj bez PD: zkouším {n}, držím {w} W ještě {t}.",
                    full: "Zdroj bez PD zkoušku zvládl celou: běží všechno jako s PD.",
                    mid: "Zdroj bez PD utáhne Střední. Vyšší výkon zkouškou neprošel.",
                    midv: "Zdroj bez PD utáhne Střední. Na vyšší výkon má jen {v} V, potřeba je aspoň 27 V.",
                    low: "Zdroj bez PD zkoušku nezvládl: Nano na něm zůstane v Úsporném.",
                    weak: "Zdroj bez PD má {v} V. Na zkoušku je potřeba aspoň 22,5 V, proto jen Úsporný.",
                    aborted: "Zkouška zdroje se přerušila. Zopakuje se po dalším zapnutí, nebo ji spusťte hned.",
                    eta: "Celá zkouška skončí asi za {t} min.",
                    st: {t: "ZKOUŠKA ZDROJE BEZ PD", idle: "Napětí naprázdno", l1: "1. STUPEŇ · STŘEDNÍ", l2: "2. STUPEŇ · VYSOKÝ A BOOST",
                    need: "Musí udržet", w: "Příkon (průměr 5 min)", vmin: "Nejnižší napětí", amax: "Nejvyšší proud", res: "Výsledek",
                    ok: "PROŠEL", bad: "NEPROŠEL", run: "PROBÍHÁ", wait: "ČEKÁ", none: "neměřeno", nopd: "bez PD",
                    old: "Zdroj zkouškou prošel dřív, než Nano začalo hodnoty ukládat. Zobrazí se po nové zkoušce.",
                    hint: "Zkouška zatíží zdroj na 110 W a potom na 153 W, pokaždé na 5 minut (rezerva 10 %). Trvá asi půl hodiny, Nano při ní těží. Na plný výkon je potřeba aspoň 27 V, jinak by konektorem šel příliš velký proud.",
                    again: "ZMĚŘIT ZDROJ ZNOVU", sure: "OPRAVDU? ASI PŮL HODINY ZKOUŠKY"}
                },
            zd: {now: "TEĎ", vin: "VSTUPNÍ NAPĚTÍ", pw: "PŘÍKON", cur: "PROUD", ad: "ADAPTÉR", guard: "HLÍDÁNÍ PŘÍKONU",
                adSub: "W (28 V × 5 A)",
                onNow: "Teď platí", onG: "hlídání Boostu", onT: "jen 105 °C + Canaan", onOrig: "originální zdroj, nejvýš asi 140 W",
                grO: [["Platí pro", "všechny profily i ruční ladění"], ["Ubírá o 1 MHz", "když průměr za 15 s přejde {a} W"], ["Hned", "nad {b} W o 1 MHz po 3 s, pak každou sekundu"], ["Přidá zpět 1 MHz", "po 10 minutách na {c} W a méně"], ["Nejvýš", "120 MHz pod bodem"]],
                gr: [["Platí pro", "Boost s hlídáním"], ["Boost z hledání ubírá o 1 MHz", "když průměr za 15 s přejde {a} W"], ["Hned", "nad {b} W o 1 MHz po 3 s, pak každou sekundu"], ["Přidá zpět 1 MHz", "po 10 minutách na {c} W a méně"], ["Ruční profily", "jen teplota 105 °C"], ["Nejvýš", "20 MHz pod bodem"]],
                lowNow: "−{n} MHz", lowNone: "na bodu", now2: "Teď", fuse: "POJISTKY",
                fr: [["Pojistka Boostu", "{f} W 10 s · {h} W hned"], ["Ochrana 155 W (jen bez profilu a do stropu 140 W)", "30 s, pak restart Nana"], ["Canaan (vždy)", "3× nad 175 W"], ["Pokles vstupu", "o 500 mV na 3 s"]],
                frFree: [["Pojistka Boostu", "150 W 10 s"], ["Ochrana výrobce", "3× nad 155 W vypne čipy"], ["Pokles vstupu", "o 500 mV na 3 s"]],
                su: {t: "JAK SILNÝ MÁTE ZDROJ", isOrig: "Nastaveno: originální zdroj 140 W. Víc než 140 W nejde: když příkon přeleze, Nano samo ubere frekvenci, u profilů i při ručním ladění.",
                    isStrong: "Potvrzeno: silnější zdroj než originální. Hledání Boostu a ladění čipů jdou nejvýš na váš strop (níž na stránce), „Víc TH/s“ přidá na jedno spuštění nejvýš tolik, kolik vyberete (1 až 10 W), ruční profily nemají mez příkonu, hlídá se u nich jen teplota 105 °C. Nad 175 W Nano vypne čipy.",
                    warn: "Pozor na konektor: USB-C konektor i kabel jsou stavěné na 5 A, při 28 V je to 140 W. Při 175 W jimi teče 6,3 A. Nad 140 W jsou přetížené, hřejí se a můžou se poškodit nebo způsobit požár. Kontrolujte, jestli konektor nepálí.",
                    sure: "Opravdu máte silnější zdroj a berete přetížení USB-C konektoru na sebe? Originální zdroj se nad 140 W může vypínat.",
                    toStrong: "MÁM SILNĚJŠÍ ZDROJ NEŽ ORIGINÁLNÍ", yes: "ANO, POTVRZUJI", no: "ZRUŠIT", toOrig: "ZPĚT NA ORIGINÁLNÍ ZDROJ 140 W",
                    setStrong: "Potvrzeno. Profily smí nad 140 W.", setOrig: "Nastaveno na 140 W. Běžící profil sjede níž během několika minut.",
                    limT: "STROP PŘÍKONU", limNow: "Teď platí", limNew: "Nově", limFree: "Zvednout nad 140 W jde jen v placené verzi.",
                    limHow: "Kolik wattů smí brát hledání Boostu a ladění čipů. Ladění „Víc TH/s“ a Laděný Boost se jím neřídí: přidá na jedno spuštění nejvýš tolik, kolik vyberete (1 až 10 W). Samo se nic nezvedne: strop posouváte po 2 W od 140 do 168 W a platí až po uložení.",
                    limUp: "Vyšší strop použije až nové hledání Boostu nebo ladění čipů. To, co teď běží, zůstane na svém bodu.", limDown: "Nižší strop platí hned: Boost z hledání na něj sjede během několika minut. Profil, který už jede výš, sám níž nejde.",
                    limTop: "Výš než 168 W nejde: po každém kroku příkon na chvíli vyskočí o 3 až 4 W a nad 175 W Nano čipy vypne.",
                    limMinus: "− 2 W", limPlus: "+ 2 W", limSave: "ULOŽIT STROP {w} W", limSaved: "Strop příkonu je {w} W."},
                tripsToday: "Zásahy dnes"},
            /* 0.8.18 krok 92 (ADR-0050): the Wi-Fi change with the way back */
            wn: {ssid: "Název sítě (SSID)", pass: "Heslo (prázdné = otevřená síť)", join: "PŘIPOJIT K NOVÉ SÍTI",
                how: "Nano se zkusí připojit k nové síti. Když se do 45 s nepřipojí, nebo změnu do 2 min nepotvrdíte z nové adresy, vrátí se samo na současnou síť. Uloží se až po potvrzení.",
                joining: "Připojuji se k nové síti… zbývá {t}.", wait: "Nano je na nové síti s adresou {ip}. Otevřete ji a potvrďte do {t}, jinak se vrátí současná síť.",
                open: "OTEVŘÍT {ip}", keep: "POTVRDIT NOVOU SÍŤ", back: "VRÁTIT SOUČASNOU SÍŤ", kept: "Nová síť je potvrzená a uložená.",
                backFail: "Nová síť se do 45 s nepřipojila – Nano se vrátilo na předchozí síť. Zkontrolujte název a heslo.",
                backTime: "Změna nebyla do 2 min potvrzená – Nano se vrátilo na předchozí síť.", backUser: "Vráceno na předchozí síť.",
                badSsid: "Název sítě: 1 až 32 bajtů.", badPass: "Heslo: 8 až 63 znaků bez diakritiky, nebo prázdné pro otevřenou síť.",
                sent: "Odesláno – Nano se připojuje k nové síti."},
            si: {now: "TEĎ", sig: "SIGNÁL WI-FI", q: "KVALITA", acc: "PŘIJATO", rej: "ODMÍTNUTO", pool: "POOL", addr: "Adresa", worker: "Těžař",
                ping: "Odezva", edit: "UPRAVIT POOLY", wifi: "WI-FI", ip: "IP adresa", mac: "MAC adresa", iface: "Rozhraní",
                restart: "RESTARTOVAT WI-FI ADAPTÉR", restartNote: "Při výpadku se restartuje jen Wi-Fi adaptér, těžba běží dál. Nano zmizí ze sítě asi na minutu.",
                change: "ZMĚNIT WI-FI", ssid: "Síť (SSID)", sigShort: "SIGNÁL",
                tSsid: "Název Wi-Fi sítě, ke které je Nano teď připojené.", tIface: "Síťové rozhraní Nana (wlan0 = Wi-Fi adaptér v USB).",
                tMac: "Hardwarová adresa Wi-Fi adaptéru – podle ní Nano najdete v routeru."},
            dn: {day: "PRŮBĚH DNE", dayNote: "Modře noční režim (nastavuje se na stránce Výkon), zeleně denní režim. Svislá čára = teď.",
                today: "DNES", health: "ZDRAVÍ NANA (DNES / CELKEM)", clear: "VYMAZAT ZÁZNAM", meaning: "CO ZNAMENAJÍ",
                sure: "Opravdu vymazat celý záznam zdraví? Klikněte znovu."},
            sv: {light: "SVĚTLO", day: "DEN", dark: "TMA", color: "Barva", effect: "Efekt", bright: "Jas", save: "ULOŽIT SVĚTLO",
                effects: ["Zhasnuto", "Stálé", "Blikání", "Dýchání", "Střídání barev"], lamp: "LAMPIČKA (REŽIM TMA)",
                lampOn: "ROZSVÍTIT NA {s}", lampOff: "ZHASNOUT", min1: "1 min", min3: "3 min", byState: "SVĚTLO PODLE STAVU", sounds: "ZVUKY",
                darkNote: "V režimu Tma jsou světla zhasnutá; lampička se rozsvítí na zvolenou dobu.",
                laterState: "Světlo podle stavu (výstrahy, pohotovost, hledání), časy zapnutí a vypnutí", laterSound: "Zvuky při událostech, hlasitost a ticho v noci",
                /* 0.8.18 krok 91 (ADR-0049, Libor 19. 12.) */
                so: {on: "ZVUKY ZAPNUTÉ", off: "VYPNOUT VŠECHNY", kinds: {blk: "Trefený blok", warn: "VÝSTRAHA", pov: "Příkon nad 155 W", caut: "POZOR", chg: "Každá změna"},
                    yes: "ZAP", no: "VYP", test: "ZKUSIT", allOff: "Všechny zvuky jsou vypnuté.",
                    /* 0.8.20 krok 100 (Libor 19. 12. 18:22–18:32, ukázky B1–B4) */
                    tChg: "ZMĚNA", tSave: "ULOŽENO", tRej: "ODMÍTNUTO",
                    quiet: "Ticho ve stejných hodinách jako zhasnuté světlo: {f}–{t} (i odpočet 155 W a blok).",
                    quietNone: "Ticho není nastavené – nastavíte ho zhasínáním světla výše.",
                    how: "Co uslyšíte: změna = krátké pípnutí. Uloženo = dva tóny nahoru. Odmítnuto = dva tóny dolů. VÝSTRAHA = jeden dlouhý vysoký tón. Příkon nad 155 W = krátké pípnutí každé 2 s. Trefený blok a POZOR jsou bez zvuku, ukáže je jen světlo. Hlasitost se řídí nastavením Nana.",
                    tTest: "Zahraje zvuk hned jednou (i v tichých hodinách)."},
                /* ADR-0047 (Libor 18. 12.): the status light */
                stOn: "ZAPNUTO", stOff: "VYPNUTO", stNow: "Teď: {s}", stOld: "Světlo podle stavu umí firmware od verze 0.8.14.",
                stNames: {none: "vše v pořádku – svítí vaše barva", standby: "Pohotovost – dýchá modře", search: "hledání Boostu – dýchá žlutě", tune: "ladění čipů – dýchá fialově",
                    caut: "POZOR – svítí oranžově", warn: "VÝSTRAHA – svítí červeně", pover: "nad 155 W – rychle bliká červeně", block: "TREFENÝ BLOK – stroboskop"},
                stOffNow: "vypnuto – svítí jen vaše barva",
                /* krok 75 (Libor 18. 12. 19:54): the light dark at set hours */
                schT: "Zhasínat v nastaveném čase", schFrom: "od", schTo: "do", schSave: "ULOŽIT ČAS", schOff: "NEZHASÍNAT",
                schIs: "Zhasíná se {f}–{t} podle hodin Nana.", schNone: "Světlo v noci samo nezhasíná.",
                schDark: "zhasnuto podle času ({f}–{t})", schBad: "Čas zadejte jako HH:MM, od a do se musí lišit.",
                excT: "V čase zhasnutí přece jen ukázat odpočet 155 W a trefený blok", excOn: "UKÁZAT", excOff: "NEUKAZOVAT",
                tSchSave: "Celé světlo (i vaše barva) v tomto čase nesvítí; ráno se samo rozsvítí, jak bylo.",
                tSchOff: "Světlo nezhasíná podle času.",
                stLegend: ["nahrávání firmwaru: běží žlutý pás", "trefený blok: stroboskop 5 minut", "příkon nad 155 W: rychle bliká červeně, po 30 s se Nano restartuje (u profilu „jen 105 °C“ neplatí)", "VÝSTRAHA: svítí červeně",
                    "POZOR: svítí oranžově", "ladění čipů: dýchá fialově", "hledání a nastavení Boostu: dýchá žlutě", "Pohotovost: dýchá modře",
                    "vše v pořádku: vaše barva ({c})"],
                colN: {off: "teď zhasnutá", white: "teď bílá", red: "teď červená", orange: "teď oranžová", yellow: "teď žlutá", green: "teď zelená", cyan: "teď tyrkysová", blue: "teď modrá", violet: "teď fialová", pink: "teď růžová", cycle: "teď se barvy střídají", unknown: "nastavíte ji výše"},
                stShort: {none: "V POŘÁDKU", standby: "POHOTOVOST", search: "HLEDÁNÍ BOOSTU", tune: "LADĚNÍ ČIPŮ", caut: "POZOR", warn: "VÝSTRAHA", pover: "NAD 155 W", block: "TREFENÝ BLOK"},
                tl: {mode: "Režim", mine: "Moje barva", shows: "Teď ukazuje", off: "JEN MOJI BARVU", dark: "Zhasíná", never: "NEZHASÍNÁ", now: "ZHASNUTO", sounds: "Zvuky", mute: "VYPNUTÉ",
                    k: {warn: "VÝSTRAHA", pov: "155 W", chg: "ZMĚNY"}},
                stNote: "Při více stavech najednou platí ten výš v seznamu. VÝSTRAHA a POZOR svítí, dokud je nepotvrdíte na stránce Výstrahy. Chyby čipů při ladění čipů POZOR nespustí, ladění je právě řeší; odpočet 155 W potvrdit nejde. V režimu Tma stavové světlo nesvítí. Vaše barva se nemění.",
                tStOn: "Světlo ukazuje stav Nana (výstrahy, 155 W, ladění čipů, hledání, Pohotovost, blok); jinak svítí vaše barva.",
                tStOff: "Svítí jen vaše barva, stav Nana světlo neukazuje."},
            /* 0.8.4 (Libor 11. 12.): pools, the pool's view of the mining and the update on our pages */
            ps: {sp: {t: "ROZDĚLENÍ TĚŽBY", set: "nastaveno {p} %", real: "za 10 min {p} %", acc: "přijato", rej: "odmítnuto", ping: "odezva", st: ["nepoužívá se", "těží", "připojuje se…"], back: "záložní"},
                /* 0.10.0 (ADR-0072): Stratum V2, why = the numbers of sh_sv2.h */
                v2: {t: "POOLY STRATUM V2", st: ["ZÁLOHA", "PŘIPOJUJE SE", "ŠIFROVANÉ", "NEJDE"], on: "klíč poolu sedí", acc: "pool přijal {n}", rej: "odmítl {n}",
                    more: "Nano to zkouší dál.", ping: "Síťová odezva: za kolik milisekund se otevře spojení s poolem. Měří se jednou za minutu. Není to čas potvrzení výsledku.",
                    why: ["", "Program pro Stratum V2 v Nanu nejde spustit.", "Adresa nebo klíč poolu nejsou správně.", "Nano nenašlo jméno poolu. Zkontrolujte adresu a internet.",
                        "Pool neodpovídá.", "Na této adrese neběží Stratum V2. Zkontrolujte port.", "Klíč poolu nesedí. Zkopírujte ho znovu z webu poolu. Stejně to vypadá, když má Nano špatný čas.", "Pool těžaře odmítl ({c}).",
                        "Spojení s poolem spadlo.", "Pool přestal odpovídat."]}, title: "SPOJENÍ S POOLEM", active: "Aktivní pool", conn: "Spojení", connOn: "připojeno", connOff: "nepřipojeno",
                last: "Poslední přijatý výsledek", ago: "před {t}", never: "zatím žádný", acc: "Přijaté výsledky", rej: "Odmítnuté", diff: "Obtížnost od poolu",
                best: "Nejlepší výsledek", block: "Výška bloku", rateStart: "Výkon podle poolu od startu", rateNow: "Výkon podle poolu (posledních {m} min)",
                rateWait: "počítám – po 5 min", rateNote: "Výkon podle poolu = přijatá obtížnost × 2³² / čas. Kolísá (výsledky jsou náhoda); za hodinu má být blízko výkonu Nana.",
                other: "Záložní pool {n}", sec: "s", min: "min", hr: "h", web: "STATISTIKY Z WEBU POOLU (co vidí pool sám)",
                /* 0.8.7 (ADR-0035): what ckpool's own web says, read by the Nano every 5 min */
                wSrc: "Zdroj", w1h: "Výkon podle poolu (1 h)", w1d: "Výkon podle poolu (1 den)", w7d: "Výkon podle poolu (7 dní)",
                wLast: "Poslední výsledek u poolu", wBest: "Nejlepší výsledek vůbec", wShares: "Výsledky celkem", wWorkers: "Těžaři",
                wAge: "Aktualizováno", wNot: "Statistiky z webu poolu Nano umí jen pro ckpool (stratum.ckpool.org).",
                wWait: "Nano je čte každých 5 minut – zatím žádná data.", wErr: "Poslední čtení se nepovedlo ({e}), ukazuji data z doby před {t}.",
                wNote: "Nano je čte přes http://{h}/users/… (bez šifrování – Nano nemá certifikáty; adresa těžaře je stejně veřejná).",
                /* 0.8.8 (Libor 11. 12. 20:39): this Nano apart from the whole address, graphics */
                me: "TOTO NANO ({w})", all: "CELÁ ADRESA – {n} TĚŽAŘŮ", workers: "TĚŽAŘI NA ADRESE (1 h)", meTag: "toto Nano",
                cmp: "VÝKON: NANO × POOL", cNano: "Nano teď (měří samo)", cP1: "Pool za 1 h", cP1d: "Pool za 1 den", cP7d: "Pool za 7 dní",
                notFound: "Těžaře {w} pool zatím v seznamu nemá (první výsledky ho tam přidají).", ring: "PŘIJATO / ODMÍTNUTO",
                /* 0.8.9 (Libor 12. 12.): what the ring means, the pool's ping beside it */
                rAcc: "přijato", rRej: "odmítnuto", rPing: "ODEZVA POOLU",
                rTip: "Zeleně přijaté výsledky – pool je započítal a platí za ně. Červeně odmítnuté – pool je nevzal (přišly pozdě po novém bloku nebo neplatné). Číslo uprostřed je podíl přijatých v %, dole počty od startu Nana (přijato / odmítnuto). Dobré je nad 99 %.",
                pingTip: "Jak rychle pool odpovídá (ms). Do 100 ms výborné, do 300 ms dobré; víc znamená víc odmítnutých výsledků.",
                /* 0.8.11 (Libor 12. 12.): is a slow ping the Wi-Fi or the internet? */
},
            po: {form: "NASTAVENÍ POOLŮ", main: "Hlavní pool", backup: "Záložní pool {n}", url: "Adresa poolu", worker: "Těžař (adresa nebo jméno)", pass: "Heslo",
                /* 0.8.9 (Libor 12. 12.): a list of up to 8 pools, the main and the backups ticked, the button on top */
                list: "SEZNAM POOLŮ ({n} z 8)", apply: "ULOŽIT DO NANA", add: "PŘIDAT POOL", colMain: "HLAVNÍ", colBack: "ZÁLOŽNÍ",
                inNano: "v Nanu: {r}", rMain: "hlavní", rBack: "záložní {n}", editT: "POOL {n}", newT: "NOVÝ POOL", ok: "ULOŽIT DO SEZNAMU", cancel: "ZRUŠIT",
                edit: "UPRAVIT", del: "SMAZAT", delSure: "OPRAVDU SMAZAT", passSet: "heslo uloženo", seed: "Seznam je zatím jen v této stránce (z poolů v Nanu) – uloží se tlačítkem Uložit do Nana.",
                howTo: "Vyberte jeden hlavní pool (kolečko) a nejvýš dva záložní (čtvereček). Nano těží na hlavním; když nejde, přepne na záložní v pořadí seznamu. Uložit do Nana pošle výběr do Nana – platí po restartu.",
                needMain: "Vyberte hlavní pool.", twoBack: "Nano umí nejvýš 2 záložní pooly – nejdřív jeden odškrtněte.", full: "Seznam má už 8 poolů – jeden smažte.",
                listSaved: "Pool uložen do seznamu.", listDel: "Pool smazán ze seznamu.", tMain: "Tento pool bude hlavní – Nano na něm těží.",
                tBack: "Záložní pool: Nano na něj přepne, když hlavní nejde (nejvýš 2).", tApply: "Pošle hlavní a záložní pooly do Nana (platí po restartu).",
                passKeep: "prázdné = ponechat současné", save: "ULOŽIT POOLY", saved: "Pooly uloženy. Platí po restartu Nana.",
                mode: "JAK TĚŽIT", one: "JEDEN POOL, OSTATNÍ ZÁLOŽNÍ", split: "ROZDĚLIT PODLE PROCENT", colPct: "PODÍL", sum: "Součet {s} %", sumBad: "Součet je {s} %, musí být 100 %.",
                splitHow: "Nano je připojené ke všem poolům s procenty zároveň a těží pro všechny pořád: za minutu dostane každý svůj podíl výkonu. Když některý vypadne, jeho podíl převezmou ostatní; když se vrátí, dostane ho zpátky. Pool s 0 % je jen záložní. Víc nevytěží, výkon se jen rozdělí.",
                splitWait: "Rozdělení je uložené a začne platit po restartu Nana.", savedNow: "Uloženo, platí hned.",
                splitE: {num: "Procenta musí být celá čísla 0 až 99.", two: "Rozdělit jde mezi dva nebo tři pooly s podílem aspoň 1 %.", sum: "Součet procent musí být 100."},
                restartNow: "RESTARTOVAT NANO TEĎ", v2tag: "V2 · ŠIFROVANĚ",
                v2T: "JAK PŘEJÍT NA STRATUM V2", v2Intro: "Stratum V2 je šifrované spojení s poolem. Samo se nezapne: pool pro něj má jinou adresu než pro V1, obvykle i jiný port, a na jejím konci je klíč.",
                v2Steps: ["Najděte na webu poolu adresu pro Stratum V2 a zapište ji ve tvaru stratum2+tcp://pool:port/klíč. Pro ckpool (sólo těžba) je to celé tohle, klepnutím se označí:",
                    "Klepněte na {add} a adresu vložte. Těžaře napište stejného jako u V1 (u ckpoolu BTC adresa, tečka a jméno Nana), heslo nechte prázdné. Pak {ok}.",
                    "U nového poolu označte kolečko {main}. U dosavadního poolu V1 označte čtvereček {back}, Nano na něj přejde, kdyby V2 vypadlo.",
                    "Klepněte na {apply} a potom na {re}. Dokud se Nano nerestartuje, těží dál postaru.",
                    "V kokpitu se v kolonce POOL ukáže velké STRATUM V2, jakmile pool přijme první výsledek, obvykle pár minut po startu těžby. Když se to nepovede, důvod je na této stránce v části {conn}."],
                note: "Stratum V1: stratum+tcp://pool:port. Stratum V2: stratum2+tcp://pool:port/klíč – spojení je šifrované, klíč najdete na webu poolu, heslo se nepoužívá. Když V2 vypadne, Nano přejde na záložní pool; jako zálohu si nechte i pool V1. Stratum+tls Nano neumí.",
                e: {empty: "Zadejte aspoň hlavní pool.", part: "Pool {n}: vyplňte adresu i těžaře.", scheme: "Pool {n}: adresa musí začínat stratum+tcp:// nebo stratum2+tcp://",
                    v2: "Pool {n}: adresa Stratum V2 má tvar stratum2+tcp://pool:port/klíč", v2key: "Pool {n}: klíč poolu je opsaný špatně, zkopírujte ho znovu z webu poolu",
                    tls: "Pool {n}: stratum+tls Nano neumí, použijte stratum2+tcp:// nebo stratum+tcp://", chars: "Pool {n}: nesmí obsahovat čárku, uvozovky ani < >",
                    long: "Pool {n}: adresa nejvýš 256 znaků, těžař a heslo nejvýš 128", pass: "Pool {n}: nový pool potřebuje heslo (stačí x)",
                    server: "Nano pooly neuložilo"}},
            up: {now: "V NANU BĚŽÍ", ver: "Verze", file: "SOUBOR S FIRMWAREM (.zip nebo .aup)", pick: "Vyberte stažený ZIP tak, jak je. Rozbalovat ho nemusíte, stránka si v něm firmware najde sama. Jde i samotný soubor .aup.",
                zipRun: "Hledám firmware v souboru {f}.", zipIn: "Firmware nalezený v souboru {f}.", zipNo: "V tomhle ZIPu není firmware (.aup). Vyberte ZIP SolarHash stažený z webu.",
                zipMany: "V tomhle ZIPu je víc souborů .aup. Vyberte jen jeden z nich, rozbalený.", zipBad: "ZIP nejde přečíst, nejspíš se nestáhl celý. Stáhněte ho znovu.",
                chosen: "Vybráno: {f} ({s} MB)", choose: "VYBRAT SOUBOR", none: "Není vybrán žádný soubor.", send: "NAHRÁT DO NANA", sure: "Opravdu nahrát {f} do Nana? Klikněte znovu.",
                sending: "Nahrávám {p} %", writing: "Zapisuji firmware – nevypínejte Nano…", ok: "Firmware přijat. Nano se restartuje.",
                restart: "Nano se restartuje – čekám na novou verzi ({t}).", done: "Hotovo – v Nanu běží {v}.", noFile: "Nejdřív vyberte soubor .zip nebo .aup.",
                badFile: "Nahrát jde jen soubor .zip nebo .aup.", notReported: "Nano nepotvrdilo výsledek. Nenahrávejte znovu, počkejte na restart a zkontrolujte verzi.",
                failed: "Nano firmware nepřijalo: {r}", lost: "Nahrávání se do Nana nedostalo (Wi-Fi?). Firmware se nezměnil.",
                note: "Nano přijme jen firmware podepsaný klíčem SolarHash. Během nahrávání stránku nezavírejte; Nano asi 2 min netěží.",
                why: {"0": "nahrávání skončilo bez výsledku; firmware se nezměnil, zkuste znovu", "-1": "vadná hlavička souboru", "-2": "nesouhlasí verze softwaru",
                    "-3": "soubor je pro jiné zařízení", "-4": "podpis nesouhlasí (není od SolarHash)", "-5": "cílový oddíl není dostupný",
                    "-6": "kontrolní součet souboru nesouhlasí", "-7": "Nano už jednu aktualizaci přijalo; nejdřív ho restartujte",
                    "-8": "zápis do paměti Nana selhal; firmware se nezměnil"}},
            vk: {now: "TEĎ", mode: "REŽIM", ths: "VÝKON TĚŽBY", w: "PŘÍKON", eff: "ÚČINNOST", point: "BOD BOOSTU", guard: "HLÍDÁNÍ",
                ctl: "REŽIM · BOOST · NOČNÍ REŽIM", noPoint: "neuložen", fac: "tovární"},
            ap: {title: "APLIKACE V TELEFONU", on: "OVLÁDÁNÍ ZAPNUTO", off: "OVLÁDÁNÍ VYPNUTO",
                note: "Když je zapnuto, Nano jde ovládat z aplikace Avalon: režim, světlo, pohotovost a restart. Příkazy pak bez hesla přijme od každého zařízení ve vaší síti, stejně jako původní firmware. Pooly, Boost a profily se mění jen tady.",
                seen: "Odmítnuté příkazy z vaší sítě od zapnutí Nana: {l}.",
                aT: "AKTIVACE", aWhy: "Nano teď není aktivované, proto aplikace neukáže režimy a světlo. Aktivaci smazala instalace nového firmwaru nebo tovární nastavení. Zapněte ji sami, zálohu k tomu nepotřebujete.",
                aSelf: "ZAPNOUT AKTIVACI", aSet: "Zapisuji aktivaci do Nana…", aFail: "Nano aktivaci nezapsalo. Zkuste to znovu.",
                aPick: "VYBRAT ZÁLOHU", aRun: "Hledám aktivaci v záloze: {p} %, uplynulo {t}", aSend: "Aktivace nalezena, zapisuji ji do Nana…",
                aNone: "V tomhle souboru aktivace není. Vyberte zálohu udělanou před instalací, kdy Nano ještě fungovalo s aplikací.",
                aBad: "Soubor se nepodařilo přečíst.", aOk: "Aktivace je zapnutá. Zavřete aplikaci v telefonu a znovu ji otevřete.",
                aNote: "Druhá možnost je vrátit ji ze zálohy udělané před instalací: Nano3S-puvodni.bin ve složce zaloha. Soubor zůstane ve vašem počítači, stránka ho jen prohledá a nikam ho neposílá."},
            fp: {t: "NEJDŘÍV ZMĚŇTE HESLO", why: "Nano má ještě heslo z výroby. Dokud ho nezměníte, může ho ovládat kdokoli ve vaší síti a přesměrovat těžbu na svou peněženku. Kokpit se otevře hned po změně.",
                keep: "Heslo si zapište. Zapomenuté heslo zruší jen tovární obnova: 5 sekund držet tlačítko v dírce. Smaže i Wi-Fi a pooly.",
                same: "Heslo z výroby nestačí, zvolte jiné."},
            sy: {bb: {t: "ČERNÁ SKŘÍŇKA", cs: true, how: "Nano si každou minutu zapíše, jak běží, a s časem každou událost: každou hlášku SolarHash i původního programu a každou výstrahu, když přijde i když zmizí. Místo je 4,5 MB, nejstarší záznamy se mažou samy. Před každým samovolným vypnutím nebo restartem navíc uloží poslední 4 minuty vteřinu po vteřině.",
                    r1: "24 HODIN", r7: "7 DNÍ", r30: "30 DNÍ", loadN: "Načítám záznamy z Nana: {n} z {m}.", empty: "Zatím tu nic není, první řádek přibude do minuty.", since: "Nejstarší záznam: {t}", all: "STÁHNOUT VŠECHNO", allNote: "Jeden soubor pro podporu. Hesla ani adresa peněženky v něm nejsou, adresa poolu ano.",
                    evT: "CO SE DĚLO", evNone: "V tomhle období se nic nestalo.", more: "ZOBRAZIT DALŠÍ ({n})", crT: "POSLEDNÍ VTEŘINY PŘED PÁDEM", crHow: "Klepněte na záznam. Nano drží posledních 8, plánované restarty a aktualizace neukládá.",
                    ths: "Výkon", err: "Chyby čipů", q: "Signál Wi-Fi", leg: "Čára je průměr, světlý pruh nejnižší a nejvyšší hodnota, červená svislice samovolný restart.",
                    ev: {start: "Nano naběhlo", planned: {2: "Restart ze stránky", 3: "Restart z aplikace nebo ze sítě", 13: "Aktualizace firmwaru"}, bad: "Neplánovaný restart: {w}", ok: "Už je v pořádku, varování zhaslo: {w}", mode: "Režim: {w}", modes: {0: "Úsporný", 1: "Střední", 2: "Vysoký"},
                        run: {fac: "Běží tovární nastavení", prof: "Běží uložený profil", man: "Běží ruční nastavení"}, standby: {on: "Pohotovost zapnutá", off: "Pohotovost vypnutá, Nano těží"}, button: {on: "Kulaté tlačítko: pohotovost", off: "Kulaté tlačítko: zpátky k těžbě"},
                        search: {chips: "Začalo ladění čipů", boost: "Začalo hledání Boostu", end: "Ladění nebo hledání skončilo"}, block: "NALEZENÝ BLOK!", pool: "Těží na poolu {w}", set: "Změna na přání: {w}", no: "Nano odmítlo změnu: {w}",
                        chip: "Hlídač čipů restartoval čipy", chipNo: "čip {n} nepočítal (pokus {a} z {m})", chipFew: "bylo méně než {n} čipů (pokus {a} z {m})", full: "V této hodině už bylo příliš mnoho záznamů, další se nezapsaly", gave: "Hlídač čipů to vzdal", wifi: "Hlídač Wi-Fi budil přijímač", boot: "Hlídač Wi-Fi restartoval Nano", safety: "Zasáhla pojistka",
                        cmd: {"sh-tune": "ladění nebo profil", "sh-fan": "ventilátor", workmode: "režim", "sh-pools": "pooly", "sh-split": "rozdělení mezi pooly", "sh-wnet": "Wi-Fi", "sh-wifi": "Wi-Fi", "sh-light": "světlo", "sh-signal": "zprávy na Signal", "sh-sound": "zvuky", "sh-lic": "placená verze", "sh-app": "aplikace v telefonu", "sh-power": "zdroj", password: "heslo"}},
                    al: {hot: "čip má 105 °C nebo víc", stopped: "těžba stojí", chips: "nepracují všechny čipy", gave: "hlídač čipů to vzdal", "fuse-stop": "pojistka výkon vypnula", "fuse-wait": "pojistka čeká na další pokus", plast: "restart kvůli příkonu přes 155 W", low: "pojistka ubrala frekvenci", err: "čip {n} má moc chyb (nad 2,5 %)", restart: "čipy se restartují", pool: "žádný pool neodpovídá", wifi: "slabý signál Wi-Fi"},
                    load: "Načítám záznamy z Nana.", none: "Žádný záznam. Nano se samo nevypnulo ani nerestartovalo.", fail: "Záznamy se nepodařilo načíst. Stránka to za chvíli zkusí znovu.", bad: "Záznam se nepodařilo přečíst.",
                    noTime: "čas neznámý (Nano nebylo na síti)", upAgain: "přesný čas neznámý (Nano nebylo na síti), znovu naběhlo {t}", ran: "běželo {t}", what: "CO SE STALO", get: "STÁHNOUT ZÁZNAM", send: "Když si nevíte rady, stáhněte záznam a pošlete ho na {m}. Hesla v něm nejsou.",
                    w: "Příkon", v: "Napětí zdroje", c: "Nejteplejší čip", from: "před {t}", end: "konec", range: "{a} až {b}, na konci {l}", sys: "HLÁŠKY SYSTÉMU",
                    short: {power: "Přišlo o napájení nebo zamrzlo", watts: "Příkon přes 155 W", dog: "Nano zamrzlo", panic: "Chyba systému", fault: "Chyba programu", chips: "Čipy neodpovídaly", pool: "Dlouho bez poolu", reset: "Tovární obnova", wifi: "Wi-Fi přijímač přestal odpovídat", other: "Neznámý důvod"},
                    why: {power: "Nano před koncem nezapsalo žádný důvod. Nejčastěji to znamená, že přišlo o proud: zdroj, kabel, zásuvka nebo dlouze stisknuté tlačítko. Vzácněji úplně zamrzlo.",
                        watts: "Příkon byl 30 sekund nad 155 W, proto se Nano samo restartovalo.", dog: "Program přestal odpovídat a pojistka Nano restartovala.", panic: "Spadlo jádro systému a Nano se restartovalo.",
                        fault: "Program v Nanu skončil chybou a Nano se restartovalo.", chips: "Nano přestalo dostávat výsledky z čipů a restartovalo se.", pool: "Nano se dlouho nespojilo se žádným poolem a restartovalo se.",
                        reset: "Někdo držel skryté tlačítko 5 sekund. Nano se vrátilo do výchozího nastavení.", wifi: "Zmizel Wi-Fi přijímač a nešlo ho probudit, proto se Nano samo restartovalo.", other: "Nano se restartovalo z důvodu {r}."},
                    seen: {volt: "Napětí zdroje před koncem kleslo z {a} na {b} V. To ukazuje na zdroj nebo kabel.", hot: "Nejteplejší čip měl {c} °C.", usb: "Systém těsně předtím hlásil potíže s Wi-Fi přijímačem.", calm: "Příkon, napětí ani teplota před koncem nevybočily."}},
                ml: {t: "NAPIŠTE NÁM", id: "Kód Nana", how: "Máte dotaz k firmwaru? Napište e-mail. Předmět už obsahuje kód vašeho Nana a verzi, nechte ho tak.", to: "Adresa", sub: "Předmět",
                    write: "NAPSAT E-MAIL", copyTo: "KOPÍROVAT ADRESU", copySub: "KOPÍROVAT PŘEDMĚT", copied: "ZKOPÍROVÁNO",
                    hint: "Když se po klepnutí nic neotevře, nemáte nastavený e-mailový program. Zkopírujte adresu a předmět do své pošty.", noId: "Kód Nana se nepodařilo přečíst. Zkuste stránku za chvíli načíst znovu."},
                paid: "Placená verze", paidYes: "ODEMČENÁ", paidNo: "ZAMČENÁ", fw: "FIRMWARE", build: "Sestavení", ver: "Verze", upd: "AKTUALIZOVAT", nano: "NANO", up: "Běží", clock: "Hodiny", zoneSet: "Hodiny Nana jsou nastavené podle vašeho časového pásma: {z}.", board: "Deska",
                reboot: "RESTART NANA", rebootSure: "Opravdu restartovat Nano? Asi 2 minuty netěží. Klikněte znovu.",
                rebootNote: "Restart celého Nana, asi 2 minuty. Nastavení zůstane.", lang: "JAZYK", login: "PŘIHLÁŠENÍ – HESLO",
                old: "Současné heslo", nw: "Nové heslo", nw2: "Nové heslo znovu", change: "ZMĚNIT HESLO",
                pwShort: "Nové heslo musí mít aspoň 6 znaků.", pwLong: "Heslo smí mít nejvýš 64 znaků.", pwComma: "Heslo nesmí obsahovat čárku (Nano ji používá jako oddělovač).", pwSame: "Nová hesla se neshodují.", pwOk: "Heslo změněno.",
                pwBad: "Nano heslo nezměnilo (špatné současné heslo?)", pools: "POOLY",
                canaan: "Původní přehled Canaanu ›", donT: "PODPOŘIT VÝVOJ",
                donText: "Líbí se vám firmware? Vývoj není zadarmo. Přispějte libovolnou částkou – naskenujte QR kód Lightning peněženkou.",
                donWeb: "ZAPLATIT NA COINOS.IO", donOpen: "OTEVŘÍT V PENĚŽENCE",
                donHint: "„Otevřít v peněžence“ funguje jen na zařízení s nainstalovanou Lightning peněženkou.",
                donNote: "Příspěvek je dobrovolný a nic neodemyká. Placený režim se platí na stránce Čipy."}
        },
        en: {
            back: "‹ COCKPIT", logout: "LOG OUT", updated: "updated", stale: "The Nano does not answer – data from {t}",
            login: "Not logged in.", loginBtn: "Log in", neterr: "The Nano does not answer", loading: "Reading the Nano: {n} of {all}, {t} s so far", oldVals: "The values are from {at}, reading new ones: {n} of {all}, {t} s so far",
            later: "Comes in version {v}.", ok: "The Nano accepted the command.", err: "The Nano did not accept the command",
            pages: {vykon: "POWER", teploty: "TEMPERATURES · FAN", cipy: "CHIPS", zdroj: "SUPPLY", sit: "NETWORK · POOL",
                den: "DAY · HEALTH", vystrahy: "ALERTS", svetlo: "LIGHT · SOUNDS", system: "SYSTEM",
                pooly: "POOLS", aktualizace: "FIRMWARE UPDATE"},
            modes: {low: "LOW", mid: "MID", high: "HIGH", boost: "BOOST", standby: "STANDBY", stopped: "STOPPED"},
            modeName: {low: "Low", mid: "Mid", high: "High", standby: "Standby"},
            lcd: {ths: "TH/s", mhz: "MHz", jth: "J/TH", w: "W", tmax: "°C MAX", err: "ERR. Ø %", rej: "REJ. %"},
            warn: "MASTER\nWARN", caut: "MASTER\nCAUT",
            chip: "CHIP ", chipT: "Chip ", rpm: "rpm", gauge: "Hashrate",
            tip: {
                warn: "MASTER WARN – red: something serious (fuse stopped the Boost, chip at 105 °C, mining stopped, chip missing). Click for alerts.",
                caut: "MASTER CAUT – amber: the guard took over 10 MHz, chip errors over 2.5 %, chip restart, pool or weak Wi-Fi. Click for alerts.",
                ths: "Hashrate now in TH/s (measured by the Nano).", mhz: "Average real frequency of the 12 chips now (measured by the chips). It follows the mode, the Boost, the power guard and manual tuning.",
                w: "Board power now. Original supply: over 140.8 W (15 s average) the Nano lowers by itself in 1 MHz steps. Stronger supply: the Boost of the search keeps the limit of the Supply page, its tuned one 168 W at most, manual profiles watch only the 105 °C temperature. Without a profile over 155 W a warning and a Nano restart after 30 s. Always: over 175 W (3 readings in a row) Canaan switches the chip power off.", tmax: "Hottest chip. Chip protection 105 °C.",
                jth: "Efficiency now: board power / hashrate, in J/TH. Lower is better.",
                err: "Average error rate of all chips. Amber over 2.5 %. Details on the Chips page.",
                rej: "Share of shares the pool rejected.", modes: "Mode the Nano runs in. Click to switch on the Power page.",
                logout: "Log out of the Nano web.", lang: "Page language",
                vykon: "Hashrate now, average since start, frequency, common chip rail voltage (mV) and J/TH efficiency. Click: modes, Boost, night mode.",
                teploty: "Hottest chip, chip average and fan speed. Click: temperature target and fan speed.",
                zdroj: "Dial: the adapter voltage – green 27–30 V, amber 12–27 V, red 12 V and less. Bar: the board power – green up to 140 W, amber 141–150 W, red over 150 W. Below: the guard (when the Nano lowers) or the 155 W protection (30 s, then a Nano restart). Click: guard and fuses.",
                cipy: "Temperature of each of the 12 chips; amber from 99 °C or with errors over 2.5 %. Click: per chip and manual tuning.",
                sit: "Wi-Fi: signal strength, link quality and the Nano's IP address. Click: MAC address, Wi-Fi restart.",
                pool: "The pool the Nano mines on: short name, share of the hashrate, best share, accepted, rejected and response time. Click: pool list and statistics.",
                r: {poolN: "how much of the work the pool really gets. With the split it is its share of the last 10 minutes. Otherwise the pool in use has all.",
                    best: "Best share since the Nano started: its difficulty. k = thousands, M = millions, G = billions, T = trillions. The higher, the closer it came to a block.",
                    acc: "Shares the pool accepted since the Nano started.", rej: "Shares the pool rejected since the Nano started (e.g. they came late).",
                    ping: "Pool response time in milliseconds: Nano → pool → back. Lower is better.",
                    v2: "The Nano mines by Stratum V2 now: the connection is encrypted and the pool has accepted a share through it. Without this sign it does not mine by V2.",
                    v2again: "Stratum V2 is coming back: the connection dropped for a while and the Nano connects again by itself. The shares of the pools above show who has the work now, the reason is on the page Pools.",
                    dbm: "Wi-Fi signal strength in dBm. It is negative – the closer to 0, the better: about −50 excellent, −67 good, −75 weak, below −80 the link drops.",
                    qual: "Wi-Fi link quality from the driver, 0–100 %. Green from 60 %, amber from 35 %, red below.",
                    ip: "The Nano's address in the home network – this web opens on it."},
                den: "The Nano's clock, the day (blue = night mode) and fuse trips today. Click: Nano health.",
                lamps: "Lights: green fine, amber caution, red trip, grey not active. Hover a light for its meaning.",
                hist: "Average hashrate in each hour of today (the Nano measures every minute). Hover a bar for its values.",
                stat: "How long the Nano runs, energy and restarts today, this week and this month.",
                st: {elapsed: "How long the Nano has been mining since its last start.",
                    eDay: "Energy the Nano took from the supply today (measured at the input, fan included).",
                    eWeek: "Energy since Monday of this week. Days are stored from version 0.8.12.",
                    eMonth: "Energy since the 1st of this month. Days are stored from version 0.8.12.",
                    rDay: "How many times mining started today: power on, restart of the Nano or of mining, update. 0 = no restart today.",
                    rWeek: "Mining starts since Monday of this week. Counted from version 0.8.12.",
                    rMonth: "Mining starts since the 1st of this month. Counted from version 0.8.12."},
                plight: "What the light shows now, your colour, when it goes dark and which sounds are on. Click: light and sound settings.",
                psys: "Firmware version. Click: restart, password, language, log out.",
                l: {pool: "The pool answers and takes work.", wifi: "Wi-Fi signal at least 30 %.", chips: "All 12 chips mine.",
                    boost: "Boost runs (stored point).", guard: "Boost power guard; the number = how many MHz lower it runs now.",
                    fan: "The fan runs on automatic (not a fixed speed).", night: "Night mode on (from–to).",
                    chipErr: "A chip has errors over 2.5 %.", fuse: "The power fuse stopped or postponed the Boost.",
                    standby: "The Nano is on standby: not mining, still online.", search: "Find Boost or Use is running.",
                    wifiReset: "The Wi-Fi adapter restarted today (Wi-Fi outage)."}
            },
            d: {vykon: "POWER", teploty: "TEMPERATURES · FAN", zdroj: "SUPPLY", cipy: "CHIPS", sit: "NETWORK", den: "DAY · HEALTH",
                poolN: "POOL {n}", bestSh: "BEST", ip: "IP ADDRESS", poolCap: "POOL",
                avg: "average", target: "target", max: "MAX", mean: "AVERAGE", vent: "FAN", vin: "INPUT", pwr: "POWER",
                guard: "guard 148.5 · fuse 150", guardS: "guard 140 · 140 W adapter", guardL: "guard {g} · limit {l} W", guardOff: "protection 155 W · 30 s", guardFree: "off over 155 W", protect: "target {t} °C · protection 105 °C", fanRpm: "{r} rpm",
                adapter: "USB-C {w} W · ≈ {a} A", wifi: "WI-FI", pool: "POOL", acc: "ACCEPTED", rej: "REJECTED",
                ping: "PING", night: "NIGHT {m} {f}–{t}", nightOff: "NIGHT MODE OFF", now: "NOW", health0: "0 FUSE TRIPS", wear: "MEMORY WEAR", wearRo: "NOT WRITING",
                wearTip: "Wear of the Nano's memory: {p} %. The most used block was erased {n}×, we count with a life of {l} erases. Bad blocks: {b} (a few from the factory are normal). Counted since the firmware was installed over USB.", wearRoTip: "After a memory error the Nano stopped writing. Settings are not saved now. Restart the Nano; if it comes back, the memory is faulty.",
                healthN: "{n}× FUSE TRIP", chipsOk: "{n}/12 working",
                errAvg: "ERRORS Ø", best: "BEST", worst: "WORST", chipShort: "ch. {c}"},
            ped: {lamps: "LIGHTS", hist: "HASHRATE TODAY · TH/s", stat: "STATISTICS", sys: "SYSTEM", log: "LOG",
                light: "LIGHT · SOUNDS", histNone: "The Nano is collecting data – the first hour in a minute.",
                histAvg: "day average: Nano {v} TH/s · pool {p} TH/s", histHour: "{h}:00 Nano – {v} TH/s, {w} W, {e} Wh, hottest {c} °C",
                histPool: "{h}:00 pool – {v} TH/s (accepted work)", legNano: "Nano (own measurement)", legPool: "pool (accepted work)",
                elapsed: "Running", eDay: "Energy today", eWeek: "Energy this week", eMonth: "Energy this month",
                rDay: "Restarts today", rWeek: "Restarts this week", rMonth: "Restarts this month",
                boost: "Boost", fw: "Firmware"},
            lamps: {pool: "POOL OK", wifi: "WI-FI OK", chips: "12 CHIPS", boost: "BOOST", guard: "GUARD", fan: "FAN AUTO",
                night: "NIGHT", chipErr: "CHIP ERRORS", fuse: "FUSE", standby: "STANDBY", search: "SEARCH", wifiReset: "WI-FI RESET"},
            /* krok 88: what happened and what to do */
            ald: {pover: "The power is over 155 W. Lower it within 30 s (Boost or profile), or the Nano restarts.",
                plast: "The Nano restarted by itself for power over 155 W. Lower the profile or the Boost (Power or Chips page).",
                "fuse-stop": "The hottest chip reached 105 °C three times, so the profile is not applied any more. More fan or a lower profile, then switch it on again.",
                "fuse-wait": "The power was over the fuse, the Nano went back to the factory settings. The Boost comes back by itself 4 MHz lower.",
                hot: "The hottest chip reached 105 °C, the Nano went back to the factory settings. Raise the fan or lower the frequency.",
                stopped: "The Nano does not mine (it is not Standby). Check the pool and the Wi-Fi, or restart the Nano.",
                chips: "A chip did not start. The chip watchdog restarts mining by itself; if that does not help, unplug the Nano for 10 s.",
                gave: "Even 3 restarts of mining did not help. Unplug the Nano for 10 s.",
                low: "The power guard took frequency so the power stays under the limit (Supply page). The profile's point is high for this power supply.",
                err: "The chip computes with errors. On the Chips page take 2–4 MHz from it and check the errors after 5 min.",
                restart: "A chip stopped giving results, the watchdog restarted mining. If it repeats, lower that chip's frequency.",
                pool: "The pool does not answer or refuses the connection. Check the pool on the Network and pool page.",
                wifi: "The Wi-Fi signal is weak, the Nano may drop out. Move the Nano closer to the router.",
                wifiReset: "The Wi-Fi dropped today and the Nano restarted the Wi-Fi adapter ({n}×). If it repeats, check the signal."},
            lampLit: "Light {l} is lit",
            al: {
                fuseStop: "The profile stopped: a chip had 105 °C three times", reapply: "APPLY AGAIN", reapplied: "The profile is applied within 10 s.", fuseWait: "Power fuse – the Boost returns in {t}",
                hot: "Chip {c} is at {t} °C (protection 105 °C)", stopped: "Mining stopped", chips: "Only {n} of 12 chips working",
                low: "The guard took {n} MHz", chipErr: "Chip {c} has {e} % errors", chipRestart: "The watchdog restarted mining (chip {c})",
                chipGave: "Chip {c} gives no results even after 3 restarts", pool: "The pool does not answer", wifi: "Weak Wi-Fi signal ({q} %)",
                pover: "Caution, the power reached the 155 W limit. If the power does not drop under this limit, the miner will be restarted.",
                poverLeft: "Restart in {s} s", poverNow: "Restarting…",
                plast: "The Nano restarted at {t}: the power was over 155 W for 30 s ({w} W). The settings stayed the same – change them (lower the Boost or the profile), or the restart will repeat.",
                plastLink: "Set the power"},
            vy: {warnT: "MASTER WARN – lights red", cautT: "MASTER CAUT – lights amber", now: "LIT NOW",
                none: "Nothing lit – all fine.", ack: "ACKNOWLEDGE", acked: "Acknowledged – the light goes out until something new happens.",
                rulesW: ["The power fuse postponed the Boost", "The profile stopped: a chip had 105 °C three times", "Power over 155 W – 30 s countdown to a restart", "The Nano restarted in the last 24 h for power over 155 W", "A chip at 105 °C or more", "Mining stopped", "Fewer than 12 chips working", "A chip gives no results even after 3 restarts"],
                rulesC: ["The power guard took more than 10 MHz", "A chip with errors over 2.5 %", "The watchdog restarted mining for a chip", "The pool does not answer", "Wi-Fi signal under 30 %"],
                log: "EVENT LOG", logNone: "No events.", chipN: "chip {c}",
                fewer: "fewer than 12 chips", enumN: "{n} chips found at the start", crcN: "chip {c}: {n} link errors", riN: "chip {c}: register error"},
            sg: {title: "MESSAGES TO SIGNAL", intro: "The Nano writes to your phone when something happens. The setup takes about 2 minutes.",
                s1: "1. Scan the code with the phone", s1t: "Signal opens the CallMeBot bot ({n}). If this page is open on the phone, just use the button.", open: "OPEN IN SIGNAL",
                s2: "2. Send it this message", s2t: "It has to be exactly like this.", hide: "Keep your number hidden in Signal (privacy settings, hidden by default). The bot then gives you a code instead of the number, and neither the bot nor the Nano knows your number.", copy: "COPY", copied: "COPIED",
                s3: "3. Paste its answer", s3t: "Within a few minutes the bot sends you a key (apikey). Paste its whole answer here, the page finds the key.",
                key: "The answer of the bot or the key", to: "Your number with the country code – only if the answer has no code", name: "Name of the Nano in the message (optional)", save: "SAVE AND SEND A TEST",
                badKey: "There is no key in the answer of the bot. Look for the word apikey and the number after it.", badTo: "The answer has no code of the account. Write the number with the country code, like +44 7700 900123.",
                help: "The bot does not answer? Its number changes at times, the valid one is always on", web: "the CallMeBot page",
                row: "Messages to Signal", state: "State", none: "NOT SET", fail: "NOT GOING OUT", set: "SET UP",
                on: "ON", off: "OFF", offNote: "The messages are off.", to3: "They go to the Signal account", ends: "ending with {n}",
                pick: "WHAT TO SEND", pickHide: "HIDE THE CHOICE", yes: "YES", no: "NO", test: "SEND A TEST", change: "CHANGE THE NUMBER OR KEY", back: "BACK", del: "DELETE", sure: "Really delete the account and the key from the Nano? Click again.",
                kinds: {heat: "Overheating: a chip at 105 °C or more", stop: "Mining stands for over 2 minutes", chips: "Not all chips work (10 minutes)", pool: "The pool does not answer (3 minutes)",
                    guard: "Protection: the Boost is off or a restart for the power", boot: "The Nano runs again after a power cut or a crash", block: "A block found", err: "A chip has many errors (10 minutes)"},
                end: "Write also when the trouble is over", keepNote: "What you leave empty stays as saved.",
                last: {"-": "Nothing was sent yet.", ok: "The last message went out at {t}.", refused: "CallMeBot refused the message ({t}). Check the number and the key.", busy: "CallMeBot is overloaded ({t}), the Nano tries again.",
                    "no answer": "CallMeBot did not answer ({t}). The message may have come, look in Signal.", net: "The Nano could not reach the internet ({t}), it tries again.", tls: "The secure connection to CallMeBot failed ({t}), the Nano tries again."},
                wait: "Sending a message to Signal, at most {t}", waitLong: "A message waits to be sent.",
                note: "The messages go through CallMeBot. It is free, it is not ours, it sees the messages (and your number unless it is hidden in Signal) and it can be down. Block the bot in Signal and the stored key is of no use to anybody. Without power or Wi-Fi the Nano cannot write, it does so once it runs again."},
            hk: {start: "Nano start", unclean: "End without shutdown", chip: "Chip restart", gave: "Chip given up", wifi: "Wi-Fi adapter restart",
                boot: "Start repair", safety: "Fuse trip"},
            hd: {start: "The Nano started.", unclean: "The Nano ended without a proper shutdown (power cut, crash or update).",
                chip: "The watchdog restarted mining because a chip gave no results.", gave: "Even 3 restarts did not help.",
                wifi: "Wi-Fi dropped and the Nano restarted only the Wi-Fi adapter.", boot: "The Nano repaired a start error.",
                safety: "Power over the fuse or a chip over 105 °C – back to factory settings; power over 155 W for 30 s – Nano restart."},
            te: {now: "NOW", hot: "HOTTEST CHIP", avg: "CHIP AVERAGE", board: "BOARD", fan: "FAN", set: "FAN – SETTINGS",
                target: "Temperature target", targetHint: "The fan holds the hottest chip at the target. A higher target = quieter and more heat.",
                duty: "Speed", auto: "Automatic", fixed: "Fixed {p} %", save: "SAVE", prot: "PROTECTIONS",
                use: "APPLY", useFor: "For the running mode ({m}) until a Nano restart or a change of profile or mode. A profile on the Chips page keeps it (Manual → Save).",
                useNow: "Used now: {f} – set by Apply or by a profile.", useDone: "Applied for {m}.",
                pr: [["Chip protection", "105 °C → factory settings"], ["Mining stop", "113 °C"], ["Power fuse", "150 W / 10 s, with a limit over 140 W 172 W"]],
                chips: "CHIP TEMPERATURES", def: "default ({t} °C)"},
            ci: {title: "Chips", sub: "Live data from the Nano, every 10 s.", auto: "Automatic", manual: "Manual",
                total: "Total hashrate", power: "Power", eff: "Efficiency", hot: "Hottest chip", fan: "Fan",
                common: "Common to all 12 chips", volt: "Rail voltage", base: "Profile frequency", temp: "Target temperature", fanL: "Fan",
                commonNote: "The voltage is one for all 12 chips (in series on one converter) – per chip only the frequency can change. Up the voltage goes in 26 mV steps every 10 s, down at once.",
                apply: "Apply", reset: "All to 0", errors: "errors {e} %", vsAvg: "{d} % from average",
                shift: "shift {o} MHz", byBoost: "set by Boost",
                byProfile: "set by a profile", byFactory: "factory", factory: "factory settings", fanAuto: "auto",
                fanP: "fan {f}", fanNone: "fan as on Temperatures", searchName: "Boost from the search",
                fanDef: "factory target", tFan: "The running mode's fan: sent with Apply, a stored profile keeps it.",
                mn: ["Eco", "Mid", "High", "Boost"],
                profTs: ["LOW PROFILES", "MID PROFILES", "HIGH PROFILES", "BOOST PROFILES"],
                runHead: "Running now: {m} · {p}.", runReal: "Really now: {v} mV · {f} MHz · {w} W.", runNot: "{m} · {p} is NOT running now: it should have {t} mV. Really now: {v} mV · {f} MHz · {w} W.", notYet: "NOT RUNNING", otherHead: "{m} is not running now; when it runs, it uses: {p}.",
                tTabRun: "The mode running now: tune and save here.",
                tTabOther: "Profiles of another mode: make one active for that mode, rename or delete; tuning is possible when that mode runs.",
                tUseOther: "The profile becomes active for {m}; applied when that mode runs.",
                dropActiveM: "Profile {n} is active for {m}; deleting it, {m} runs factory settings.",
                pFactory: "{m}: FACTORY SETTINGS", tFactory: "The mode runs without a profile, with factory settings; stored profiles stay.",
                pFactoryDone: "{m} runs factory settings.",
                onlyRun: "Only the running mode can be tuned and saved. Switch to {m} on the Power page, or wait for the time mode.",
                saveIn: "Saved to the profiles of {m} (running now), with the fan as it runs now.",
                pUsedOther: "Profile {n} is active for {m}; applied when that mode runs.",
                autoT: "AUTOMATIC – BEST RESULTS OF FIND BOOST", autoName: "Automatic {n}",
                autoNone: "No results yet – run Find Boost on the Power page.",
                autoOld: "Tuned in an earlier search:", autoTunAfter: "comes on once you take this point with USE", autoKeep: "SAVE TO PROFILES", tAutoKeep: "Saves what runs now (the point of the search and the chip shifts) into a free place among your Boost profiles.", autoKept: "Automatic {n} tuned",
                autoTunDone: {ton: "Tuned turned on.", toff: "Tuned turned off.", tdrop: "Tuned deleted."},
                autoNeedHigh: "Use works only in High or Boost while the Nano mines and no search runs.",
                runLow: "{f} MHz, {d} lower for the power", autoMhz: "chips {r} MHz (set {f})", autoNow: "Really now: chips {r} MHz, {t} TH/s, {w} W, {j} J/TH. The values above are from the search.", autoJob: "A search, Use or chip tuning runs. Its progress is in violet above this list.",
                tAutoUse: "Tries this setting (about 10 min, you see the progress here and on the Power page) and, within the limits, saves it as the Boost with the power guard (over the limit of the search it lowers the frequency). The chip shifts of a manual profile are not used.",
                autoStarted: "Use runs, about 10 minutes. You see every step and the time left in violet below.",
                stAuto: "Automatic: the running mode's profile sets frequency and voltage (without a profile factory settings).",
                stManual: "Manual: rail voltage and a ±100 MHz frequency shift of each chip. Unsaved settings are undone after 15 minutes.",
                stPending: "Shifts not applied: {n}. Click Apply.",
                sent: "Shifts sent. A clean chip measurement comes after 2 chip windows – the countdown is above the chips.",
                winWait: "Each chip measures its TH/s and errors in windows; the page is finding out how long a window lasts.",
                winNext: "Next chip measurement in about {t} (a chip window lasts about {l}).",
                winSoon: "Next chip measurement any moment (a chip window lasts about {l}).",
                winOld: "TH/s and errors are still from before the change. Mixed measurement in about {t}, a clean one with the new settings {l} later.",
                winOldU: "TH/s and errors are still from before the change. A clean measurement with the new settings comes after 2 chip windows.",
                winMixed: "This measurement is mixed (part of the window ran before the change). Clean with the new settings in about {t}.",
                winMixedU: "This measurement is mixed (part of the window ran before the change). A clean one comes with the next chip window.",
                winClean: "The clean measurement with the new settings is here – judge the errors and TH/s now.",
                lowV: "voltage {d} mV under the average – take MHz off",
                tLowV: "The chips are in series: a chip with a higher frequency draws more current and its voltage drops, the others rise. A chip 15 mV or more under the average is usually overdriven – take a few MHz off it.",
                voltNow: "now {v} mV", voltWant: "set {v} mV", allChips: "All chips",
                ramp: "The voltage rises by 26 mV every 10 s: now {n} mV, target {t} mV (about {s}).",
                rampW: "The voltage is at {n} mV (target {t} mV), the power {w} W. The next step comes when the chips settle, within 1.5 minutes.",
                rampF: "The voltage stays at {n} mV (target {t} mV), the chip frequencies are being set first.",
                warnT: "CAUTION – ONLY THE TEMPERATURE IS WATCHED",
                warn: "With a stronger supply manual tuning and manual profiles watch only the 105 °C temperature, no power limit and no restart at 155 W. With the original supply the Nano lowers by itself over 140 W. They go up in steps; from 147 W each voltage step waits 1.5 minutes for the chips to settle, so the power does not jump. Over 175 W 3 times in a row Canaan switches the chip power off and only unplugging the power helps.",
                profT: "BOOST PROFILES", empty: "empty", running: "ACTIVE", editing: "EDITING", offN: "shifts on {n} chips", offNone: "no shifts",
                srcHead: "The test of the supply runs. No profile runs now, it comes on by itself after it, in about {t} min.", tagAfter: "AFTER THE TEST", tSrc: "Wait until the test of the supply ends.",
                tunLater: "Saved: after the test of the supply {p} runs.", tunSaved2: "Saved for profile {n}.",
                sw: "Switching to {p}: frequency {a} MHz → {b} MHz, voltage {v} mV → {w} mV. {t} so far, usually within 5 minutes.", swDone: "Done, {p} runs.", swP: ["the original profile {n}", "Tuned{i} under profile {n}"],
                boot: "The Nano started a while ago: first 2 minutes of mining with factory settings, then the profile comes on ({t} left).",
                tun: "Tuned", tunOrig: "original, not running", tUseTun: "Its tuned one runs. TURN OFF beside the tuned one goes back to the original.", tUseRun: "This profile is already chosen.", tunSame: "from the chip tuning · MHz of the chips as in the profile", tunRange: "from the chip tuning · {a} to {b} MHz per chip against the profile",
                meas: "measured: {t} TH/s · {w} W · {j} J/TH · errors {e} % · hottest chip {c} °C", measNone: "not measured yet, the values show after about 10 minutes of running",
                tMeas: "Mean of the last hour it ran on this Nano. Measured {m} min in all, last on {d}.",
                weak: "No stronger supply is confirmed: every profile runs at about 140 W at most. Confirm it on the Supply page.",
                tunOff: "OFF", tunWith: "comes on with the profile",
                tunOnB: "TURN ON", tunOffB: "TURN OFF", tunSave: "SAVE TO THE TUNED ONE", tunSaved: "Saved to the tuned one under profile {n}. The original profile stayed.",
                tunSet: "Tuned{i} under profile {n}: {s}.", tunS: ["off, the original profile runs", "on", "deleted, the original profile runs", "deleted"], tagTun: "BEING TUNED",
                tunEdit: "You are editing the tuned one under profile {n}. Saving to it changes its MHz of the chips and its voltage, the original profile stays. Saving to profile {n} would overwrite the original and delete all its tuned ones.",
                tTunRen: "Changes only the name of this tuned one. An empty name brings Tuned back.", tunRenamed: "The tuned one is renamed.",
                tTunEdit: "Loads the tuned MHz and voltage into manual tuning. Then save to the tuned one or as a new profile.",
                tTunSave: "Saves the MHz of the chips and the voltage to the tuned one. The fan and the original profile stay.", tTunOn: "The profile runs with its tuned chips.",
                tTunOff: "The profile runs as it was saved. The tuned one stays and can be turned on again.", tTunDrop: "Deletes only the tuned one, the original profile stays. Click twice.",
                onlyT: "only 105 °C", withG: "with the power guard", withO: "140 W at most", searchBoost: "Boost from the search: {f} MHz, {v} mV, guard from {g} W.",
                pUse: "USE", pEdit: "EDIT", pRen: "RENAME", pDrop: "DELETE", pDropSure: "REALLY DELETE", pRenOk: "SAVE NAME", cancel: "CANCEL",
                name: "Profile name", saveNew: "SAVE AS A NEW PROFILE", saveTo: "SAVE TO PROFILE {n}", saveAsNew: "SAVE AS NEW",
                editHead: "You are editing profile {n} – {name}. Change the voltage or shifts, Apply, then save.",
                full: "All 5 profiles are used – delete one, or edit one and save it back.",
                dropActive: "Profile {n} runs as the Boost now; deleting it brings back factory High.",
                profDef: "Profile {n}",
                nameErr: "Name: at most 60 characters, no control characters.",
                pSaved: "Saved to profile {n}, running as {m} – no time limit.",
                pUsed: "Profile {n} sent – the countdown is below the buttons.", pEdited: "Profile {n} loaded into manual tuning – change it and save.",
                pRenamed: "Profile {n} renamed.", pDropped: "Profile {n} deleted.",
                pCancel: "Edit cancelled: factory settings, the profile of {m} – the countdown is below the buttons.",
                tVoltM: "Lower the rail voltage by 26 mV (one converter step). Sent with Apply.",
                tVoltP: "Raise the rail voltage by 26 mV. Up it goes in 26 mV steps every 10 s. Sent with Apply.",
                tAllM: "Take 2 MHz from all 12 chips. Sent with Apply.", tAllP: "Add 2 MHz to all 12 chips. Sent with Apply.",
                tUse: "The profile becomes active for the running mode: applied within 10 s, the voltage goes up in steps.",
                tEdit: "Loads the profile into manual tuning (15 min time limit). Change it and save it back.",
                tRen: "Changes the profile's name; the settings stay.", tDrop: "Deletes the profile. Click twice.",
                tSaveNew: "Saves voltage, frequency, shifts and the fan exactly as they run now into the first free profile of the running mode and runs it.",
                tSaveTo: "Overwrites the profile with what runs now (the fan too) and runs it.",
                tCancel: "Drops the edit: the mode's stored profile runs again at once, no factory settings in between (factory only for a mode without a profile).",
                manHelpT: "HOW MANUAL TUNING WORKS",
                manHelp: ["A shift changes the frequency of that chip only; the other chips keep theirs.",
                    "The chips are in series: a chip with a higher frequency gets a few mV less, the others a little more. Board power and the neighbours' temperature rise.",
                    "A chip 15 mV or more under the average voltage is overdriven: take MHz off it and its voltage returns. The aim is even chip voltages and errors under 2.5 %.",
                    "Each chip measures its TH/s and errors in windows; the page shows the last complete window. The window in which the change came is mixed, only the next one is clean – so the first clear reaction takes 1–2 min. The countdown is above the chips.",
                    "During manual tuning only the 105 °C temperature is watched (then factory settings and the mode's stored profile again in about 2 min); you watch the power yourself, only with the original supply the Nano lowers the frequency by itself over 140 W.",
                    "Unsaved settings return to the mode's stored profile by themselves after 15 min. Save as a new profile (or Save to profile) keeps them.",
                    "Change by 2–4 MHz, wait 5 min after each change and check the chip errors (under 2.5 %) and power (under 175 W).",
                    "The rail voltage stays the same even when you add to all chips: a shift changes the frequency only. Adding the same to all chips leaves each chip's voltage almost unchanged.",
                    "2 MHz is about 0.5 % of the frequency: +0.03 TH/s hashrate, +0.6 W power. That is less than the hashrate's own variation – you see it only after 5–10 min, or in the hashrate seen by the pool over an hour.",
                    "The Boost from the search already runs just under its limit (Supply page) and its guard would take added watts back; a manual profile runs exactly as you save it. A chip with errors is helped by slowing it down a few MHz.",
                    "The risk is small: a shift does not raise the voltage, the 105 °C protection watches the temperature; too much frequency shows mainly as chip errors. A higher voltage raises the power most – watch the watts.",
                    "Change the rail voltage one 26 mV step at a time (about +3–4 W). A higher voltage makes sense only when the chips make more than 2.5 % errors at a higher frequency."],
                cdSettle: "Settling after the change: {t} left", cdSettled: "Settled – check the chip errors (under 2.5 %) and power (under 175 W).",
                cdRevert: "Unsaved shifts are undone in {t}.", cdExpired: "Manual shifts expired: the Nano runs factory settings, the mode's stored profile returns in about {t}.",
                cdBack: "Manual shifts expired, the mode's stored profile runs again.", extend: "EXTEND BY 15 MIN", extended: "Extended – the shifts last another 15 min.",
                paidOnly: "Manual tuning is part of the paid mode. Unlock it on this page under the chips.", 
                tAuto: "Automatic: the running mode's profile sets frequency and voltage (without a profile factory settings).", tManual: "Manual tuning: rail voltage and the frequency shift of single chips. Unsaved settings are undone after 15 min.",
                tMinus: "Take 2 MHz from this chip; the other chips do not change. Sent to the Nano with Apply.",
                tPlus: "Add 2 MHz to this chip; the other chips do not change. Sent to the Nano with Apply.",
                tApply: "Sends the voltage, shifts and fan to the Nano (only 105 °C is watched). Then wait 5 min for it to settle.",
                tReset: "Sets the shifts of all chips to 0; sent to the Nano with Apply.",
                tExtend: "Tells the Nano you are still tuning: the shifts last another 15 min.",
                cdEdit: "Editing profile {n}: nothing is undone by itself – save or discard.",
                discard: "DISCARD UNSAVED", tDiscard: "Drops the unsaved shifts and voltage at once: the mode's stored profile (or factory settings) returns, no waiting for the limit.",
                discarded: "Unsaved settings discarded.",
                cdUse: "Profile {n} being applied: {t}", cdUsed: "Profile {n} applied, the voltage and the frequency go up in steps.",
                cdProf: "The profile of {m} is applied in {t}", cdProfDone: "The profile of {m} should run now.",
                cdFactory: "Factory settings being applied: {t}", cdFactoryDone: "Factory settings run."},
            src: {
                    warm: "Supply without PD: the test starts after 3 minutes of mining in Low ({t} left).",
                    settle: "Supply without PD: testing whether it can power {n} – waiting for it to settle ({t} left). Then the load goes up.",
                    load: "Supply without PD: testing {n}, raising the load – now {w} W, {t} so far.",
                    hold: "Supply without PD: testing {n}, holding {w} W for {t} more.",
                    full: "The supply without PD passed the whole test: everything runs as with PD.",
                    mid: "The supply without PD can power Mid. It did not pass the test for more.",
                    midv: "The supply without PD can power Mid. For more it gives only {v} V; at least 27 V is needed.",
                    low: "The supply without PD did not pass the test: the Nano stays in Low on it.",
                    eta: "The whole test ends in about {t} min.",
                    weak: "The supply without PD gives {v} V. The test needs at least 22.5 V, so Low only.",
                    aborted: "The supply test was interrupted. It repeats after the next power-on, or start it now.",
                    st: {t: "TEST OF A SUPPLY WITHOUT PD", idle: "Voltage with no load", l1: "LEVEL 1 · MID", l2: "LEVEL 2 · HIGH AND BOOST",
                    need: "Has to hold", w: "Power (5 min average)", vmin: "Lowest voltage", amax: "Highest current", res: "Result",
                    ok: "PASSED", bad: "FAILED", run: "RUNNING", wait: "WAITING", none: "not measured", nopd: "no PD",
                    old: "The supply passed the test before the Nano started to keep the values. They appear after a new test.",
                    hint: "The test loads the supply to 110 W and then to 153 W, 5 minutes each (10 % reserve). It takes about half an hour, the Nano mines meanwhile. Full power needs at least 27 V, or too much current would go through the connector.",
                    again: "TEST THE SUPPLY AGAIN", sure: "REALLY? ABOUT HALF AN HOUR OF TESTING"}
                },
            zd: {now: "NOW", vin: "INPUT VOLTAGE", pw: "POWER", cur: "CURRENT", ad: "ADAPTER", guard: "POWER GUARD",
                adSub: "W (28 V × 5 A)",
                onNow: "Now in force", onG: "Boost guard", onT: "only 105 °C + Canaan", onOrig: "original supply, about 140 W at most",
                grO: [["Applies to", "all profiles and manual tuning"], ["Goes 1 MHz down", "when the 15 s average is over {a} W"], ["At once", "over {b} W 1 MHz after 3 s, then every second"], ["1 MHz back up", "after 10 minutes at {c} W or less"], ["At most", "120 MHz under the point"]],
                gr: [["Applies to", "guarded Boost"], ["Boost of the search goes 1 MHz down", "when the 15 s average is over {a} W"], ["At once", "over {b} W 1 MHz after 3 s, then every second"], ["1 MHz back up", "after 10 minutes at {c} W or less"], ["Manual profiles", "only the 105 °C temperature"], ["At most", "20 MHz under the point"]],
                lowNow: "−{n} MHz", lowNone: "at the point", now2: "Now", fuse: "FUSES",
                fr: [["Boost fuse", "{f} W 10 s · {h} W now"], ["155 W protection (only without a profile and up to a limit of 140 W)", "30 s, then a Nano restart"], ["Canaan (always)", "3× over 175 W"], ["Input drop", "500 mV for 3 s"]],
                frFree: [["Boost fuse", "150 W 10 s"], ["Factory protection", "3× over 155 W turns the chips off"], ["Input drop", "500 mV for 3 s"]],
                su: {t: "HOW STRONG IS YOUR SUPPLY", isOrig: "Set: the original 140 W supply. More than 140 W is not possible: when the power goes over, the Nano lowers the frequency by itself, with profiles and manual tuning alike.",
                    isStrong: "Confirmed: a stronger supply than the original. The search for the Boost and the chip tuning go up to your limit at most (below on this page), “More TH/s” adds at most as much as you pick (1 to 10 W) every time you start it, manual profiles have no power limit, only the 105 °C temperature is watched. Over 175 W the Nano cuts the chips.",
                    warn: "Mind the connector: the USB-C connector and the cable are made for 5 A, 140 W at 28 V. At 175 W 6.3 A flows through them. Above 140 W they are overloaded, get hot and may be damaged or cause a fire. Check that the connector is not burning hot.",
                    sure: "Do you really have a stronger supply and take the overloaded USB-C connector on yourself? The original supply may switch off above 140 W.",
                    toStrong: "MY SUPPLY IS STRONGER THAN THE ORIGINAL", yes: "YES, I CONFIRM", no: "CANCEL", toOrig: "BACK TO THE ORIGINAL 140 W SUPPLY",
                    setStrong: "Confirmed. Profiles may go over 140 W.", setOrig: "Set to 140 W. The running profile goes down within a few minutes.",
                    limT: "POWER LIMIT", limNow: "Now in force", limNew: "New", limFree: "Over 140 W only in the paid version.",
                    limHow: "How many watts the search for the Boost and the chip tuning may take. It does not hold for the tuning “More TH/s” and the tuned Boost: it adds at most as much as you pick (1 to 10 W) every time you start it. Nothing rises by itself: you move the limit by 2 W from 140 to 168 W and it holds once saved.",
                    limUp: "A higher limit is used by a new search for the Boost or chip tuning. What runs now stays at its point.", limDown: "A lower limit holds at once: the Boost of the search goes down to it within a few minutes. A profile that runs higher does not go down by itself.",
                    limTop: "No more than 168 W: after every step the power jumps by 3 to 4 W for a while and over 175 W the Nano cuts the chips.",
                    limMinus: "− 2 W", limPlus: "+ 2 W", limSave: "SAVE THE LIMIT {w} W", limSaved: "The power limit is {w} W."},
                tripsToday: "Trips today"},
            /* 0.8.18 krok 92 (ADR-0050) */
            wn: {ssid: "Network name (SSID)", pass: "Password (empty = open network)", join: "JOIN THE NEW NETWORK",
                how: "The Nano tries the new network. If it does not connect within 45 s, or you do not confirm the change from the new address within 2 min, it goes back to the current network by itself. It is saved only once confirmed.",
                joining: "Joining the new network… {t} left.", wait: "The Nano is on the new network at {ip}. Open it and confirm within {t}, or the current network comes back.",
                open: "OPEN {ip}", keep: "CONFIRM THE NEW NETWORK", back: "BACK TO THE CURRENT NETWORK", kept: "The new network is confirmed and saved.",
                backFail: "The new network did not connect within 45 s – the Nano went back to the network before. Check the name and the password.",
                backTime: "The change was not confirmed within 2 min – the Nano went back to the network before.", backUser: "Back on the network before.",
                badSsid: "Network name: 1 to 32 bytes.", badPass: "Password: 8 to 63 characters without accents, or empty for an open network.",
                sent: "Sent – the Nano is joining the new network."},
            si: {now: "NOW", sig: "WI-FI SIGNAL", q: "QUALITY", acc: "ACCEPTED", rej: "REJECTED", pool: "POOL", addr: "Address", worker: "Worker",
                ping: "Ping", edit: "EDIT POOLS", wifi: "WI-FI", ip: "IP address", mac: "MAC address", iface: "Interface",
                restart: "RESTART WI-FI ADAPTER", restartNote: "On an outage only the Wi-Fi adapter restarts, mining goes on. The Nano leaves the network for about a minute.",
                change: "CHANGE WI-FI", ssid: "Network (SSID)", sigShort: "SIGNAL",
                tSsid: "Name of the Wi-Fi network the Nano is connected to now.", tIface: "The Nano's network interface (wlan0 = the USB Wi-Fi adapter).",
                tMac: "Hardware address of the Wi-Fi adapter – find the Nano by it in the router."},
            dn: {day: "THE DAY", dayNote: "Blue = night mode (set on the Power page), green = day mode. The vertical line = now.",
                today: "TODAY", health: "NANO HEALTH (TODAY / TOTAL)", clear: "CLEAR THE RECORD", meaning: "WHAT THEY MEAN",
                sure: "Really clear the whole health record? Click again."},
            sv: {light: "LIGHT", day: "DAY", dark: "DARK", color: "Colour", effect: "Effect", bright: "Brightness", save: "SAVE LIGHT",
                effects: ["Off", "Steady", "Blinking", "Breathing", "Colour cycle"], lamp: "LAMP (DARK MODE)",
                lampOn: "LIGHT FOR {s}", lampOff: "SWITCH OFF", min1: "1 min", min3: "3 min", byState: "LIGHT BY STATE", sounds: "SOUNDS",
                darkNote: "In Dark mode the lights are off; the lamp lights up for the chosen time.",
                laterState: "Light by state (alerts, standby, search), on and off times", laterSound: "Sounds on events, volume and quiet at night",
                /* 0.8.18 krok 91 (ADR-0049) */
                so: {on: "SOUNDS ON", off: "ALL OFF", kinds: {blk: "Block found", warn: "MASTER WARN", pov: "Power over 155 W", caut: "MASTER CAUT", chg: "Every change"},
                    yes: "ON", no: "OFF", test: "TRY", allOff: "All sounds are off.",
                    /* 0.8.20 krok 100 */
                    tChg: "CHANGE", tSave: "SAVED", tRej: "REFUSED",
                    quiet: "Quiet in the same hours as the dark light: {f}–{t} (the 155 W countdown and a block too).",
                    quietNone: "No quiet hours – set them with the light's dark hours above.",
                    how: "What you will hear: a change = a short beep. Saved = two tones up. Refused = two tones down. WARNING = one long high tone. Power over 155 W = a short beep every 2 s. A block found and CAUTION make no sound, only the light shows them. The volume follows the Nano's setting.",
                    tTest: "Plays the sound once now (also in the quiet hours)."},
                stOn: "ON", stOff: "OFF", stNow: "Now: {s}", stOld: "The light by state needs firmware 0.8.14 or newer.",
                stNames: {none: "all fine – your colour", standby: "Standby – breathes blue", search: "Boost search – breathes yellow", tune: "chip tuning – breathes violet",
                    caut: "CAUTION – amber", warn: "WARNING – red", pover: "over 155 W – blinks red fast", block: "BLOCK FOUND – strobe"},
                stOffNow: "off – only your colour",
                schT: "Dark at set hours", schFrom: "from", schTo: "to", schSave: "SAVE HOURS", schOff: "NEVER DARK",
                schIs: "Dark {f}–{t} by the Nano's clock.", schNone: "The light does not go dark by itself at night.",
                schDark: "dark by the hours ({f}–{t})", schBad: "Enter the time as HH:MM; from and to must differ.",
                excT: "In the dark hours still show the 155 W countdown and a block found", excOn: "SHOW", excOff: "DO NOT SHOW",
                tSchSave: "The whole light (your colour too) stays dark at these hours; in the morning it comes back as it was.",
                tSchOff: "The light does not go dark by the hours.",
                stLegend: ["firmware upload: a yellow band runs", "block found: strobe for 5 minutes", "power over 155 W: blinks red fast, after 30 s the Nano restarts (not with an “only 105 °C” profile)", "WARNING: red",
                    "CAUTION: amber", "chip tuning: breathes violet", "Boost search and Use: breathes yellow", "Standby: breathes blue",
                    "all fine: your colour ({c})"],
                colN: {off: "now off", white: "now white", red: "now red", orange: "now orange", yellow: "now yellow", green: "now green", cyan: "now turquoise", blue: "now blue", violet: "now violet", pink: "now pink", cycle: "now cycling colours", unknown: "set it above"},
                stShort: {none: "ALL FINE", standby: "STANDBY", search: "BOOST SEARCH", tune: "CHIP TUNING", caut: "CAUTION", warn: "WARNING", pover: "OVER 155 W", block: "BLOCK FOUND"},
                tl: {mode: "Mode", mine: "My colour", shows: "Shows now", off: "MY COLOUR ONLY", dark: "Goes dark", never: "NEVER", now: "DARK NOW", sounds: "Sounds", mute: "OFF",
                    k: {warn: "WARNING", pov: "155 W", chg: "CHANGES"}},
                stNote: "With more states at once the one higher in the list wins. WARNING and CAUTION light until you acknowledge them on the Alerts page. During the chip tuning chip errors are no CAUTION, the tuning is dealing with them; the 155 W countdown cannot be acknowledged. In dark mode the status light stays off. Your colour does not change.",
                tStOn: "The light shows the Nano's state (alerts, 155 W, chip tuning, search, standby, block); otherwise your colour.",
                tStOff: "Only your colour; the light does not show the Nano's state."},
            ps: {sp: {t: "SPLIT AMONG POOLS", set: "set {p} %", real: "in 10 min {p} %", acc: "accepted", rej: "rejected", ping: "answer", st: ["not used", "mining", "connecting…"], back: "backup"},
                v2: {t: "STRATUM V2 POOLS", st: ["BACKUP", "CONNECTING", "ENCRYPTED", "FAILS"], on: "the key of the pool fits", acc: "the pool accepted {n}", rej: "refused {n}",
                    more: "The Nano keeps trying.", ping: "Network answer time: how many milliseconds it takes to open a connection to the pool. Measured once a minute. It is not the time until a share is accepted.",
                    why: ["", "The Stratum V2 program in the Nano does not start.", "The address or the key of the pool is not valid.", "The Nano did not find the name of the pool. Check the address and the internet.",
                        "The pool does not answer.", "There is no Stratum V2 at this address. Check the port.", "The key of the pool does not fit. Copy it again from the pool's website. A wrong clock of the Nano looks the same.", "The pool refused the worker ({c}).",
                        "The connection to the pool was lost.", "The pool stopped answering."]}, title: "POOL CONNECTION", active: "Active pool", conn: "Connection", connOn: "connected", connOff: "not connected",
                last: "Last accepted share", ago: "{t} ago", never: "none yet", acc: "Accepted shares", rej: "Rejected", diff: "Difficulty from the pool",
                best: "Best share", block: "Block height", rateStart: "Hashrate seen by the pool since start", rateNow: "Hashrate seen by the pool (last {m} min)",
                rateWait: "counting – after 5 min", rateNote: "Hashrate seen by the pool = accepted difficulty × 2³² / time. It varies (share luck); over an hour it should be close to the Nano's hashrate.",
                other: "Backup pool {n}", sec: "s", min: "min", hr: "h", web: "STATISTICS FROM THE POOL'S WEBSITE (what the pool itself sees)",
                wSrc: "Source", w1h: "Hashrate seen by the pool (1 h)", w1d: "Hashrate seen by the pool (1 day)", w7d: "Hashrate seen by the pool (7 days)",
                wLast: "Last share at the pool", wBest: "Best share ever", wShares: "Shares in total", wWorkers: "Workers",
                wAge: "Updated", wNot: "The Nano reads the pool's website statistics for ckpool only (stratum.ckpool.org).",
                wWait: "The Nano reads them every 5 minutes – no data yet.", wErr: "The last read failed ({e}), showing data from {t} ago.",
                wNote: "The Nano reads them over http://{h}/users/… (unencrypted – the Nano has no certificates; the miner address is public anyway).",
                me: "THIS NANO ({w})", all: "WHOLE ADDRESS – {n} WORKERS", workers: "WORKERS ON THE ADDRESS (1 h)", meTag: "this Nano",
                cmp: "HASHRATE: NANO × POOL", cNano: "Nano now (own measurement)", cP1: "Pool 1 h", cP1d: "Pool 1 day", cP7d: "Pool 7 days",
                notFound: "The pool does not list worker {w} yet (the first shares add it).", ring: "ACCEPTED / REJECTED",
                rAcc: "accepted", rRej: "rejected", rPing: "POOL PING",
                rTip: "Green: accepted shares – the pool counted them and pays for them. Red: rejected – the pool did not take them (late after a new block, or invalid). The number in the middle is the accepted share in %, below the counts since the Nano started (accepted / rejected). Above 99 % is good.",
                pingTip: "How fast the pool answers (ms). Up to 100 ms excellent, up to 300 ms good; more means more rejected shares.",
},
            po: {form: "POOL SETTINGS", main: "Main pool", backup: "Backup pool {n}", url: "Pool address", worker: "Worker (address or name)", pass: "Password",
                list: "POOL LIST ({n} of 8)", apply: "SAVE TO THE NANO", add: "ADD A POOL", colMain: "MAIN", colBack: "BACKUP",
                inNano: "in the Nano: {r}", rMain: "main", rBack: "backup {n}", editT: "POOL {n}", newT: "NEW POOL", ok: "SAVE TO THE LIST", cancel: "CANCEL",
                edit: "EDIT", del: "DELETE", delSure: "REALLY DELETE", passSet: "password stored", seed: "The list is only on this page so far (from the Nano's pools) – Save to the Nano stores it.",
                howTo: "Choose one main pool (the circle) and at most two backups (the square). The Nano mines on the main one; when it fails it switches to the backups in the list order. Save to the Nano sends the choice – it applies after a restart.",
                needMain: "Choose the main pool.", twoBack: "The Nano takes at most 2 backup pools – untick one first.", full: "The list already has 8 pools – delete one.",
                listSaved: "Pool saved to the list.", listDel: "Pool deleted from the list.", tMain: "This pool becomes the main one – the Nano mines on it.",
                tBack: "Backup pool: the Nano switches to it when the main one fails (at most 2).", tApply: "Sends the main and backup pools to the Nano (applies after a restart).",
                passKeep: "empty = keep the current one", save: "SAVE POOLS", saved: "Pools saved. They apply after the Nano restarts.",
                mode: "HOW TO MINE", one: "ONE POOL, THE OTHERS AS BACKUP", split: "SPLIT BY PERCENT", colPct: "SHARE", sum: "Sum {s} %", sumBad: "The sum is {s} %, it must be 100 %.",
                splitHow: "The Nano is connected to all pools with a percent at once and mines for all of them all the time: over a minute each gets its share of the hashrate. When one fails, the others take its share; when it is back, it gets it again. A pool with 0 % is only a backup. It does not mine more, the hashrate is only divided.",
                splitWait: "The split is saved and applies after the Nano restarts.", savedNow: "Saved, it applies now.",
                splitE: {num: "The percents must be whole numbers from 0 to 99.", two: "The split needs two or three pools with at least 1 %.", sum: "The percents must add up to 100."},
                restartNow: "RESTART THE NANO NOW", v2tag: "V2 · ENCRYPTED",
                v2T: "HOW TO SWITCH TO STRATUM V2", v2Intro: "Stratum V2 is an encrypted connection to the pool. It does not start by itself: the pool has another address for it than for V1, usually another port too, and a key at the end of it.",
                v2Steps: ["Find the address for Stratum V2 on the pool's website and write it as stratum2+tcp://pool:port/key. For ckpool (solo mining) it is all of this, a click selects it:",
                    "Click {add} and paste the address. The worker is the same as with V1 (for ckpool the BTC address, a dot and the name of the Nano), leave the password empty. Then {ok}.",
                    "Tick the circle {main} at the new pool. At the V1 pool you have used tick the square {back}: the Nano goes there when V2 fails.",
                    "Click {apply} and then {re}. Until the Nano restarts it mines as before.",
                    "The POOL display of the cockpit shows a big STRATUM V2 once the pool has accepted the first share, usually a few minutes after the mining starts. When it does not work, the reason is on this page under {conn}."],
                note: "Stratum V1: stratum+tcp://pool:port. Stratum V2: stratum2+tcp://pool:port/key – the connection is encrypted, the key is on the pool's website, no password is used. When V2 fails, the Nano goes to a backup pool; keep a V1 pool as a backup too. The Nano cannot do stratum+tls.",
                e: {empty: "Enter at least the main pool.", part: "Pool {n}: fill in the address and the worker.", scheme: "Pool {n}: the address must start with stratum+tcp:// or stratum2+tcp://",
                    v2: "Pool {n}: a Stratum V2 address looks like stratum2+tcp://pool:port/key", v2key: "Pool {n}: the key of the pool is mistyped, copy it again from the pool's website",
                    tls: "Pool {n}: the Nano cannot do stratum+tls, use stratum2+tcp:// or stratum+tcp://", chars: "Pool {n}: no comma, quotes or < >",
                    long: "Pool {n}: address at most 256 characters, worker and password at most 128", pass: "Pool {n}: a new pool needs a password (x will do)",
                    server: "The Nano did not save the pools"}},
            up: {now: "THE NANO RUNS", ver: "Version", file: "FIRMWARE FILE (.zip or .aup)", pick: "Choose the downloaded ZIP as it is. No need to unpack it, the page finds the firmware in it. An .aup file works too.",
                zipRun: "Looking for the firmware in {f}.", zipIn: "The firmware found in {f}.", zipNo: "There is no firmware (.aup) in this ZIP. Choose the SolarHash ZIP downloaded from the web.",
                zipMany: "There are more .aup files in this ZIP. Choose just one of them, unpacked.", zipBad: "The ZIP cannot be read, most likely it was not downloaded whole. Download it again.",
                chosen: "Chosen: {f} ({s} MB)", choose: "CHOOSE A FILE", none: "No file chosen.", send: "UPLOAD TO THE NANO", sure: "Really upload {f} to the Nano? Click again.",
                sending: "Uploading {p} %", writing: "Writing the firmware – do not switch the Nano off…", ok: "Firmware accepted. The Nano restarts.",
                restart: "The Nano restarts – waiting for the new version ({t}).", done: "Done – the Nano runs {v}.", noFile: "Choose a .zip or .aup file first.",
                badFile: "Only a .zip or .aup file can be uploaded.", notReported: "The Nano did not report the result. Do not upload again; wait for the restart and check the version.",
                failed: "The Nano did not accept the firmware: {r}", lost: "The upload did not reach the Nano (Wi-Fi?). The firmware is unchanged.",
                note: "The Nano accepts only firmware signed with the SolarHash key. Keep the page open while uploading; the Nano does not mine for about 2 min.",
                why: {"0": "the upload ended without a result; the firmware is unchanged, try again", "-1": "bad file header", "-2": "software version mismatch",
                    "-3": "the file is for another device", "-4": "the signature does not match (not from SolarHash)", "-5": "target partition unavailable",
                    "-6": "file checksum mismatch", "-7": "the Nano already took an update; restart it first",
                    "-8": "writing to the Nano's memory failed; the firmware is unchanged"}},
            vk: {now: "NOW", mode: "MODE", ths: "HASHRATE", w: "POWER", eff: "EFFICIENCY", point: "BOOST POINT", guard: "GUARD",
                ctl: "MODE · BOOST · NIGHT MODE", noPoint: "not stored", fac: "factory"},
            ap: {title: "PHONE APP", on: "CONTROL ON", off: "CONTROL OFF",
                note: "When on, the Avalon app can control the Nano: mode, light, standby and restart. It then takes these commands without a password from every device in your network, as the original firmware does. Pools, Boost and profiles are changed only here.",
                seen: "Commands from your network refused since the Nano started: {l}.",
                aT: "ACTIVATION", aWhy: "The Nano is not activated now, so the app does not show the modes and the light. The installation of the new firmware or a factory reset erased the activation. Turn it on yourself, no backup is needed.",
                aSelf: "TURN ON ACTIVATION", aSet: "Writing the activation to the Nano…", aFail: "The Nano did not write the activation. Try again.",
                aPick: "CHOOSE THE BACKUP", aRun: "Looking for the activation in the backup: {p} %, {t} so far", aSend: "Activation found, writing it to the Nano…",
                aNone: "There is no activation in this file. Choose the backup made before the installation, when the Nano still worked with the app.",
                aBad: "The file could not be read.", aOk: "The activation is on. Close the app on the phone and open it again.",
                aNote: "The other way is to bring it back from the backup made before the installation: Nano3S-puvodni.bin in the folder zaloha. The file stays on your computer, the page only searches it and sends it nowhere."},
            fp: {t: "CHANGE THE PASSWORD FIRST", why: "The Nano still has the password from the factory. Until you change it, anybody in your network can control the Nano and send the mining to their own wallet. The cockpit opens right after the change.",
                keep: "Write the password down. Only a factory reset removes a forgotten one: hold the button in the pinhole for 5 seconds. It also erases the Wi-Fi and the pools.",
                same: "The factory password is not enough, choose another one."},
            sy: {bb: {t: "BLACK BOX", how: "Every minute the Nano writes down how it runs, and every event with its time: every message of SolarHash and of the original programs, and every alert when it comes and when it goes. There is room for 4.5 MB, the oldest records are deleted by themselves. Before each stop or restart of its own it also keeps the last 4 minutes second by second.",
                    r1: "24 HOURS", r7: "7 DAYS", r30: "30 DAYS", loadN: "Reading the records from the Nano: {n} of {m}.", empty: "Nothing here yet, the first line comes within a minute.", since: "Oldest record: {t}", all: "DOWNLOAD EVERYTHING", allNote: "One file for the support. It holds no passwords and no wallet address, but it does hold the address of the pool.",
                    evT: "WHAT HAPPENED WHEN", evNone: "Nothing happened in this time.", more: "SHOW MORE ({n})", crT: "THE LAST SECONDS BEFORE A CRASH", crHow: "Click a record. The Nano keeps the last 8; planned restarts and updates are not kept.",
                    ths: "Hashrate", err: "Chip errors", q: "Wi-Fi signal", leg: "The line is the average, the light band the lowest and the highest value, a red upright a restart of its own.",
                    ev: {start: "The Nano started", planned: {2: "Restart from the page", 3: "Restart from the app or the network", 13: "Firmware update"}, bad: "Unplanned restart: {w}", ok: "Fine again, the warning went out: {w}", mode: "Mode: {w}", modes: {0: "Low", 1: "Mid", 2: "High"},
                        run: {fac: "Factory settings run", prof: "A stored profile runs", man: "Manual settings run"}, standby: {on: "Standby on", off: "Standby off, the Nano mines"}, button: {on: "Round button: standby", off: "Round button: back to mining"},
                        search: {chips: "Chip tuning started", boost: "Boost search started", end: "Tuning or search ended"}, block: "BLOCK FOUND!", pool: "Mines on pool {w}", set: "Changed on request: {w}", no: "The Nano refused a change: {w}",
                        chip: "The chip watchdog restarted the chips", chipNo: "chip {n} gave no result (try {a} of {m})", chipFew: "fewer than {n} chips (try {a} of {m})", full: "Too many records in this hour, the further ones were not written", gave: "The chip watchdog gave up", wifi: "The Wi-Fi watchdog woke the adapter", boot: "The Wi-Fi watchdog restarted the Nano", safety: "A fuse acted",
                        cmd: {"sh-tune": "tuning or a profile", "sh-fan": "fan", workmode: "mode", "sh-pools": "pools", "sh-split": "split between pools", "sh-wnet": "Wi-Fi", "sh-wifi": "Wi-Fi", "sh-light": "light", "sh-signal": "messages to Signal", "sh-sound": "sounds", "sh-lic": "paid version", "sh-app": "phone app", "sh-power": "supply", password: "password"}},
                    al: {hot: "a chip is at 105 °C or more", stopped: "mining is stopped", chips: "not all chips work", gave: "the chip watchdog gave up", "fuse-stop": "the fuse switched the power off", "fuse-wait": "the fuse waits for the next try", plast: "restart for a power over 155 W", low: "the fuse lowered the frequency", err: "chip {n} has too many errors (over 2.5 %)", restart: "the chips restart", pool: "no pool answers", wifi: "weak Wi-Fi signal"},
                    load: "Reading the records from the Nano.", none: "No record. The Nano has not stopped or restarted by itself.", fail: "The records could not be read. The page tries again in a while.", bad: "The record could not be read.",
                    noTime: "time unknown (the Nano was not on the network)", upAgain: "exact time unknown (the Nano was not on the network), came up again {t}", ran: "had run {t}", what: "WHAT HAPPENED", get: "DOWNLOAD THE RECORD", send: "If you are not sure what to do, download the record and send it to {m}. It holds no passwords.",
                    w: "Power", v: "Supply voltage", c: "Hottest chip", from: "{t} before", end: "end", range: "{a} to {b}, {l} at the end", sys: "SYSTEM MESSAGES",
                    short: {power: "Lost power or froze", watts: "Power over 155 W", dog: "The Nano froze", panic: "System error", fault: "Program error", chips: "The chips did not answer", pool: "Long without a pool", reset: "Factory reset", wifi: "The Wi-Fi adapter stopped answering", other: "Unknown reason"},
                    why: {power: "The Nano wrote no reason before the end. Most often that means it lost power: the supply, the cable, the socket or a long press of the button. More rarely it froze completely.",
                        watts: "The power was over 155 W for 30 seconds, so the Nano restarted itself.", dog: "The program stopped answering and the watchdog restarted the Nano.", panic: "The system kernel crashed and the Nano restarted.",
                        fault: "The program in the Nano ended with an error and the Nano restarted.", chips: "The Nano stopped getting results from the chips and restarted.", pool: "The Nano reached no pool for a long time and restarted.",
                        reset: "Someone held the hidden button for 5 seconds. The Nano went back to its default settings.", wifi: "The Wi-Fi adapter was gone and its reset did not help, so the Nano restarted itself.", other: "The Nano restarted for the reason {r}."},
                    seen: {volt: "The supply voltage fell from {a} to {b} V before the end. That points to the supply or the cable.", hot: "The hottest chip was at {c} °C.", usb: "Just before that the system reported trouble with the Wi-Fi adapter.", calm: "The power, the voltage and the temperature were as usual before the end."}},
                ml: {t: "WRITE TO US", id: "Code of the Nano", how: "A question about the firmware? Send an e-mail. The subject already has the code of your Nano and the version, please leave it so.", to: "Address", sub: "Subject",
                    write: "WRITE AN E-MAIL", copyTo: "COPY THE ADDRESS", copySub: "COPY THE SUBJECT", copied: "COPIED",
                    hint: "If nothing opens after a click, no e-mail program is set up. Copy the address and the subject into your mail.", noId: "The code of the Nano could not be read. Try to load the page again in a while."},
                paid: "Paid version", paidYes: "UNLOCKED", paidNo: "LOCKED", fw: "FIRMWARE", build: "Build", ver: "Version", upd: "UPDATE", nano: "NANO", up: "Running", clock: "Clock", zoneSet: "The clock of the Nano now follows your time zone: {z}.", board: "Board",
                reboot: "RESTART NANO", rebootSure: "Really restart the Nano? It does not mine for about 2 minutes. Click again.",
                rebootNote: "Restarts the whole Nano, about 2 minutes. Settings stay.", lang: "LANGUAGE", login: "LOGIN – PASSWORD",
                old: "Current password", nw: "New password", nw2: "New password again", change: "CHANGE PASSWORD",
                pwShort: "The new password needs at least 6 characters.", pwLong: "The password may have at most 64 characters.", pwComma: "The password must not contain a comma (the Nano uses it as a separator).", pwSame: "The new passwords do not match.", pwOk: "Password changed.",
                pwBad: "The Nano did not change the password (wrong current password?)", pools: "POOLS",
                canaan: "Original Canaan dashboard ›", donT: "SUPPORT THE DEVELOPMENT",
                donText: "Do you like the firmware? Developing it is not free. Send any amount – scan the QR code with a Lightning wallet.",
                donWeb: "PAY ON COINOS.IO", donOpen: "OPEN IN A WALLET",
                donHint: "\"Open in a wallet\" works only on a device with a Lightning wallet installed.",
                donNote: "The contribution is voluntary and unlocks nothing. The paid mode is paid on the Chips page."}
        }
    };

    /* the flags of the language buttons (drawn here: the fonts have no flag characters) */
    var FLAG_CS = "<svg viewBox=\"0 0 6 4\" width=\"30\" height=\"20\" aria-hidden=\"true\"><rect width=\"6\" height=\"4\" fill=\"#d7141a\"></rect>" +
        "<rect width=\"6\" height=\"2\" fill=\"#fff\"></rect><path d=\"M0 0L3 2L0 4z\" fill=\"#11457e\"></path></svg>";
    var FLAG_EN = "<svg viewBox=\"0 0 60 30\" width=\"30\" height=\"20\" preserveAspectRatio=\"none\" aria-hidden=\"true\">" +
        "<clipPath id=\"shc-uk\"><path d=\"M30 15h30v15zv15H0zH0V0zV0h30z\"></path></clipPath>" +
        "<path d=\"M0 0v30h60V0z\" fill=\"#012169\"></path><path d=\"M0 0l60 30m0-30L0 30\" stroke=\"#fff\" stroke-width=\"6\"></path>" +
        "<path d=\"M0 0l60 30m0-30L0 30\" clip-path=\"url(#shc-uk)\" stroke=\"#c8102e\" stroke-width=\"4\"></path>" +
        "<path d=\"M30 0v30M0 15h60\" stroke=\"#fff\" stroke-width=\"10\"></path><path d=\"M30 0v30M0 15h60\" stroke=\"#c8102e\" stroke-width=\"6\"></path></svg>";
    /* each language under its own name (the flag buttons, the System page) */
    var LANG_NAMES = {cs: "Čeština", en: "English"};
    var DETAIL = ["vykon", "teploty", "cipy", "zdroj", "sit", "den", "vystrahy", "svetlo", "system", "pooly", "aktualizace"];
    /* the plan: in which version what the page announces comes (one place, ADR-0029..0032) */
    var NEXT = {sound: "0.8.18", wifi: "0.8.18"};
    /* ADR-0047: the colours of the status light, in the order of stLegend */
    var SL_COL = ["#ffb000", "#ffffff", "#ff3b30", "#ff3b30", "#ff8a00", "#a94bff", "#ffb000", "#3b6bff", null];
    var SL_ST = {block: 1, pover: 2, warn: 3, caut: 4, tune: 5, search: 6, standby: 7};
    /* firmware times (sh_tune.h): watchdog of unsaved tuning, delay before the stored Boost */
    var MAN_REVERT_MS = 900000, BOOST_DELAY_MS = 120000, SETTLE_MS = 300000;
    var TH_MAX = 8, W_GUARD = 148.5, W_FUSE = 150, W_CANAAN = 155;
    var W_SEARCH = 142, W_SEARCH_HOT = 143; /* ADR-0052: the guard of the Boost of the search */

    /* ---- pure functions ---------------------------------------------------------------- */
    var C = {TXT: TXT, DETAIL: DETAIL, LANG_NAMES: LANG_NAMES, NEXT: NEXT, dec: ","};
    C.fmt = function (v, d) {
        return v === null || v === undefined || isNaN(v) ? "–" : Number(v).toFixed(d).replace(".", C.dec); /* "," cs, "." en */
    };
    /* unix s -> "17. 12. 16:40" (local time of the browser) */
    C.hhmm = function (t) {
        var d = new Date(t * 1000), z = function (n) { return (n < 10 ? "0" : "") + n; };
        return d.getDate() + ". " + (d.getMonth() + 1) + ". " + z(d.getHours()) + ":" + z(d.getMinutes());
    };
    C.fill = function (s, o) {
        return String(s).replace(/\{(\w+)\}/g, function (m, k) { return o && o[k] !== undefined ? o[k] : m; });
    };
    C.esc = function (s) {
        return String(s === null || s === undefined ? "" : s).replace(/[&<>"']/g, function (c) {
            return {"&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;"}[c];
        });
    };
    /* "#/cipy" -> "cipy"; anything else -> "" (the cockpit) */
    C.route = function (hash) {
        var m = /^#\/([a-z]+)$/.exec(String(hash || ""));
        return m && DETAIL.indexOf(m[1]) >= 0 ? m[1] : "";
    };
    /* sh-net "IF[wlan0] QUAL[47] LEVEL[-63] ..." -> {iface, qual, level} or null */
    C.parseNet = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0], msg = st && st.STATUS !== "E" ? String(st.Msg || "") : "";
        var q = /QUAL\[(-?\d+)\]/.exec(msg), l = /LEVEL\[(-?\d+)\]/.exec(msg), i = /IF\[([^\]]*)\]/.exec(msg);
        return q || l ? {iface: i ? i[1] : "", qual: q ? +q[1] : null, level: l ? +l[1] : null} : null;
    };
    /* ADR-0102: sh-flash "FLASH[ec 431 life 60000 bad 3 ro 0]" -> {ec, life, bad, ro, pct} or null (older firmware, not known) */
    C.parseFlash = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0];
        var m = /FLASH\[ec (\d+) life (\d+) bad (\d+) ro (\d)\]/.exec(st && st.Msg || "");
        if (!m || !+m[2]) return null;
        return {ec: +m[1], life: +m[2], bad: +m[3], ro: +m[4] === 1, pct: Math.min(100, +m[1] / +m[2] * 100)};
    };
    /* ADR-0103 (krok 242): "SIGNAL[on] TO[222] EV[7f] END[1] LAST[ok 1798000000] NAME[Dilna]" ->
       {on, to, ev: {heat, ..}, end, last, at, name}, null: a firmware without it */
    C.SIG = ["heat", "stop", "chips", "pool", "guard", "boot", "block", "err"];
    C.SIG_BOT = "+34644527488"; /* https://www.callmebot.com/blog/free-api-signal-send-messages/ (30. 12. 2026) */
    C.SIG_SAY = "I allow callmebot to send me messages";
    C.SIG_WEB = "https://www.callmebot.com/blog/free-api-signal-send-messages/";
    C.parseSignal = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0];
        var m = /SIGNAL\[(on|off)\] TO\[([^\]]*)\] EV\[([0-9a-f]+)\] END\[(\d)\] LAST\[(.*?) (\d+)\] NAME\[([^\]]*)\]/.exec(st && st.STATUS !== "E" && st.Msg || "");
        if (!m) return null;
        var ev = {}, b = parseInt(m[3], 16);
        C.SIG.forEach(function (k, i) { ev[k] = (b >> i & 1) === 1; });
        return {on: m[1] === "on", to: m[2], ev: ev, end: m[4] === "1", last: m[5], at: +m[6], name: m[7]};
    };
    /* the key: alone, or anywhere in the pasted answer of the bot */
    C.sigKey = function (t) {
        t = String(t || "").trim();
        if (/^[A-Za-z0-9]{3,32}$/.test(t) && /\d/.test(t)) return t;
        var m = /api\s*key(?:\s+is)?[\s:=*"'“„]*([A-Za-z0-9]*\d[A-Za-z0-9]*)/i.exec(t);
        return m && m[1].length >= 3 && m[1].length <= 32 ? m[1] : "";
    };
    /* the number with the country code, or the code of an account with a hidden number; "" bad */
    C.sigTo = function (t) {
        t = String(t || "").trim();
        if (/^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i.test(t)) return t.toLowerCase();
        t = t.replace(/[\s().\/-]/g, "").replace(/^00/, "+");
        return /^\+[1-9]\d{7,14}$/.test(t) ? t : "";
    };
    /* who it goes to, from the pasted answer. krok 244 (Libor 30. 12. 23:13 "aby nikdo nemohl získat klíč a číslo"):
       with the number hidden in Signal the bot gives a code of the account, then the Nano never has the number */
    C.sigToIn = function (t) {
        var u = /(?:^|[^0-9a-f-])([0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12})(?![0-9a-f-])/i.exec(String(t || ""));
        if (u) return u[1].toLowerCase();
        var m = /phone=(?:%2B|\+)?([0-9a-f-]+)/i.exec(String(t || ""));
        return m ? C.sigTo(/-/.test(m[1]) ? m[1] : "+" + m[1]) : "";
    };
    C.sigName = function (t) {
        t = String(t || "").trim();
        if (t.normalize) t = t.normalize("NFD").replace(/[\u0300-\u036f]/g, "");
        return t.replace(/[^A-Za-z0-9 ._-]/g, "").slice(0, 16).trim();
    };
    /* ADR-0047: sh-light "LIGHT[on] STATE[caut] W[..] C[err6]" -> {on, state, w, c} or null (older firmware) */
    /* 0.8.18 krok 91: "SOUND[on blk warn pov caut]" -> {on, ev: {blk, warn, pov, caut}}
     * 0.8.20 krok 100: "SOUND[on .. chg] BUZ[tone] OUT[tone 12]" -> also ev.chg, bell, out {via, n}
     * (0.8.19 without them: chg null = the row is not shown) */
    /* 0.8.47: "APP[on|off] SEEN[..]" -> {on, seen, factory}; null: a firmware without it. ADR-0076:
       "PW[factory]" between them = the web still has the password from the factory */
    C.parseApp = function (resp) {
        var m = /APP\[(on|off)\]( PW\[factory\])? SEEN\[([^\]]*)\]/.exec(((resp && resp.STATUS || [])[0] || {}).Msg || "");
        return m ? {on: m[1] === "on", factory: !!m[2], seen: m[3].split(" ").filter(Boolean)} : null;
    };
    /* ADR-0076: is "activation = 1" in the backup of the Nano's memory? Read piece by piece in the
       browser, nothing is sent. step(0..1) tells how far it is. -> Promise(true | false) */
    C.findActivation = function (file, step) {
        var PART = 4194304, OVER = 64, re = /activation[ \t]*=[ \t]*1(?![0-9])/;
        function from(at) {
            if (at >= file.size) return Promise.resolve(false);
            return file.slice(at, Math.min(file.size, at + PART + OVER)).arrayBuffer().then(function (b) {
                if (re.test(new TextDecoder("latin1").decode(b))) return true;
                if (step) step(Math.min(1, (at + PART) / file.size));
                return from(at + PART);
            });
        }
        return from(0);
    };
    /* 0.9.0: the version of this page = of the firmware that serves it (a test keeps it equal to VERSION) */
    C.VERSION = "1.0.9";
    /* krok 205 (Libor 24. 12. 19:19): the Nano comes with UTC, so the night mode and the dark light of a customer ran an
       hour or two late. The zone to set, or "" = leave it: only the one from the factory is ever replaced */
    C.zoneFor = function (nano, browser) {
        var utc = /^(Etc\/)?(UTC|GMT|UCT|Zulu|Universal|Greenwich)$/;
        return utc.test(String(nano || "")) && /^[A-Za-z0-9_+\/-]{3,60}$/.test(String(browser || "")) && !utc.test(browser) ? browser : "";
    };
    /* 0.9.0 (ADR-0068): the split among pools. "SPLIT[on] P[70 702 1 31,30 298 1 45]": percent set, what the
       pool really got in the last 10 min (0.1 %), 1 mines / 2 connecting / 0 not used, answer time ms */
    /* 0.10.5: the firmware parts the pools by ";"; up to 0.10.4 by a comma, which the API of the Nano changes to "?" */
    C.parseSplit = function (resp) {
        var m = /SPLIT\[(on|off|wait)\] P\[([^\]]*)\]/.exec(((resp && resp.STATUS || [])[0] || {}).Msg || "");
        if (!m) return null;
        return {state: m[1], p: m[2] ? m[2].split(/[,;?]/).map(function (x) {
            var a = x.trim().split(" ").map(Number);
            return {pct: a[0] || 0, real: a[1] >= 0 ? a[1] / 10 : null, st: a[2] || 0, ping: a[3] || 0};
        }) : []};
    };
    /* the id of a pool in "sh-split": FNV-1a of "<address>\n<worker>" (sh_split_id) */
    C.splitId = function (url, user) {
        var h = 0x811c9dc5, t = url + "\n" + user;
        for (var i = 0; i < t.length; i++) h = Math.imul(h ^ t.charCodeAt(i) & 255, 16777619) >>> 0;
        return ("0000000" + h.toString(16)).slice(-8);
    };
    /* 0.10.0 (ADR-0072): "SV2[<id> <state> <why> <accepted> <refused> <port> <code> <ms>,..]" -> by the id; null = none */
    C.parseSv2 = function (resp) {
        var m = /SV2\[([^\]]*)\]/.exec(((resp && resp.STATUS || [])[0] || {}).Msg || ""), o = {};
        if (!m) return null;
        m[1].split(/[,;?]/).forEach(function (x) {
            var a = x.trim().split(" ");
            if (a.length === 7 || a.length === 8) o[a[0]] = {st: +a[1] || 0, why: +a[2] || 0, ok: +a[3] || 0, bad: +a[4] || 0, code: a[6] === "-" ? "" : a[6], ms: +a[7] || 0};
        });
        return o;
    };
    /* krok 192: the example of the guide on the page Pooly; the address and key of solo.ckpool.org, read 24. 12. 2026 */
    C.V2_EXAMPLE = "stratum2+tcp://stratum.ckpool.org:3336/9anrRNhBh7869XtNnFcCuGBRZP51E635qGbu457J5kHdszhfRc3";
    C.isV2 = function (url) { return /^stratum2\+tcp:\/\//.test(String(url || "")); };
    /* the answer time of pool p in ms, null = not known. v1: what the miner measured itself; with V2 the
       miner talks to sh-sv2 in the Nano only, the time is that of opening a connection to the pool */
    C.poolPing = function (s, p, v1) {
        if (p && C.isV2(p.url)) { var q = s && s.sv2 && s.sv2[C.splitId(p.url, p.user)]; return q && q.ms ? q.ms : null; }
        return v1 === undefined || v1 === null ? null : +v1;
    };
    /* krok 190 (Libor 24. 12. 13:18): the pools of the Nano with the part of the work each one really gets:
       of the last 10 min with the split (just after its start the set percent), else all to the one in use;
       two rows, a third one only for a pool of the split. pct null: the Nano does not mine */
    C.poolRowsNow = function (s) {
        var x = s && s.split, on = !!(x && x.state === "on"), mines = !!(s && s.ok && s.ths > 0), out = [];
        ((s && s.pools) || []).forEach(function (p) {
            var q = on && x.p[p.n], pct = q ? (q.real !== null ? Math.round(q.real) : q.st === 1 ? q.pct : 0) : p.active ? 100 : 0;
            if (p.url && p.n < 3 && (p.n < 2 || q && q.pct || p.active)) out[p.n] = {name: C.poolShort(p.url), pct: mines ? pct : null};
        });
        if (!out.length && s && s.pool && s.pool.addr) out[0] = {name: C.poolShort(s.pool.addr), pct: mines ? 100 : null};
        for (var i = 0; i < Math.max(2, out.length); i++) if (!out[i]) out[i] = {name: "", pct: null};
        return out;
    };
    /* does it really mine by Stratum V2 now (Libor 24. 12. 13:11: "jen pokud opravdu pojede přes V2"): the
       Nano hashes, it is the pool in use or one with its share of the split, its encrypted connection runs
       without a fault and the pool has accepted a share through it */
    C.minesV2 = function (s) {
        var x = s && s.split;
        if (!s || !s.ok || !(s.ths > 0) || !s.sv2) return false;
        return (s.pools || []).some(function (p) {
            var q = x && x.state === "on" && x.p[p.n], v = C.isV2(p.url) && s.sv2[C.splitId(p.url, p.user)];
            return !!v && v.st === 2 && !v.why && v.ok > 0 && (q && q.pct ? q.st === 1 : !!p.active);
        });
    };
    /* the sign STRATUM V2. krok 193 (Libor 24. 12. 14:11: "ať nemizí pokaždé, když Nano ztratí spojení"): "on" =
       it mines by V2 now; "again" = it did since its start and gets back there by itself (the connection
       drops, a backup pool or the others of the split have the work meanwhile); "" = V2 is not what the
       Nano shall mine by, has not worked yet, or the Nano is in standby */
    C.signV2 = function (s) {
        if (C.minesV2(s)) return "on";
        if (!s || s.softoff || !s.sv2) return "";
        var x = s.split;
        return (s.pools || []).some(function (p) {
            var q = x && x.state === "on" ? x.p[p.n] : null, v = C.isV2(p.url) && s.sv2[C.splitId(p.url, p.user)];
            return !!v && v.ok > 0 && (q ? q.pct > 0 : p.n === 0 || !!p.active);
        }) ? "again" : "";
    };
    /* a V2 address: "" good, "v2" not in the form, "v2key" the checksum of the key does not fit */
    C.v2Bad = function (url) {
        var m = /^stratum2\+tcp:\/\/[A-Za-z0-9._-]{1,253}(?::(\d{1,5}))?\/([^\/#]+)\/?$/.exec(url);
        if (!m || (m[1] !== undefined && !(+m[1] > 0 && +m[1] < 65536))) return "v2";
        var b = C.base58(m[2]);
        if (!b || b.length !== 38) return "v2key";
        var h = C.sha256(C.sha256(b.slice(0, 34)));
        return b[0] === 1 && b[1] === 0 && b.slice(34).every(function (x, i) { return x === h[i]; }) ? "" : "v2key";
    };
    C.base58 = function (t) {
        var abc = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz", out = [], i, j, c;
        for (i = 0; i < t.length; i++) {
            if ((c = abc.indexOf(t[i])) < 0) return null;
            for (j = 0; j < out.length; j++) { c += out[j] * 58; out[j] = c & 255; c >>= 8; }
            for (; c; c >>= 8) out.push(c & 255);
        }
        for (i = 0; t[i] === "1"; i++) out.push(0);
        return out.reverse();
    };
    /* bytes -> 32 bytes; the browser's own crypto is not there over plain http */
    C.sha256 = function (msg) {
        var K2 = [], H = [], n = 2, i, j, w = [], b = msg.slice(), len = msg.length * 8;
        var frac = function (x) { return (x - Math.floor(x)) * 4294967296 | 0; };
        for (; K2.length < 64; n++) {
            for (i = 2; i * i <= n && n % i; i++);
            if (i * i <= n) continue;
            if (H.length < 8) H.push(frac(Math.sqrt(n)));
            K2.push(frac(Math.cbrt(n)));
        }
        b.push(128);
        while (b.length % 64 !== 56) b.push(0);
        b.push(0, 0, 0, 0, len >>> 24 & 255, len >>> 16 & 255, len >>> 8 & 255, len & 255);
        var rr = function (x, k) { return x >>> k | x << (32 - k); };
        for (j = 0; j < b.length; j += 64) {
            var a = H.slice();
            for (i = 0; i < 64; i++) {
                if (i < 16) w[i] = b[j + 4 * i] << 24 | b[j + 4 * i + 1] << 16 | b[j + 4 * i + 2] << 8 | b[j + 4 * i + 3];
                else w[i] = (rr(w[i - 2], 17) ^ rr(w[i - 2], 19) ^ w[i - 2] >>> 10) + w[i - 7] + (rr(w[i - 15], 7) ^ rr(w[i - 15], 18) ^ w[i - 15] >>> 3) + w[i - 16] | 0;
                var t1 = a[7] + (rr(a[4], 6) ^ rr(a[4], 11) ^ rr(a[4], 25)) + (a[4] & a[5] ^ ~a[4] & a[6]) + K2[i] + w[i] | 0;
                var t2 = (rr(a[0], 2) ^ rr(a[0], 13) ^ rr(a[0], 22)) + (a[0] & a[1] ^ a[0] & a[2] ^ a[1] & a[2]) | 0;
                a = [t1 + t2 | 0, a[0], a[1], a[2], a[3] + t1 | 0, a[4], a[5], a[6]];
            }
            H = H.map(function (x, k) { return x + a[k] | 0; });
        }
        return [].concat.apply([], H.map(function (x) { return [x >>> 24, x >>> 16 & 255, x >>> 8 & 255, x & 255]; }));
    };
    /* an address to read: without stratum+tcp://, the long key of a V2 pool shortened */
    C.poolText = function (url, scheme) {
        var t = String(url || "").replace(/\/([1-9A-HJ-NP-Za-km-z]{4})[1-9A-HJ-NP-Za-km-z]{36,56}([1-9A-HJ-NP-Za-km-z]{4})\/?$/, "/$1…$2");
        return scheme ? t : t.replace(/^stratum2?\+tcp:\/\//, "");
    };
    /* the percents for sh-split; {cmd} or {e} */
    C.splitCmd = function (list) {
        var a = list.filter(function (p) { return p.pct > 0; }), sum = a.reduce(function (x, p) { return x + p.pct; }, 0);
        if (list.some(function (p) { return !(p.pct >= 0 && p.pct <= 99 && p.pct === Math.round(p.pct)); })) return {e: "num"};
        if (a.length < 2) return {e: "two"};
        if (sum !== 100) return {e: "sum"};
        return {cmd: a.map(function (p) { return p.pct + "-" + C.splitId(p.url, p.user); }).join("-")};
    };
    C.parseSound = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0], msg = st && st.STATUS !== "E" ? String(st.Msg || "") : "";
        var m = /SOUND\[(on|off)((?: [a-z]+)*)\]/.exec(msg);
        if (!m) return null;
        var k = m[2].trim() ? m[2].trim().split(" ") : [], ev = {}, bz = /BUZ\[(tone|bell)\]/.exec(msg), o = /OUT\[(tone|bell|none) (\d+)\]/.exec(msg);
        ["blk", "warn", "pov", "caut"].forEach(function (x) { ev[x] = k.indexOf(x) >= 0; });
        ev.chg = bz ? k.indexOf("chg") >= 0 : null;
        return {on: m[1] === "on", ev: ev, bell: bz ? bz[1] === "bell" : null, out: o ? {via: o[1], n: +o[2]} : null};
    };
    /* 0.8.18 krok 92: "WNET[keep 97 192.168.1.57]" -> {state, s, ip, why} */
    C.parseWnet = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0], msg = st && st.STATUS !== "E" ? String(st.Msg || "") : "";
        var m = /WNET\[(idle|join|keep|kept|back)(?: (\d+))?(?: ([0-9.]+))?(?: (fail|time|user))?\]/.exec(msg);
        if (!m) return null;
        var why = /WNET\[back (fail|time|user)\]/.exec(msg);
        return {state: m[1], s: m[2] !== undefined ? +m[2] : 0, ip: m[3] || "", why: why ? why[1] : ""};
    };
    /* UTF-8 bytes of a string as hex */
    C.hexUtf8 = function (t) {
        var b = unescape(encodeURIComponent(String(t))), h = "";
        for (var i = 0; i < b.length; i++) h += (b.charCodeAt(i) < 16 ? "0" : "") + b.charCodeAt(i).toString(16);
        return h;
    };
    /* 0.8.45: the name of the user's colour (key of sv.colN); led from estats */
    C.colourName = function (led) {
        if (!led || !led.rgb) return "unknown";
        if (!led.effect) return "off";
        if (led.effect === 4) return "cycle";
        var r = led.rgb[0], g = led.rgb[1], b = led.rgb[2], hi = Math.max(r, g, b), lo = Math.min(r, g, b), d = hi - lo, h;
        if (!hi) return "off";
        if (d / hi < 0.2) return "white";
        h = 60 * (hi === r ? ((g - b) / d + 6) % 6 : hi === g ? (b - r) / d + 2 : (r - g) / d + 4);
        return h < 14 || h >= 345 ? "red" : h < 42 ? "orange" : h < 70 ? "yellow" : h < 165 ? "green" : h < 200 ? "cyan" : h < 255 ? "blue" : h < 295 ? "violet" : "pink";
    };
    C.parseLight = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0], msg = st && st.STATUS !== "E" ? String(st.Msg || "") : "";
        var on = /LIGHT\[(on|off)\]/.exec(msg), s = /STATE\[([a-z]+)\]/.exec(msg);
        /* krok 75: SCH[2200-0700 exc dark] | SCH[off] | SCH[off exc] */
        var sc = /SCH\[(off|(\d\d)(\d\d)-(\d\d)(\d\d))((?: exc)?)((?: dark)?)\]/.exec(msg);
        var list = function (t) { var m = new RegExp(t + "\\[([^\\]]*)\\]").exec(msg); return m && m[1] ? m[1].split(",") : []; };
        var sch = sc ? {on: sc[1] !== "off", from: sc[2] ? sc[2] + ":" + sc[3] : "", to: sc[4] ? sc[4] + ":" + sc[5] : "", exc: !!sc[6], dark: !!sc[7]} : null;
        return on && s ? {on: on[1] === "on", state: s[1], w: list("W"), c: list("C"), sch: sch} : null;
    };
    /* 0.8.12: GET /api/v1/litestats -> {ssid, rssi} of the Wi-Fi the Nano is on, or null */
    C.parseLite = function (j) {
        var m = j && j.STATS && j.STATS[0] && j.STATS[0].MMID0Summary;
        return m && typeof m.SSID === "string" ? {ssid: m.SSID, rssi: m.RSSI !== undefined ? +m.RSSI : null} : null;
    };
    /* sh-power "PMW[..] VIN[..] GHSspd[..] JTH[..] POVER[s] PLAST[t W]" -> {w, vin, ghs, jth, pover, plast} or null;
       ADR-0045: POVER seconds to the 155 W restart (0 none), PLAST the last such restart {t: unix s, w} */
    C.parsePowerAll = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0], msg = st ? String(st.Msg || "") : "";
        var m = /PMW\[(\d+)\]/.exec(msg), v = /VIN\[(\d+)\]/.exec(msg), g = /GHSspd\[([\d.]+)\]/.exec(msg), j = /JTH\[([\d.]+)\]/.exec(msg);
        var po = /POVER\[(\d+)\]/.exec(msg), pl = /PLAST\[(\d+) (\d+)\]/.exec(msg);
        return m ? {w: +m[1] / 1000, vin: v ? +v[1] / 1000 : null, ghs: g ? +g[1] : null, jth: j ? +j[1] : null,
            pover: po ? +po[1] : 0, plast: pl ? {t: +pl[1], w: +pl[2]} : null} : null;
    };
    /* ADR-0045: the last 155 W restart is shown for a day (then it is history in the event log) */
    C.PLAST_S = 86400;
    C.plastShown = function (pl, nowS) {
        return !!(pl && pl.t >= 1767225600 && nowS - pl.t >= -300 && nowS - pl.t < C.PLAST_S);
    };
    /* everything the pages show, from the raw reads; any read may be missing (null) */
    C.derive = function (r) {
        r = r || {};
        var e = r.estats, rec = e && e.STATS && e.STATS[0], ms = rec && rec.MMID0Summary;
        var sys = ms && ms.Sysinfo || {}, hi = ms && ms.Hashinfo || {};
        var pw = C.parsePowerAll(r.power), fan = SH.parseFan(r.fan), tune = P.parseTune(r.tune);
        var model = null;
        try { model = rec && rec.HBinfo && rec.HBinfo.HB_0_Info ? SH.model(e, pw ? pw.w * 1000 : null) : null; } catch (x) { model = null; }
        var chips = model ? model.chips : [];
        var hot = chips.reduce(function (a, c) { return !a || c.temp > a.temp ? c : a; }, null);
        var ps = sys.PS || [], est = P.parseEstats(e);
        var d = r.dash || {}, ghs = pw && pw.ghs !== null ? pw.ghs : hi.GHSspd;
        var s = {
            ok: !!ms,
            ths: ghs !== undefined && ghs !== null ? ghs / 1000 : null,
            avgThs: hi.GHSavg !== undefined ? hi.GHSavg / 1000 : null,
            w: pw ? pw.w : (ps[6] || null),
            vin: pw && pw.vin ? pw.vin : (ps[2] ? ps[2] / 1000 : null),
            rail: ps[5] || null,
            jth: pw && pw.jth ? pw.jth : null,
            pover: pw ? pw.pover : 0, /* ADR-0045 */
            plast: pw ? pw.plast : null,
            tmax: hi.TMax !== undefined ? hi.TMax : (hot ? hot.temp : null),
            tavg: hi.TAvg !== undefined ? hi.TAvg : null,
            board: sys.OTemp !== undefined ? sys.OTemp : null,
            fanPct: sys.FanR !== undefined ? sys.FanR : null,
            fanRpm: sys.Fan1 !== undefined ? sys.Fan1 : null,
            workmode: hi.WORKMODE,
            softoff: sys.SoftOFF || 0,
            elapsed: sys.Elapsed !== undefined ? sys.Elapsed : (rec ? rec.Elapsed : null),
            ver: sys.Ver || d.version || "",
            led: est ? est.led : null,
            chips: chips,
            chipsWorking: chips.filter(function (c) { return c.mw > 0 || c.ghs > 0; }).length,
            hot: hot,
            tune: tune,
            fan: fan,
            night: P.parseNight(r.fan),
            health: P.parseHealth(r.health),
            net: C.parseNet(r.net),
            flash: C.parseFlash(r.flash), /* ADR-0102 */
            light: C.parseLight(r.light), /* ADR-0047 */
            signal: C.parseSignal(r.signal), /* ADR-0103 */
            sound: C.parseSound(r.sound), /* krok 91 */
            app: C.parseApp(r.app), /* krok 159 */
            activated: sys.Activation === undefined ? null : Number(sys.Activation) === 1, /* ADR-0076 */
            wnet: C.parseWnet(r.wnet), /* krok 92 */
            split: C.parseSplit(r.split), /* 0.9.0 */
            sv2: C.parseSv2(r.sv2), /* 0.10.0 */
            pnames: C.parsePNames(r.pnames), /* krok 76 */
            pstat: C.parsePStat(r.pstat), /* ADR-0071 */
            nanoId: C.nanoId(r.lic),
            pool: {addr: d.address || d.current_pool || "", worker: d.worker || "", acc: r.dash ? Number(d.accepted) || 0 : undefined, rej: r.dash ? Number(d.reject) || 0 : undefined,
                rejPct: d.rejected_percentage, ping: d.ping, status: d.pool_status},
            mac: d.mac || "",
            power: est && tune ? P.powerState(est, tune) : null,
            prof: C.parseProfiles(r.prof),
            autos: C.bestPoints(P.parseBoost(r.boost), 5), /* ADR-0046 */
            /* 0.8.5: the offsets of the running Boost from sh-profiles.json; the read has only their count */
            profOff: (function (pp) { return pp && pp.boost ? pp.boost.off.slice() : C.profileOffsets(r.tune); })(C.parseProfiles(r.prof)),
            pools: C.parsePools(r.pools),
            hist: C.parseHist(r.hist),
            days: C.parseDays(r.hist), /* 0.8.12 */
            histNow: r.hist && r.hist.now > 0 ? +r.hist.now : null,
            poolWeb: C.parsePoolWeb(r.poolWeb),
            wifi: C.parseLite(r.lite), /* 0.8.12: SSID and RSSI from litestats */
            poolRows: [1, 2, 3].map(function (i) { return {url: d["pool" + i] || "", worker: d["worker" + i] || ""}; })
        };
        /* the stored Boost point minus what the power guard took */
        s.boostFreq = tune && tune.profile ? tune.profile.freq - (tune.low && tune.low.state === "run" ? tune.low.n : 0) : null;
        /* 0.8.12 (Libor 17. 12.: "pořád 418 MHz, má ukazovat reálný průměr čipů"): the average of the
           chips' real frequencies (PLL counts x CF of estats), so it follows the mode, Boost, guard and shifts */
        s.freq = (function () {
            var f = chips.filter(function (c) { return c.mhz > 0; });
            return f.length ? Math.round(f.reduce(function (a, c) { return a + c.mhz; }, 0) / f.length) : null;
        })();
        s.amps = s.w && s.vin ? s.w / s.vin : null;
        if (!s.jth && s.w && s.ths) s.jth = s.w / s.ths;
        return s;
    };
    /* MASTER WARN / CAUT: what is lit and why (each item {key, text}) */
    C.alerts = function (s, T, nowS) {
        var A = T.al, w = [], c = [];
        if (!s || !s.ok) return {warn: w, caut: c};
        var t = s.tune, low = t && t.low;
        if (nowS === undefined) nowS = Date.now() / 1000;
        /* ADR-0045: over 155 W the countdown; after the restart a day long the request for a change */
        if (s.pover > 0) w.push({key: "pover", text: A.pover});
        if (C.plastShown(s.plast, nowS))
            w.push({key: "plast" + s.plast.t, text: C.fill(A.plast, {t: C.hhmm(s.plast.t), w: s.plast.w})});
        if (low && low.state === "stop") w.push({key: "fuse-stop", text: A.fuseStop});
        /* 0.8.16 krok 85: counted down every second from the read (s.fuseEnd, set by the page) */
        if (low && low.state === "wait")
            w.push({key: "fuse-wait", text: C.fill(A.fuseWait, {t: P.clock(s.fuseEnd ? s.fuseEnd - nowS : low.s)})});
        if (s.hot && s.hot.temp >= 105) w.push({key: "hot", text: C.fill(A.hot, {c: s.hot.n, t: s.hot.temp})});
        if (s.softoff && s.softoff !== P.SOFTOFF_API) w.push({key: "stopped", text: A.stopped});
        if (s.chips.length && s.chipsWorking < 12 && !s.softoff) w.push({key: "chips", text: C.fill(A.chips, {n: s.chipsWorking})});
        if (t && t.chips && t.chips.state === "gave-up") w.push({key: "gave", text: C.fill(A.chipGave, {c: t.chips.chip})});
        if (low && low.state === "run" && low.n > 10) c.push({key: "low", text: C.fill(A.low, {n: low.n})});
        s.chips.forEach(function (ch) {
            /* 0.8.45: as the Nano's light – not while the chip tuning works on them; lit until 2.3 % */
            if (t && t.auto && t.auto.state === "chip") return;
            if (ch.err > (s.light && s.light.c.indexOf("err" + ch.n) >= 0 ? 2.3 : 2.5)) c.push({key: "err" + ch.n, text: C.fill(A.chipErr, {c: ch.n, e: C.fmt(ch.err, 1)})});
        });
        if (t && t.chips && t.chips.state === "restart") c.push({key: "restart", text: C.fill(A.chipRestart, {c: t.chips.chip})});
        if (s.pool.status !== undefined && s.pool.status !== null && s.pool.status !== "" && String(s.pool.status) !== "1")
            c.push({key: "pool", text: A.pool});
        if (s.net && s.net.qual !== null && s.net.qual < 30) c.push({key: "wifi", text: C.fill(A.wifi, {q: s.net.qual})});
        return {warn: w, caut: c};
    };
    /* krok 88: what happened and what to do, for an alert key (err4 -> err, plast1734... -> plast) */
    C.alertWhy = function (key, T) {
        var D = T.ald || {}, k = /^err\d+$/.test(key) ? "err" : /^plast/.test(key) ? "plast" : key;
        return D[k] || "";
    };
    /* krok 88: the lit lights of the pedestal that no MASTER item explains (only the Wi-Fi reset) */
    C.lampsOnly = function (s, T) {
        var w = s && s.health && s.health.kinds && s.health.kinds.wifi;
        return w && w.today ? [{key: "wifiReset", text: C.fill(T.lampLit, {l: T.lamps.wifiReset}),
            why: C.fill((T.ald || {}).wifiReset || "", {n: w.today})}] : [];
    };
    /* an acknowledged set stays dark until a key appears that was not acknowledged */
    C.lit = function (items, acked) {
        acked = acked || [];
        /* ADR-0045: the running 155 W countdown cannot be acknowledged */
        return items.some(function (a) { return a.key === "pover" || acked.indexOf(a.key) < 0; });
    };
    /* night window -> bands of the day [{from, to, night}] in hours 0..24 */
    C.dayBands = function (n) {
        if (!n || n.mode < 0 || n.from === n.to) return [{from: 0, to: 24, night: false}];
        if (n.from < n.to) return [{from: 0, to: n.from, night: false}, {from: n.from, to: n.to, night: true}, {from: n.to, to: 24, night: false}]
            .filter(function (b) { return b.to > b.from; });
        return [{from: 0, to: n.to, night: true}, {from: n.to, to: n.from, night: false}, {from: n.from, to: 24, night: true}]
            .filter(function (b) { return b.to > b.from; });
    };
    /* seconds -> "2 d 03:04" */
    C.upText = function (s) {
        if (s === null || s === undefined || isNaN(s)) return "–";
        var d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
        return d + " d " + (h < 10 ? "0" : "") + h + ":" + (m < 10 ? "0" : "") + m;
    };
    /* chip offsets wanted vs sent -> sh-tune arguments */
    /* 0.8.5 (ADR-0034): a profile name -> {hex} of its UTF-8 bytes (the firmware's wire form), or
       {err: 1}: no control characters (0.8.6: any other one). Krok 76 (Libor 18. 12.): up to 60
       characters; hex = what mm_miner keeps (at most 32 bytes, cut at a character), long = the whole
       name for sh-pname (core_miner's file) */
    C.PNAME_CHARS = 60;
    C.profName = function (name) {
        name = String(name === null || name === undefined ? "" : name).trim();
        var chars = Array.from(name);
        if (chars.length > C.PNAME_CHARS || /[\u0000-\u001f\u007f]/.test(name)) return {err: 1};
        var hexOf = function (t) {
            var e = encodeURIComponent(t), h = "", i;
            for (i = 0; i < e.length; i++) {
                if (e[i] === "%") { h += e.substr(i + 1, 2).toLowerCase(); i += 2; }
                else h += ("0" + e.charCodeAt(i).toString(16)).slice(-2);
            }
            return h;
        };
        var hex = "", k;
        for (k = 0; k < chars.length; k++) {
            var c = hexOf(chars[k]);
            if (hex.length + c.length > 64) break;
            hex += c;
        }
        return {hex: hex, long: hexOf(name), name: name};
    };
    /* the code of this Nano (sh-lic ID[..], the one the payment carries), "" not known */
    C.nanoId = function (r) {
        var m = r && r.STATUS && r.STATUS[0] ? /\bID\[([0-9a-fA-F]{8})\]/.exec(String(r.STATUS[0].Msg || "")) : null;
        return m ? m[1].toUpperCase() : "";
    };
    /* the subject of a question: which Nano and which version asks */
    C.mailSubject = function (id) { return "[Nano" + (id ? " " + id : "") + "] SolarHash " + C.VERSION; };
    /* ADR-0071: sh-pstat.json (core_miner) -> {"<set>/<MHz>/<mV>/<12 offsets>": {w, ths, jth, err, tmax, min, at}} */
    C.parsePStat = function (j) {
        var out = {};
        (j && j.v === 1 && Array.isArray(j.r) ? j.r : []).forEach(function (a) {
            if (!Array.isArray(a) || a.length !== 21 || !a.every(function (x) { return typeof x === "number" && isFinite(x); }) || !(a[15] > 0) || !(a[16] > 0)) return;
            out[a.slice(0, 3).concat(a.slice(3, 15)).join("/")] = {w: a[15] / 10, ths: a[16] / 1000, jth: a[15] / 10 / (a[16] / 1000), err: a[17] >= 0 ? a[17] / 1000 : null, tmax: a[18], min: a[19], at: a[20]};
        });
        return out;
    };
    /* the values measured with exactly these settings, or null */
    C.pstatOf = function (ps, set, f, v, off) { return ps && ps[[set, f, v].concat(off).join("/")] || null; };
    /* krok 76: sh-pnames.json (core_miner) -> {"b2": "long name", ...} or {} */
    C.parsePNames = function (j) {
        var out = {}, n = j && j.v === 1 && j.n && typeof j.n === "object" ? j.n : {};
        Object.keys(n).forEach(function (k) { if (/^[lmhb][1-5](t[1-5])?$/.test(k) && typeof n[k] === "string" && n[k]) out[k] = n[k]; });
        return out;
    };
    /* 0.8.5: sh-profiles.json (mm_miner) -> {active, edit, boost, slots[5]} or null.
       ADR-0046 (Libor 17. 12.): also run (the set that runs: 0 Low, 1 Mid, 2 High, 3 Boost; -1 not
       said) and sets[4] = {active, slots[5], edit} – the Boost is sets[3] (the 0.8.5 fields); a
       profile may carry its fan {fixed %, target degC} */
    C.parseProfiles = function (j) {
        function prof(p) {
            if (!p || typeof p !== "object" || !Array.isArray(p.off) || p.off.length !== 12) return null;
            var fan = Array.isArray(p.fan) && p.fan.length === 2 ? {fixed: +p.fan[0] || 0, target: +p.fan[1] || 0} : null;
            return {name: String(p.name || ""), t: p.t ? 1 : 0, mode: +p.mode || 0, v: +p.v || 0, f: +p.f || 0,
                off: p.off.map(function (o) { return +o || 0; }), fan: fan};
        }
        if (!j || typeof j !== "object" || !Array.isArray(j.slots) || j.slots.length !== 5) return null;
        var eset = typeof j.eset === "number" && j.eset >= 0 ? j.eset : 3, edit = +j.edit || 0, slots = j.slots.map(prof);
        var sets = [0, 1, 2].map(function (k) {
            var x = Array.isArray(j.sets) && j.sets[k] && Array.isArray(j.sets[k].slots) && j.sets[k].slots.length === 5 ? j.sets[k] : null;
            var sl = x ? x.slots.map(prof) : [null, null, null, null, null], a = x ? +x.active || 0 : 0;
            return {active: a >= 1 && a <= 5 && sl[a - 1] ? a : 0, slots: sl, edit: eset === k ? edit : 0};
        });
        sets.push({active: +j.active || 0, slots: slots, edit: eset === 3 ? edit : 0});
        /* ADR-0051: the tuned chips of the running profile */
        var u = j.tuned, tuned = u && u.on && Array.isArray(u.off) && u.off.length === 12 ?
            {set: +u.set, slot: +u.slot || 0, off: u.off.map(function (o) { return +o || 0; })} : null;
        /* 0.8.48: the tuned chips of the places of the running mode, {"<slot>": [12]} */
        var toff = {};
        Object.keys(j.toff && typeof j.toff === "object" ? j.toff : {}).forEach(function (k) {
            if (/^[1-5]$/.test(k) && Array.isArray(j.toff[k]) && j.toff[k].length === 12) toff[k] = j.toff[k].map(function (o) { return +o || 0; });
        });
        /* 0.8.48: every tuned profile, on or off: {"b1": {on, off[12]}}; ADR-0067: the 2nd to 5th of a profile "b1-2" */
        var tall = {};
        Object.keys(j.tall && typeof j.tall === "object" ? j.tall : {}).forEach(function (k) {
            var a = j.tall[k];
            if (/^[lmhb][1-5](-[2-5])?$/.test(k) && Array.isArray(a) && (a.length === 13 || a.length === 14)) tall[k] = {i: +k.slice(3) || 1, on: a[0] === 1, mv: +a[13] || 0, off: a.slice(1, 13).map(function (o) { return +o || 0; })};
        });
        /* ADR-0082: the tuned ones of the search's Boost, with the point each was made from:
         * {"<i>": [on, 12 offsets, rail mV, mV of the point, MHz of the point]} */
        var tauto = [];
        Object.keys(j.tauto && typeof j.tauto === "object" ? j.tauto : {}).forEach(function (k) {
            var a = j.tauto[k];
            if (/^[1-5]$/.test(k) && Array.isArray(a) && a.length === 16) tauto.push({i: +k, on: a[0] === 1, off: a.slice(1, 13).map(function (o) { return +o || 0; }), mv: +a[13] || 0, v: +a[14] || 0, f: +a[15] || 0});
        });
        return {tuned: tuned, toff: toff, tall: tall, tauto: tauto, locked: j.locked === 1, strong: j.strong === 1 ? 1 : j.strong === 0 ? 0 : null, lim: C.limOk(j.lim) ? j.lim : null /* ADR-0084 */, active: +j.active || 0, edit: eset === 3 ? edit : 0, boost: prof(j.boost), slots: slots,
            run: typeof j.run === "number" && j.run >= 0 && j.run <= 3 ? j.run : -1, hasSets: Array.isArray(j.sets), sets: sets};
    };
    /* ADR-0046: sets by index: 0 Low, 1 Mid, 2 High, 3 Boost; the letter of the slot commands */
    C.SET_KEYS = ["low", "mid", "high", "boost"];
    C.SET_LETTERS = ["l", "m", "h", "b"];
    /* the set that runs: the firmware's list says it, else the power state (older firmware) */
    C.runSet = function (s) {
        var pp = s && s.prof;
        if (pp && pp.run >= 0) return pp.run;
        return C.SET_KEYS.indexOf(s && s.power);
    };
    /* ADR-0067: the tuned ones of a place in the order of their numbers; the one that is on, else the newest */
    C.tunedList = function (pp, k, n) {
        var key = C.SET_LETTERS[k] + n;
        if (k === 3 && n === 0) /* ADR-0082: the search's Boost: those made from the point it has now */
            return (pp && pp.tauto || []).filter(function (u) { return C.autoFits(pp, u); });
        return [1, 2, 3, 4, 5].map(function (i) { return pp && pp.tall && pp.tall[i > 1 ? key + "-" + i : key] || null; }).filter(Boolean);
    };
    C.autoFits = function (pp, u) { return !!(pp && pp.boost && u.v === pp.boost.v && u.f === pp.boost.f); };
    C.tunedOf = function (pp, k, n) {
        var l = C.tunedList(pp, k, n);
        return l.filter(function (u) { return u.on; })[0] || l[l.length - 1] || null;
    };
    /* the profile the running set runs: its active place; the Boost without a place = the search's */
    C.runProfile = function (s) {
        var pp = s && s.prof, k = C.runSet(s);
        if (!pp || k < 0) return null;
        var set = pp.sets[k];
        /* 3: the Boost that runs (a copy of its active place) */
        var p = k === 3 ? pp.boost : set.active && set.slots[set.active - 1] ? set.slots[set.active - 1] : null;
        var u = pp.tuned;
        if (!p || !u || u.set !== k || u.slot !== set.active) return p;
        var x = C.tunedOf(pp, k, u.slot); /* ADR-0064: with its own rail */
        return Object.assign({}, p, {off: u.off, v: x && x.mv || p.v}); /* ADR-0051: it runs with its tuned chips */
    };
    /* krok 238 (Libor 29. 12. 23:34: "tady to ukazuje dobře a přitom je to špatně"): 1 the measured rail
       is the one of the profile, 0 it is not (still on its way, or something else runs), -1 not known */
    C.profRuns = function(s) {
        var p = C.runProfile(s);
        return !p || !p.v || !s.rail ? -1 : Math.abs(s.rail - p.v) <= 20 ? 1 : 0;
    };
    /* krok 120: what decides the shifts of the running mode: the search / Použít (none), or its profile */
    C.profSig = function (s) {
        var a = s && s.tune && s.tune.auto, p = C.runProfile(s);
        if (a && /^(run|use|chip)$/.test(a.state)) return "job";
        return C.runSet(s) + ":" + (p ? [p.v, p.f, p.off.join(",")].join(":") : "-");
    };
    /* ADR-0046 (Libor 17. 12.: "Boost … v automatu 5, které najde"): the best measured points of the
       search that passed, by verified TH/s, each setting once -> [{f, v, fan, ths, w, jth, e}] */
    C.bestPoints = function (b, n) {
        if (!b || b.old || !Array.isArray(b.points)) return [];
        var seen = {}, out = [];
        b.points.filter(function (q) { return q && q.ok && (q.k === "measure" || q.k === "final") && q.f && q.v; })
            /* the final of a setting (2x 15 min) says more than its 5 min measurement */
            .filter(function (q, i, all) { return q.k === "final" || !all.some(function (z) { return z.k === "final" && P.useArg(z) === P.useArg(q); }); })
            .sort(function (x, y) { return P.useful(y) - P.useful(x); })
            .forEach(function (q) {
                var key = P.useArg(q);
                if (seen[key] || out.length >= n) return;
                seen[key] = 1;
                out.push({f: +q.f, v: +q.v, fan: +q.fan || 0, ths: P.useful(q), w: +q.w || 0, jth: P.useful(q) ? (+q.w || 0) / P.useful(q) : 0, e: +q.e || 0, fr: +q.fr || 0, ok: 1, k: "measure", key: key});
            });
        return out;
    };
    /* a profile's fan for the page: "40 %" / "auto · 95 °C" / "auto" */
    C.fanText = function (f, T) {
        if (!f) return "";
        return f.fixed ? f.fixed + " %" : f.target ? T.ci.fanAuto + " · " + f.target + " °C" : T.ci.fanAuto;
    };
    C.chipCommands = function (have, want) {
        var out = [], i;
        if (want.every(function (o) { return o === 0; }) && have.some(function (o) { return o !== 0; })) return ["chip-all-0"];
        for (i = 0; i < 12; i++)
            if ((have[i] || 0) !== (want[i] || 0)) out.push("chip-" + (i + 1) + "-" + want[i]);
        return out;
    };
    /* dashboard "0.25" / 0.25 / "0.25%" -> "0,25"; anything else "–" */
    C.pct = function (v) {
        var n = parseFloat(String(v === null || v === undefined ? "" : v).replace(",", "."));
        return isNaN(n) ? "–" : C.fmt(n, 2);
    };
    /* sh-tune read "PROFILE[mode 2 volt 3756 freq 422 off 5:-20 7:+4]" -> 12 stored chip offsets, MHz */
    C.profileOffsets = function (resp) {
        var st = resp && resp.STATUS && resp.STATUS[0], m = st && /PROFILE\[[^\]]*\boff([^\]]*)\]/.exec(String(st.Msg || ""));
        var out = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0], re = /(\d+):([+-]?\d+)/g, x;
        while (m && (x = re.exec(m[1])))
            if (+x[1] >= 1 && +x[1] <= 12) out[+x[1] - 1] = +x[2];
        return out;
    };
    /* 0.8.2: the firmware writes event details in English ("chip 12 gives no nonce"); the Czech
       page shows only what it can say in Czech (the chip number), the English page the detail */
    /* GET /api/v1/pools (cgminer "pools") -> [{n, url, user, status, active, acc, rej, last, lastDiff, diff, best, height, da}] */
    C.parsePools = function (resp) {
        var l = resp && resp.POOLS;
        if (!l || !l.length) return [];
        return l.map(function (p) {
            return {n: p.POOL, url: p.URL || "", user: p.User || "", status: p.Status || "", active: p["Stratum Active"] === true,
                acc: p.Accepted, rej: p.Rejected, last: p["Last Share Time"], lastDiff: p["Last Share Difficulty"], diff: p["Stratum Difficulty"],
                best: p["Best Share"], height: p["Current Block Height"], da: p["Difficulty Accepted"]};
        });
    };
    /* accepted difficulty -> TH/s: one difficulty-1 share is 2^32 hashes */
    C.poolThs = function (dDiff, dSec) {
        return dSec > 0 && dDiff >= 0 ? dDiff * 4294967296 / dSec / 1e12 : null;
    };
    /* seconds -> "12 s", "5 min", "3 h" */
    /* 0.8.7 (ADR-0035): sh-hist.json of core_miner -> [{t, n, ths, w, wh, tmax}] (t = unix s of the hour) or null */
    /* 0.8.12: the days of sh-hist.json "d":[[day t, Wh x10, starts],...] -> [{t, kwh, starts}] or null */
    C.parseDays = function (j) {
        if (!j || j.v !== 1 || !Array.isArray(j.d)) return null;
        return j.d.filter(function (x) { return Array.isArray(x) && x.length >= 3 && x[0] > 0; })
            .map(function (x) { return {t: +x[0], kwh: x[1] / 10000, starts: +x[2]}; });
    };
    /* 0.8.12 (Libor 17. 12.): energy and starts of today, this week (from Monday) and this month
       (from the 1st) by the local calendar of nowUnix -> {e: {d, w, m} kWh, r: {d, w, m}}; null
       without days */
    C.periods = function (days, nowUnix) {
        if (!days || !nowUnix) return null;
        var n = new Date(nowUnix * 1000), d0 = new Date(n.getFullYear(), n.getMonth(), n.getDate());
        var w0 = new Date(d0.getFullYear(), d0.getMonth(), d0.getDate() - (d0.getDay() + 6) % 7);
        var m0 = new Date(d0.getFullYear(), d0.getMonth(), 1), o = {e: {d: 0, w: 0, m: 0}, r: {d: 0, w: 0, m: 0}};
        var td = d0.getTime() / 1000, tw = w0.getTime() / 1000, tm = m0.getTime() / 1000;
        days.forEach(function (x) {
            if (x.t > nowUnix) return;
            if (x.t >= td) { o.e.d += x.kwh; o.r.d += x.starts; }
            if (x.t >= tw) { o.e.w += x.kwh; o.r.w += x.starts; }
            if (x.t >= tm) { o.e.m += x.kwh; o.r.m += x.starts; }
        });
        return o;
    };
    C.parseHist = function (j) {
        if (!j || j.v !== 1 || !Array.isArray(j.h)) return null;
        return j.h.filter(function (x) { return Array.isArray(x) && x.length >= 6 && x[0] > 0; })
            .map(function (x) {
                /* 0.8.8: [6] seconds, [7] the pool's view GH/s (accepted difficulty); 0.8.7 had 6 numbers */
                return {t: +x[0], n: +x[1], ths: x[2] / 1000, w: x[3] / 10, wh: x[4] / 10, tmax: +x[5],
                    pool: x.length >= 8 && x[6] > 0 ? x[7] / 1000 : null};
            });
    };
    /* the hours of today's local date -> {h: [24 x hour|null], kwh, ths (average of the hours with data), n} */
    /* 0.8.11: chips [{n, err}] -> {avg, best: chip, worst: chip} by errors (%), null without
       error numbers; on a tie the lower chip number */
    /* 0.8.12 (Libor 17. 12.): which power limits are in force now. The guard (148.5 W) and the
       150 W fuse watch only a running Boost whose profile is not "only 105 degC"; otherwise only
       the 155 W protection (ADR-0045: 30 s, then a Nano restart) -> {guarded, amber, red} in W */
    C.LIM_MIN = 140; C.LIM_MAX = 168; C.LIM_STEP = 2; /* sh_tune.h SH_TUNE_LIMIT_* */
    C.limOk = function (w) { return typeof w === "number" && w >= C.LIM_MIN && w <= C.LIM_MAX && (w - C.LIM_MIN) % C.LIM_STEP === 0; };
    /* the limit of the Boost of the search that holds, W */
    C.searchLimit = function (s) {
        var u = s && s.prof && s.prof.strong === 1 && !s.prof.locked && s.prof.tuned;
        if (u && u.set === 3 && u.slot === 0) return C.LIM_MAX; /* ADR-0095: its tuned one */
        return s && s.prof && s.prof.lim || C.LIM_MIN;
    };
    C.powerLimits = function (s) {
        var p = s && s.tune && s.tune.profile;
        var g = !!(s && s.power === "boost" && p && !p.unguarded);
        if (s && s.prof && s.prof.strong === 0) return {guarded: true, search: true, orig: true, amber: W_SEARCH, red: W_SEARCH_HOT}; /* ADR-0070 */
        if (g && !p.slot) return {guarded: true, search: true, amber: C.searchLimit(s) > C.LIM_MIN ? C.searchLimit(s) + 2 : W_SEARCH, red: C.searchLimit(s) > C.LIM_MIN ? C.searchLimit(s) + 4 : W_SEARCH_HOT}; /* ADR-0084 */
        return g ? {guarded: true, amber: W_GUARD, red: W_FUSE} : {guarded: false, amber: W_FUSE, red: W_CANAAN};
    };
    C.chipStats = function (chips) {
        var c = (chips || []).filter(function (x) { return x && typeof x.err === "number" && isFinite(x.err); });
        if (!c.length) return null;
        var sum = 0, best = c[0], worst = c[0];
        c.forEach(function (x) {
            sum += x.err;
            if (x.err < best.err) best = x;
            if (x.err > worst.err) worst = x;
        });
        return {avg: sum / c.length, best: best, worst: worst};
    };
    C.today = function (hours, now) {
        var d = new Date(now), y = d.getFullYear(), m = d.getMonth(), day = d.getDate(), h = [], i, kwh = 0, sum = 0, n = 0, ps = 0, pn = 0;
        for (i = 0; i < 24; i++) h.push(null);
        (hours || []).forEach(function (x) {
            var t = new Date(x.t * 1000);
            if (t.getFullYear() !== y || t.getMonth() !== m || t.getDate() !== day) return;
            h[t.getHours()] = x; kwh += x.wh / 1000;
            if (x.n) { sum += x.ths; n++; }
            if (x.pool !== null && x.pool !== undefined) { ps += x.pool; pn++; }
        });
        return {h: h, kwh: kwh, ths: n ? sum / n : null, n: n, pool: pn ? ps / pn : null};
    };
    /* ckpool "6.5T" / "650G" / "1.2P" -> TH/s, or null */
    C.rateTh = function (v) {
        var m = /^\s*([0-9.]+)\s*([KMGTPE]?)/.exec(String(v === null || v === undefined ? "" : v));
        if (!m) return null;
        var f = {"": 1e-12, K: 1e-9, M: 1e-6, G: 1e-3, T: 1, P: 1e3, E: 1e6}[m[2]];
        return +m[1] * f;
    };
    /* sh-pool.json of core_miner -> {host, user, at, tryAt, err, d: {h1, h1d, h7d, last, best, shares, workers}|null} or null */
    C.parsePoolWeb = function (j) {
        if (!j || j.v !== 1) return null;
        var d = j.data && typeof j.data === "object" ? j.data : null;
        function one(x) {
            return {h1: C.rateTh(x.hashrate1hr), h1d: C.rateTh(x.hashrate1d), h7d: C.rateTh(x.hashrate7d), last: +x.lastshare || 0,
                best: +x.bestever || +x.bestshare || 0, shares: +x.shares || 0};
        }
        /* 0.8.8: ckpool's worker[]; the firmware says which one is this Nano ("<address>.<worker>") */
        var me = String(j.worker || ""), list = d && Array.isArray(d.worker) ? d.worker.filter(function (x) { return x && x.workername; }) : [];
        var ws = list.map(function (x) {
            var o = one(x), n = String(x.workername);
            o.name = n.indexOf(".") >= 0 ? n.slice(n.indexOf(".") + 1) : n;
            o.me = !!me && n.toLowerCase() === me.toLowerCase();
            return o;
        });
        var mine = ws.filter(function (x) { return x.me; })[0] || null;
        if (d) { var a = one(d); a.workers = +d.workers || ws.length; }
        return {host: String(j.host || ""), user: String(j.user || ""), worker: me, at: +j.at || 0, tryAt: +j["try"] || 0, err: String(j.err || ""),
            d: d ? a : null, ws: ws, me: mine};
    };
    /* 1234567 -> "1,23 M" (share difficulty) */
    /* 0.8.12 (Libor 17. 12.): "stratum+tcp://eusolo.ckpool.org:3333" -> "ckpool.org" (the last two
       labels of the host; an IP address stays whole), "" -> "" */
    C.poolShort = function (url) {
        var h = String(url || "").replace(/^[a-z0-9+.-]+:\/\//i, "").replace(/[\/?#].*$/, "").replace(/:\d+$/, "").replace(/^.*@/, "");
        if (!h) return "";
        if (/^\d{1,3}(\.\d{1,3}){3}$/.test(h) || h.indexOf(".") < 0) return h;
        return h.split(".").slice(-2).join(".");
    };
    /* 0.8.12: best share in large units with one decimal: 13300000000 -> "13,3 G" */
    C.bigShort = function (v) {
        v = Number(v);
        if (!isFinite(v) || v <= 0) return "–";
        var u = ["", " k", " M", " G", " T", " P", " E"], i = 0;
        while (v >= 1000 && i < u.length - 1) { v /= 1000; i++; }
        return C.fmt(v, i ? 1 : 0) + u[i];
    };
    C.big = function (v) {
        if (!v && v !== 0) return "–";
        var u = ["", " k", " M", " G", " T", " P", " E"], i = 0;
        while (v >= 1000 && i < u.length - 1) { v /= 1000; i++; }
        return C.fmt(v, i ? 2 : 0) + u[i];
    };
    /* today's hours as bars, TH/s; the current hour brighter */
    C.histSvg = function (day, nowHour, E) {
        var max = 0, i, bars = "", w = 300, hgt = 70, bw = w / 24, half = (bw - 2) / 2;
        day.h.forEach(function (x) { if (x && x.ths > max) max = x.ths; if (x && x.pool > max) max = x.pool; });
        max = Math.max(max, 1);
        for (i = 0; i < 24; i++) {
            var x = day.h[i];
            if (!x) continue;
            /* 0.8.8 (Libor 11. 12.): two bars an hour – the Nano's own measurement, the pool's view */
            var bh = Math.max(1, Math.round(x.ths / max * (hgt - 4)));
            bars += "<rect class=\"hb\" x=\"" + (i * bw + 1).toFixed(1) + "\" y=\"" + (hgt - bh) + "\" width=\"" + half.toFixed(1) + "\" height=\"" + bh +
                "\" fill=\"" + (i === nowHour ? "#3ddc84" : "#23804d") + "\"><title>" +
                C.esc(C.fill(E.histHour, {h: i, v: C.fmt(x.ths, 2), w: C.fmt(x.w, 1), e: C.fmt(x.wh, 0), c: x.tmax})) + "</title></rect>";
            if (x.pool !== null && x.pool !== undefined) {
                var ph = Math.max(1, Math.round(x.pool / max * (hgt - 4)));
                bars += "<rect class=\"hp\" x=\"" + (i * bw + 1 + half).toFixed(1) + "\" y=\"" + (hgt - ph) + "\" width=\"" + half.toFixed(1) + "\" height=\"" + ph +
                    "\" fill=\"" + (i === nowHour ? "#6f8fff" : "#4169e1") + "\"><title>" + C.esc(C.fill(E.histPool, {h: i, v: C.fmt(x.pool, 2)})) + "</title></rect>";
            }
        }
        var ticks = [0, 6, 12, 18, 23].map(function (h) {
            return "<text x=\"" + (h * bw + bw / 2).toFixed(1) + "\" y=\"" + (hgt + 12) + "\" text-anchor=\"middle\">" + h + "</text>";
        }).join("");
        return "<svg class=\"hist\" viewBox=\"0 0 " + w + " " + (hgt + 14) + "\" role=\"img\">" +
            "<line x1=\"0\" y1=\"" + hgt + "\" x2=\"" + w + "\" y2=\"" + hgt + "\" stroke=\"#1d2a22\"/>" + bars + ticks + "</svg>" +
            "<p class=\"leg\"><i style=\"background:#3ddc84\"></i>" + C.esc(E.legNano) + " <i style=\"background:#4169e1\"></i>" + C.esc(E.legPool) + "</p>";
    };
    /* krok 210 (Libor 25. 12.: "potřebuji vědět co se stalo"): one record of the black box, miner-plugin/sh_trace.h:
       "BOOT;<reason>;<sub>", the head, a line a second, "K;<up>;<level>;<text>" of the kernel */
    C.parseCrash = function (text) {
        var l = String(text || "").split("\n"), b = /^BOOT;0x([0-9A-F]+);0x([0-9A-F]+)$/i.exec((l[0] || "").trim()), h = (l[1] || "").trim().split(";"), rows = [], msgs = [], boot = 0;
        if (!b || h[0] !== "t") return null;
        l.slice(2).forEach(function (x) {
            var k = /^K;(\d+);(\d+);(.*)$/.exec(x), p = x.split(";"), o = {};
            if (k) { msgs.push({t: +k[1], text: k[3].trim()}); return; }
            if (p[0] === "B") { boot = +p[1] || 0; return; } /* 1.0.3: when the Nano came up again */
            if (p.length < h.length || !/^\d+$/.test(p[0])) return;
            h.forEach(function (n, i) { o[n] = p[i]; });
            var ok = +o.n > 0; /* no sample of the input meter: a gap, not 0 W */
            rows.push({t: +o.t, up: +o.up, w: ok ? +o.W : null, v: ok ? +o.VINmin / 1000 : null, c: +o.Tmax > 0 ? +o.Tmax : null, ths: +o.THs});
        });
        if (!rows.length) return null;
        return {why: C.crashWhy(parseInt(b[1], 16), parseInt(b[2], 16)), code: "0x" + b[1] + "." + b[2], rows: rows, msgs: msgs,
            at: rows[rows.length - 1].t > 1750000000 ? rows[rows.length - 1].t : 0, boot: boot, up: rows[rows.length - 1].up};
    };
    /* MC_BOOTBY_* of Canaan's mc_api_bootby.h; 0x155 = SH_POVER_BOOT_SUB */
    C.crashWhy = function (r, sub) {
        if (r === 6) return sub === 0x155 ? "watts" : sub === 0xF1 ? "dog" : sub === 0xF3 ? "panic" : "fault";
        return {1: "power", 4: "dog", 7: "chips", 10: "chips", 17: "chips", 18: "chips", 19: "chips", 8: "pool", 9: "reset", 11: "wifi"}[r] || "other";
    };
    /* what the last seconds show, as [key of E.seen, values] */
    C.crashSeen = function (x) {
        var v = x.rows.map(function (r) { return r.v; }).filter(function (n) { return n !== null; }), out = [], end = v.slice(-10), top = 0,
            mid = v.slice().sort(function (a, b) { return a - b; })[Math.floor(v.length / 2)], low = Math.min.apply(null, end);
        x.rows.forEach(function (r) { if (r.c > top) top = r.c; });
        if (end.length && mid - low >= 1) out.push(["volt", {a: C.fmt(mid, 1), b: C.fmt(low, 1)}]);
        if (top >= 105) out.push(["hot", {c: top}]);
        if (x.msgs.some(function (m) { return /\busb\b|rtl8|wlan|bluetooth/i.test(m.text); })) out.push(["usb", {}]);
        return out.length ? out : [["calm", {}]];
    };
    /* krok 211 (Libor 25. 12. 8:04: "týden, jeden den? ... aby bylo opravdu vše zaznamenáno"): the diary
       (miner-plugin/sh_diary.h), its files oldest first -> {m: minutes, e: events, from}. A run starts without
       a clock: its lines get their time from the first line of the same run that has one */
    /* krok 231 (ADR-0097): the black box keeps every message of the plugin as the log has it (kind
     * "msg"). The Czech page says each in Czech: [the C format without "SolarHash ", the Czech text];
     * {0} {1} … are the values in the order of the format. A test reads the C sources and fails when
     * a message has no line here. */
    var LOG_CS = [
        ["%d wrong passwords on port 4028, refused there for %u s", "Port 4028: {0}× špatné heslo, {1} s se tam přihlášení odmítá"],
        ["activation restored from the backup", "Aktivace obnovena ze zálohy"],
        ["control from the phone app %s", "Ovládání z aplikace v telefonu: {0}"],
        ["autotest", "Hledání Boostu"],
        ["autotest: %s refused (%s)", "Hledání Boostu: povel {0} odmítnut ({1})"],
        ["autotest: %s not written", "Hledání Boostu: soubor {0} se nepodařilo zapsat"],
        ["autotest: kept search of another version – a new one", "Hledání Boostu: uložené hledání je z jiné verze, začíná nové"],
        ["autotest: the limit is %d W now, a new search", "Hledání Boostu: strop je teď {0} W, začíná nové hledání"],
        ["autotest: the last search was cut (restart or power) at %d MHz / %d mV, foreseen %d.%d W", "Hledání Boostu: minulé přerušil restart nebo výpadek proudu při {0} MHz / {1} mV, čekalo se {2},{3} W"],
        ["autotest: %d MHz / %d mV / fan %d deleted from the results (%d)", "Hledání Boostu: bod {0} MHz / {1} mV / cíl {2} °C smazán z výsledků ({3})"],
        ["autotest: mm_miner went back to factory (%s)", "Hledání Boostu: Nano se vrátilo na tovární nastavení ({0})"],
        ["autotest: input %d mV, %d mV at the start – the adapter is at its end", "Hledání Boostu: napětí zdroje {0} mV, na začátku {1} mV – zdroj je na konci sil"],
        ["autotest: %s – %d.%d W (limit %d.%d W), input %d mV, hottest %d degC", "Hledání Boostu: {0} – {1},{2} W (mez {3},{4} W), zdroj {5} mV, nejteplejší čip {6} °C"],
        ["autotest: sh-tune %s refused", "Hledání Boostu: povel ladění {0} odmítnut"],
        ["autotest: rail voltage not readable (%d mV)", "Hledání Boostu: napětí čipů nejde přečíst ({0} mV)"],
        ["autotest: power not read – not stepping up", "Hledání Boostu: příkon nejde přečíst – nepřidává"],
        ["autotest: power not read – frequency not raised", "Hledání Boostu: příkon nejde přečíst – frekvenci nezvyšuje"],
        ["autotest: %d MHz over %d.%d W even at %d mV", "Hledání Boostu: {0} MHz bere přes {1},{2} W i při {3} mV"],
        ["autotest: no answer from mm_miner", "Hledání Boostu: řízení čipů neodpovídá"],
        ["autotest: not taken up (%s)", "Hledání Boostu: nenavázalo se ({0})"],
        ["autotest: not started (%s)", "Hledání Boostu nezačalo ({0})"],
        ["autotest: taken up again (%d. time) at %s %d MHz / %d mV / fan %d, %d windows and %d points kept, limit %d.%d W", "Hledání Boostu pokračuje ({0}.) u kroku {1} {2} MHz / {3} mV / cíl {4} °C, zůstává {5} měření a {6} bodů, strop {7},{8} W"],
        ["autotest: start at the factory rail %d mV (fan targets 90/85/95/100 degC, temporary), limit %d.%d W", "Hledání Boostu začíná na továrním napětí {0} mV (cíle ventilátoru 90/85/95/100 °C jen po dobu hledání), strop {1},{2} W"],
        ["autotest: %s %d MHz / %d mV / fan %d: %s (%d.%d W, %d degC)", "Hledání Boostu: {0} {1} MHz / {2} mV / cíl {3} °C: {4} ({5},{6} W, {7} °C)"],
        ["autotest: %s %d MHz / %d mV: gross chip errors – window ended after %d s", "Hledání Boostu: {0} {1} MHz / {2} mV: hrubé chyby čipů – měření ukončeno po {3} s"],
        ["autotest: %s %d MHz / %d mV: no verified nonces in the window (pool?) – once more", "Hledání Boostu: {0} {1} MHz / {2} mV: v měření nebyl žádný ověřený výsledek (pool?) – ještě jednou"],
        ["autotest: %s %d MHz / %d mV / fan %d: %d.%d W, %d GH/s %s (useful %d, GHSspd %d, real %d MHz), hottest %d/%d degC, errors %d.%02d %% (chip %d %d.%02d %%, ignored %d %d.%02d %% %d %d.%02d %%) – %s", "Hledání Boostu: {0} {1} MHz / {2} mV / cíl {3} °C: {4},{5} W, {6} GH/s {7} (užitečných {8}, GHSspd {9}, skutečně {10} MHz), čipy {11}/{12} °C, chyby {13},{14} % (čip {15} {16},{17} %, nepočítá se {18} {19},{20} % a {21} {22},{23} %) – {24}"],
        ["autotest: end – Boost %d MHz / %d mV, fan %d degC: %d.%d W, %d GH/s (useful %d)", "Hledání Boostu skončilo – Boost {0} MHz / {1} mV, cíl {2} °C: {3},{4} W, {5} GH/s (užitečných {6})"],
        ["autotest: end (%s) – no Boost point, %d steps", "Hledání Boostu skončilo ({0}) – žádný bod pro Boost, kroků {1}"],
        ["autotest: check of %d MHz / %d mV: hottest %d degC (fan target %d), %d.%d W", "Použít: kontrola {0} MHz / {1} mV: nejteplejší čip {2} °C (cíl {3} °C), {4},{5} W"],
        ["autotest: Boost %d MHz / %d mV: %ld mW on average", "Použít: Boost {0} MHz / {1} mV bere v průměru {2} mW, to je moc"],
        ["autotest: %d MHz / %d mV held %d s: %ld mW on average", "Použít: {0} MHz / {1} mV vydrželo {2} s, v průměru {3} mW"],
        ["autotest: Boost %d MHz / %d mV: %s (%s)", "Použít: Boost {0} MHz / {1} mV nevyšel: {2} (fáze: {3})"],
        ["autotest: Boost %d MHz / %d mV tried again %d MHz lower", "Použít: Boost {0} MHz / {1} mV se zkouší znovu o {2} MHz níž"],
        ["autotest: Boost = %d MHz / %d mV, fan %d degC (saved, %d MHz under the search: more power today)", "Použít: Boost uložen {0} MHz / {1} mV, cíl {2} °C – o {3} MHz níž než při hledání, protože dnes bere víc W"],
        ["autotest: Boost = %d MHz / %d mV, fan %d degC (saved)", "Použít: Boost uložen {0} MHz / {1} mV, cíl {2} °C"],
        ["autotest: Boost %d MHz / %d mV not applied (%s)", "Použít: Boost {0} MHz / {1} mV nepoužit ({2})"],
        ["black box: %s not kept", "Černá skříňka: {0} se nepodařilo uschovat"],
        ["black box: %s not written", "Černá skříňka: {0} se nepodařilo zapsat"],
        ["chips: asic_miner logged%s", "Hlídač čipů: program čipů zapsal{0}"],
        ["chips: chip %d gives no valid nonce while the others do – restarting the mining (standby %d s and back), attempt %d of %d", "Hlídač čipů: čip {0} nepočítá, ostatní ano – restartuje těžbu (pohotovost {1} s a zpátky), pokus {2} z {3}"],
        ["chips: fewer than %d chips for %d s – restarting the mining (standby %d s and back), attempt %d of %d", "Hlídač čipů: méně než {0} čipů po {1} s – restartuje těžbu (pohotovost {2} s a zpátky), pokus {3} z {4}"],
        ["chips: standby refused by mm_miner – no restart now", "Hlídač čipů: pohotovost odmítnuta, teď nerestartuje"],
        ["chips: mining on again – chips set up anew", "Hlídač čipů: těžba zase běží, čipy se nastavily znovu"],
        ["chips: soft-on refused (try %d), again in 10 s", "Hlídač čipů: zapnutí těžby odmítnuto (pokus {0}), znovu za 10 s"],
        ["chips: mining could not be switched on again – switch it on on the page", "Hlídač čipů: těžbu se nepodařilo zapnout – zapněte ji na stránce"],
        ["chips: %ld restarts today already – no more today; unplug the Nano for 10 s, or clear the health record on the page", "Hlídač čipů: dnes už {0} restartů, další dnes nebude; odpojte Nano na 10 s, nebo na stránce smažte záznam o zdraví"],
        ["chips: %s after %d restarts – no more restarts; unplug the Nano for 10 s", "Hlídač čipů: ani po {1} restartech to nepomohlo ({0}), další nebude; odpojte Nano na 10 s"],
        ["chips: all %d chips work again", "Hlídač čipů: všech {0} čipů zase počítá"],
        ["chips: watchdog not started", "Hlídač čipů se nespustil"],
        ["chips: watchdog started (every %d s)", "Hlídač čipů běží (kontrola každých {0} s)"],
        ["chip tuning: state not written", "Ladění po čipech: stav se nepodařilo zapsat"],
        ["chip tuning: %d chips known from before", "Ladění po čipech: {0} čipů je známých z minula"],
        ["chip tuning: tried %s: %d.%d W, %d GH/s, errors %d.%02d %% – %s", "Ladění po čipech: zkusilo {0}: {1},{2} W, {3} GH/s, chyby {4},{5} % – {6}"],
        ["chip tuning: goes on after a restart", "Ladění po čipech pokračuje po restartu"],
        ["chip tuning: started", "Ladění po čipech začalo"],
        ["chip tuning: a safety (%s) – that change is dropped", "Ladění po čipech: zasáhla ochrana ({0}) – tahle změna se ruší"],
        ["chip tuning: stopped", "Ladění po čipech zastaveno"],
        ["chip tuning: done, nothing better found, all as before", "Ladění po čipech hotovo: nic lepšího nenašlo, vše jako předtím"],
        ["chip tuning: done, no gain for 30 min, the best kept", "Ladění po čipech hotovo: 30 minut bez zisku, nechává to nejlepší"],
        ["chip tuning: done", "Ladění po čipech hotovo"],
        ["diary: %u messages came too fast and are lost", "Černá skříňka: {0} hlášek přišlo moc rychle a chybí"],
        ["fan settings loaded: %s", "Ventilátor: načtené nastavení: {0}"],
        ["fan: temporary test target expired", "Ventilátor: dočasný zkušební cíl vypršel"],
        ["fan: temporary fixed duty expired", "Ventilátor: dočasné pevné otáčky vypršely"],
        ["fan: own control in work mode %u – hottest chip target %d degC, fan %d..%d %% (now %d %%, hottest %d degC)%s", "Ventilátor: řídí SolarHash v režimu {0} – drží nejteplejší čip na {1} °C, otáčky {2}–{3} % (teď {4} %, čip {5} °C){6}"],
        ["fan: factory control in work mode %u – average chip target %d degC", "Ventilátor: tovární řízení v režimu {0} – průměr čipů na {1} °C"],
        ["night: %s not saved", "Noc: {0} se nepodařilo uložit"],
        ["night: standby again after a restart (%d)", "Noc: po restartu znovu pohotovost ({0})"],
        ["night: %s refused (%d) – again in 5 min", "Noc: {0} odmítnuto ({1}) – znovu za 5 minut"],
        ["night: standby (not mining), work mode %d kept", "Noc: pohotovost (netěží), režim {0} zůstává"],
        ["night: work mode %d -> %d (%s)", "Noc: režim {0} → {1} ({2})"],
        ["fan: your APPLY setting (%s, %s) is dropped, a profile is applied again – now %s, %s", "Ventilátor: vaše nastavení z POUŽÍT ({0}, {1}) se zrušilo, protože se znovu použil profil – teď platí {2}, {3}"],
        ["fan: profile's fan in work mode %u – %s, %s", "Ventilátor: z profilu v režimu {0} – {1}, {2}"],
        ["fan: profile's fan off – the stored settings again", "Ventilátor: ventilátor z profilu vypnut, platí uložené nastavení"],
        ["fan: used in work mode %u – %s, %s (not stored; a profile keeps it)", "Ventilátor: POUŽÍT v režimu {0} – {1}, {2} (neuloženo, platí do restartu nebo změny profilu)"],
        ["fan: temporary fixed duty %u %% (not stored)", "Ventilátor: dočasně pevně {0} % (neuloženo)"],
        ["fan: temporary fixed duty off", "Ventilátor: dočasné pevné otáčky vypnuty"],
        ["fan: temporary test target %u degC (not stored)", "Ventilátor: dočasný zkušební cíl {0} °C (neuloženo)"],
        ["fan: temporary test target off", "Ventilátor: dočasný zkušební cíl vypnut"],
        ["fan: quiet night removed in 0.6.4 – use the night power mode", "Ventilátor: tichá noc už není, použijte noční režim"],
        ["fan setting could not be saved — nothing changed", "Ventilátor: nastavení se nepodařilo uložit, nic se nezměnilo"],
        ["fan: set by hand – the profile's fan ends", "Ventilátor: nastaven ručně, ventilátor z profilu končí"],
        ["health: counts cleared from the page", "Záznam o zdraví smazán ze stránky"],
        ["learning: %s not written", "Učení: {0} se nepodařilo zapsat"],
        ["learning: %s unreadable, from nothing", "Učení: {0} nejde přečíst, začíná od nuly"],
        ["learning: %d measurements of the last chip tuning taken over", "Učení: převzato {0} měření z minulého ladění čipů"],
        ["learning: not started", "Učení se nespustilo"],
        ["paid mode: %s cannot be written", "Placená verze: {0} nejde zapsat"],
        ["paid mode: license received, unlocked%s", "Placená verze: licence přišla, odemčeno{0}"],
        ["paid mode: %u sats paid, unlocked for 24 h until the license comes", "Placená verze: zaplaceno {0} sats, odemčeno na 24 h, než přijde licence"],
        ["paid mode: no invoice (%s)", "Placená verze: fakturu se nepodařilo získat ({0})"],
        ["sound: %s not written", "Zvuky: {0} se nepodařilo zapsat"],
        ["BLOCK! share %.0f >= network difficulty %.0f", "BLOK! Share {0} dosáhl obtížnosti sítě {1}"],
        ["light: %s not written", "Světlo: {0} se nepodařilo zapsat"],
        ["light: not started", "Světlo se nespustilo"],
        ["light: %.*s", "Světlo: {0}"],
        ["sound: %s", "Zvuky: {0}"],
        ["sound: test %d Hz", "Zvuky: zkušební tón {0} Hz"],
        ["sound: test %s", "Zvuky: zkouška zvuku {0}"],
        ["button: held 3 s, standby stays, mining cannot start now", "Tlačítko drženo 3 s: pohotovost zůstává, těžba teď nejde spustit"],
        ["button: held 3 s, standby %s", "Tlačítko drženo 3 s: pohotovost {0}"],
        ["names: %s unreadable, no long names", "Názvy: {0} nejde přečíst, dlouhé názvy nejsou"],
        ["pools: %s unreadable, the list starts empty", "Pooly: {0} nejde přečíst, seznam je prázdný"],
        ["pools: place %d %s, %d in the list", "Pooly: místo {0} {1}, v seznamu {2}"],
        ["power: %s not written", "Příkon: {0} se nepodařilo zapsat"],
        ["power: %d W over the %d W limit – Nano restart in %d s unless it drops", "Příkon {0} W je nad mezí {1} W – když neklesne, Nano se za {2} s restartuje"],
        ["power: back under %d W (%d W), no restart", "Příkon je zpět pod {0} W ({1} W), restart nebude"],
        ["power: %s", "Příkon: {0}"],
        ["power: restart failed – next try in %d s", "Příkon: restart se nepovedl, další pokus za {0} s"],
        ["profile values: %s not written", "Hodnoty profilů: {0} se nepodařilo zapsat"],
        ["profile values: %s unreadable, from nothing", "Hodnoty profilů: {0} nejde přečíst, začíná od nuly"],
        ["split: %s unreadable, no split", "Rozdělení mezi pooly: {0} nejde přečíst, nerozděluje se"],
        ["split: %s", "Rozdělení mezi pooly: {0}"],
        ["source: result not stored", "Zkouška zdroje: výsledek se neuložil"],
        ["source: values not stored", "Zkouška zdroje: hodnoty se neuložily"],
        ["source: rail %d mV refused", "Zkouška zdroje: napětí {0} mV odmítnuto"],
        ["source: supply without PD, %d mV, %s", "Zdroj bez PD, {0} mV, {1}"],
        ["source: step %d -> %d (%d W, %d mV)", "Zkouška zdroje: krok {0} → {1} ({2} W, {3} mV)"],
        ["history: %s unreadable, starting empty", "Historie: {0} nejde přečíst, začíná prázdná"],
        ["history: %d hours, %d days loaded", "Historie: načteno {0} hodin a {1} dní"],
        ["pool stats: %s", "Statistiky poolu: {0}"],
        ["history: %s not written", "Historie: {0} se nepodařilo zapsat"],
        ["history: not started", "Historie se nespustila"],
        ["sv2: %s: %.240s", "Stratum V2: {0}: {1}"],
        ["sv2: exit %d: %s", "Stratum V2: program skončil ({0}): {1}"],
        ["sv2: %s: %s", "Stratum V2: {0}: {1}"],
        ["sv2: %s", "Stratum V2: {0}"],
        ["sv2: %s:%d connected, encrypted, for core_miner at port %d", "Stratum V2: připojeno šifrovaně k {0}:{1} (pro těžbu na portu {2})"],
        ["trace: %s not written", "Stopa běhu: {0} se nepodařilo zapsat"],
        ["trace: %s not opened", "Stopa běhu: {0} se nepodařilo otevřít"],
        ["trace: writer not started", "Stopa běhu se nezapisuje"],
        ["tune: %s not written", "Ladění: {0} se nepodařilo zapsat"],
        ["tune: %s refused – %s", "Ladění: povel {0} odmítnut – {1}"],
        ["tune: factory behaviour back (%s)", "Ladění: zpátky tovární nastavení ({0})"],
        ["tune: paid mode %s", "Ladění: placená verze {0}"],
        ["tune: supply %s", "Ladění: zdroj {0}"],
        ["tune: mode %d stored %s, slot %d", "Ladění: režim {0} má uloženo {1}, místo {2}"],
        ["tune: stored %s, boost %s, slot %d", "Ladění: uloženo {0}, Boost {1}, místo {2}"],
        ["tune: PLL base from %d to %d MHz in %d MHz steps", "Ladění: frekvence z {0} na {1} MHz po {2} MHz"],
        ["tune: rail %d mV reached (%d W)", "Ladění: napětí čipů {0} mV dosaženo ({1} W)"],
        ["tune: PLL base stops at %d MHz at the guard (%d W), %d under", "Hlídání příkonu: frekvence končí na {0} MHz ({1} W), o {2} MHz níž než v profilu"],
        ["tune: PLL base %d MHz reached (%d W)", "Ladění: frekvence {0} MHz dosažena ({1} W)"],
        ["tune: power %d.%d W, original supply – manual tuning %d MHz lower, now %d MHz", "Hlídání příkonu: {0},{1} W na původním zdroji – ruční ladění o {2} MHz níž, teď {3} MHz"],
        ["tune: power %d.%d W – Boost %d MHz lower, now %d MHz (%d under the profile)", "Hlídání příkonu: {0},{1} W – Boost o {2} MHz níž, teď {3} MHz ({4} MHz pod profilem)"],
        ["tune: power %d.%d W – Boost %d MHz up again, now %d MHz (%d under the profile)", "Hlídání příkonu: {0},{1} W – Boost o {2} MHz zpátky nahoru, teď {3} MHz ({4} MHz pod profilem)"],
        ["tune: profile \\\"%s\\\" glides from %d mV %d MHz: down to %d MHz, rail %d mV, up to %d MHz (%d MHz steps)", "Profil „{0}“ se nasazuje plynule z {1} mV {2} MHz: dolů na {3} MHz, napětí {4} mV, nahoru na {5} MHz (po {6} MHz)"],
        ["tune: profile \\\"%s\\\" reached in steps: %d mV, %d MHz (%d W)", "Profil „{0}“ nasazen po krocích: {1} mV, {2} MHz ({3} W)"],
        ["tune: %s, profile \\\"%s\\\" in steps from %d mV, %d MHz", "Ladění: {0}, profil „{1}“ po krocích od {2} mV, {3} MHz"],
        ["tune: mode %d slot %d \\\"%s\\\" saved and running %s", "Ladění: režim {0}, profil {1} „{2}“ uložen a běží: {3}"],
        ["tune: mode %d slot %d \\\"%s\\\" is its profile", "Ladění: režim {0} má profil {1} „{2}“"],
        ["tune: mode %d runs factory", "Ladění: režim {0} běží tovární"],
        ["tune: mode %d slot %d \\\"%s\\\" as manual tuning, rail %d -> %d mV", "Ladění: režim {0}, profil {1} „{2}“ jako ruční ladění, napětí {3} → {4} mV"],
        ["tune: mode %d slot %d renamed \\\"%s\\\"", "Ladění: režim {0}, profil {1} přejmenován na „{2}“"],
        ["tune: mode %d slot %d deleted", "Ladění: režim {0}, profil {1} smazán"],
        ["tune: manual tuning %s", "Ladění: ruční ladění {0}"],
        ["tune: slot %d \\\"%s\\\" saved and running %s", "Ladění: profil {0} „{1}“ uložen a běží: {2}"],
        ["tune: slot %d \\\"%s\\\" is the Boost", "Ladění: profil {0} „{1}“ je teď Boost"],
        ["tune: slot %d \\\"%s\\\" as manual tuning, rail %d -> %d mV", "Ladění: profil {0} „{1}“ jako ruční ladění, napětí {2} → {3} mV"],
        ["tune: slot %d renamed \\\"%s\\\"", "Ladění: profil {0} přejmenován na „{1}“"],
        ["tune: slot %d deleted", "Ladění: profil {0} smazán"],
        ["tune: factory of mode %d kept as slot %d (%d mV %d MHz)", "Ladění: tovární nastavení režimu {0} uloženo jako profil {1} ({2} mV, {3} MHz)"],
        ["tune: tuned chips %d of set %d slot %d %s, not what runs", "Ladění čipů: sada {0} (režim {1}, profil {2}) {3}, na běžícím se nic nemění"],
        ["tune: tuned chips %d of set %d slot %d kept", "Ladění čipů: sada {0} (režim {1}, profil {2}) uložena"],
        ["tune: tuned chips %d of set %d slot %d %s", "Ladění čipů: sada {0} (režim {1}, profil {2}) {3}"],
        ["tune: limit of the search %d W, set by the owner", "Ladění: strop hledání {0} W, nastavil majitel"],
        ["tune: the limit not stored", "Ladění: strop se neuložil"],
        ["tune: supply %s, confirmed by the owner", "Ladění: zdroj {0}, potvrdil majitel"],
        ["tune: profile saved %s", "Ladění: profil uložen: {0}"],
        ["tune: profile cleared", "Ladění: profil smazán"],
        ["tune: boost %s", "Boost {0}"],
        ["tune: %s%s", "Ladění: ruční nastavení: {0}{1}"],
        ["tune: rail to %d mV in %d mV steps", "Ladění: napětí čipů na {0} mV po {1} mV"],
        ["tune: Boost (only 105 degC) again in %d min, trip %d of %d", "Boost (hlídá jen 105 °C) se vrátí za {0} min, zásah {1} z {2}"],
        ["tune: profile suspended after %d temperature trips until restart, save or boost-on", "Profil je po {0} teplotních zásazích vypnutý do restartu, uložení nebo zapnutí Boostu"],
        ["tune: Boost again in %d min, %d MHz under the profile", "Boost se vrátí za {0} min, o {1} MHz níž než v profilu"],
        ["tune: profile suspended until restart, save or boost-on", "Profil je vypnutý do restartu, uložení nebo zapnutí Boostu"],
        ["tune: profile applied %s", "Ladění: profil použit: {0}"],
        ["tune: profile from %d mV in %d mV steps, %d MHz (%d under it)", "Ladění: profil se nasazuje od {0} mV po {1} mV, {2} MHz (o {3} MHz níž)"],
        ["Wi-Fi: %s not saved", "Wi-Fi: {0} se nepodařilo uložit"],
        ["Wi-Fi: dongle power switch (GPIO %d) not usable", "Wi-Fi: vypínač napájení přijímače (GPIO {0}) nejde použít"],
        ["Wi-Fi: %s – dongle %s:%s not on USB", "Wi-Fi: {0} – přijímač {1}:{2} není na USB"],
        ["Wi-Fi: %s – USB %s could not be reset", "Wi-Fi: {0} – USB {1} nešlo resetovat"],
        ["Wi-Fi: USB %s not authorized again", "Wi-Fi: USB {0} se znovu nezapnulo"],
        ["Wi-Fi: %s – USB %s reset in software (drivers off %d ms, on), waiting for wlan0", "Wi-Fi: {0} – USB {1} resetováno (ovladače vypnuty na {2} ms), čeká na přijímač"],
        ["Wi-Fi: the whole USB reset (%d host, power %s, %d s)%s", "Wi-Fi: celé USB resetováno ({0}×, napájení {1}, {2} s){3}"],
        ["Wi-Fi: the USB reset before is still running", "Wi-Fi: předchozí reset USB ještě běží"],
        ["Wi-Fi: %s", "Wi-Fi: {0}"],
        ["Wi-Fi: %s - dongle reset %d", "Wi-Fi: {0} – reset přijímače č. {1}"],
        ["Wi-Fi: %s (once)", "Wi-Fi: {0} (jen jednou)"],
        ["Wi-Fi: connected again after %ld s", "Wi-Fi: po {0} s zase připojeno"],
        ["Wi-Fi: the connection is not watched (no thread)", "Wi-Fi: spojení se nehlídá"],
        ["Wi-Fi: %s – dongle power off for %d s (cycle %d)", "Wi-Fi: {0} – přijímač vypnut na {1} s (kolo {2})"],
        ["Wi-Fi: dongle power on, waiting for wlan0", "Wi-Fi: přijímač zapnut, čeká na připojení"],
        ["Wi-Fi: wlan0 back after %d power cycle(s)", "Wi-Fi: přijímač je zpět po {0} vypnutích"],
        ["Wi-Fi: no wlan0 after %d resets of the dongle – reboot", "Wi-Fi: přijímač se nevrátil ani po {0} resetech – Nano se restartuje"],
        ["Wi-Fi change: reconfigure refused – the saved network comes back at the next start", "Změna Wi-Fi: odmítnuta, uložená síť se vrátí při dalším startu"],
        ["Wi-Fi change: back to the saved network (%s)", "Změna Wi-Fi: zpátky na uloženou síť ({0})"],
        ["Wi-Fi change: the new network connected (%s), waiting 2 min for the confirmation", "Změna Wi-Fi: nová síť připojena ({0}), 2 minuty čeká na potvrzení"],
        ["Wi-Fi change: joining a new network (%s), %d s to connect", "Změna Wi-Fi: připojuje novou síť ({0}), má {1} s"],
        ["Wi-Fi change: the new network confirmed and saved", "Změna Wi-Fi: nová síť potvrzena a uložena"],
        ["signal: message sent", "Signal: zpráva odeslána"],
        ["signal: message not sent (%s)", "Signal: zpráva neodeslána ({0})"],
        ["signal: not started", "Signal: posílání se nespustilo"]
    ];
    /* values that are English words themselves (reasons, states) */
    var LOG_W = {
        "not logged in": "nepřihlášeno", "answered": "odpověděla", "gave no result": "nevrátila výsledek", "the upload was truncated": "soubor nedorazil celý", "no firmware image in the request": "v požadavku není firmware", "invalid credentials": "špatné jméno nebo heslo", "command not allowed": "povel není povolený", "invalid parameter": "chybný parametr", "invalid request body": "chybný obsah požadavku", "no such resource": "taková adresa neexistuje", "not a JSON request": "chybný tvar požadavku", "only POST is accepted": "chybný způsob požadavku", "too many failed attempts": "moc neúspěšných pokusů", "device not activated": "Nano není aktivované",
        "accepted": "přijato", "enabled": "zapnuto", "disabled": "vypnuto",
        "on": "zapnuto", "off": "vypnuto", "default target": "výchozí cíl", "automatic": "automatika", "auto": "automaticky", "auto (0 = PID)": "automaticky", "fixed": "pevně",
        "kept": "necháno", "not kept": "nenecháno", "keep": "necháno", "no change": "beze změny", "deleted": "smazána", "saved": "uloženo",
        "over 140 W": "nad 140 W", "original, 140 W": "původní 140 W", "with the power guard": "s hlídáním příkonu", "only 105 degC": "hlídá jen 105 °C",
        "edit left": "konec úprav", "profile switched": "přepnutý profil", " – night quiet": " – noční ticho", " – night cap lifted, chips too hot": " – noční strop zrušen, čipy moc horké",
        " (NOT written to the flash)": " (NEZAPSÁNO do paměti)", " – NOT complete": " – NEÚPLNÉ", "NOT switched": "nepřepnuto",
        "standby": "pohotovost", "work mode": "režim", "soft-on": "zapnutí těžby", "night power": "noční výkon", "morning, mining again, day mode back": "ráno, znovu těží, denní režim", "morning, day mode back": "ráno, denní režim",
        "a chip still gives no nonce": "čip pořád nepočítá", "still fewer than 12 chips": "pořád méně než 12 čipů",
        "runs everything (stored)": "zvládá všechny režimy", "holds Mid (stored)": "zvládá Střední", "Low only (stored)": "jen Úsporný",
        "hottest chip at the limit": "nejteplejší čip na mezi", "power at 174 W": "příkon 174 W", "power at 165 W": "příkon 165 W", "work mode changed": "změnil se režim", "no command from the tuning script for 15 min": "15 minut nepřišel povel",
        "aging running or rail / PLL not controllable": "napětí ani frekvenci teď nejde řídit", "factory behaviour came back just now": "právě se vrátilo tovární nastavení", "out of range for this work mode": "mimo rozsah tohoto režimu", "supply without PD: not proven strong enough": "zdroj bez PD není ověřený jako dost silný",
        "no paid mode": "není placená verze", "profile: PLL hold refused": "profil: frekvenci nešlo nastavit", "profile: chip offsets not sent": "profil: nastavení čipů se neposlalo", "slot edit": "úprava profilu", "slot edit refused": "úprava profilu odmítnuta",
        "another profile of this mode": "jiný profil tohoto režimu", "profile of this mode off": "profil režimu vypnut", "profile of this mode deleted": "profil režimu smazán", "another Boost profile": "jiný profil Boostu", "Boost profile deleted": "profil Boostu smazán",
        "tuned chips: rail not controllable": "ladění čipů: napětí nejde řídit", "supply: rail not controllable": "zdroj: napětí nejde řídit", "profile cleared": "profil smazán", "boost on": "Boost zapnut", "boost off": "Boost vypnut", "sh-tune off": "ladění vypnuto",
        "supply without PD": "zdroj bez PD", "another mode runs": "běží jiný režim", "asic_miner restarted": "restartoval se program čipů", "mm_miner start": "start řízení",
        "the new one did not connect": "nová se nepřipojila", "not confirmed within 2 min": "do 2 minut nepotvrzeno", "by the user": "na přání",
        "ended": "spojení skončilo", "sh-sv2 does not start": "program se nespustil", "the address or the key is not valid": "adresa nebo klíč neplatí", "name resolution": "adresa se nedá najít", "no answer": "bez odpovědi", "not Stratum V2": "tohle není Stratum V2", "the key does not fit (or the clock is wrong)": "klíč nesedí (nebo jdou špatně hodiny)", "the pool refused the worker": "pool odmítl workera", "the connection ended": "spojení skončilo", "the pool stopped answering": "pool přestal odpovídat",
        "the buzzer plays tones (SND_TONE)": "bzučák hraje tóny", "no SND_TONE, on / off beeps only": "bzučák jen pípá", "usb-reset requested": "vyžádaný reset USB", "no wlan0": "chybí přijímač", "no message": "bez hlášky",
        "cool": "chlazení", "ramp": "náběh", "warm": "zahřívání", "check": "kontrola",
        "hot": "teplota", "power": "příkon", "base": "výchozí měření",
        "connected": "připojeno", "not joined": "nepřipojeno k síti", "no address": "bez adresy", "router silent": "router neodpovídá",
        "errors": "chyby", "reverted": "vráceno", "nodata": "bez dat", "lost": "ztráta výpočtů", "fill": "doplnění", "measure": "měření", "final": "finále", "down": "krok níž",
        "ok": "v pořádku", "user": "na přání", "mode": "změnil se režim", "mining": "netěží", "reset": "reset čipů", "rail": "napětí čipů", "data": "chybí data", "refused": "odmítnuto", "limit": "mez", "save": "neuloženo", "none": "nic nevyhovělo",
        "hottest chip at 103 degC": "nejteplejší čip 103 °C", "power or input over the limit": "příkon nebo zdroj nad mezí", "sh-tune: autotest or Boost change already running": "hledání nebo změna Boostu už běží",
        "open": "zkouší", "flat": "beze změny", "span": "mimo rozsah", "cut": "ukončeno",
        "http": "chyba serveru", "answer": "nesrozumitelná odpověď", "dna": "kód Nana se nepřečetl", "server": "server neodpověděl", "dns": "adresa se nedá najít", "socket": "chyba sítě", "connect": "nejde se připojit", "send": "nejde odeslat",
        "refused": "odmítnuto", "busy": "služba je přetížená", "no answer": "bez odpovědi", "no tls": "chybí zabezpečené spojení", "tls": "zabezpečené spojení se nepovedlo", "tls verify": "neověřený certifikát"
    };
    var logRe = null;
    function logRules() {
        if (logRe) return logRe;
        logRe = LOG_CS.map(function (r) {
            var lit = 0, re = r[0].replace(/\\"/g, "\"").split(/(%%|%(?:\.\*|\.\d+|0\d)?l?[sduf])/).map(function (part, i) {
                if (i % 2 === 0) { lit += part.length; return part.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"); }
                if (part === "%%") { lit++; return "%"; }
                return /d|u/.test(part) ? "(-?\\d+)" : /f/.test(part) ? "(-?\\d+(?:\\.\\d+)?)" : "(.*?)";
            }).join("");
            return {re: new RegExp("^" + re + "$"), cs: r[1], lit: lit};
        }).sort(function (a, b) { return b.lit - a.lit; });
        return logRe;
    }
    function logValue(v, deep) {
        if (LOG_W.hasOwnProperty(v)) return LOG_W[v];
        var p = /^PROFILE\[(.*)\]$/.exec(v), m;
        m = /^fixed (\d+) %$/.exec(v);
        if (m) return "pevně " + m[1] + " %";
        m = /^target (\d+) degC$/.exec(v);
        if (m) return "cíl " + m[1] + " °C";
        if (p) {
            if (p[1] === "off") return "žádný profil";
            return p[1].replace(/\bmode (\d)/, "režim $1,").replace(/\bvolt (\d+)/, "$1 mV,").replace(/\bfreq (\d+)/, "$1 MHz,").replace(/\boff\b ?/, "čipy ").replace(/\bn(\d+)/, "upravených čipů $1").replace(/ t\b/, ", vlastní cíl").replace(/ s(\d+)\b/, ", profil $1");
        }
        m = /^over (\d+)\.(\d) W foreseen$/.exec(v);
        if (m) return "čekalo se přes " + m[1] + "," + m[2] + " W";
        m = /^(.*) - joining again$/.exec(v);
        if (m) return logValue(m[1]) + " – připojuje se znovu";
        m = /^(.*), (\d+) dongle resets - reboot$/.exec(v);
        if (m) return logValue(m[1]) + ", " + m[2] + " resetů přijímače – Nano se restartuje";
        m = /^(.*), (only other networks seen|our network seen|no network seen)$/.exec(v);
        if (m) return logValue(m[1]) + ", " + {"only other networks seen": "vidí jen cizí sítě", "our network seen": "naši síť vidí", "no network seen": "nevidí žádnou síť"}[m[2]];
        m = /^(.*) for (\d+) s(.*)$/.exec(v);
        if (m) return logValue(m[1]) + " už " + m[2] + " s" + m[3];
        m = /^power above (\d+) W for (\d+) s \((\d+) W\) - restart, same settings$/.exec(v);
        if (m) return "příkon byl " + m[2] + " s nad " + m[1] + " W (" + m[3] + " W) – restart se stejným nastavením";
        m = /^(.*?) \((-?\d+) W, (-?\d+) degC\)$/.exec(v);
        if (m) return logValue(m[1]) + " (" + m[2] + " W, " + m[3] + " °C)";
        return deep ? v : C.logText("SolarHash " + v, true);
    }
    /* one message in Czech; unknown ones stay as they are */
    C.logText = function (msg, deep) {
        var s = String(msg).replace(/^SolarHash /, ""), rules = logRules(), i, m;
        for (i = 0; i < rules.length; i++) {
            m = rules[i].re.exec(s);
            if (m) return C.fill(rules[i].cs, m.slice(1).map(function (v) { return logValue(v, true); }));
        }
        return deep ? String(msg).replace(/^SolarHash /, "") : s;
    };
    C.LOG_CS = LOG_CS;
    /* krok 232 (Libor 29. 12.: "černá skřínka musí ukazovat všechno"): what Canaan's own programs
     * write into miner.log is in the black box too (kind "log"). [their C format, the Czech text] */
    var CANAAN_CS = [
        ["board %u: chip efuse bin is blank", "Deska {0}: tovární údaje o kvalitě čipů jsou prázdné"],
        ["efuse record %u (board %u asic %u%s) not sent to mm_miner yet; retrying", "Údaj o čipu č. {0} (deska {1}, čip {2}{3}) se ještě nepředal řízení; zkouší se znovu"],
        ["board %d: no valid chip count (1..%d) after %d scans; the board stays off", "Deska {0}: ani po {2} zjišťováních nevychází platný počet čipů (1–{1}); deska zůstává vypnutá"],
        ["board %u: %u chips found, chip link running at %u baud, freq ratio %u (0x%08x)", "Deska {0}: nalezeno {1} čipů, linka k čipům běží rychlostí {2} Bd, poměr frekvence {3} (0x{4})"],
        ["cannot create the IPC lock; asic_miner exits", "Nejde vytvořit zámek pro komunikaci; program čipů končí"],
        ["default work build failed — board %u will not hash until a pool job arrives", "Výchozí práci pro čipy se nepodařilo sestavit – deska {0} nebude počítat, dokud nepřijde práce z poolu"],
        ["enumerate -> %u chip(s) (try %d)", "Hledání čipů: nalezeno {0} (pokus {1})"],
        ["job from core_miner dropped: %d bytes, expected %d (MSG_ASIC_JOB); core_miner and asic_miner may come from different builds", "Práce od těžebního programu zahozena: {0} bajtů, čekalo se {1} – programy mohou být z různých sestavení"],
        ["no hashboard found; asic_miner exits", "Nenalezena žádná deska s čipy; program čipů končí"],
        ["nonce buffer full: %u nonces discarded because core_miner did not collect them in time", "Zásobník výsledků je plný: {0} výsledků zahozeno, protože je těžební program včas nepřevzal"],
        ["read nonce begin", "Začíná čtení výsledků z čipů"],
        ["starting, version %s", "Program startuje, verze {0}"],
        ["stopped", "Program zastaven"],
        ["CRC m:%d a:%d fsm_to:%u di_to:%u check_fail:%u start:%u glitch:%u", "Chyby kontrolních součtů: CRC m:{0} a:{1}, stav {2}/{3}, neprošlo {4}, start {5}, rušení {6}"],
        ["ri error m:%d a:%03d", "Chyba čtení čipu (ri) m:{0} a:{1}"],
        ["status update dropped:%s%s%s", "Stavová hlášení čipů se ztrácejí:{0}{1}{2}"],
        ["status update resumed", "Stavová hlášení čipů zase chodí"],
        ["activation refused: signature check failed", "Aktivace odmítnuta: podpis nesouhlasí"],
        ["API setting %s unavailable", "Povel {0} není k dispozici"],
        ["ascset %s refused, raw args \"%s\"", "Povel pro čipy {0} odmítnut, parametry „{1}“"],
        ["ascset worklevel refused, raw args \"%s\"", "Povel na úroveň výkonu odmítnut, parametry „{0}“"],
        ["reboot request not sent: mm_miner unreachable", "Žádost o restart se neodeslala: řízení Nana neodpovídá"],
        ["settz %s applied by mm_miner", "Řízení Nana použilo časové pásmo {0}"],
        ["settz %s not confirmed: no answer from mm_miner", "Časové pásmo {0} nepotvrzeno: řízení Nana neodpovídá"],
        ["settz %s not forwarded (control channel down)", "Časové pásmo {0} se nepředalo (spojení s řízením nefunguje)"],
        ["settz %s not forwarded (invalid)", "Časové pásmo {0} se nepředalo (neplatné)"],
        ["settz %s refused by mm_miner (result %d)", "Řízení Nana odmítlo časové pásmo {0} (výsledek {1})"],
        ["%u wrong %s checks in %u s, %s checks refused for %u s", "{0}× špatné {1} za {2} s, další pokusy se {4} s odmítají"],
        ["%d mining pool(s) configured", "Nastavených poolů: {0}"],
        ["MSG_MM_PERIPH accepted again (%d bytes)", "Hlášení o stavu desky zase chodí ({0} bajtů)"],
        ["MSG_MM_PERIPH dropped, %d bytes, %d expected", "Hlášení o stavu desky zahozeno: {0} bajtů, čekalo se {1}"],
        ["cannot open the channel to asic_miner (%s); no work can reach the chips", "Nejde otevřít spojení s programem čipů ({0}); práce se k čipům nedostane"],
        ["cannot open the channel to mm_miner (%s); settings changes will not be applied", "Nejde otevřít spojení s řízením Nana ({0}); změny nastavení se neprovedou"],
        ["cannot start the pool probe (%s); a recovered pool is not switched back to automatically", "Nejde spustit hlídání poolů ({0}); na obnovený pool se samo nepřepne"],
        ["cannot start the work thread (%s); exiting", "Nejde spustit pracovní vlákno ({0}); program končí"],
        ["no mining pool is configured; mining waits until one is set", "Není nastaven žádný pool; těžba čeká, až ho nastavíte"],
        ["some pool API commands are unavailable (enable/disable/add/remove/switch/priority/zero)", "Některé povely pro pooly nejsou k dispozici"],
        ["the setpool API command is unavailable", "Povel pro nastavení poolu není k dispozici"],
        ["MSG_ASIC_TELEM accepted again (%d bytes)", "Hlášení o čipech zase chodí ({0} bajtů)"],
        ["MSG_ASIC_TELEM dropped, %d bytes, %d expected", "Hlášení o čipech zahozeno: {0} bajtů, čekalo se {1}"],
        ["nonce stats: %u nonces, %u sent, %u lowdiff, %u stale, %u dup, %u hw, %u drop", "Výsledky z čipů: {0} celkem, {1} odesláno, {2} pod obtížností, {3} pozdě, {4} dvakrát, {5} chybných, {6} zahozeno"],
        ["pool %d %s but not saved; it reverts after a restart", "Pool {0}: {1}, ale neuloženo; po restartu se změna vrátí"],
        ["pool %d answers again; switching back if it stays up for %d s", "Pool {0} zase odpovídá; přepne se zpět, když vydrží {1} s"],
        ["pool %d stable for %d s; switching back to it", "Pool {0} drží {1} s; přepíná se na něj zpět"],
        ["%s refused, raw payload \"%s\"", "{0} odmítnuto, data „{1}“"],
        ["API command %s unavailable", "Povel {0} není k dispozici"],
        ["API request not finished after %u s", "Požadavek na rozhraní neskončil ani po {0} s"],
        ["Lost %u shares due to stratum disconnect on pool %d (stale total %u)", "Ztraceno {0} sharů kvůli odpojení od poolu {1} (celkem pozdních {2})"],
        ["Pool %d job %s not sent to the ASICs: %zu merkle branches (max %d), merkle list %zu chars (max %d)", "Pool {0}: práce {1} se neposlala čipům – příliš mnoho větví merkle ({2}, nejvýš {3}), {4} znaků (nejvýš {5})"],
        ["Pool %d job %s not sent to the ASICs: coinb1 %zu hex chars (max %d)", "Pool {0}: práce {1} se neposlala čipům – coinb1 má {2} znaků (nejvýš {3})"],
        ["Pool %d job %s not sent to the ASICs: coinbase tail %zu bytes (max %d)", "Pool {0}: práce {1} se neposlala čipům – konec coinbase má {2} bajtů (nejvýš {3})"],
        ["Pool %d job %s not sent to the ASICs: nonce2 size %d (min %d)", "Pool {0}: práce {1} se neposlala čipům – nonce2 má velikost {2} (nejméně {3})"],
        ["Rejected %s Diff %s/%s ASC 0 pool %d (%s), %u accepted / %u rejected so far; code=%d id=%d job=%s age=%s sub=%s dt=%s n2=%s nonce=%s roll=%s jobdiff=%s%s", "Pool {3} ODMÍTL share {0} (obtížnost {1}/{2}), důvod: {4}; přijato {5}, odmítnuto {6}; kód {7}, č. {8}, práce {9}, stáří {10}, odesláno {11}, odezva {12}, n2 {13}, nonce {14}, roll {15}, obtížnost práce {16}{17}"],
        ["Stratum connection to pool %d interrupted: %s — reconnecting", "Spojení s poolem {0} se přerušilo: {1} – připojuje se znovu"],
        ["cannot connect to pool %d (%s:%d): %s; retrying", "Nejde se připojit k poolu {0} ({1}:{2}): {3}; zkouší se znovu"],
        ["cannot use pool %d (Stratum V2); retrying", "Pool {0} nejde použít (Stratum V2); zkouší se znovu"],
        ["connected to pool %d (%s:%d)", "Připojeno k poolu {0} ({1}:{2})"],
        ["job %s unverifiable (header would not build) — its nonces cannot be checked", "Práci {0} nejde ověřit (nejde sestavit hlavičku) – její výsledky se nedají zkontrolovat"],
        ["logged in to pool %d, mining", "Přihlášeno k poolu {0}, těží se"],
        ["message from pool %d: %s", "Zpráva od poolu {0}: {1}"],
        ["pool %d asked us to reconnect elsewhere; ignored, staying on the configured pool", "Pool {0} chtěl, abychom se připojili jinam; ignorováno, zůstává nastavený pool"],
        ["pool %d changed the version-rolling mask to %08x (rolling %s)", "Pool {0} změnil masku verze na {1} (rolování {2})"],
        ["pool %d has an invalid URL (%s); skipping it", "Pool {0} má neplatnou adresu ({1}); přeskakuje se"],
        ["pool %d sent a message that could not be understood; ignored (state %d)", "Pool {0} poslal zprávu, které nejde rozumět; ignorováno (stav {1})"],
        ["pool %d sent no usable job in %d s; trying the next pool", "Pool {0} neposlal použitelnou práci {1} s; zkouší se další pool"],
        ["pool %d took %u s to answer a share", "Pool {0} odpovídal na share {1} s"],
        ["pool %d version-rolling %s (mask %08x)", "Pool {0}: rolování verze {1} (maska {2})"],
        ["pool %d: new block, height %u", "Pool {0}: nový blok v síti, výška {1}"],
        ["split: connected to pool %d (%s:%d)", "Rozdělení: připojeno k poolu {0} ({1}:{2})"],
        ["split: no thread for pool %d", "Rozdělení: pro pool {0} nejde spustit vlákno"],
        ["split: pool %d (%s:%d) does not answer: %s", "Rozdělení: pool {0} ({1}:{2}) neodpovídá: {3}"],
        ["split: the session with pool %d ended: %s", "Rozdělení: spojení s poolem {0} skončilo: {1}"],
        ["API setting wallpaper unavailable", "Povel pro tapetu není k dispozici"],
        ["API wallpaper %s received: forwarded to mm_miner", "Tapeta {0} přijata, předána řízení Nana"],
        ["API wallpaper clear: forwarded to mm_miner", "Smazání tapety předáno řízení Nana"],
        ["wallpaper not cleared: mm_miner did not take the request", "Tapeta se nesmazala: řízení Nana žádost nepřevzalo"],
        ["wallpaper not saved: cannot create the staging folder (%s)", "Tapeta se neuložila: nejde vytvořit pomocnou složku ({0})"],
        ["wallpaper not saved: cannot open the staged file (%s)", "Tapeta se neuložila: nejde otevřít nahraný soubor ({0})"],
        ["wallpaper not saved: cannot write the staged file (%s)", "Tapeta se neuložila: nejde zapsat nahraný soubor ({0})"],
        ["wallpaper not shown: mm_miner did not take it", "Tapeta se nezobrazila: řízení Nana ji nepřevzalo"],
        ["wallpaper refused: checksum mismatch", "Tapeta odmítnuta: kontrolní součet nesouhlasí"],
        ["wallpaper reload request not sent to mm_miner", "Žádost o znovunačtení tapety se řízení Nana neodeslala"],
        ["wallpaper upload %u abandoned: no data for %u s", "Nahrávání tapety {0} zrušeno: {1} s nepřišla data"],
        ["BLE setup '%s' failed to start", "Nastavení přes Bluetooth „{0}“ se nespustilo"],
        ["Bluetooth name '%s'", "Jméno pro Bluetooth „{0}“"],
        ["Config write %s timeout (%d s) not set (%s); a stalled client can block config writes", "Zápis nastavení {0}: časový limit ({1} s) nejde nastavit ({2}); zaseknutý klient může zápisy blokovat"],
        ["Config write connection failed (%s); retrying", "Spojení pro zápis nastavení selhalo ({0}); zkouší se znovu"],
        ["Config write refused: incomplete request (%s)", "Zápis nastavení odmítnut: neúplný požadavek ({0})"],
        ["Config write refused: request from an incompatible build", "Zápis nastavení odmítnut: požadavek z neslučitelného sestavení"],
        ["Config write refused: unknown request type %u", "Zápis nastavení odmítnut: neznámý druh požadavku {0}"],
        ["Config write result not sent back (%s)", "Výsledek zápisu nastavení se neodeslal ({0})"],
        ["Config write service already running", "Služba pro zápis nastavení už běží"],
        ["Config write service unavailable this boot: thread start failed", "Služba pro zápis nastavení do restartu nefunguje: nejde spustit vlákno"],
        ["Config write service unavailable: cannot bind %s (%s)", "Služba pro zápis nastavení nefunguje: nejde navázat {0} ({1})"],
        ["Config write service unavailable: cannot lock %s (%s)", "Služba pro zápis nastavení nefunguje: nejde zamknout {0} ({1})"],
        ["Config write service unavailable: cannot open %s (%s)", "Služba pro zápis nastavení nefunguje: nejde otevřít {0} ({1})"],
        ["Config write service unavailable: cannot set permissions on %s (%s)", "Služba pro zápis nastavení nefunguje: nejde nastavit práva {0} ({1})"],
        ["Config write service unavailable: listen failed (%s)", "Služba pro zápis nastavení nefunguje: naslouchání selhalo ({0})"],
        ["Config write service unavailable: socket failed (%s)", "Služba pro zápis nastavení nefunguje: spojení nejde vytvořit ({0})"],
        ["Device activation not saved: writing the activation file failed", "Aktivace zařízení se neuložila: zápis selhal"],
        ["Hardware settings not saved: writing the settings failed", "Nastavení hardwaru se neuložilo: zápis selhal"],
        ["Old wallpaper %s not removed (%s)", "Stará tapeta {0} se nesmazala ({1})"],
        ["Wallpaper folder not readable (%s)", "Složku s tapetami nejde přečíst ({0})"],
        ["Wallpaper not published: cannot create the wallpaper folder (%s)", "Tapeta se nenastavila: nejde vytvořit složku ({0})"],
        ["Wallpaper not published: copying the uploaded image failed", "Tapeta se nenastavila: kopírování obrázku selhalo"],
        ["Wallpaper not published: renaming the new wallpaper failed (%s)", "Tapeta se nenastavila: přejmenování selhalo ({0})"],
        ["Wallpaper not published: the uploaded image is missing", "Tapeta se nenastavila: nahraný obrázek chybí"],
        ["Web password not saved: writing the settings failed", "Heslo k webu se neuložilo: zápis selhal"],
        ["config write refused: factory recovery in progress", "Zápis nastavení odmítnut: probíhá obnova továrního nastavení"],
        ["config write refused: settings store frozen", "Zápis nastavení odmítnut: nastavení je zamčené"],
        ["device activation saved", "Aktivace zařízení uložena"],
        ["hardware settings saved", "Nastavení hardwaru uloženo"],
        ["no web password in the settings — web login password not set", "V nastavení není heslo k webu – přihlašovací heslo není nastaveno"],
        ["pool settings saved", "Nastavení poolů uloženo"],
        ["pools read refused: the request names another pools file", "Čtení poolů odmítnuto: požadavek ukazuje na jiný soubor"],
        ["pools update refused: the request names another pools file", "Úprava poolů odmítnuta: požadavek ukazuje na jiný soubor"],
        ["wallpaper cleared", "Tapeta smazána"],
        ["wallpaper published", "Tapeta nastavena"],
        ["web password saved", "Heslo k webu uloženo"],
        ["%d child process(es) did not stop within %u ms — killing them", "{0} podřízených programů neskončilo do {1} ms – ukončují se natvrdo"],
        ["%d child process(es) still not gone after being killed", "{0} podřízených programů běží i po ukončení natvrdo"],
        ["Reboot in %u s ignored: an earlier reboot is already scheduled", "Restart za {0} s se ignoruje: už je naplánovaný dřívější"],
        ["Reboot not scheduled: thread start failed", "Restart se nenaplánoval: nejde spustit vlákno"],
        ["Reboot on request failed; request dropped", "Restart na přání selhal; žádost zrušena"],
        ["The later reboot request it superseded is dropped as well", "Pozdější žádost o restart, kterou nahradil, se ruší také"],
        ["control command %s (%s): %s", "Povel pro řízení Nana „{0}“ ({1}): {2}"],
        ["reboot requested by API, rebooting in %u s (reason code 0x%02x)", "Rozhraní žádá restart, proběhne za {0} s (kód důvodu 0x{1})"],
        ["LCD settings NOT persisted", "Nastavení displeje se NEULOŽILO"],
        ["Chip bin: %u", "Třída čipů: {0}"],
        ["Reading efuse data", "Čtou se tovární údaje čipů"],
        ["Renaming %s failed (%u records); %s not generated", "Přejmenování {0} selhalo ({1} záznamů); {2} se nevytvořil"],
        ["Writing %s failed (%u records); %s not generated", "Zápis {0} selhal ({1} záznamů); {2} se nevytvořil"],
        ["efuse record %u arrived with no scan in progress; efuse file not generated", "Údaj o čipu {0} přišel bez probíhajícího čtení; soubor se nevytvořil"],
        ["efuse record dropped: %d bytes, %d expected (asic_miner from another build?); efuse file not generated", "Údaj o čipu zahozen: {0} bajtů, čekalo se {1}; soubor se nevytvořil"],
        ["efuse record out of order (got %u, expected %u), a record was lost; efuse file not generated", "Údaje o čipech přišly mimo pořadí (přišel {0}, čekal se {1}), jeden se ztratil; soubor se nevytvořil"],
        ["efuse records not saved: cannot open the efuse file", "Údaje o čipech se neuložily: nejde otevřít soubor"],
        ["efuse sweep found no chips; efuse file not generated", "Čtení údajů o čipech nenašlo žádný čip; soubor se nevytvořil"],
        ["%s missing and not copied from the factory defaults", "{0} chybí a nezkopíroval se z továrních hodnot"],
        ["%s missing — copied from %s", "{0} chyběl – zkopírován z {1}"],
        ["%s unreadable — recreated from %s", "{0} nejde přečíst – vytvořen znovu z {1}"],
        ["%s: %d missing setting(s) set from the factory defaults", "{0}: {1} chybějících položek doplněno z továrních hodnot"],
        ["%s: missing settings not set from the factory defaults", "{0}: chybějící položky se nedoplnily"],
        ["Factory reset: could not restore %s", "Tovární nastavení: {0} se nepodařilo obnovit"],
        ["Factory reset: filter run time (%u min) not kept; it is reset to the default", "Tovární nastavení: doba provozu filtru ({0} min) se nezachovala"],
        ["Factory reset: reboot failed; settings not reloaded and not saved until the next reboot", "Tovární nastavení: restart selhal; nastavení se do dalšího restartu nenačítá ani neukládá"],
        ["Factory reset: reboot failed; settings reloaded, the device keeps running", "Tovární nastavení: restart selhal; nastavení znovu načteno, Nano běží dál"],
        ["Factory reset: restoring defaults failed; rebooting WITHOUT recording a boot reason", "Tovární nastavení: obnova selhala; restartuje se BEZ zápisu důvodu"],
        ["Factory reset: settings not saved", "Tovární nastavení: nastavení se neuložilo"],
        ["factory reset done", "Tovární nastavení obnoveno"],
        ["systemcfg.ini not readable — settings are not loaded or saved", "Soubor nastavení systému nejde přečíst – nastavení se nenačítá ani neukládá"],
        ["systemcfg.ini: %d missing setting(s) set from the factory defaults", "Nastavení systému: {0} chybějících položek doplněno z továrních hodnot"],
        ["systemcfg.ini: missing settings not set from the factory defaults", "Nastavení systému: chybějící položky se nedoplnily"],
        ["chip temperature available again — fan back to automatic control", "Teplota čipů je zase k dispozici – ventilátor zpět na automatiku"],
        ["fan controller available again — fan control resumed", "Ovladač ventilátoru je zase k dispozici – řízení pokračuje"],
        ["fan controller still unavailable — retrying every 60 s", "Ovladač ventilátoru stále nedostupný – zkouší se každých 60 s"],
        ["fan target %u degC for mode %u (%s)", "Ventilátor: cílová teplota {0} °C v režimu {1} ({2})"],
        ["fan target stays at %u degC (set by API) in mode %u", "Ventilátor: cíl zůstává {0} °C (nastaven přes rozhraní) v režimu {1}"],
        ["no usable chip temperature for over %u s — fan set to full speed for safety (chips reporting %s, average %d degC)", "{0} s není použitelná teplota čipů – ventilátor z bezpečnosti na plno (čipy hlásí {1}, průměr {2} °C)"],
        ["LED effects unavailable: thread start failed, the strip keeps its current color", "Světelné efekty nefungují: nejde spustit vlákno, pásek drží barvu"],
        ["LED mode set to %s", "Režim světla: {0}"],
        ["LED set: effect %u, color #%06X, brightness %u, color temperature %u", "Světlo: efekt {0}, barva #{1}, jas {2}, teplota barvy {3}"],
        ["LED setting [%s] %s = \"%s\" is not a valid number; keeping %u", "Světlo: [{0}] {1} = „{2}“ není číslo; zůstává {3}"],
        ["LED setting \"%s\" refused: the LED is in dark mode", "Nastavení světla „{0}“ odmítnuto: světlo je v režimu tma"],
        ["LED settings reloaded: %s mode, effect %u, color #%06X", "Nastavení světla načteno: režim {0}, efekt {1}, barva #{2}"],
        ["LED strip update failed; retrying", "Světelný pásek se nepodařilo překreslit; zkouší se znovu"],
        ["Night lamp off", "Noční lampička vypnuta"],
        ["Night lamp on for %u s", "Noční lampička zapnuta na {0} s"],
        ["light-strip settings NOT persisted; they are lost on reboot", "Nastavení světla se NEULOŽILO; po restartu se ztratí"],
        ["%s exceeds %u MB and can be neither rotated nor truncated", "{0} přerostl {1} MB a nejde otočit ani zkrátit"],
        ["%s not rotated: copy to .1 failed, log kept", "{0} se neotočil: kopie selhala, log zůstává"],
        ["%s rotated in-run (over %u MB, previous content kept in .1)", "{0} otočen za běhu (přes {1} MB, starý obsah je v .1)"],
        ["%s truncated without rotation: copy to .1 failed and the log exceeded %u MB, its contents are lost", "{0} zkrácen bez zálohy: kopie selhala a log přerostl {1} MB, obsah je ztracen"],
        ["%s (pid %d) could not be started (program missing or not executable); retrying in %u s", "{0} (pid {1}) se nepodařilo spustit (chybí nebo nejde spustit); další pokus za {2} s"],
        ["%s (pid %d) exited with code %d; restarting in %u s", "{0} (pid {1}) skončil s kódem {2}; restart za {3} s"],
        ["%s (pid %d) was killed by signal %d; restarting in %u s", "{0} (pid {1}) ukončil signál {2}; restart za {3} s"],
        ["%s stopped responding for %u s — killing and restarting it", "{0} {1} s neodpovídá – ukončuje se a spouští znovu"],
        ["HASH FAULT: %s (pid %d) could not be started after %u retries — mining stopped, hashboard power off", "CHYBA TĚŽBY: {0} (pid {1}) se nespustil ani po {2} pokusech – těžba zastavena, napájení desky vypnuto"],
        ["HASH FAULT: %s exited before its chips came up — mining stopped, hashboard power off", "CHYBA TĚŽBY: {0} skončil dřív, než čipy naběhly – těžba zastavena, napájení desky vypnuto"],
        ["Mac %.2s:%.2s:%.2s:%.2s:%.2s:%.2s", "Síťová adresa MAC {0}:{1}:{2}:{3}:{4}:{5}"],
        ["WDT thread could not start — WDT released (timeout %d s) and NOT supervising this boot", "Hlídací obvod (watchdog) se nespustil (limit {0} s) a tento běh nehlídá"],
        ["[BOOT] Bootby:0x%02X.0x%08X (%s)", "[START] Nabootováno: 0x{0}.0x{1} ({2})"],
        ["board model mismatch: boot environment says HW='%s' SW='%s', this firmware is for HW='%s' SW='%s'", "Model desky nesouhlasí: v zavaděči HW=„{0}“ SW=„{1}“, tento firmware je pro HW=„{2}“ SW=„{3}“"],
        ["board model not checked: HW/SW not readable from the boot environment (HW='%s' SW='%s')", "Model desky se neověřil: v zavaděči nejde přečíst HW/SW (HW=„{0}“ SW=„{1}“)"],
        ["configuration service failed to start — mm_miner exits", "Služba nastavení se nespustila – řízení Nana končí"],
        ["control channel not open — API settings and device commands will not take effect", "Řídicí spojení není otevřené – nastavení a povely se neprovedou"],
        ["hashboard power-on failed at startup (%s, code %d) — %s", "Napájení desky se při startu nepodařilo zapnout ({0}, kód {1}) – {2}"],
        ["mm_miner %s", "Řízení Nana startuje, verze {0}"],
        ["settings NOT persisted; they are lost on reboot", "Nastavení se NEULOŽILO; po restartu se ztratí"],
        ["Device ID (DNA): %s", "Číslo zařízení (DNA): {0}"],
        ["Device ID not readable (open dna device error)", "Číslo zařízení nejde přečíst (nejde otevřít)"],
        ["Device ID not readable (read dna error)", "Číslo zařízení nejde přečíst (chyba čtení)"],
        ["Device name taken from the %s MAC address (device ID unreadable)", "Jméno zařízení vzato z adresy MAC ({0}), číslo zařízení nejde přečíst"],
        ["IP %s", "IP adresa: {0}"],
        ["Wired port %s was down; brought it up", "Síťový port {0} byl vypnutý; zapnut"],
        ["OTA: %s is not on tmpfs; after one successful upgrade every later upload is refused", "Aktualizace: {0} není v paměti; po jednom úspěšném nahrání se další odmítají"],
        ["OTA: %s is not set in the U-Boot env; package refused", "Aktualizace: {0} není nastaveno v zavaděči; balík odmítnut"],
        ["OTA: '%s' is unset; bin '%s' refused", "Aktualizace: „{0}“ není nastaveno; soubor „{1}“ odmítnut"],
        ["OTA: '%s' is unset; package refused", "Aktualizace: „{0}“ není nastaveno; balík odmítnut"],
        ["OTA: '%s' written, %lld bytes", "Aktualizace: „{0}“ zapsáno, {1} bajtů"],
        ["OTA: MTD partitions unreadable; package refused", "Aktualizace: oddíly paměti nejde přečíst; balík odmítnut"],
        ["OTA: UBI state unreadable under %s; package refused", "Aktualizace: stav paměti v {0} nejde přečíst; balík odmítnut"],
        ["OTA: bin '%s' is %d bytes, only %lld bytes of RAM available to stage it; bin refused", "Aktualizace: soubor „{0}“ má {1} bajtů, v paměti je jen {2}; odmítnut"],
        ["OTA: bin '%s' is not a partition name", "Aktualizace: „{0}“ není název oddílu"],
        ["OTA: bin ended with no partition open", "Aktualizace: soubor skončil bez otevřeného oddílu"],
        ["OTA: cannot create %s: %s", "Aktualizace: nejde vytvořit {0}: {1}"],
        ["OTA: cannot create the memory stage for '%s': %s", "Aktualizace: nejde připravit „{0}“ v paměti: {1}"],
        ["OTA: cannot listen on %s: %s", "Aktualizace: nejde naslouchat na {0}: {1}"],
        ["OTA: cannot stage %zu bytes of '%s' in RAM", "Aktualizace: {0} bajtů „{1}“ se nevejde do paměti"],
        ["OTA: env store failed (%d), slot switch NOT committed for %s; the running image still boots, re-run the upgrade", "Aktualizace: zápis do zavaděče selhal ({0}), přepnutí na {1} NEPOTVRZENO; běží dál starý firmware, nahrajte znovu"],
        ["OTA: erasing '%s' failed", "Aktualizace: mazání „{0}“ selhalo"],
        ["OTA: firmware upgrade unavailable this boot: thread start failed", "Aktualizace firmwaru do restartu nefunguje: nejde spustit vlákno"],
        ["OTA: more than %d slot switches in one package", "Aktualizace: balík má víc než {0} přepnutí"],
        ["OTA: package %s '%s' does not match this board's '%s'", "Aktualizace: balík {0} „{1}“ nepatří na tuto desku „{2}“"],
        ["OTA: partition '%s' (mtd%d) is attached to UBI; package refused", "Aktualizace: oddíl „{0}“ (mtd{1}) je používán; balík odmítnut"],
        ["OTA: partition '%s' has no usable size; bin refused", "Aktualizace: oddíl „{0}“ nemá použitelnou velikost; odmítnuto"],
        ["OTA: partition '%s' is %lld bytes, the package declares %d; package refused", "Aktualizace: oddíl „{0}“ má {1} bajtů, balík čeká {2}; odmítnut"],
        ["OTA: partition '%s' not found; bin refused", "Aktualizace: oddíl „{0}“ nenalezen; soubor odmítnut"],
        ["OTA: partition '%s' not found; package refused", "Aktualizace: oddíl „{0}“ nenalezen; balík odmítnut"],
        ["OTA: service unavailable this boot", "Služba aktualizace do restartu nefunguje"],
        ["OTA: service unavailable this boot: out of memory", "Služba aktualizace do restartu nefunguje: málo paměti"],
        ["OTA: slot switch committed: %s", "Aktualizace: přepnuto na nový firmware: {0}"],
        ["OTA: status reply not delivered: %s", "Aktualizace: odpověď o stavu se neodeslala: {0}"],
        ["OTA: upgrade failed (%d), nothing switched", "Aktualizace selhala ({0}), nic se nepřepnulo"],
        ["OTA: upgrade succeeded", "Aktualizace proběhla úspěšně"],
        ["OTA: upload ended incomplete at %d%%, nothing switched", "Aktualizace: nahrávání skončilo na {0} %, nic se nepřepnulo"],
        ["OTA: upload refused, an upgrade already succeeded and waits for its reboot", "Aktualizace odmítnuta: jedna už proběhla a čeká na restart"],
        ["OTA: writing '%s' failed at offset %lld", "Aktualizace: zápis „{0}“ selhal na pozici {1}"],
        ["OTA: writing the last page of '%s' failed", "Aktualizace: zápis poslední stránky „{0}“ selhal"],
        ["hashboard %d serial number could not be read", "Sériové číslo desky {0} nejde přečíst"],
        ["hashboard serial numbers could not be read — left blank", "Sériová čísla desek nejde přečíst – zůstávají prázdná"],
        ["no new job > 6 min, %s ip", "Přes 6 minut nepřišla nová práce, IP {0}"],
        ["POWER FAULT: output power %d W above the %d W limit for %d checks in a row — mining stopped, hashboard power off", "PORUCHA NAPÁJENÍ: příkon {0} W nad mezí {1} W {2}× po sobě – těžba zastavena, napájení desky vypnuto"],
        ["POWER FAULT: power supply output %d below the %d minimum for %d checks in a row (output power %d W, 12 V reading %d) — mining stopped, hashboard power off", "PORUCHA NAPÁJENÍ: výstup zdroje {0} pod minimem {1} {2}× po sobě (příkon {3} W, 12 V čte {4}) – těžba zastavena, napájení desky vypnuto"],
        ["hashboard power on (volt %u)", "Napájení desky s čipy zapnuto (napětí {0})"],
        ["hashboard power-on refused — reboot in progress", "Zapnutí napájení desky odmítnuto – probíhá restart"],
        ["power adapter allows only %u W — running mode %u as mode %u (the selection is kept)", "Zdroj dovolí jen {0} W – režim {1} běží jako režim {2} (volba zůstává)"],
        ["power supply output could not be read for %d checks in a row", "Výstup zdroje nejde přečíst {0}× po sobě"],
        ["work mode %u could not be saved", "Režim výkonu {0} se nepodařilo uložit"],
        ["work mode %u refused: factory recovery in progress", "Režim {0} odmítnut: probíhá obnova továrního nastavení"],
        ["work mode %u refused: mode %u has not finished aging", "Režim {0} odmítnut: režim {1} ještě nedokončil stárnutí čipů"],
        ["work mode button ignored: only mode %u is allowed", "Tlačítko režimu ignorováno: povolen je jen režim {0}"],
        ["AGING FAILED: no usable frequency found — mining stopped, hashboard power off", "STÁRNUTÍ ČIPŮ SELHALO: nenašla se použitelná frekvence – těžba zastavena, napájení desky vypnuto"],
        ["API soft-%s ignored — over-temperature cool-down in progress", "Povel soft-{0} přes rozhraní ignorován – probíhá chlazení po přehřátí"],
        ["API soft-on refused — mining stopped by %s; a soft-off then soft-on releases it", "Zapnutí těžby přes rozhraní odmítnuto – těžbu zastavilo: {0}; uvolní ho vypnutí a zapnutí"],
        ["API soft-on refused — over-temperature cool-down in progress", "Zapnutí těžby přes rozhraní odmítnuto – probíhá chlazení po přehřátí"],
        ["FAN FAULT: fan mask 0x%x read below %d RPM on %d samples in a row at %d%% duty — mining stopped, hashboard power off", "PORUCHA VENTILÁTORU: ventilátor 0x{0} pod {1} ot./min {2}× po sobě při {3} % – těžba zastavena, napájení desky vypnuto"],
        ["OVER HOT: chips above %d C%s — mining stopped for %u s to cool down", "PŘEHŘÁTÍ: čipy nad {0} °C{1} – těžba zastavena na {2} s, aby se zchladily"],
        ["POWER FAULT: hashboard power-on failed (%s, code %d) — mining stays stopped", "PORUCHA NAPÁJENÍ: desku se nepodařilo zapnout ({0}, kód {1}) – těžba zůstává zastavená"],
        ["all %d chips report a temperature again", "Všech {0} čipů zase hlásí teplotu"],
        ["chips reporting — fan back to automatic control", "Čipy hlásí teplotu – ventilátor zpět na automatiku"],
        ["cool-down finished — mining restarts", "Chlazení dokončeno – těžba se restartuje"],
        ["cool-down finished — mining stays stopped because a fault is still latched", "Chlazení dokončeno – těžba zůstává zastavená kvůli trvající poruše"],
        ["cool-down finished — mining stays stopped because of the API soft-off", "Chlazení dokončeno – těžba zůstává zastavená kvůli vypnutí přes rozhraní"],
        ["hashboards starting — fan held at %d%% until the chips report", "Desky s čipy startují – ventilátor drží {0} %, než se čipy ozvou"],
        ["mining restarted (soft-on, reason: %s)", "Těžba znovu spuštěna (zapnutí, důvod: {0})"],
        ["mining stopped (soft-off, reason: %s)", "Těžba zastavena (vypnutí, důvod: {0})"],
        ["only %d of %d chips report a temperature (%d silent) — the over-temperature check uses the chips that report", "Teplotu hlásí jen {0} z {1} čipů ({2} mlčí) – ochrana proti přehřátí používá ty, které hlásí"],
        ["reboot failed — mining stays stopped", "Restart selhal – těžba zůstává zastavená"],
        ["scheduled %s %s (time %lld)", "Naplánováno {0} {1} (čas {2})"],
        ["scheduled %s rejected: time %lld is before now (%lld)", "Plán {0} odmítnut: čas {1} je v minulosti (teď {2})"],
        ["scheduled %s rejected: valid %u is not 0 or 1", "Plán {0} odmítnut: platnost {1} není 0 ani 1"],
        ["scheduled soft-%s due — applying now", "Nastal čas naplánovaného soft-{0} – provádí se"],
        ["scheduled soft-on skipped — over-temperature cool-down in progress", "Naplánované zapnutí přeskočeno – probíhá chlazení po přehřátí"],
        ["soft-%s requested by API, applying now", "Rozhraní žádá soft-{0}, provádí se"],
        ["soft-off by API recorded — mining stays stopped after the over-temperature cool-down", "Vypnutí přes rozhraní zaznamenáno – těžba zůstane zastavená i po chlazení"],
        ["soft-off by API — mining stopped, hashboard power off; pool connection and API stay up", "Těžba vypnuta přes rozhraní – napájení desky vypnuto; pool a web běží dál"],
        ["soft-on by API — mining %s", "Těžba zapnuta přes rozhraní – {0}"],
        ["%s (pid %d) did not stop within %u s — killing it", "{0} (pid {1}) neskončil do {2} s – ukončuje se natvrdo"],
        ["%s (pid %d) still not gone after being killed", "{0} (pid {1}) běží i po ukončení natvrdo"],
        ["%s could not be started — retrying in %u s", "{0} se nepodařilo spustit – další pokus za {1} s"],
        ["%s not started — reboot in progress", "{0} se nespustil – probíhá restart"],
        ["could not start %s (fork failed)", "{0} se nepodařilo spustit (systém nevytvořil proces)"],
        ["shutting down — stopping child processes and hashboard power", "Vypíná se – zastavují se programy a napájení desky"],
        ["start-up wait over — starting %s", "Čekání po startu skončilo – spouští se {0}"],
        ["started %s (pid %d)", "Spuštěn {0} (pid {1})"],
        ["waiting %u s after start-up before starting %s", "Po startu se čeká {0} s, pak se spustí {1}"],
        ["[BOOT] Reboot reason 0x%02X sub 0x%08X, %s", "[START] Důvod restartu 0x{0}, podrobnost 0x{1}, {2}"],
        ["firmware update done — rebooting into the new image in %u s", "Aktualizace firmwaru hotova – restart do nového za {0} s"],
        ["power off failed — mining stays stopped", "Vypnutí selhalo – těžba zůstává zastavená"],
        ["power off failed: %s", "Vypnutí selhalo: {0}"],
        ["powering off", "Nano se vypíná"],
        ["reboot failed — the new firmware starts at the next power cycle", "Restart selhal – nový firmware naběhne po příštím zapnutí"],
        ["reboot failed: %s", "Restart selhal: {0}"],
        ["reboot reason could not be saved", "Důvod restartu se nepodařilo uložit"],
        ["asic_miner status message of wrong size (%d of %d bytes) ignored — are all miner programs from the same build?", "Hlášení programu čipů má špatnou velikost ({0} z {1} bajtů), ignorováno – jsou programy ze stejného sestavení?"],
        ["asic_miner status messages accepted again", "Hlášení programu čipů zase chodí"],
        ["core_miner status message of wrong size (%d of %d bytes) ignored — are all miner programs from the same build?", "Hlášení těžebního programu má špatnou velikost ({0} z {1} bajtů), ignorováno – jsou programy ze stejného sestavení?"],
        ["core_miner status messages accepted again", "Hlášení těžebního programu zase chodí"],
        ["hashboard %d inlet temperature not readable (outlet %d degC)", "Deska {0}: teplotu na vstupu nejde přečíst (výstup {1} °C)"],
        ["hashboard %d temperature not readable", "Deska {0}: teplotu nejde přečíst"],
        ["hashboard %d temperature readable again", "Deska {0}: teplota jde zase přečíst"],
        ["settz %s applied but NOT persisted", "Časové pásmo {0} použito, ale NEULOŽENO"],
        ["settz %s: \"%s\" — timezone unchanged", "Časové pásmo {0}: „{1}“ – pásmo se nemění"],
        ["timezone %s: \"%s\" — staying on the image default", "Časové pásmo {0}: „{1}“ – zůstává výchozí"],
        ["timezone -> %s (%s)", "Časové pásmo nastaveno na {0} ({1})"],
        ["timezone restored -> %s (%s)", "Časové pásmo obnoveno na {0} ({1})"],
        ["LCD setting [lcd] %s = \"%s\" is not a valid number; keeping the default", "Displej: [lcd] {0} = „{1}“ není číslo; zůstává výchozí"],
        ["Button event %d: no action", "Tlačítko, událost {0}: nic nedělá"],
        ["Button press %d ignored: too many presses queued", "Stisk tlačítka {0} ignorován: příliš mnoho stisků po sobě"],
        ["Buttons unavailable: decode thread start failed", "Tlačítka nefungují: nejde spustit vlákno"],
        ["Buttons unavailable: input start failed", "Tlačítka nefungují: vstup se nespustil"],
        ["Screen unavailable: UI thread start failed", "Displej nefunguje: nejde spustit vlákno"],
        ["TP1 button held: factory recovery", "Tlačítko TP1 podrženo: obnova továrního nastavení"],
        ["TP1 button: starting provisioning", "Tlačítko TP1: spouští se párování"],
        ["TP2 button double click: switching to work mode %d", "Tlačítko TP2 dvakrát: přepíná na režim {0}"],
        ["TP2 button double click: work mode unchanged", "Tlačítko TP2 dvakrát: režim se nemění"],
        ["TP2 button held: shutting down", "Tlačítko TP2 podrženo: vypíná se"],
        ["TP2 button: LED woken", "Tlačítko TP2: světlo probuzeno"],
        ["TP2 button: next screen", "Tlačítko TP2: další obrazovka"],
        ["V/F ctrl did not start (thread creation failed)", "Řízení napětí a frekvence se nespustilo (nejde vytvořit vlákno)"],
        ["aging %u: %.2f TH/s, %d W, pe %.2f J/TH, %u MHz, volt %d, t %d C", "Stárnutí čipů {0}: {1} TH/s, {2} W, {3} J/TH, {4} MHz, napětí {5}, {6} °C"],
        ["aging best frequency %u MHz could not be applied — chips stay at %u MHz", "Nejlepší frekvenci ze stárnutí {0} MHz nejde nastavit – čipy zůstávají na {1} MHz"],
        ["aging best hash: %u MHz, volt %d, %d GH/s, %d W, pe %.2f J/TH, t %d C", "Stárnutí – nejvíc výkonu: {0} MHz, napětí {1}, {2} GH/s, {3} W, {4} J/TH, {5} °C"],
        ["aging best pe: %u MHz, volt %d, %d GH/s, %d W, pe %.2f J/TH, t %d C", "Stárnutí – nejúspornější: {0} MHz, napětí {1}, {2} GH/s, {3} W, {4} J/TH, {5} °C"],
        ["aging best point: %u MHz, volt %d%s", "Stárnutí – nejlepší bod: {0} MHz, napětí {1}{2}"],
        ["aging finished but the result could not be saved", "Stárnutí čipů skončilo, ale výsledek se neuložil"],
        ["aging mode %u finished — result saved (%s)", "Stárnutí v režimu {0} skončilo – výsledek uložen ({1})"],
        ["aging mode %u started [%u %u] MHz", "Stárnutí v režimu {0} začíná [{1} {2}] MHz"],
        ["aging stopped: %u MHz is above the %u MHz limit — back to the work frequency", "Stárnutí zastaveno: {0} MHz je nad mezí {1} MHz – zpět na pracovní frekvenci"],
        ["cali M:%u L:%d %s", "Kalibrace M:{0} L:{1} {2}"],
        ["power regulation for mode %u: %u W, volt %u", "Regulace příkonu v režimu {0}: {1} W, napětí {2}"],
        ["volt %u outside [%u %u] using %u", "Napětí {0} mimo rozsah [{1} {2}], použije se {3}"],
        ["volt %u->%d (%u W, tgt %u W)", "Napětí {0} → {1} ({2} W, cíl {3} W)"],
        ["volt could not be read at start", "Napětí se na začátku nepodařilo přečíst"],
        ["work mode %u reached %u MHz", "Režim {0}: dosaženo {1} MHz"],
        ["work mode %u: need %u->%u MHz, volt %u", "Režim {0}: ladí {1} → {2} MHz, napětí {3}"],
        ["work mode %u: tgt %u MHz, volt %u", "Režim {0}: cíl {1} MHz, napětí {2}"],
        ["%s spawned %u times without a live report — no more start-up grace; the WDT now allows %u s of silence instead of %u s", "{0} se spustil {1}× bez hlášení o životě – hlídací obvod teď dovolí {2} s ticha místo {3} s"],
        ["WDT hardware deadline %u ms is longer than the %u ms supervision limit", "Lhůta hlídacího obvodu {0} ms je delší než limit dohledu {1} ms"],
        ["WDT: V/F control has not run for %u s", "Hlídací obvod: řízení napětí a frekvence {0} s neběželo"],
        ["WDT: no recent report from %s", "Hlídací obvod: {0} se neozývá"],
        ["WDT timeout from %s; rebooting (0x%08x of 0x%08x)", "Hlídací obvod: {0} neodpovídá včas; restart (0x{1} z 0x{2})"],
        ["board %u asic %u: set PLL freq %u/%u/%u/%u", "Deska {0}, čip {1}: nastavena frekvence {2}/{3}/{4}/{5} MHz"],
        ["board %u: chip efuse not ready after 5 ms (control 0x%08x); bin grade unavailable", "Deska {0}: tovární údaje čipu nebyly do 5 ms připravené (0x{1}); třída čipu není známa"],
        ["board %u: chip efuse read failed; bin grade unavailable", "Deska {0}: tovární údaje čipu nejde přečíst"],
        ["board %u: chip temperature sensor read timed out", "Deska {0}: čidlo teploty čipu neodpovědělo včas"],
        ["board %u: chip voltage sensor read timed out", "Deska {0}: čidlo napětí čipu neodpovědělo včas"],
        ["board %d asic %d: %s did not lock (lock count 0x%08x, expected 0x%08x)", "Deska {0}, čip {1}: {2} se nezasynchronizoval (počet 0x{3}, čekalo se 0x{4})"],
        ["board %d asic %d: 0x%x read %d word, except %d word", "Deska {0}, čip {1}: registr 0x{2} přečetl {3} slov místo {4}"],
        ["board %d asic %d: chip link read of register 0x%x failed (%d)", "Deska {0}, čip {1}: čtení registru 0x{2} selhalo ({3})"],
        ["board %d asic %d: corrupted reply data for register 0x%x (CRC received 0x%02x, expected 0x%02x)", "Deska {0}, čip {1}: poškozená odpověď z registru 0x{2} (součet 0x{3}, čekal se 0x{4})"],
        ["board %d asic %d: corrupted reply header for register 0x%x (CRC received 0x%02x, expected 0x%02x)", "Deska {0}, čip {1}: poškozená hlavička odpovědi z registru 0x{2} (součet 0x{3}, čekal se 0x{4})"],
        ["board %d asic %d: no reply to register 0x%x read (%s, %d bytes received)", "Deska {0}, čip {1}: bez odpovědi na čtení registru 0x{2} ({3}, přišlo {4} bajtů)"],
        ["board %d asic %d: register 0x%x read timed out after %d ms (%d bytes received)", "Deska {0}, čip {1}: čtení registru 0x{2} nestihlo {3} ms (přišlo {4} bajtů)"],
        ["board %d asic %d: reply for register 0x%x has %d words, expected at most %d", "Deska {0}, čip {1}: odpověď z registru 0x{2} má {3} slov, čekalo se nejvýš {4}"],
        ["board %d asic %d: reply for register 0x%x too long (%d bytes, limit %d)", "Deska {0}, čip {1}: odpověď z registru 0x{2} je moc dlouhá ({3} bajtů, mez {4})"],
        ["board %d asic %u: nonce read failed", "Deska {0}, čip {1}: výsledek nejde přečíst"],
        ["board %d asic %u: nonce reply has an unexpected length (%u words)", "Deska {0}, čip {1}: výsledek má nečekanou délku ({2} slov)"],
        ["board %d: chip link framing in sync again after %u resyncs (%u warning lines suppressed)", "Deska {0}: linka k čipům je zase v pořádku po {1} srovnáních ({2} varování vynecháno)"],
        ["board %d: chip link out of sync, skipped %d stray bytes (first 0x%02x)", "Deska {0}: linka k čipům se rozhodila, přeskočeno {1} bajtů (první 0x{2})"],
        ["board %d: chips answering again after %u silent reads (%u error lines suppressed)", "Deska {0}: čipy zase odpovídají po {1} tichých čteních ({2} chyb vynecháno)"],
        ["board %d: nonce version mask 0x%08x matches none of the active masks 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x; counted against mask 0", "Deska {0}: maska verze 0x{1} neodpovídá žádné platné (0x{2} 0x{3} 0x{4} 0x{5} 0x{6} 0x{7} 0x{8} 0x{9}); počítá se jako maska 0"],
        ["board %d: nonce version masks match again (%u mismatch lines suppressed)", "Deska {0}: masky verze zase sedí ({1} hlášek vynecháno)"],
        ["board %d: reply came from asic %u, expected asic %u", "Deska {0}: odpověděl čip {1}, čekal se čip {2}"],
        ["board %d: reply for register 0x%08x, expected 0x%08x", "Deska {0}: odpověď z registru 0x{1}, čekal se 0x{2}"],
        ["board %d: reply marked as a write (0x%02x), expected a read reply", "Deska {0}: odpověď označená jako zápis (0x{1}), čekalo se čtení"],
        ["board %u: cannot open chip link %s: %s", "Deska {0}: nejde otevřít linku k čipům {1}: {2}"],
        ["board %u: cannot set chip link to %u baud", "Deska {0}: linku k čipům nejde nastavit na {1} Bd"],
        ["board %u: chip link %s opened at %u baud", "Deska {0}: linka k čipům {1} otevřena rychlostí {2} Bd"],
        ["board %u: chip link not open, %u bytes not sent", "Deska {0}: linka k čipům není otevřená, {1} bajtů neodesláno"],
        ["board %u: chip link write failed after %u of %u bytes: %s", "Deska {0}: zápis na linku k čipům selhal po {1} z {2} bajtů: {3}"],
        ["chip link write of %u words refused: more than the transmit buffer holds (%u)", "Zápis {0} slov k čipům odmítnut: víc, než se vejde do zásobníku ({1})"],
        ["Buzzer not found; sounds disabled", "Bzučák nenalezen; zvuky vypnuty"],
        ["Buzzer: sound command could not be sent", "Bzučák: zvuk se nepodařilo poslat"],
        ["Buttons: input device %s disappeared", "Tlačítka: vstupní zařízení {0} zmizelo"],
        ["EEPROM: bus could not be opened", "Paměť EEPROM: sběrnici nejde otevřít"],
        ["EEPROM: bus not open", "Paměť EEPROM: sběrnice není otevřená"],
        ["EEPROM: read failed", "Paměť EEPROM: čtení selhalo"],
        ["Fan %d: speed control PWM%u (chip %d channel %d) unavailable", "Ventilátor {0}: řízení otáček PWM{1} (čip {2}, kanál {3}) není k dispozici"],
        ["Fans: %d/%d pwm channel(s) stop", "Ventilátory: {0}/{1} kanálů zastaveno"],
        ["Hashboard controller bus unavailable; inlet/outlet temperatures will read as missing (%d)", "Řadič desky s čipy nedostupný; teploty vstupu a výstupu budou chybět ({0})"],
        ["Hashboards: controller started on %d board(s)", "Řadič desek s čipy spuštěn ({0} desek)"],
        ["mtd%d: %zu bytes at 0x%llx do not fit %lld bytes", "Paměť mtd{0}: {1} bajtů na 0x{2} se nevejde do {3} bajtů"],
        ["mtd%d: block at 0x%llx failed and is marked bad", "Paměť mtd{0}: blok na 0x{1} selhal, označen jako vadný"],
        ["mtd%d: cannot check a block for damage at 0x%llx: %s", "Paměť mtd{0}: blok na 0x{1} nejde zkontrolovat: {2}"],
        ["mtd%d: cannot mark the block at 0x%llx bad: %s", "Paměť mtd{0}: blok na 0x{1} nejde označit jako vadný: {2}"],
        ["mtd%d: cannot open for writing: %s", "Paměť mtd{0}: nejde otevřít pro zápis: {1}"],
        ["mtd%d: cannot unlock block at 0x%x", "Paměť mtd{0}: blok na 0x{1} nejde odemknout"],
        ["mtd%d: erase at 0x%llx failed: %s", "Paměť mtd{0}: mazání na 0x{1} selhalo: {2}"],
        ["mtd%d: no geometry, '%s' ignored", "Paměť mtd{0}: neznámé rozměry, „{1}“ ignorováno"],
        ["mtd%d: too many damaged blocks, the image does not fit", "Paměť mtd{0}: příliš mnoho vadných bloků, obraz se nevejde"],
        ["mtd%d: write abandoned, %u buffered bytes dropped", "Paměť mtd{0}: zápis přerušen, {1} bajtů zahozeno"],
        ["mtd%d: write at 0x%llx failed: %s", "Paměť mtd{0}: zápis na 0x{1} selhal: {2}"],
        ["mtd: cannot open %s: %s", "Paměť: nejde otevřít {0}: {1}"],
        ["Network %s: WiFi not connected after %u s", "Síť {0}: Wi-Fi nepřipojena ani po {1} s"],
        ["Network %s: no cable link after %u s", "Síť {0}: kabel nenavázal spojení ani po {1} s"],
        ["%s: renewing its IP address and switching DNS back to it", "{0}: obnovuje IP adresu a vrací na ni DNS"],
        ["DNS switched back to %s static server %s", "DNS přepnuto zpět na pevný server {0}: {1}"],
        ["Wired network %s: link down, IP address released", "Drátová síť {0}: spojení spadlo, IP adresa uvolněna"],
        ["Wired network %s: link up, requesting an IP address", "Drátová síť {0}: spojení navázáno, žádá o IP adresu"],
        ["Power input: %u mV, %u mA (%u W), %u W (before PD connected)", "Zdroj před PD: {0} mV, {1} mA ({2} W), k dispozici {3} W"],
        ["Power: PD adapter provides %u W (%u mA at %u mV)", "USB-C zdroj nabízí {0} W ({1} mA při {2} mV)"],
        ["Power: PD config failed; continuing", "Domluva se zdrojem (PD) selhala; pokračuje se"],
        ["Power: PD voltage request failed", "Zdroj odmítl požadované napětí"],
        ["Power: adapter offers no usable voltage", "Zdroj nenabízí žádné použitelné napětí"],
        ["Power: cannot open the PD bus %s", "Nejde otevřít linku ke zdroji {0}"],
        ["Power: cannot write %s", "Nejde zapsat {0}"],
        ["Power: could not set hashboard voltage %u; powering on anyway", "Napětí čipů {0} nejde nastavit; zapíná se i tak"],
        ["Power: could not set hashboard voltage to minimum (%d)", "Napětí čipů nejde nastavit na minimum ({0})"],
        ["Power: hashboard power-off failed (GPIO %d); the hashboard may still be powered", "Napájení desky nejde vypnout (GPIO {0}); deska může být dál pod proudem"],
        ["Power: hashboard power-on failed (GPIO %d); powering off again", "Napájení desky se nezapnulo (GPIO {0}); vypíná se"],
        ["Power: input %u mV is under the 18 V minimum", "Napětí zdroje {0} mV je pod minimem 18 V"],
        ["Power: input meter (INA226) did not accept its configuration", "Měřič příkonu (INA226) nepřijal nastavení"],
        ["Power: input meter configuration failed; readings may be wrong", "Měřič příkonu se nepodařilo nastavit; údaje mohou být špatně"],
        ["Power: input voltage unreadable after PD negotiation", "Po domluvě se zdrojem nejde přečíst napětí"],
        ["Power: requested hashboard voltage %u outside %u..%u; using %u", "Požadované napětí čipů {0} mimo {1}–{2}; použije se {3}"],
        ["Power: supply without PD at %u mV, budget %u W (Low mode until the supply test)", "Zdroj bez PD, {0} mV, rozpočet {1} W (jen Úsporný, než proběhne zkouška zdroje)"],
        ["Power: waiting for the adapter capabilities", "Čeká se na nabídku zdroje"],
        ["Fan %d: speed sensor %s unavailable: %s", "Ventilátor {0}: čidlo otáček {1} není k dispozici: {2}"],
        ["ubootenv: cannot load the variable list (%d)", "Zavaděč: nejde načíst seznam proměnných ({0})"],
        ["ubootenv: cannot read %s", "Zavaděč: nejde přečíst {0}"],
        ["ubootenv: libubootenv initialisation failed", "Zavaděč: knihovna se nespustila"],
        ["ubootenv: stored environment blank and %s unavailable (%d)", "Zavaděč: uložené nastavení je prázdné a {0} není k dispozici ({1})"],
        ["ubootenv: stored environment unreadable (%d), refusing to replace it", "Zavaděč: uložené nastavení nejde přečíst ({0}), nepřepisuje se"],
        ["ubootenv: storing the environment failed (%d)", "Zavaděč: uložení nastavení selhalo ({0})"],
        ["WDT set %d s, actual is %d s", "Hlídací obvod nastaven na {0} s, skutečně {1} s"],
        ["WDT started (requested %d s) but its timeout could not be read back; feeding every %d ms", "Hlídací obvod spuštěn (chtěno {0} s), lhůtu nejde přečíst; obnovuje se každých {1} ms"],
        ["WDT: cannot open %s; running without a hardware WDT", "Hlídací obvod: nejde otevřít {0}; běží se bez něj"],
        ["WDT: driver refused a %d s timeout; keeping the hardware default, so the timings below are the driver's", "Hlídací obvod: ovladač odmítl lhůtu {0} s; platí výchozí"],
        ["WDT: early warning (pretimeout) not supported; no clean reboot before a WDT reset", "Hlídací obvod: předběžné varování není podporováno"],
        ["WDT: hardware deadline is only %d s, too short for %d feeds every %d ms; the WDT can fire between two feeds", "Hlídací obvod: lhůta jen {0} s je moc krátká pro {1} obnovení po {2} ms; může zasáhnout mezi nimi"],
        ["WDT: stop request not written; it may still reset the board", "Hlídací obvod: zastavení se nezapsalo; může ještě restartovat desku"],
        ["WDT: the previous boot ended in %s (status 0x%x)", "Hlídací obvod: předchozí běh skončil: {0} (stav 0x{1})"],
        ["LED strip: cannot open %s", "Světelný pásek: nejde otevřít {0}"],
        ["API command %s %s (code %d: %s)", "Povel rozhraní {0}: {1} (kód {2}: {3})"],
        /* krok 241: the web server of the Nano */
        ["REST %s requested from /api/v1/%s", "Povel ze stránky: {0}"],
        ["REST /api/v1/%s refused: %s", "Požadavek /api/v1/{0} odmítnut: {1}"],
        ["REST %s failed: core_miner did not answer", "Povel {0} selhal: těžba neodpověděla"],
        ["REST %s failed: core_miner reply too large", "Povel {0} selhal: odpověď těžby je moc dlouhá"],
        ["file %s downloaded from the web page", "Soubor {0} stažen ze stránky"],
        ["%s download failed: file not readable (%s)", "Stažení {0} selhalo: soubor nejde přečíst ({1})"],
        ["%s download failed: out of memory", "Stažení {0} selhalo: došla paměť"],
        ["%s download refused: %s does not exist", "Stažení {0} odmítnuto: {1} neexistuje"],
        ["%s download refused: %s is not a regular file", "Stažení {0} odmítnuto: {1} není běžný soubor"],
        ["%s download refused: no file to send", "Stažení {0} odmítnuto: není co poslat"],
        ["log download refused: HTTPS required", "Stažení záznamu odmítnuto: je potřeba HTTPS"],
        ["log download refused: no such log \"%s\"", "Stažení záznamu odmítnuto: „{0}“ neexistuje"],
        ["log download refused: not logged in", "Stažení záznamu odmítnuto: nepřihlášeno"],
        ["log download refused: only POST is accepted", "Stažení záznamu odmítnuto: chybný způsob požadavku"],
        ["log export of %s stopped: the client closed the connection", "Stahování {0} přerušeno: prohlížeč zavřel spojení"],
        ["log export of %s ended %lld bytes short of the %lld announced; the file shrank or could not be read, so the download is incomplete", "Stahování {0} skončilo o {1} bajtů dřív z {2}: soubor není celý"],
        ["firmware upload received from the web page (%lld bytes), passing it to the upgrade service", "Přijat nový firmware ze stránky ({0} bajtů), předává se k aktualizaci"],
        ["firmware upload complete; the upgrade service is verifying and writing flash", "Firmware je v Nanu; kontroluje se a zapisuje"],
        ["firmware upload finished: upgrade service %s, result code %d", "Nahrání firmwaru skončilo: aktualizace {0}, výsledek {1}"],
        ["firmware upload failed: the upgrade service stopped accepting data (result code %d)", "Nahrání firmwaru selhalo: aktualizace přestala přijímat data (výsledek {0})"],
        ["firmware upload refused: another upload is in progress", "Nahrání firmwaru odmítnuto: jiné právě běží"],
        ["firmware upload refused: the upgrade service is not reachable", "Nahrání firmwaru odmítnuto: aktualizace není dostupná"],
        ["firmware upload refused: %s", "Nahrání firmwaru odmítnuto: {0}"],
        ["web login", "Přihlášení na stránku"],
        ["web logout", "Odhlášení ze stránky"],
        ["web token issued", "Vydáno oprávnění pro přihlášený program"],
        ["web token key created", "Vytvořen klíč pro oprávnění"],
        ["web token refused: %s", "Oprávnění odmítnuto: {0}"],
        ["web token request refused: %s", "Žádost o oprávnění odmítnuta: {0}"],
        ["no web token key; no token is issued or accepted", "Chybí klíč pro oprávnění; žádné se nevydá ani nepřijme"],
        ["cannot keep the web token key on the data partition; using a temporary one until reboot", "Klíč pro oprávnění nejde uložit; do restartu platí dočasný"],
        ["cannot keep the HTTPS certificate on the data partition; using a new one until reboot", "Certifikát HTTPS nejde uložit; do restartu platí nový"],
        ["%u %s in %u s, %s refused for %u s", "{0} neúspěšných pokusů o přihlášení za {2} s, dalších {4} s se odmítá"],
        ["web server starting", "Server stránky se spouští"],
        ["web server on port %s", "Server stránky běží na portu {0}"],
        ["web server could not start on ports %s and %s", "Server stránky se nespustil na portech {0} a {1}"],
        ["civetweb is built without TLS; the web server does not start", "Server stránky nemá šifrování; nespustí se"],
        ["no HTTPS certificate could be made; the web server does not start", "Certifikát HTTPS nejde vytvořit; server stránky se nespustí"],
        ["HTTPS could not start on port %s; the web server stops", "HTTPS se nespustilo na portu {0}; server stránky končí"],
        ["HTTPS could not start on port %s; the REST API is served on port %s only", "HTTPS se nespustilo na portu {0}; rozhraní běží jen na portu {1}"],
        ["reboot requested from the web page", "Restart Nana ze stránky"],
        ["reboot request from the web page was not accepted by the miner", "Restart ze stránky těžba nepřijala"],
        ["timezone set from the web page: %s", "Časové pásmo nastaveno ze stránky: {0}"],
        ["setting the timezone from the web page failed: %s", "Nastavení časového pásma ze stránky selhalo: {0}"],
        ["pool settings saved from the web page (%d pool(s))", "Pooly uloženy ze stránky (počet: {0})"],
        ["saving pool settings from the web page failed: %s", "Uložení poolů ze stránky selhalo: {0}"],
        ["%s from the web page refused: %s", "Povel ze stránky ({0}) odmítnut: {1}"],
        ["%s missing — copied from the factory default", "{0} chybí; zkopírováno z továrního nastavení"],
        ["miner %s reply not understood, ignored (starts: %s)", "Odpověď těžby na {0} je nesrozumitelná, vynechána (začíná: {1})"],
        ["cannot read miner %s; the dashboard shows it as empty until the miner answers", "Od těžby nejde přečíst {0}; stránka to ukáže prázdné, dokud neodpoví"],
        ["API connection failed (%s); retrying", "Spojení s rozhraním selhalo ({0}); zkouší se znovu"],
        ["API reply to %s is %zu bytes or more, at most %zu fit: not sent", "Odpověď rozhraní na {0} má {1} bajtů a víc, vejde se {2}: neodeslána"],
        ["API request of %zu bytes or more refused", "Požadavek na rozhraní o {0} bajtech a víc odmítnut"],
        ["API server (port %d) not started: %s", "Server rozhraní (port {0}) se nespustil: {1}"],
        ["API server (trusted socket) not started: %s", "Server rozhraní (vnitřní) se nespustil: {0}"],
        ["API server cannot listen on %s: %s", "Server rozhraní nemůže naslouchat na {0}: {1}"],
        ["API server cannot listen on port %d: %s", "Server rozhraní nemůže naslouchat na portu {0}: {1}"],
        ["API server cannot use port %d: %s", "Server rozhraní nemůže použít port {0}: {1}"],
        ["API server listening on %s", "Server rozhraní naslouchá na {0}"],
        ["API server listening on port %d", "Server rozhraní naslouchá na portu {0}"],
        ["trusted API request not received within %d ms; connection closed", "Vnitřní požadavek nepřišel do {0} ms; spojení zavřeno"],
        ["API setting %s %s (code %d: %s)", "Nastavení {0}: {1} (kód {2}: {3})"],
        ["API setting %s (unit %d) refused: arguments longer than %zu bytes", "Nastavení {0} (jednotka {1}) odmítnuto: parametry delší než {2} bajtů"],
        ["API setting %s is not supported on this device", "Nastavení {0} toto zařízení nepodporuje"],
        ["API setting %s: arguments are %zu bytes, at most %zu allowed", "Nastavení {0}: parametry mají {1} bajtů, povoleno nejvýš {2}"],
        ["API setting name is %zu bytes, at most %zu allowed", "Název nastavení má {0} bajtů, povoleno nejvýš {1}"],
        ["API setting request refused: %s (request %zu bytes, limits: subcommand %zu, arguments %zu; starts \"%s\")", "Požadavek na nastavení odmítnut: {0} (požadavek {1} bajtů, meze: název {2}, parametry {3}; začíná „{4}“)"],
        ["time set epoch=%lld tz=%s", "Čas nastaven: {0}, pásmo {1}"],
        ["pool sent a message longer than %d bytes; it is skipped", "Pool poslal zprávu delší než {0} bajtů; přeskočena"],
        ["pool sent over %d bytes without a line break; disconnecting", "Pool poslal přes {0} bajtů bez konce řádku; odpojuje se"],
        ["Network command %s failed (exit %d): %s", "Síťový příkaz {0} selhal (kód {1}): {2}"],
        ["IPC socket %s: could not restrict permissions (%s); left at default", "Vnitřní spojení {0}: práva nejde omezit ({1}); zůstávají výchozí"],
        ["Cannot open the operator log (%s); operator events go to the main log only", "Nejde otevřít provozní log ({0}); události jdou jen do hlavního logu"],
        ["%s is already running (pid %s); not started again", "{0} už běží (pid {1}); znovu se nespouští"],
        ["program %s not found; it was not started", "Program {0} nenalezen; nespustil se"],
        ["%s started (pid %s)", "{0} spuštěn (pid {1})"],
        ["starting the miner", "Spouští se těžba"],
        ["data partition not mounted; using default settings%s", "Datový oddíl nepřipojen; použito výchozí nastavení"],
        ["application partition not mounted; the miner was not started", "Oddíl s programy nepřipojen; těžba se nespustila"],
        ["application slot %s", "Systémový oddíl: {0}"],
        ["WiFi driver (8723du) did not load", "Ovladač Wi-Fi (8723du) se nenačetl"],
        ["stopping the miner", "Zastavuje se těžba"],
        ["mm_miner did not exit within 8 s; force-killed (hashboard power may still be on)", "Řízení Nana neskončilo do 8 s; ukončeno natvrdo (deska může být dál pod proudem)"],
        ["miner programs did not exit within 8 s; force-killed", "Těžební programy neskončily do 8 s; ukončeny natvrdo"]
    ];
    var PROG = {mm_miner: ["Řízení Nana", "Control"], core_miner: ["Těžba", "Mining"], asic_miner: ["Čipy", "Chips"], "avalon-miner": ["Spouštění", "Service"], miner_web: ["Stránka Nana", "Web page"]};
    var canRe = null;
    function canRules() {
        if (canRe) return canRe;
        canRe = CANAAN_CS.map(function (r) {
            var lit = 0, head = "", re = r[0].replace(/;/g, " ").split(/(%%|%(?:\.\*|\.\d+|0?\d+)?(?:ll|l|z|h)?[sduxXfg])/).map(function (part, i) {
                if (i % 2 === 0) {
                    lit += part.length;
                    if (part.length > head.length) head = part;
                    return part.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
                }
                if (part === "%%") { lit++; return "%"; }
                return /[du]$/.test(part) ? "(-?\\d+)" : /[xX]$/.test(part) ? "([0-9a-fA-F]+)" : /[fg]$/.test(part) ? "(-?\\d+(?:\\.\\d+)?)" : "(.*?)";
            }).join("");
            return {re: new RegExp("^" + re + "$"), cs: r[1], lit: lit, head: head};
        }).sort(function (a, b) { return b.lit - a.lit; });
        return canRe;
    }
    /* "[OP] mm_miner: text" -> {text, col} in the language of the page */
    C.canaan = function (line, cs) {
        var p = /^(?:\[(\w+)\] )?([\w-]+): (.*)$/.exec(line), lvl = p && p[1] || "", prog = p && PROG[p[2]], msg = prog ? p[3] : String(line).replace(/^\[\w+\] /, "");
        var col = lvl === "ERR" || /FAULT|OVER HOT|AGING FAILED/.test(msg) ? "bad" : lvl === "WARN" || /refused|failed|interrupted/.test(msg) ? "warn" : "";
        var who = prog ? prog[cs ? 0 : 1] : "Nano", out = null, rules, i, m;
        if (cs) {
            rules = canRules();
            for (i = 0; i < rules.length && out === null; i++) {
                if (msg.indexOf(rules[i].head) < 0) continue;
                m = rules[i].re.exec(msg);
                if (m) out = C.fill(rules[i].cs, m.slice(1).map(function (v) { return logValue(v, true); }));
            }
        }
        return {text: cs ? (out === null ? who + " (anglicky): " + msg : who + ": " + out) : who + ": " + msg, col: col};
    };
    C.CANAAN_CS = CANAAN_CS;
    /* a change the owner made, in words: [command, arguments, Czech, English]; unknown: as sent */
    var CMD_W = [
        ["sh-fan", /^use-auto-def$/, "POUŽÍT automaticky, výchozí cíl", "APPLY automatic, default target"],
        ["sh-fan", /^use-auto-(\d+)$/, "POUŽÍT automaticky, cíl {0} °C", "APPLY automatic, target {0} °C"],
        ["sh-fan", /^use-(\d+)-def$/, "POUŽÍT pevně {0} %, výchozí cíl", "APPLY fixed {0} %, default target"],
        ["sh-fan", /^use-(\d+)-(\d+)$/, "POUŽÍT pevně {0} %, cíl {1} °C", "APPLY fixed {0} %, target {1} °C"],
        ["sh-fan", /^target-(\d|all)-(\d+)$/, "cíl teploty {1} °C (režim {0})", "temperature target {1} °C (mode {0})"],
        ["sh-fan", /^fixed-auto$/, "otáčky automaticky", "fan automatic"],
        ["sh-fan", /^fixed-(\d+)$/, "pevné otáčky {0} %", "fixed fan {0} %"],
        ["sh-tune", /^volt-(\d+)$/, "napětí čipů {0} mV", "rail {0} mV"],
        ["sh-tune", /^freq-(\d+)$/, "frekvence {0} MHz", "frequency {0} MHz"],
        ["sh-tune", /^chip-all-0$/, "všechny čipy na společné frekvence", "every chip back on the common points"],
        ["sh-tune", /^chip-(\d+)-(-?\d+)$/, "čip {0}: {1} MHz", "chip {0}: {1} MHz"],
        ["sh-tune", /^off$/, "zpět na tovární nastavení", "back to factory"],
        ["sh-tune", /^save$/, "uložit nastavení jako profil", "store as the profile"],
        ["sh-tune", /^clear$/, "smazat profil", "delete the profile"],
        ["sh-tune", /^boost-on$/, "zapnout Boost", "Boost on"],
        ["sh-tune", /^boost-off$/, "vypnout Boost", "Boost off"],
        ["sh-tune", /^autotest-stop$/, "zastavit hledání Boostu", "stop the Boost search"],
        ["sh-tune", /^autotest/, "spustit hledání Boostu", "start the Boost search"],
        ["sh-tune", /^use-(\d+)-(\d+)(?:-(\d+))?$/, "Použít bod {0} MHz / {1} mV", "Use the point {0} MHz / {1} mV"],
        ["sh-tune", /^chiptune-stop/, "zastavit ladění po čipech", "stop the chip tuning"],
        ["sh-tune", /^chiptune-start-more/, "ladění po čipech: víc TH/s", "chip tuning: more TH/s"],
        ["sh-tune", /^chiptune/, "spustit ladění po čipech", "start the chip tuning"],
        ["sh-tune", /^slot-use-(\d)$/, "použít uložený profil č. {0}", "use stored profile no. {0}"],
        ["sh-tune", /^slot-store-(\d)/, "uložit do profilu č. {0}", "store into profile no. {0}"],
        ["sh-tune", /^slot-edit-(\d)$/, "upravit profil č. {0}", "edit profile no. {0}"],
        ["sh-tune", /^slot-drop-(\d)$/, "smazat profil č. {0}", "delete profile no. {0}"],
        ["sh-tune", /^supply-orig$/, "zdroj: původní 140 W", "supply: original 140 W"],
        ["sh-tune", /^supply-strong$/, "zdroj: silnější než 140 W", "supply: stronger than 140 W"],
        ["sh-tune", /^guard-0$/, "ruční ladění hlídá jen 105 °C", "manual tuning watches only 105 °C"],
        ["sh-tune", /^guard-1$/, "ruční ladění hlídá i příkon", "manual tuning watches the power too"],
        ["sh-tune", /^tuned-drop/, "smazat vyladěné čipy", "delete the tuned chips"],
        ["sh-tune", /^tuned-on/, "zapnout vyladěné čipy", "tuned chips on"],
        ["sh-tune", /^tuned-off/, "vypnout vyladěné čipy", "tuned chips off"],
        ["sh-tune", /^tuned-keep$/, "uložit vyladěné čipy", "keep the tuned chips"]
    ];
    C.logEn = function (msg) { /* the same line for the English page */
        var t = String(msg).replace(/^SolarHash /, "").replace(/\bdegC\b/g, "°C");
        return t.charAt(0).toUpperCase() + t.slice(1);
    };
    C.cmdWords = function (cmd, args, cs) {
        for (var i = 0; i < CMD_W.length; i++) {
            var m = CMD_W[i][0] === cmd && CMD_W[i][1].exec(args);
            if (m) return C.fill(CMD_W[i][cs ? 2 : 3], m.slice(1));
        }
        return args;
    };
    /* krok 241 (Libor 30. 12. 22:00: "tyhle zprávy jsem chtěl odstranit"): what an open page reads; older records still have it */
    var PAGE_READ = /;log;(?:\[\w+\] )?miner_web: (?:REST sh-\S+ requested from \/api\/|file sh-\S+ downloaded from the web page)/;
    C.dropReads = function (text) { return String(text || "").split("\n").filter(function (l) { return !PAGE_READ.test(l); }).join("\n"); };
    C.parseDiary = function (texts) {
        var runs = [], by = {}, m = [], e = [], last = 0;
        texts.forEach(function (x) {
            C.dropReads(x).split("\n").forEach(function (l) {
                var p = l.split(";"), t = +p[2], up = +p[3];
                if (!/^[MCE]$/.test(p[0]) || p.length < 6 || isNaN(t) || isNaN(up)) return;
                if (!by[p[1]]) runs.push(by[p[1]] = {base: null, l: []});
                if (t > 0 && by[p[1]].base === null) by[p[1]].base = t - up;
                by[p[1]].l.push({k: p[0], t: t, up: up, p: p});
            });
        });
        runs.forEach(function (r) {
            r.l.forEach(function (x) {
                var t = x.t || (r.base === null ? 0 : r.base + x.up), p = x.p, n = function (i) { return p[i] === undefined || p[i] === "" || isNaN(+p[i]) ? null : +p[i]; };
                if (t) last = t;
                if (x.k === "E") e.push({t: t, s: t || last, up: x.up, kind: p[4], d: p.slice(5).join(";")});
                if (x.k !== "M" || !t || p.length < 18) return;
                var w = n(4) < 0 ? null : n(4);
                m.push({t: t, w: w, w2: n(5) < 0 ? null : n(5), v: n(6) ? n(6) / 1000 : null, ths: n(9), c: n(10) || null, err: n(13) < 0 ? null : n(13) / 100, q: n(14) < 0 ? null : n(14)});
            });
        });
        m.sort(function (a, b) { return a.t - b.t; });
        e.forEach(function (x, i) { x.i = i; });
        e.sort(function (a, b) { return b.s - a.s || b.i - a.i; });
        return {m: m, e: e, from: m.length ? m[0].t : 0, to: last};
    };
    /* an event in words -> {text, col: "bad" | "warn" | "good" | ""} */
    C.diaryEvent = function (x, B) {
        var E = B.ev, w = x.d.trim(), al = function (k) {
            var g = /^err(\d+)$/.exec(k);
            return g ? C.fill(B.al.err, {n: g[1]}) : B.al[/^plast/.test(k) ? "plast" : k] || k;
        };
        if (x.kind === "start") {
            var r = /^0x([0-9A-F]+)\.([0-9A-F]+) ?(.*)$/i.exec(w), n = r ? parseInt(r[1], 16) : -1;
            if (E.planned[n]) return {text: E.planned[n], col: ""};
            return r ? {text: C.fill(E.bad, {w: B.short[C.crashWhy(n, parseInt(r[2], 16))].replace(/^[^W]/, function (z) { return z.toLowerCase(); })}), col: "bad", crash: true} : {text: E.start, col: ""};
        }
        if (x.kind === "warn" || x.kind === "caut" || x.kind === "ok") {
            var a = al(w);
            return {text: x.kind === "ok" ? C.fill(E.ok, {w: a}) : a.charAt(0).toUpperCase() + a.slice(1), col: x.kind === "warn" ? "bad" : x.kind === "caut" ? "warn" : "good"};
        }
        var cs = !!B.cs;
        if (x.kind === "log") return C.canaan(w, cs);
        if (x.kind === "msg") return {text: cs ? C.logText(w) : C.logEn(w), col: /refused|not (written|kept|saved|applied|taken|started)|dropped|safety|suspended|trip |over the|lost|unreadable|gives no|fewer than|could not|failed|cannot/.test(w) ? "warn" : ""};
        if (x.kind === "set") {
            var c = w.split(" "), args = c.slice(2).join(" ");
            return {text: C.fill(c[0] === "ok" ? E.set : E.no, {w: (E.cmd[c[1]] || c[1] || "") + (args ? ": " + C.cmdWords(c[1], args, cs) : "")}), col: c[0] === "ok" ? "" : "warn"};
        }
        if (x.kind === "full") return {text: E.full, col: "warn"};
        if (x.kind === "chip" || x.kind === "gave") { /* which chip, which attempt */
            var cm = /^chip (\d+)\D+?(\d+)\/(\d+)/.exec(w), fm = /^fewer than (\d+) chips\D+?(\d+)\/(\d+)/.exec(w), head = E[x.kind];
            return {text: head + (cm ? " – " + C.fill(E.chipNo, {n: cm[1], a: cm[2], m: cm[3]}) : fm ? " – " + C.fill(E.chipFew, {n: fm[1], a: fm[2], m: fm[3]}) : w ? ": " + (cs ? C.logText(w) : C.logEn(w)) : ""), col: x.kind === "gave" ? "bad" : "warn"};
        }
        if (x.kind === "mode") return {text: C.fill(E.mode, {w: E.modes[w] || w}), col: ""};
        if (x.kind === "pool") return {text: C.fill(E.pool, {w: w.replace(/[a-z0-9+]+:\/\//, "")}), col: ""};
        if (E[x.kind] && typeof E[x.kind] === "object") return {text: E[x.kind][w] || w, col: ""};
        return {text: E[x.kind] || x.kind + " " + w, col: x.kind === "block" ? "good" : /^(gave|boot|safety)$/.test(x.kind) ? "bad" : "warn"};
    };
    /* minutes -> buckets of the time axis: the average as a line, the lowest and the highest as a band */
    C.diaryChart = function (rows, key, t0, t1, name, unit, dec, col, E, marks) {
        var W = 320, H = 72, N = 160, b = [], a = Infinity, z = -Infinity, last = null, i;
        for (i = 0; i < N; i++) b.push(null);
        rows.forEach(function (r) {
            var v = r[key], hi = key === "w" && r.w2 !== null ? r.w2 : v, k = Math.min(N - 1, Math.floor((r.t - t0) / (t1 - t0) * N));
            if (v === null || r.t < t0 || k < 0) return;
            var c = b[k] = b[k] || {n: 0, s: 0, lo: Infinity, hi: -Infinity};
            c.n++; c.s += v; c.lo = Math.min(c.lo, v); c.hi = Math.max(c.hi, hi);
            a = Math.min(a, v); z = Math.max(z, hi); last = v;
        });
        if (last === null) return "";
        var pad = Math.max((z - a) * 0.1, dec ? 0.05 : 1), lo = a - pad, span = z + pad - lo, y = function (v) { return (H - (v - lo) / span * H).toFixed(1); }, x = function (k) { return ((k + 0.5) / N * W).toFixed(1); };
        var line = "", band = "", run = [], gap = Math.max(1, Math.ceil(150 / ((t1 - t0) / N))), miss = 0;
        function flush() {
            if (!run.length) return;
            line += "M" + run.map(function (k) { return x(k) + " " + y(b[k].s / b[k].n); }).join("L") + (run.length === 1 ? "h1" : "");
            band += "M" + run.map(function (k) { return x(k) + " " + y(b[k].hi); }).join("L") + "L" + run.slice().reverse().map(function (k) { return x(k) + " " + y(b[k].lo); }).join("L") + "Z";
            run = [];
        }
        for (i = 0; i < N; i++) if (b[i]) { run.push(i); miss = 0; } else if (++miss >= gap) flush();
        flush();
        var txt = C.fill(E.range, {a: C.fmt(a, dec), b: C.fmt(z, dec), l: C.fmt(last, dec) + " " + unit}), day = t1 - t0 <= 90000, ticks = "";
        for (i = 0; i <= 4; i++) {
            var d = new Date((t0 + (t1 - t0) * i / 4) * 1000), two = function (n) { return (n < 10 ? "0" : "") + n; };
            ticks += "<text x=\"" + W * i / 4 + "\" y=\"" + (H + 12) + "\" text-anchor=\"" + (i === 0 ? "start" : i === 4 ? "end" : "middle") + "\">" + (day ? d.getHours() + ":" + two(d.getMinutes()) : d.getDate() + ". " + (d.getMonth() + 1) + ".") + "</text>";
        }
        return "<div class=\"bbl\"><p class=\"nt\"><b>" + C.esc(name) + "</b> " + C.esc(txt) + "</p><svg viewBox=\"0 0 " + W + " " + (H + 16) + "\" role=\"img\" aria-label=\"" + C.esc(name + " " + txt) + "\">" +
            "<line x1=\"0\" y1=\"" + H + "\" x2=\"" + W + "\" y2=\"" + H + "\" stroke=\"#1d2a22\"/>" +
            marks.filter(function (t) { return t >= t0 && t <= t1; }).map(function (t) { var q = ((t - t0) / (t1 - t0) * W).toFixed(1); return "<line x1=\"" + q + "\" y1=\"0\" x2=\"" + q + "\" y2=\"" + H + "\" stroke=\"#ff5a5a\" stroke-width=\"1\"/>"; }).join("") +
            "<path d=\"" + band + "\" fill=\"" + col + "\" opacity=\".22\"/><path d=\"" + line + "\" fill=\"none\" stroke=\"" + col + "\" stroke-width=\"1.6\" stroke-linejoin=\"round\"/>" + ticks + "</svg></div>";
    };
    /* one measure of the record as a line: its own scale, the first and the last second under it */
    C.crashLine = function (x, key, name, unit, dec, col, E) {
        var w = 300, h = 64, r = x.rows, a = Infinity, b = -Infinity, last = null, d = "", pen = false, t0 = r[0].up, t1 = r[r.length - 1].up;
        r.forEach(function (p) { if (p[key] !== null) { a = Math.min(a, p[key]); b = Math.max(b, p[key]); last = p[key]; } });
        if (last === null) return "";
        var pad = Math.max((b - a) * 0.12, key === "v" ? 0.1 : 1), lo = a - pad, span = b + pad - lo, txt = C.fill(E.range, {a: C.fmt(a, dec), b: C.fmt(b, dec), l: C.fmt(last, dec) + " " + unit});
        r.forEach(function (p) {
            if (p[key] === null) { pen = false; return; }
            d += (pen ? "L" : "M") + ((p.up - t0) / Math.max(1, t1 - t0) * w).toFixed(1) + " " + (h - (p[key] - lo) / span * h).toFixed(1);
            pen = true;
        });
        return "<div class=\"bbl\"><p class=\"nt\"><b>" + C.esc(name) + "</b> " + C.esc(txt) + "</p><svg viewBox=\"0 0 " + w + " " + (h + 14) + "\" role=\"img\" aria-label=\"" + C.esc(name + " " + txt) + "\">" +
            "<line x1=\"0\" y1=\"" + h + "\" x2=\"" + w + "\" y2=\"" + h + "\" stroke=\"#1d2a22\"/><path d=\"" + d + "\" fill=\"none\" stroke=\"" + col + "\" stroke-width=\"1.6\" stroke-linejoin=\"round\"/>" +
            "<text x=\"0\" y=\"" + (h + 12) + "\">" + C.esc(C.fill(E.from, {t: C.mmss((t1 - t0) * 1000)})) + "</text><text x=\"" + w + "\" y=\"" + (h + 12) + "\" text-anchor=\"end\">" + C.esc(E.end) + "</text></svg></div>";
    };
    /* 0.8.8: horizontal bars on one scale: [{label, v, col, tag}] -> HTML */
    C.hbars = function (rows, unit) {
        var max = 0;
        rows.forEach(function (r) { if (r.v > max) max = r.v; });
        return "<div class=\"hbars\">" + rows.map(function (r) {
            var pct = max > 0 && r.v > 0 ? Math.max(1, Math.round(r.v / max * 100)) : 0;
            return "<div class=\"hbr" + (r.tag ? " me" : "") + "\"><span>" + C.esc(r.label) + (r.tag ? " <em>" + C.esc(r.tag) + "</em>" : "") + "</span>" +
                "<div class=\"tr\"><i style=\"width:" + pct + "%;background:" + (r.col || "#3ddc84") + "\"></i></div>" +
                "<b>" + (r.v === null || r.v === undefined ? "–" : C.fmt(r.v, 2) + " " + unit) + "</b></div>";
        }).join("") + "</div>";
    };
    /* 0.8.8: accepted / rejected as a ring */
    C.ring = function (acc, rej, title, E) {
        /* 0.8.10: the API may send "100" as text; "100" + "1" would be "1001" (10 %) */
        acc = Number(acc) || 0; rej = Number(rej) || 0;
        var t = acc + rej, f = t ? acc / t : 0, r = 34, c = 2 * Math.PI * r;
        return "<div class=\"ring\"><svg viewBox=\"0 0 90 90\" width=\"90\" height=\"90\" role=\"img\"><title>" + C.esc(title) + "</title>" +
            "<circle cx=\"45\" cy=\"45\" r=\"" + r + "\" fill=\"none\" stroke=\"#ff5a4f\" stroke-width=\"10\"/>" +
            "<circle cx=\"45\" cy=\"45\" r=\"" + r + "\" fill=\"none\" stroke=\"#3ddc84\" stroke-width=\"10\" stroke-dasharray=\"" +
            (c * f).toFixed(1) + " " + c.toFixed(1) + "\" transform=\"rotate(-90 45 45)\"/>" +
            "<text x=\"45\" y=\"50\" text-anchor=\"middle\">" + (t ? C.fmt(f * 100, 1) + " %" : "–") + "</text></svg>" +
            (E ? "<span class=\"rl\"><i style=\"background:#3ddc84\"></i>" + C.esc(E.rAcc) + " " + (acc || 0) +
                "</span><span class=\"rl\"><i style=\"background:#ff5a4f\"></i>" + C.esc(E.rRej) + " " + (rej || 0) + "</span>"
                : "<span>" + (acc || 0) + " / " + (rej || 0) + "</span>") + "</div>";
    };
    /* 0.8.9: ASCII -> hex of its bytes (pool fields are ASCII only) */
    C.hexA = function (v) {
        return String(v).split("").map(function (c) { return ("0" + c.charCodeAt(0).toString(16)).slice(-2); }).join("");
    };
    /* 0.8.9: sh-pools.json -> 8 places [{url, user, pass}|null] or null */
    C.parsePoolList = function (j) {
        if (!j || j.v !== 1 || !Array.isArray(j.p) || j.p.length !== 8) return null;
        return j.p.map(function (x) { return x && x.url ? {url: String(x.url), user: String(x.user || ""), pass: String(x.pass || "")} : null; });
    };
    /* 0.8.9: the Nano's three pools -> the choice in the list {main, back[]} (indexes) */
    C.poolChoice = function (list, rows) {
        var idx = function (r) {
            for (var i = 0; r && r.url && i < list.length; i++)
                if (list[i] && list[i].url === r.url && list[i].user === r.worker) return i;
            return -1;
        };
        var m = idx(rows[0]), b = [idx(rows[1]), idx(rows[2])].filter(function (i) { return i >= 0 && i !== m; });
        return {main: m, back: b};
    };
    C.agoText = function (sec, E) {
        if (sec === null || sec === undefined || isNaN(sec) || sec < 0) return "–";
        return sec < 90 ? Math.round(sec) + " " + E.sec : sec < 5400 ? Math.round(sec / 60) + " " + E.min : Math.round(sec / 3600) + " " + E.hr;
    };
    /* the pool form as typed -> list to save or an error key {e, n} (the same rules as the Canaan page) */
    C.poolForm = function (rows, saved) {
        var out = [], i, r2;
        for (i = 0; i < rows.length; i++) {
            r2 = rows[i];
            var any = r2.url || r2.worker || r2.pass;
            if (!any) continue;
            var n = i + 1;
            if (!r2.url || !r2.worker) return {e: "part", n: n};
            if (/^stratum\+(tls|ssl):\/\//.test(r2.url)) return {e: "tls", n: n};
            if (C.isV2(r2.url)) {
                if (C.v2Bad(r2.url)) return {e: C.v2Bad(r2.url), n: n};
            } else if (!/^stratum\+tcp:\/\/./.test(r2.url)) return {e: "scheme", n: n};
            if (/[,'"<>]/.test(r2.url + r2.worker + r2.pass)) return {e: "chars", n: n};
            if (r2.url.length > 256 || r2.worker.length > 128 || r2.pass.length > 128) return {e: "long", n: n};
            if (!r2.pass && !(saved && saved[i])) return {e: "pass", n: n};
            out.push({slot: n, url: r2.url, worker: r2.worker, pass: r2.pass});
        }
        return out.length ? out : {e: "empty", n: 1};
    };
    /* the form body of POST /api/v1/pools (pool1..3, worker1..3, passwd1..3; empty password = keep) */
    C.poolBody = function (list) {
        var f = [], i, row;
        for (i = 1; i <= 3; i++) {
            row = list.filter(function (x) { return x.slot === i; })[0] || {url: "", worker: "", pass: ""};
            f.push("pool" + i + "=" + encodeURIComponent(row.url), "worker" + i + "=" + encodeURIComponent(row.worker), "passwd" + i + "=" + encodeURIComponent(row.pass));
        }
        return f.join("&");
    };
    /* the firmware's upgrade answer -> {ok, code} ("Upgrade ok(1), percent(100)" / "Upgrade failed(-4), percent(12)") */
    C.upResult = function (msg) {
        var m = /Upgrade (ok|failed)\((-?\d+)\)/.exec(String(msg || ""));
        return m ? {ok: m[1] === "ok", code: m[2]} : null;
    };
    /* ms -> "m:ss" */
    C.mmss = function (ms) {
        var sec = Math.max(0, Math.ceil(ms / 1000));
        return Math.floor(sec / 60) + ":" + (sec % 60 < 10 ? "0" : "") + sec % 60;
    };
    /* manual tuning clock: since the last chip command (at, ms) -> what to show */
    C.manualClock = function (at, now) {
        if (!at) return null;
        var d = now - at;
        if (d < 0) return null;
        if (d < MAN_REVERT_MS) return {state: "run", settle: Math.max(0, SETTLE_MS - d), revert: MAN_REVERT_MS - d};
        if (d < MAN_REVERT_MS + BOOST_DELAY_MS) return {state: "expired", boost: MAN_REVERT_MS + BOOST_DELAY_MS - d};
        if (d < MAN_REVERT_MS + BOOST_DELAY_MS + 60000) return {state: "back"};
        return {state: "gone"};
    };
    /* krok 68 (Libor 17. 12.): a chip's TH/s and errors come from its speed-log window (asic_telem.c
       RS_SPDLOG, last complete window); the page sees a new window when the values change. Changes
       closer than WIN_GAP_MS are one window still being read chip by chip. */
    var WIN_GAP_MS = 20000, WIN_MAX_MS = 600000, LOWV_MV = 15;
    C.winTrack = function (w, chips, now) {
        if (!chips || !chips.length) return w || null;
        var sig = chips.map(function (c) { return c.ghs.toFixed(3) + "/" + c.err.toFixed(3); }).join(",");
        if (!w) return {sig: sig, at: 0, len: 0, n: 0};
        if (sig === w.sig) return w;
        if (w.at && now - w.at < WIN_GAP_MS) return {sig: sig, at: w.at, len: w.len, n: w.n};
        var d = w.at ? now - w.at : 0;
        return {sig: sig, at: now, len: d && d <= WIN_MAX_MS ? d : w.len, n: w.n + 1};
    };
    /* ms to the next window, or null while its length is unknown */
    C.winLeft = function (w, now) { return w && w.at && w.len ? Math.max(0, w.at + w.len - now) : null; };
    /* since a change made at window count applyN: 0 old values, 1 mixed window, 2 clean */
    C.winStage = function (w, applyN) { return !w || applyN === null || applyN < 0 ? 2 : Math.max(0, Math.min(2, w.n - applyN)); };
    /* mV a chip is under the average of the chips, when that is LOWV_MV or more; else 0 */
    C.lowV = function (chips, i) {
        var v = chips.filter(function (c) { return c.mv > 0; });
        if (!v.length || !(chips[i].mv > 0)) return 0;
        var d = Math.round(v.reduce(function (x, c) { return x + c.mv; }, 0) / v.length - chips[i].mv);
        return d >= LOWV_MV ? d : 0;
    };
    C.why = function (why, lang, t) {
        if (!why) return "";
        /* 0.8.19 krok 95: what asic_miner logged ("| enum 11 try 2 | crc c12x16 | ri c12") */
        var en = /\| enum (\d+)(?: try (\d+))?/.exec(why), cr = /\| crc c(\d+)x(\d+)/.exec(why), ri = /\| ri c(\d+)/.exec(why);
        var V = t.vy, facts = [];
        if (en) facts.push(C.fill(V.enumN, {n: en[1]}));
        if (cr) facts.push(C.fill(V.crcN, {c: cr[1], n: cr[2]}));
        if (ri) facts.push(C.fill(V.riN, {c: ri[1]}));
        var tail = facts.length ? " (" + facts.join(", ") + ")" : "";
        if (lang === "en") return " – " + why.split(" | ")[0] + tail;
        var m = /\bchip (\d+)\b/.exec(why), fw = /fewer than (\d+) chips/.exec(why);
        return m ? " – " + C.fill(V.chipN, {c: m[1]}) + tail : fw ? " – " + V.fewer + tail : tail ? " –" + tail : "";
    };
    /* ADR-0085 (Libor 27. 12.: "abych to nemusel rozbalovat a hledat"): the firmware out of the ZIP from the
       web, in the browser. Only the list at the end of the ZIP is read; our build stores the .aup without
       compression, so it is just a part of the file on the disk. Rejects with "no", "many" or "bad" (cut,
       encrypted or broken). Whether it is ours the Nano decides by the signature, as before. */
    C.zipAup = function (file, R) {
        R = R || root;
        var bad = function () { throw "bad"; };
        var read = function (from, to) { return file.slice(from, to).arrayBuffer().then(function (b) { return new DataView(b); }); };
        var tail = Math.max(0, file.size - 65557), hit;
        return read(tail, file.size).then(function (v) {
            for (var i = v.byteLength - 22; i >= 0; i--)
                if (v.getUint32(i, true) === 0x06054b50) {
                    var n = v.getUint32(i + 12, true), at = v.getUint32(i + 16, true);
                    if (at + n > tail + i) return bad();
                    return read(at, at + n);
                }
            return bad();
        }).then(function (v) {
            var p = 0, l = [];
            while (p + 46 <= v.byteLength && v.getUint32(p, true) === 0x02014b50) {
                var nl = v.getUint16(p + 28, true), name = new R.TextDecoder("utf-8").decode(new Uint8Array(v.buffer, v.byteOffset + p + 46, nl));
                if (/\.aup$/i.test(name) && !/(^|\/)(__MACOSX\/|\._)/.test(name))
                    l.push({name: name.replace(/^.*[\/\\]/, ""), enc: v.getUint16(p + 8, true) & 1, how: v.getUint16(p + 10, true),
                        packed: v.getUint32(p + 20, true), size: v.getUint32(p + 24, true), at: v.getUint32(p + 42, true)});
                p += 46 + nl + v.getUint16(p + 30, true) + v.getUint16(p + 32, true);
            }
            if (p !== v.byteLength) return bad();
            if (l.length !== 1) throw l.length ? "many" : "no";
            hit = l[0];
            if (hit.enc || !hit.size || hit.how !== 0 && hit.how !== 8) return bad();
            return read(hit.at, hit.at + 30);
        }).then(function (v) {
            if (v.byteLength < 30 || v.getUint32(0, true) !== 0x04034b50) return bad();
            var from = hit.at + 30 + v.getUint16(26, true) + v.getUint16(28, true), part = file.slice(from, from + hit.packed);
            if (part.size !== hit.packed) return bad();
            if (hit.how === 0) return part;
            if (!R.DecompressionStream) return bad();
            return new R.Response(part.stream().pipeThrough(new R.DecompressionStream("deflate-raw"))).blob();
        }).then(function (b) {
            if (b.size !== hit.size) return bad();
            return new R.File([b], hit.name);
        }).catch(function (e) { throw e === "no" || e === "many" ? e : "bad"; });
    };
    /* the new web password: checks before it is sent */
    C.FACTORY_PASS = "admin"; /* the password of the web from the factory (ADR-0076) */
    C.passwordCheck = function (old, nw, nw2, T) {
        if (!nw || nw.length < 6) return T.sy.pwShort;
        if (nw.length > 64 || (old && old.length > 64)) return T.sy.pwLong;
        if (nw !== nw2) return T.sy.pwSame;
        if (/,/.test(old || "") || /,/.test(nw)) return T.sy.pwComma;
        if (!old) return T.sy.pwBad;
        return "";
    };

    /* ---- drawing helpers (SVG as text) ------------------------------------------------- */
    var G = "#3ddc84", AMB = "#ffb000", RED = "#ff5a4f", DIM = "#14261b", M = "#8fa397", W = "#e6efe9", CY = "#33d6ff", VI = "#bfa0ff";
    function pt(r, deg) {
        var a = deg * Math.PI / 180;
        return (92 + r * Math.cos(a)).toFixed(1) + " " + (92 + r * Math.sin(a)).toFixed(1);
    }
    /* segmented 270° gauge as on the approved chip tile; frac 0..1; warn/danger fractions colour the end */
    C.gaugeSvg = function (frac, warn, danger, label) {
        frac = Math.max(0, Math.min(1, frac || 0));
        var by = {}, k, out = "";
        for (k = 0; k < 45; k++) {
            var f = k / 44, deg = 135 + 270 * f, lit = f <= frac, col;
            if (danger !== null && danger !== undefined && f >= danger) col = lit ? RED : "#3a1414";
            else if (warn !== null && warn !== undefined && f >= warn) col = lit ? AMB : "#3a2a0a";
            else col = lit ? G : DIM;
            by[col] = (by[col] || "") + "M" + pt(73, deg) + "L" + pt(85, deg);
        }
        for (k in by) out += "<path d=\"" + by[k] + "\" stroke=\"" + k + "\" stroke-width=\"3\" stroke-linecap=\"round\" fill=\"none\"></path>";
        var nd = 135 + 270 * frac;
        out += "<path d=\"M" + pt(60, nd) + "L" + pt(70, nd) + "\" stroke=\"" + W + "\" stroke-width=\"3\" stroke-linecap=\"round\" fill=\"none\"></path>";
        return "<svg viewBox=\"0 0 184 160\" width=\"100%\" height=\"100%\" role=\"img\" aria-label=\"" + C.esc(label) + "\">" + out + "</svg>";
    };
    /* 0.8.20 krok 102 (Libor 19. 12. 18:45): the ZDROJ tile – the dial shows the adapter's volts,
     * 0–30 V: 27–30 green, 12–27 amber, 12 and less red; the bar beside it the watts, 0–170 W:
     * up to 140 green, 141–150 amber, over 150 red (the whole scale coloured, the lit part bright) */
    C.V_MAX = 30;
    C.voltCol = function (v, lit) { return v <= 12 ? (lit ? RED : "#3a1414") : v < 27 ? (lit ? AMB : "#3a2a0a") : (lit ? G : "#12301f"); };
    C.wattCol = function (w, lit) { return w > 150 ? (lit ? RED : "#3a1414") : w > 140 ? (lit ? AMB : "#3a2a0a") : (lit ? G : "#12301f"); };
    C.voltGaugeSvg = function (v, label) {
        var frac = Math.max(0, Math.min(1, (v || 0) / C.V_MAX)), by = {}, k, out = "";
        for (k = 0; k < 45; k++) {
            var f = k / 44, deg = 135 + 270 * f, col = C.voltCol(f * C.V_MAX, f <= frac && v > 0);
            by[col] = (by[col] || "") + "M" + pt(73, deg) + "L" + pt(85, deg);
        }
        for (k in by) out += "<path d=\"" + by[k] + "\" stroke=\"" + k + "\" stroke-width=\"3\" stroke-linecap=\"round\" fill=\"none\"></path>";
        var nd = 135 + 270 * frac;
        out += "<path d=\"M" + pt(60, nd) + "L" + pt(70, nd) + "\" stroke=\"" + W + "\" stroke-width=\"3\" stroke-linecap=\"round\" fill=\"none\"></path>";
        return "<svg viewBox=\"0 0 184 160\" width=\"100%\" height=\"100%\" role=\"img\" aria-label=\"" + C.esc(label) + "\">" + out + "</svg>";
    };
    C.W_MAX = 170; /* Libor 19. 12. 18:54: the bar up to 170 W */
    C.wattBarSvg = function (w, label) { /* 17 segments of 10 W, 0–170 W */
        var n = C.W_MAX / 10, lit = Math.ceil(Math.max(0, Math.min(C.W_MAX, w || 0)) / 10), by = {}, k, out = "";
        for (k = 0; k < n; k++) { /* a segment 10k–10k+10 W lights from 10k W up: 152 W lights a red one */
            var col = C.wattCol(k * 10 + 1, k < lit);
            by[col] = (by[col] || "") + "M10 " + (6 + (n - 1 - k) * 8.2) + "h20v5.6h-20z";
        }
        for (k in by) out += "<path d=\"" + by[k] + "\" fill=\"" + k + "\"></path>";
        return "<svg width=\"32\" height=\"120\" viewBox=\"0 0 40 150\" role=\"img\" aria-label=\"" + C.esc(label) + "\">" + out + "</svg>";
    };
    C.thermoSvg = function (t, label) {
        var h = Math.round(Math.max(0, Math.min(1, ((t || 0) - 40) / 73)) * 112 + 8), col = t >= 105 ? RED : t >= 95 ? AMB : G;
        return "<svg width=\"32\" height=\"120\" viewBox=\"0 0 40 150\" role=\"img\" aria-label=\"" + C.esc(label) + "\">" +
            "<rect x=\"13\" y=\"6\" width=\"12\" height=\"122\" rx=\"6\" fill=\"#08100b\" stroke=\"#2a3d31\"></rect>" +
            "<rect x=\"16\" y=\"" + (128 - h) + "\" width=\"6\" height=\"" + h + "\" rx=\"3\" fill=\"" + col + "\"></rect>" +
            "<circle cx=\"19\" cy=\"134\" r=\"12\" fill=\"" + col + "\" stroke=\"#2a3d31\"></circle>" +
            "<path d=\"M28 18h8M28 33h5M28 48h8M28 63h5M28 78h8M28 93h5M28 108h8\" stroke=\"#2a3d31\" stroke-width=\"1\" fill=\"none\"></path></svg>";
    };
    C.segSvg = function (frac, label, col) {
        var lit = Math.round(Math.max(0, Math.min(1, frac || 0)) * 14), on = "", off = "", k;
        for (k = 0; k < 14; k++) {
            var seg = "M10 " + (8 + (13 - k) * 10) + "h20v7h-20z";
            if (k < lit) on += seg; else off += seg;
        }
        return "<svg width=\"32\" height=\"120\" viewBox=\"0 0 40 150\" role=\"img\" aria-label=\"" + C.esc(label) + "\">" +
            "<path d=\"" + off + "\" fill=\"" + DIM + "\"></path><path d=\"" + on + "\" fill=\"" + (col || G) + "\"></path></svg>";
    };

    /* ---- the page ---------------------------------------------------------------------------- */
    C.mount = function (el, opt) {
        opt = opt || {};
        var doc = el.ownerDocument || root.document, win = opt.window || root;
        var fetchF = opt.fetch || root.fetch.bind(root), setT = opt.setTimeout || root.setTimeout;
        var nowF = opt.now || function () { return new Date(); };
        var store = opt.storage !== undefined ? opt.storage : (function () { try { return root.localStorage; } catch (e) { return null; } })();
        function sget(k) { try { return store ? store.getItem(k) : null; } catch (e) { return null; } }
        function sset(k, v) { try { if (store) store.setItem(k, v); } catch (e) { /* private mode */ } }
        var st = {lang: sget("sh_lang") === "en" ? "en" : "cs", raw: {}, s: null, at: 0, err: "", login: false, busy: false,
            msg: "", msgErr: false, chipMode: "auto", chipWant: null, chipSent: null, healthSure: 0, rebootSure: 0,
            acked: [], ackedC: [], fanForm: null, ledForm: null, view: "", power: null, timer: null, slow: 0,
            voltWant: null, voltSent: null, voltTarget: 0, renSlot: 0, dropSure: 0, srcSure: 0, supSure: 0, nameForm: null,
            profTab: -1, lastRun: null, win: null, applyN: -1};
        try { st.manualAt = +sget("sh_chip_at") || 0; st.manualSent = JSON.parse(sget("sh_chip_sent") || "null"); } catch (e) { st.manualAt = 0; st.manualSent = null; }
        st.fanAt = +sget("sh_fan_at") || 0; /* krok 246 */
        try { st.acked = JSON.parse(sget("sh_ack_w") || "[]"); st.ackedC = JSON.parse(sget("sh_ack_c") || "[]"); } catch (e) { st.acked = []; st.ackedC = []; }
        var K = {};
        function T() { return TXT[st.lang]; }

        function fetchT(url, o, ms) {
            o = o || {};
            var AC = root.AbortController, oo = {}, k, t;
            for (k in o) oo[k] = o[k];
            if (AC) { var ac = new AC(); oo.signal = ac.signal; t = setT(function () { ac.abort(); }, ms || 8000); }
            return fetchF(url, oo).then(function (r) { if (t && root.clearTimeout) root.clearTimeout(t); return r; },
                function (e) { if (t && root.clearTimeout) root.clearTimeout(t); throw e; });
        }
        function asJson(r) {
            if (r.status === 401 || r.status === 403) throw {login: true};
            if (!r.ok) throw {message: "HTTP " + r.status};
            return r.json();
        }
        function get(url) { return fetchT(url, {cache: "no-store"}, 8000).then(asJson); }
        function postRead(body) {
            return fetchT("/api/v1/solarhash", {method: "POST", cache: "no-store", headers: {"Content-Type": "application/json"},
                body: JSON.stringify(body)}, 8000).then(asJson);
        }
        /* a write: up to 3 tries, each 1 byte longer (the 45-byte hang, ADR-0022) */
        function write(url, body, attempt, method, once) {
            attempt = attempt || 0;
            /* krok 120 (Libor 21. 12.: "nefunguje restart"): no body, no JSON type – Canaan's server refuses
               a JSON request without a body (400), so RESTART NANA never got through */
            return fetchT(url, {method: method || "POST", cache: "no-store", headers: body === null ? {} : {"Content-Type": "application/json"},
                /* krok 97: a 45-byte body never goes out (ADR-0022), not even the first time */
                body: body === null ? undefined : JSON.stringify(body) + new Array(attempt + 1).join(" ") + (JSON.stringify(body).length === 45 ? " " : "")}, 15000).then(function (r) {
                if (r.status === 401 || r.status === 403) throw {login: true};
                if (!r.ok) throw {message: "HTTP " + r.status};
                return r.json().catch(function () { return {}; });
            }, function (e) { throw {retry: true, message: e && e.message || String(e)}; }).then(function (j) {
                var s0 = j && j.STATUS && j.STATUS[0];
                if (s0 && s0.STATUS === "E") throw {message: s0.Msg || "E"};
                return j;
            }).catch(function (e) {
                if (e && e.retry && attempt < 2 && !once)
                    return new Promise(function (res) { setT(res, 1500 * (attempt + 1)); }).then(function () { return write(url, body, attempt + 1, method); });
                throw e;
            });
        }
        function writes(list) {
            return list.reduce(function (p, c) { return p.then(function () { return write(c.url, c.body); }); }, Promise.resolve());
        }
        function act(promise, okText) {
            st.busy = true; st.msg = ""; render();
            return promise.then(function () { st.msg = okText || T().ok; st.msgErr = false; st.forget = true; },
                function (e) { st.msg = e && e.login ? T().login : T().err + (e && e.message ? " (" + e.message + ")" : ""); st.msgErr = true; if (e && e.login) st.login = true; })
                .then(function () { st.busy = false; return K.refresh(true); });
        }

        /* krok 205: once for a page and only after the login; the clock itself comes from the internet, here just the zone */
        function zoneOnce() {
            if (st.zoneAsked) return;
            st.zoneAsked = true;
            get("/api/v1/timezone").then(function (j) {
                st.zone = j && j.timezone || "";
                var want = C.zoneFor(st.zone, browserZone());
                if (!want) return null;
                var body = "timezone=" + encodeURIComponent(want);
                return fetchT("/api/v1/timezone", {method: "POST", cache: "no-store", headers: {"Content-Type": "application/x-www-form-urlencoded"},
                    body: body + (body.length === 45 ? "&" : "")}, 15000).then(function (r) { /* 45 bytes: ADR-0022 */
                    if (!r.ok) return null;
                    st.zone = want;
                    if (!st.msg) { st.msg = C.fill(T().sy.zoneSet, {z: want}); st.msgErr = false; }
                    return K.refresh(true);
                });
            }).catch(function () { /* the next time the page opens */ });
        }
        function browserZone() {
            try { return opt.zone !== undefined ? opt.zone : root.Intl.DateTimeFormat().resolvedOptions().timeZone; } catch (e) { return ""; }
        }

        /* reads: fast every 10 s, slow (fan, health, net, dashboard) every 30 s */
        K.refresh = function (all) {
            var slow = all || st.slow <= 0 || !st.raw.fan;
            /* while the supply test runs, its file is read every time */
            var testing = st.raw.src && /warm|settle|load|hold/.test(st.raw.src.state);
            var estFail = null;
            var jobs = [
                /* 0.8.1: only a failed estats means "the Nano does not answer"; another read that
                   fails keeps its last value (11. 12.: sh-net refused by the web server lit it) */
                get("/api/v1/estats?parameter=all").then(function (j) { st.raw.estats = j; }, function (e) { estFail = e || {}; throw e; }),
                postRead({command: "sh-power"}).then(function (j) { st.raw.power = j; }),
                postRead({command: "sh-tune"}).then(function (j) { st.raw.tune = j; })
            ];
            /* krok 92: the Wi-Fi change every read while it runs, else with the slow reads */
            var wb = st.s && st.s.wnet && (st.s.wnet.state === "join" || st.s.wnet.state === "keep");
            if (wb || slow) jobs.push(postRead({command: "sh-wnet"}).then(function (j) { st.raw.wnet = j; }, function () { st.raw.wnet = null; }));
            if (slow || st.sigN > 0) jobs.push(postRead({command: "sh-signal"}).then(function (j) { st.raw.signal = j; }, function () { st.raw.signal = null; })); /* ADR-0103 */
            if (slow || testing)
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-source.json"}, 8000)
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { st.raw.src = j && j.v === 1 ? j : null; if (st.raw.src) srcTimes(st.raw.src); }));
            if (slow) {
                jobs.push(postRead({command: "sh-fan"}).then(function (j) { st.raw.fan = j; }));
                jobs.push(postRead({command: "sh-health"}).then(function (j) { st.raw.health = j; }));
                jobs.push(postRead({command: "sh-flash"}).then(function (j) { st.raw.flash = j; }, function () { st.raw.flash = null; })); /* ADR-0102 */
                jobs.push(postRead({command: "sh-net"}).then(function (j) { st.raw.net = j; }));
                jobs.push(postRead({command: "sh-light"}).then(function (j) { st.raw.light = j; }, function () { st.raw.light = null; })); /* ADR-0047 */
                jobs.push(postRead({command: "sh-split"}).then(function (j) { st.raw.split = j; }, function () { st.raw.split = null; })); /* 0.9.0 */
                jobs.push(postRead({command: "sh-app"}).then(function (j) { st.raw.app = j; }, function () { st.raw.app = null; })); /* krok 159 */
                if (!C.nanoId(st.raw.lic)) jobs.push(postRead({command: "sh-lic"}).then(function (j) { st.raw.lic = j; }, function () { /* an older firmware */ })); /* the code never changes */
                jobs.push(postRead({command: "sh-sound"}).then(function (j) { st.raw.sound = j; }, function () { st.raw.sound = null; })); /* krok 91 */
                jobs.push(get("/api/v1/dashboard").then(function (j) {
                    st.raw.dash = j;
                    if (![1, 2, 3].some(function (i) { return j && C.isV2(j["pool" + i]); })) { st.raw.sv2 = null; return null; }
                    return postRead({command: "sh-sv2"}).then(function (x) { st.raw.sv2 = x; }, function () { /* krok 193: no answer once: the last state stays */ }); /* 0.10.0: only with a V2 pool */
                }));
                jobs.push(get("/api/v1/pools").then(function (j) { st.raw.pools = j; poolSample(j); }));
                jobs.push(get("/api/v1/litestats").then(function (j) { st.raw.lite = j; })); /* 0.8.12: SSID */
                /* 0.8.5: the Boost profiles (mm_miner's file, POST /runlog as the Boost table) */
                /* ADR-0046: the Boost's automatic profiles = the best results of the search (404 = none yet) */
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-boost.json"}, 8000)
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { st.raw.boost = j; }));
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-profiles.json"}, 8000)
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { if (C.parseProfiles(j)) st.raw.prof = j; }));
                /* 0.8.7: the hours and the pool's own statistics (core_miner's files) */
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-hist.json"}, 8000)
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { if (C.parseHist(j)) st.raw.hist = j; }));
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-pnames.json"}, 8000) /* krok 76 */
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { st.raw.pnames = j; }, function () { st.raw.pnames = null; }));
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-pstat.json"}, 8000) /* ADR-0071 */
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { if (j && j.v === 1) st.raw.pstat = j; }, function () { /* an older firmware */ }));
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-pools.json"}, 8000)
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { st.raw.plist = C.parsePoolList(j) ? j : {v: 1, p: [null, null, null, null, null, null, null, null], none: 1}; }));
                jobs.push(fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-pool.json"}, 8000)
                    .then(function (r) { return r.ok ? r.json() : null; }).then(function (j) { if (C.parsePoolWeb(j)) st.raw.poolWeb = j; }));
                st.slow = 3;
            } else st.slow--;
            var errs = [];
            /* krok 218 (ADR-0083, Libor 27. 12.: "stránka se načítá i 1 minutu"): the first load shows what
               has come already; one slow answer no longer holds back all the others */
            var first = !st.at && (!st.s || !!st.oldAt);
            if (first) { st.load = {n: 0, all: jobs.length, at: +nowF()}; render(); }
            function came() {
                if (!first || !st.load) return;
                st.load.n++;
                if (st.load.n >= st.load.all || !st.raw.estats || st.oldAt) { loadNote(); return; }
                st.s = C.derive(st.raw);
                if (st.view) loadNote(); else render(); /* the detail pages wait for everything */
            }
            return Promise.all(jobs.map(function (p) { return p.catch(function (e) { errs.push(e); }).then(came); })).then(function () {
                st.load = null;
                st.login = errs.some(function (e) { return e && e.login; });
                if (st.oldAt && (st.login || !estFail)) { st.oldAt = ""; if (st.login || !st.raw.estats) st.s = null; }
                if (st.login) sset("sh_last", "");
                else if (!estFail && st.raw.dash && st.raw.prof) sset("sh_last", JSON.stringify({v: C.VERSION, at: +nowF(), raw: st.raw}));
                st.err = estFail && !st.login ? T().neterr : "";
                if (st.raw.estats) { st.s = C.derive(st.raw); if (!estFail) { st.at = nowF(); st.win = C.winTrack(st.win, st.s.chips, +st.at); } }
                /* 0.8.16 krok 85: the fuse wait counts down every second between the reads */
                var fl = st.s && st.s.tune && st.s.tune.low;
                if (st.s) st.s.fuseEnd = fl && fl.state === "wait" ? +nowF() / 1000 + fl.s : 0;
                /* ADR-0045: the 155 W countdown goes on every second between the reads */
                st.povEnd = st.s && st.s.pover > 0 ? +nowF() + st.s.pover * 1000 : 0;
                /* 0.8.4: the update is done once the Nano answers with another version */
                if (st.up && st.up.phase === "restart" && !estFail && st.s && st.s.ver && st.s.ver !== st.up.from) {
                    st.up = {phase: "done", ver: st.s.ver};
                }
                /* ADR-0046: another mode runs – the firmware went back to factory, so does the page */
                var rk = st.s ? C.runSet(st.s) : -1;
                if (st.s && st.lastRun !== null && rk !== st.lastRun) {
                    manualClear(); st.chipMode = "auto"; st.chipSent = null; st.chipWant = null; st.voltWant = null;
                    st.voltSent = null; st.voltTarget = 0; st.nameForm = null; st.profTab = -1; st.renSlot = 0; st.dropSure = 0;
                    st.applyN = st.win ? st.win.n : -1; /* krok 68: the chips' values are from before the switch */
                    /* krok 77: the new mode's stored profile comes after 2 min of mining – count it down */
                    var nset = st.s.prof && st.s.prof.sets[rk];
                    st.cdAct = nset && nset.active && !srcOn(st.raw.src) ? {until: +nowF() + BOOST_DELAY_MS, k: "cdProf", done: "cdProfDone", v: {m: T().ci.mn[rk]}} : null;
                }
                if (st.s) st.lastRun = rk;
                if (st.s && st.s.rail && (!st.railSeen || st.railSeen.v !== st.s.rail)) st.railSeen = {v: st.s.rail, at: +nowF()};
                /* krok 120 (Libor 21. 12.: "pořád zůstaly manuálně předělané čipy"): the page kept the
                   chip shifts of the profile before; another profile of the same mode shows its own */
                var sig = C.profSig(st.s);
                if (st.s && st.lastSig && sig !== st.lastSig) {
                    manualClear(); st.chipMode = "auto"; st.chipSent = null; st.chipWant = null; st.voltWant = null; st.voltSent = null;
                }
                if (st.s) st.lastSig = sig;
                /* the starting point of the chip offsets: the profile of the running mode carries them */
                var mc = C.manualClock(st.manualAt, +nowF());
                if (st.s && !st.chipSent && mc && mc.state === "run" && st.manualSent && st.manualSent.length === 12) {
                    st.chipSent = st.manualSent.slice(); /* reloaded page: the shifts still run in the Nano */
                    st.chipWant = st.chipSent.slice(); st.chipMode = "manual";
                }
                if (mc && mc.state === "gone" && !editing()) manualClear();
                if (st.s && !st.chipSent) {
                    var rp = C.runProfile(st.s);
                    st.chipSent = sig === "job" ? [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] : rp ? rp.off.slice() : rk === 3 ? st.s.profOff.slice() : [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];
                    st.chipWant = st.chipSent.slice();
                }
                render();
                if (st.s && !st.login && !(st.s.app && st.s.app.factory)) zoneOnce();
            });
        };
        function loadText() { return fill(st.oldAt ? T().oldVals : T().loading, {at: st.oldAt || "", n: st.load.n, all: st.load.all, t: Math.max(0, Math.round((+nowF() - st.load.at) / 1000))}); }
        function loadNote() {
            var e = st.load && doc.getElementById && doc.getElementById("shc-load");
            if (e) e.textContent = loadText();
        }
        /* krok 218 (Libor 27. 12.: "chci aby se to načetlo okamžitě"): the main page opens with the last values
           this browser saw, marked with their time; only shown, nothing is decided by them */
        function lastValues() {
            try {
                var o = JSON.parse(sget("sh_last") || "null");
                if (!o || o.v !== C.VERSION || !o.raw || !o.raw.estats || st.view) return;
                var d = new Date(o.at), old = +nowF() - o.at;
                if (!(old >= 0 && old < 7 * 86400000)) return;
                st.oldAt = (old > 43200000 ? d.getDate() + ". " + (d.getMonth() + 1) + ". " : "") + d.getHours() + ":" + (d.getMinutes() < 10 ? "0" : "") + d.getMinutes();
                st.s = C.derive(o.raw);
            } catch (e) { st.oldAt = ""; st.s = null; }
        }
        K.start = function () {
            st.view = C.route(win.location && win.location.hash);
            lastValues();
            if (win.addEventListener) win.addEventListener("hashchange", function () {
                if (st.load) { st.s = null; st.oldAt = ""; } /* a detail page has controls: never on old or partial values */
                st.view = C.route(win.location.hash); st.msg = ""; render(); if (win.scrollTo) win.scrollTo(0, 0);
            });
            render();
            var loop = function () { K.refresh().then(function () {
                if (opt.loaded) { opt.loaded(); opt.loaded = null; } /* krok 218: the fonts after the data */
                st.timer = setT(loop, 10000);
            }); };
            loop();
            var second = function () { tick(); loadNote(); setT(second, 1000); };
            setT(second, 1000);
            return K;
        };
        K.state = st;
        /* 0.8.4: samples of the accepted difficulty of the active pool for "hashrate seen by the pool" */
        st.poolSamples = [];
        function poolSample(j) {
            var a = C.parsePools(j).filter(function (x) { return x.active; })[0];
            if (!a || typeof a.da !== "number") return;
            var t = +nowF(), l = st.poolSamples;
            if (l.length && (a.da < l[l.length - 1].da || a.url !== l[l.length - 1].url)) l.length = 0; /* restart or another pool */
            l.push({t: t, da: a.da, url: a.url});
            while (l.length > 2 && t - l[1].t >= 3600000) l.shift(); /* keep about the last hour */
        }
        /* the pool block: is the Nano connected, what the pool accepted, hashrate seen by the pool */
        function poolHtml() {
            var s = st.s || {pools: [], pool: {}}, t = T(), E = t.ps, a = s.pools.filter(function (x) { return x.active; })[0];
            var now = +nowF() / 1000, l = st.poolSamples, rows = [], rateNow = null, minutes = 0;
            if (l.length >= 2 && l[l.length - 1].t - l[0].t >= 300000) {
                minutes = Math.round((l[l.length - 1].t - l[0].t) / 60000);
                rateNow = C.poolThs(l[l.length - 1].da - l[0].da, (l[l.length - 1].t - l[0].t) / 1000);
            }
            var rateStart = a && s.elapsed ? C.poolThs(a.da, s.elapsed) : null;
            rows.push([E.active, a ? C.poolText(a.url) : "–", CY]);
            rows.push([t.si.worker, a ? a.user : "–"]);
            rows.push([E.conn, a ? E.connOn : E.connOff, a ? G : RED]);
            rows.push([E.last, a && a.last > 1e9 ? fill(E.ago, {t: C.agoText(now - a.last, E)}) : E.never, a && a.last > 1e9 && now - a.last > 600 ? AMB : G]);
            rows.push([E.acc, a ? String(a.acc) : "–", G]);
            rows.push([E.rej, a ? String(a.rej) : "–"]);
            rows.push([E.diff, a && a.diff ? fmt(a.diff, 0) : "–"]);
            rows.push([E.best, a && a.best ? fmt(a.best, 0) : "–"]);
            rows.push([E.block, a && a.height ? String(a.height) : "–"]);
            rows.push([E.rateStart, rateStart !== null ? fmt(rateStart, 2) + " TH/s" : "–", G]);
            rows.push([minutes ? fill(E.rateNow, {m: minutes}) : fill(E.rateNow, {m: 5}), rateNow !== null ? fmt(rateNow, 2) + " TH/s" : E.rateWait, G]);
            s.pools.filter(function (x) { return !x.active && x.url; }).forEach(function (x) {
                rows.push([fill(E.other, {n: x.n + 1}), C.poolText(x.url) + " · " + x.status]);
            });
            /* 0.8.8: the graphics on top, the rows below (Libor 11. 12.: "jen řádky – chce to grafiku") */
            return splitHtml() + sv2Html() + poolGfx() + kv(rows) + note(E.rateNote) + poolWebHtml();
        }
        /* 0.10.0 (ADR-0072): the Stratum V2 pools of the Nano: encrypted, connecting, or why not */
        function sv2Html() {
            var s = st.s, E = T().ps.v2, l = s && s.sv2 ? s.pools.filter(function (p) { return C.isV2(p.url); }) : [];
            if (!l.length) return "";
            return "<h3 class=\"sub0\">" + esc(E.t) + "</h3><div class=\"spl\">" + l.map(function (p) {
                var x = s.sv2[C.splitId(p.url, p.user)] || {st: 0, why: 0, ok: 0, bad: 0, code: ""}, k = x.why ? 3 : x.st;
                var cnt = x.ok || x.bad ? " · " + fill(E.acc, {n: x.ok}) + " · " + fill(E.rej, {n: x.bad}) + (x.bad && x.code ? " (" + x.code + ")" : "") : "";
                return "<div class=\"spr\"><div class=\"spn\"><b>" + esc(C.poolText(p.url)) + "</b><i>" + esc(p.user || "") + "</i></div>" +
                    "<div class=\"spp\"><b class=\"v2s\" style=\"color:" + [M, VI, G, RED][k] + "\">" + esc(E.st[k]) + "</b></div>" +
                    "<div class=\"spi\">" + esc(k === 3 ? fill(E.why[x.why] || "", {c: x.code || "–"}) + " " + E.more : ((k === 2 ? E.on : "") + cnt).replace(/^ · /, "")) + "</div></div>";
            }).join("") + "</div>";
        }
        function activePool() { return ((st.s && st.s.pools) || []).filter(function (p) { return p.active; })[0]; }
        function activeV2() { var p = activePool(); return !!(p && C.isV2(p.url)); }
        /* 0.9.0 (ADR-0068): what each pool of the split has and gets */
        function splitOn() { var x = st.s && st.s.split; return !!(x && x.state === "on"); }
        function splitHtml() {
            var w = st.s && st.s.split;
            if (w && w.state === "wait") return "<h3 class=\"sub0\">" + esc(T().ps.sp.t) + "</h3>" + note(T().po.splitWait, AMB); /* 0.10.5: set, but not running: said here too */
            if (!splitOn()) return "";
            var s = st.s, E = T().ps.sp;
            return "<h3 class=\"sub0\">" + esc(E.t) + "</h3><div class=\"spl\">" + s.split.p.map(function (x, i) {
                var p = s.pools.filter(function (q) { return q.n === i; })[0] || {}, on = x.st === 1 && x.pct > 0;
                if (!p.url) return "";
                return "<div class=\"spr\"><div class=\"spn\"><b>" + esc(C.poolText(p.url)) + "</b><i>" + esc(p.user || "") + "</i></div>" +
                    "<div class=\"spp\"><b style=\"color:" + (on ? G : x.pct ? VI : M) + "\">" + (x.pct && x.real !== null && s.ths ? fmt(s.ths * x.real / 100, 2) + " TH/s" : "–") + "</b><i>" +
                    esc(x.pct ? fill(E.set, {p: x.pct}) + (x.real !== null ? " · " + fill(E.real, {p: fmt(x.real, 1)}) : "") : E.back) + "</i></div>" +
                    "<div class=\"spb\"><i style=\"width:" + (x.pct && x.real !== null ? x.real : 0) + "%\"></i>" + (x.pct ? "<u style=\"left:" + x.pct + "%\"></u>" : "") + "</div>" +
                    "<div class=\"spi\">" + esc(x.pct ? E.st[x.st] : E.st[0]) + (x.pct ? " · " + esc(E.acc) + " " + (p.acc || 0) + " · " + esc(E.rej) + " " + (p.rej || 0) +
                    (C.poolPing(s, p, x.ping) ? " · " + esc(E.ping) + " " + C.poolPing(s, p, x.ping) + " ms" : "") : "") + "</div></div>";
            }).join("") + "</div>";
        }
        /* 0.8.7 (ADR-0035): what the pool's own website says (the Nano reads it every 5 min) */
        /* 0.8.8: Nano × pool bars (this Nano's row of the pool's web) and accepted / rejected */
        function poolGfx() {
            var s = st.s || {pool: {}}, E = T().ps, pw = s.poolWeb, d = pw && pw.d;
            var own = pw && (pw.me || (d && (d.workers || pw.ws.length) <= 1 ? d : null));
            /* 0.9.0: with the split this pool gets only its share of the Nano */
            var ap = (s.pools || []).filter(function (x) { return x.active; })[0], sx = splitOn() && ap && s.split.p[ap.n];
            var cmp = C.hbars([{label: E.cNano, v: sx && sx.real !== null ? s.ths * sx.real / 100 : s.ths, col: "#3ddc84"}, {label: E.cP1, v: own ? own.h1 : null, col: "#4169e1"},
                {label: E.cP1d, v: own ? own.h1d : null, col: "#3a5ccc"}, {label: E.cP7d, v: own ? own.h7d : null, col: "#2f4ba8"}], "TH/s");
            /* 0.8.9 (Libor 12. 12.): the ring explained (legend + tip), the pool's ping beside it, not at the bottom */
            var ping = C.poolPing(s, activePool(), s.pool.ping);
            return "<div class=\"pgfx\"><div><h3 class=\"sub0\">" + esc(E.cmp) + "</h3>" + cmp + "</div>" +
                "<div class=\"rings\"" + tipA(E.rTip) + "><h3 class=\"sub0\">" + esc(E.ring) + "</h3>" + C.ring(s.pool.acc, s.pool.rej, E.ring, E) + "</div>" +
                "<div class=\"pcol\"><div class=\"pping\"" + tipA(activeV2() ? E.v2.ping : E.pingTip) + "><h3 class=\"sub0\">" + esc(E.rPing) + "</h3><b style=\"color:" +
                (ping === null ? W : ping <= 100 ? G : ping <= 300 ? AMB : RED) + "\">" + (ping === null ? "–</b>" : ping + "</b><span>ms</span>") + "</div></div></div>";
            /* 0.8.12 (Libor 17. 12.): the Wi-Fi signal is in the Wi-Fi card, not in the pool's */
        }
        function poolWebHtml() {
            var s = st.s || {}, E = T().ps, pw = s.poolWeb, now = +nowF() / 1000, d = pw && pw.d;
            var head = "<h3 class=\"sub\">" + esc(E.web) + "</h3>";
            if (!pw) return head + note(E.wWait);
            if (!d) return head + note(pw.err === "not ckpool" ? E.wNot : E.wWait + (pw.err ? " (" + pw.err + ")" : ""));
            var th = function (v) { return v !== null && v !== undefined ? fmt(v, 2) + " TH/s" : "–"; };
            var ago = function (t) { return t > 1e9 ? fill(E.ago, {t: C.agoText(now - t, E)}) : E.never; };
            /* 0.8.8 (Libor 11. 12. 20:39): this Nano on its own; the whole address only when it has more workers */
            /* 0.8.9 (Libor 12. 12.: "vždy jen jednoho těžaře, toho, co k tomu patří"): only this Nano; the address
               itself only when it is this Nano's alone */
            var me = pw.me, many = (d.workers || pw.ws.length) > 1, own = me || (!many ? d : null), wname = pw.worker.indexOf(".") >= 0 ? pw.worker.slice(pw.worker.indexOf(".") + 1) : pw.worker;
            var block = function (x) {
                return kv([[E.w1h, th(x.h1), G], [E.w1d, th(x.h1d)], [E.w7d, th(x.h7d)],
                    [E.wLast, ago(x.last), x.last > 1e9 && now - x.last > 600 ? AMB : G], [E.wBest, x.best ? C.big(x.best) : "–"],
                    [E.wShares, x.shares ? C.big(x.shares) : "–"]]);
            };
            var out = head;
            if (own) out += "<h3 class=\"sub\">" + esc(fill(E.me, {w: wname || "–"})) + "</h3>" + block(own);
            else out += note(fill(E.notFound, {w: wname || "–"}), AMB);
            out += kv([[E.wAge, pw.at ? ago(pw.at) : "–", pw.at && now - pw.at > 900 ? AMB : null], [E.wSrc, pw.host]]);
            return out + (pw.err ? note(fill(E.wErr, {e: pw.err, t: C.agoText(now - pw.at, E)}), AMB) : "") + note(fill(E.wNote, {h: pw.host}));
        }
        K.poolWebHtml = poolWebHtml;
        K.poolHtml = poolHtml;
        function manualSet(sent) {
            st.manualAt = +nowF(); st.manualSent = sent;
            sset("sh_chip_at", String(st.manualAt)); sset("sh_chip_sent", JSON.stringify(sent));
        }
        function manualClear() {
            st.manualAt = 0; st.manualSent = null;
            sset("sh_chip_at", ""); sset("sh_chip_sent", "");
            if (st.fanAt) { st.fanAt = 0; sset("sh_fan_at", ""); }
        }
        /* krok 246 (Libor 30. 12. 23:21: a change of the fan alone did not start the 5 minutes): the chips settle again
           and their values are from before. While unsaved shifts run, the Nano gets a ping: its 15 min and those of
           the page start again together, as after a change of the voltage or MHz */
        function fanChanged() {
            var mc = C.manualClock(st.manualAt, +nowF()), sent = st.chipSent || st.manualSent;
            st.applyN = st.win ? st.win.n : 0;
            if (sent && st.manualAt && (editing() || mc && mc.state === "run"))
                return write("/api/v1/solarhash", {command: "sh-tune", parameter: "ping"}).then(function () { manualSet(sent.slice()); });
            st.fanAt = +nowF(); sset("sh_fan_at", String(st.fanAt));
            return Promise.resolve();
        }
        /* the settling after a change of the fan when no unsaved shifts run: nothing goes back by itself */
        function fanLine() {
            var E = T().ci, d = +nowF() - st.fanAt;
            if (!st.fanAt || d < 0 || d >= MAN_REVERT_MS) return "";
            return "<p class=\"cd" + (d < SETTLE_MS ? " v" : "") + "\">" + esc(d < SETTLE_MS ? fill(E.cdSettle, {t: C.mmss(SETTLE_MS - d)}) : E.cdSettled) + "</p>";
        }
        /* 0.8.2: the times of manual tuning, redrawn every second without redrawing the page */
        function rampLine() {
            var rail = st.s && st.s.rail, tg = st.voltTarget;
            if (!tg || !rail) return "";
            if (rail >= tg - 13) { st.voltTarget = 0; return ""; }
            /* krok 120 (Libor 21. 12.: an hour of "asi 0:10"): a rail that does not move is said so */
            if (st.railSeen && +nowF() - st.railSeen.at > 25000) {
                return "<p class=\"cd v\">" + esc(fill(st.s.w >= 146 ? T().ci.rampW : T().ci.rampF, {n: rail, t: tg, w: fmt(st.s.w, 0)})) + "</p>";
            }
            return "<p class=\"cd v\">" + esc(fill(T().ci.ramp, {n: rail, t: tg, s: C.mmss(Math.ceil((tg - rail) / 26) * 10000)})) + "</p>";
        }
        /* krok 77: a running action counts down every second: {until ms, k: text key, done: key, v: values} */
        function actLine() {
            var a = st.cdAct, E = T().ci;
            if (!a) return "";
            var left = a.until - +nowF();
            if (left <= -15000) { st.cdAct = null; return ""; }
            return "<p class=\"cd" + (left > 0 ? " v" : "") + "\">" + esc(left > 0 ? fill(E[a.k], Object.assign({t: C.mmss(left)}, a.v)) : fill(E[a.done], a.v)) + "</p>";
        }
        function cdStart(ms, k, done, v) { st.cdAct = {until: +nowF() + ms, k: k, done: done, v: v || {}}; }
        /* krok 77: a stored profile of the running mode is being edited (the firmware says so) */
        function editing() {
            var pp = st.s && st.s.prof, rk = C.runSet(st.s || {});
            return pp && rk >= 0 && pp.sets[rk] && pp.sets[rk].edit && pp.sets[rk].slots[pp.sets[rk].edit - 1] ? pp.sets[rk].edit : 0;
        }
        /* krok 238: the profile the page calls active is not what runs; a manual tuning or an edit runs its own point on purpose */
        function notRuns()
        {
            return st.chipMode !== "manual" && !editing() && C.profRuns(st.s) === 0;
        }
        function runTag()
        {
            var E = T().ci, no = notRuns();
            return "<em class=\"tg " + (no ? "v" : "on") + "\">" + esc(no ? E.notYet : E.running) +
                    "</em>";
        }
        /* 0.8.51 (Libor 23. 12. 23:58): what the Nano does when it switches between the tuned one and the original */
        function swStart(n, on, p, u, from, no) {
            var s = st.s || {}, mean = function (a) { return a.reduce(function (x, y) { return x + y; }, 0) / 12; };
            /* from what runs (the original or another tuned one, ADR-0067) to what will */
            var d = mean(on ? u.off : p.off) - mean(from ? from.off : p.off);
            if (!s.freq || !s.rail || !p.v) return;
            st.sw = {at: +nowF(), n: n, on: on, no: no, b: Math.round(s.freq + d), w: on && u.mv || p.v, ok: 0};
        }
        function swLine() {
            var w = st.sw, s = st.s, E = T().ci, now = +nowF();
            if (!w || !s) return "";
            var name = fill(E.swP[w.on ? 1 : 0], {n: w.n, i: w.no});
            if (!w.ok && s.freq && Math.abs(s.freq - w.b) <= 5 && s.rail && Math.abs(s.rail - w.w) <= 13) w.ok = now;
            if (w.ok ? now - w.ok > 60000 : now - w.at > 900000) { st.sw = null; return ""; }
            return "<p class=\"cd" + (w.ok ? "" : " v") + "\">" + esc(w.ok ? fill(E.swDone, {p: name}) :
                fill(E.sw, {p: name, a: s.freq || "–", b: w.b, v: s.rail || "–", w: w.w, t: C.mmss(now - w.at)})) + "</p>";
        }
        /* the first 2 min of mining run factory settings (SH_TUNE_APPLY_DELAY_MS) */
        function bootLine() {
            var s = st.s, rk = C.runSet(s || {}), set = s && s.prof && rk >= 0 ? s.prof.sets[rk] : null;
            if (!set || !set.active || !(s.elapsed >= 0) || srcOn(st.raw.src) || isLocked() || st.cdAct) return "";
            var left = BOOST_DELAY_MS - s.elapsed * 1000 - (st.at ? +nowF() - +st.at : 0);
            return left > 0 ? "<p class=\"cd v\">" + esc(fill(T().ci.boot, {t: C.mmss(left)})) + "</p>" : "";
        }
        function cdHtml() {
            return bootLine() + swLine() + (st.sw ? "" : rampLine()) + actLine() + cdHtml0();
        }
        function cdHtml0() {
            var E = T().ci, mc = C.manualClock(st.manualAt, +nowF()), ed = editing();
            if (ed && st.manualAt) { /* krok 77: editing never runs out */
                var d = +nowF() - st.manualAt;
                return "<p class=\"cd" + (d < SETTLE_MS ? " v" : "") + "\">" + esc(d < SETTLE_MS ? fill(E.cdSettle, {t: C.mmss(SETTLE_MS - d)}) : E.cdSettled) + "</p>" +
                    "<p class=\"cd\">" + esc(fill(E.cdEdit, {n: ed})) + "</p>";
            }
            if (!mc || mc.state === "gone") return fanLine();
            if (mc.state === "expired") return "<p class=\"cd w\">" + esc(fill(E.cdExpired, {t: C.mmss(mc.boost)})) + "</p>";
            if (mc.state === "back") return "<p class=\"cd\">" + esc(E.cdBack) + "</p>";
            return "<p class=\"cd" + (mc.settle > 0 ? " v" : "") + "\">" + esc(mc.settle > 0 ? fill(E.cdSettle, {t: C.mmss(mc.settle)}) : E.cdSettled) + "</p>" +
                "<p class=\"cd w\">" + esc(fill(E.cdRevert, {t: C.mmss(mc.revert)})) + " " +
                "<button type=\"button\" class=\"b\" data-a=\"chips-extend\"" + (st.busy ? " disabled" : "") + tipA(E.tExtend) + ">" + esc(E.extend) + "</button></p>";
        }
        K.cdHtml = cdHtml;
        /* krok 68: when the chips' next measurement comes, and whether it is from before the change */
        function winHtml() {
            var E = T().ci, w = st.win, now = +nowF(), g = C.winStage(w, st.applyN), left = C.winLeft(w, now);
            var t = left === null ? "" : C.mmss(left), l = w && w.len ? C.mmss(Math.round(w.len / 5000) * 5000) : "";
            var next = left === null ? E.winWait : left > 0 ? fill(E.winNext, {t: t, l: l}) : fill(E.winSoon, {l: l});
            if (g === 0) return "<p class=\"cd v\">" + esc(left === null ? E.winOldU : fill(E.winOld, {t: left > 0 ? t : "0:05", l: l})) + "</p>";
            if (g === 1) return "<p class=\"cd v\">" + esc(left === null ? E.winMixedU : fill(E.winMixed, {t: left > 0 ? t : "0:05"})) + "</p>";
            return (st.applyN >= 0 ? "<p class=\"cd\">" + esc(E.winClean) + "</p>" : "") + "<p class=\"cd v\">" + esc(next) + "</p>";
        }
        K.winHtml = winHtml;
        function tick() {
            if (st.s && st.s.fuseEnd) { /* krok 85 */
                var fw = doc.getElementById && doc.getElementById("shc-fw");
                if (fw) fw.innerHTML = esc(C.fill(T().al.fuseWait, {t: P.clock(st.s.fuseEnd - (+nowF()) / 1000)}));
            }
            if (st.sigEnd && st.s && st.s.signal) { /* ADR-0103 */
                var sg = doc.getElementById && doc.getElementById("shc-sg");
                if (sg) sg.innerHTML = sigLast(T().sg, st.s.signal);
            }
            if (st.povEnd) { /* ADR-0045 */
                var pe = doc.getElementById && doc.getElementById("shc-pov");
                if (pe) pe.innerHTML = esc(povLeft());
            }
            if (st.view === "aktualizace" && st.up && st.up.phase === "restart") {
                var cd = doc.getElementById && doc.getElementById("shc-cd");
                if (cd) cd.innerHTML = upLine();
            }
            var sj = st.view === "zdroj" && st.raw.src, se = sj && /warm|settle|load|hold/.test(sj.state) && doc.getElementById &&
                doc.getElementById("shc-src");
            if (se) se.innerHTML = note(srcText(sj, T().src, T().modes, sj.state, (sj.mv / 1000).toFixed(1)), VI) + note(srcEta(sj, T().src), VI);
            if (st.view === "cipy") {
                var we = doc.getElementById && doc.getElementById("shc-win");
                if (we) we.innerHTML = winHtml();
            }
            if (st.view === "cipy" && (st.manualAt || st.voltTarget || st.cdAct || st.fanAt)) {
                var el2 = doc.getElementById && doc.getElementById("shc-cd");
                if (el2) el2.innerHTML = cdHtml();
                var mc = C.manualClock(st.manualAt, +nowF());
                /* the firmware undid the unsaved shifts: start again from the stored Boost (krok 77: not while editing) */
                if (mc && mc.state === "gone" && !editing()) { manualClear(); st.chipSent = null; st.chipWant = null; st.chipMode = "auto"; render(); }
            }
        }
        K.tick = tick;

        /* ---- rendering ---- */
        var esc = C.esc, fmt = C.fmt, fill = C.fill;
        function a(href, cls, inner, label, tip) {
            return "<a href=\"" + href + "\" class=\"" + cls + "\"" + (label ? " aria-label=\"" + esc(label) + "\"" : "") +
                (tip ? " data-tip=\"" + esc(tip) + "\"" : "") + ">" + inner + "</a>";
        }
        /* ADR-0045 (Libor 17. 12.): over 155 W the warning with the countdown; after the 155 W
           restart, until acknowledged or for a day, the request to change the settings */
        function povLeft() {
            var left = st.povEnd ? Math.ceil((st.povEnd - (+nowF())) / 1000) : 0;
            return left > 0 ? fill(T().al.poverLeft, {s: left}) : T().al.poverNow;
        }
        function poverBanner() {
            var s = st.s, A = T().al, h = "", pl = s && s.plast;
            if (!s || !s.ok) return "";
            if (s.pover > 0)
                h += "<p class=\"msg err pov\" role=\"alert\"><b>" + esc(A.pover) + "</b> <span id=\"shc-pov\">" + esc(povLeft()) + "</span></p>";
            if (C.plastShown(pl, +nowF() / 1000) && st.acked.indexOf("plast" + pl.t) < 0)
                h += "<p class=\"msg err pov\" role=\"alert\">" + esc(fill(A.plast, {t: C.hhmm(pl.t), w: pl.w})) + " " +
                    a("#/vykon", "", esc(A.plastLink)) + "</p>";
            return h;
        }
        function tipA(tip) { return tip ? " data-tip=\"" + esc(tip) + "\"" : ""; }
        function btn(id, text, on, extra) {
            return "<button type=\"button\" class=\"b" + (on ? " on" : "") + "\" data-a=\"" + id + "\"" + (st.busy ? " disabled" : "") + (extra || "") + ">" + esc(text) + "</button>";
        }
        /* r[4] (krok 190): the end of the value that is always seen, r[1] before it is cut when there is no room */
        function kv(rows) {
            return "<div class=\"kv\">" + rows.map(function (r) {
                return "<div" + (r[3] ? " data-tip=\"" + esc(r[3]) + "\"" : "") + "><span>" + esc(r[0]) + "</span><b" + (r[2] ? " style=\"color:" + r[2] + "\"" : "") + (r[4] ? " class=\"cut\"><em>" + esc(r[1]) + "</em>" + esc(r[4]) : ">" + esc(r[1])) + "</b></div>";
            }).join("") + "</div>";
        }
        function panel(span, title, body) { return "<section class=\"pn s" + span + "\"><h2>" + esc(title) + "</h2>" + body + "</section>"; }
        function big(lab, v, u, col) {
            return "<div class=\"big\"><span>" + esc(lab) + "</span><b style=\"color:" + (col || W) + "\">" + esc(v) + "</b><i>" + esc(u || "") + "</i></div>";
        }
        function note(t, col) { return "<p class=\"nt\"" + (col ? " style=\"color:" + col + "\"" : "") + ">" + esc(t) + "</p>"; }
        /* ADR-0047: the status light – on / off, what it shows now, what each colour means */
        /* 0.8.18 krok 91 (ADR-0049): the sounds – all on / off, each, a test; quiet = the light's dark hours */
        function soundPanel(s, E) {
            var so = s && s.sound, O = E.so, sc = s && s.light && s.light.sch;
            if (!so) return later(NEXT.sound, E.laterSound);
            /* krok 94 (Libor 19. 12.): the buzzer only ticks for VÝSTRAHA and the 155 W countdown */
            var rows = ["warn", "pov"].map(function (k) {
                return "<div class=\"sor\"><span>" + esc(O.kinds[k]) + "</span>" + btn("so-" + k + "-on", O.yes, so.ev[k]) + btn("so-" + k + "-off", O.no, !so.ev[k]) +
                    btn("so-test-" + k, O.test, false, tipA(O.tTest)) + "</div>";
            }).join("");
            /* 0.8.20 krok 100 (Libor 19. 12.): a sound for every change; ZKUSIT each; tones or the beep */
            if (so.ev.chg !== null && so.ev.chg !== undefined)
                rows += "<div class=\"sor\"><span>" + esc(O.kinds.chg) + "</span>" + btn("so-chg-on", O.yes, so.ev.chg) + btn("so-chg-off", O.no, !so.ev.chg) + "</div>" +
                    "<div class=\"bt\">" + btn("so-test-chg", O.test + " " + O.tChg, false, tipA(O.tTest)) + btn("so-test-save", O.test + " " + O.tSave, false, tipA(O.tTest)) +
                    btn("so-test-rej", O.test + " " + O.tRej, false, tipA(O.tTest)) + "</div>";
            return "<div class=\"bt\">" + btn("so-on", O.on, so.on) + btn("so-off", O.off, !so.on) + "</div>" + (so.on ? "" : note(O.allOff, AMB)) + rows +
                note(sc && sc.on ? fill(O.quiet, {f: sc.from, t: sc.to}) : O.quietNone) + note(O.how);
        }
        /* 0.8.45 (Libor 23. 12.: "bídné, žádné informace"): the light and sounds at a glance */
        function lightTile(s, E) {
            var L = E.tl, l = s.light, so = s.sound, sc = l && l.sch, led = s.led, mine = led ? P.ledShown(led) : null, dark = led && led.mode === 1;
            var dot = function (c) { return c ? "<i class=\"ld\" style=\"background:" + c + "\"></i>" : ""; };
            var row = function (k, v, c) { return "<div><span>" + esc(k) + "</span><b>" + dot(c) + esc(v) + "</b></div>"; };
            var h = row(L.mode, led ? (dark ? E.dark : E.day) : "–");
            if (led) h += row(L.mine, (E.effects[led.effect] || "–") + (led.effect ? " · " + (led.bright || 100) + " %" : ""), led.effect ? mine : null);
            if (l) {
                var out = dark || (sc && sc.dark && !(sc.exc && l.on && (l.state === "pover" || l.state === "block")));
                h += row(L.shows, out ? L.now : l.on ? E.stShort[l.state] || l.state : L.off, out ? null : l.on && SL_ST[l.state] !== undefined ? SL_COL[SL_ST[l.state]] : mine);
                if (sc) h += row(L.dark, sc.on ? sc.from + "–" + sc.to : L.never);
            }
            if (so) h += row(L.sounds, (so.on && ["warn", "pov", "chg"].filter(function (k) { return so.ev[k]; }).map(function (k) { return L.k[k]; }).join(", ")) || L.mute);
            return "<div class=\"kv\">" + h + "</div>";
        }
        function stateLight(s, E) {
            var l = s && s.light;
            if (!l) return note(E.stOld);
            var dark = s.led && s.led.mode === 1, sc = l.sch || {on: false, from: "", to: "", exc: false, dark: false};
            var now = dark ? E.darkNote : sc.dark && !(sc.exc && l.on && (l.state === "pover" || l.state === "block")) ? fill(E.schDark, {f: sc.from, t: sc.to}) :
                !l.on ? E.stOffNow : E.stNames[l.state] || l.state;
            return "<div class=\"bt\">" + btn("sl-on", E.stOn, l.on, tipA(E.tStOn)) + btn("sl-off", E.stOff, !l.on, tipA(E.tStOff)) + "</div>" +
                note(fill(E.stNow, {s: now})) +
                "<h3 class=\"pa\">" + esc(E.schT) + "</h3><div class=\"g2\"><label>" + esc(E.schFrom) + " <input type=\"time\" id=\"shc-lf\" value=\"" + esc(sc.from || "22:00") + "\"></label>" +
                "<label>" + esc(E.schTo) + " <input type=\"time\" id=\"shc-lt\" value=\"" + esc(sc.to || "07:00") + "\"></label></div>" +
                "<div class=\"bt\">" + btn("sl-sched", E.schSave, sc.on, tipA(E.tSchSave)) + btn("sl-nosched", E.schOff, !sc.on, tipA(E.tSchOff)) + "</div>" +
                note(sc.on ? fill(E.schIs, {f: sc.from, t: sc.to}) : E.schNone) +
                "<h3 class=\"pa\">" + esc(E.excT) + "</h3><div class=\"bt\">" + btn("sl-exc-on", E.excOn, sc.exc) + btn("sl-exc-off", E.excOff, !sc.exc) + "</div>" +
                "<ul class=\"slg\">" + E.stLegend.map(function (x, i) { return "<li><i style=\"background:" + (SL_COL[i] || (s.led ? P.ledShown(s.led) : G)) + "\"></i>" + esc(fill(x, {c: E.colN[C.colourName(s.led)]})) + "</li>"; }).join("") + "</ul>" +
                note(E.stNote);
        }
        function later(v, what) { return "<p class=\"later\">" + esc(what ? what + " – " : "") + esc(fill(T().later, {v: v})) + "</p>"; }
        function msgLine() { return st.msg ? "<p class=\"msg" + (st.msgErr ? " err" : "") + "\" role=\"status\">" + esc(st.msg) + "</p>" : ""; }
        function tcol(t) { return t >= 105 ? RED : t >= 95 ? AMB : G; }

        function header() {
            var s = st.s || {}, t = T(), al = st.load ? {warn: [], caut: []} : C.alerts(st.s, t, +nowF() / 1000), mode = s.power || "";
            var warnLit = C.lit(al.warn, st.acked), cautLit = C.lit(al.caut, st.ackedC);
            /* 0.8.12 (Libor 17. 12.): VÝSTRAHA, POZOR, TH/s, MHz, J/TH, W, °C MAX, CHYBY Ø, ODMÍT. % – [label, value, tip, colour] */
            var P1 = t.tip, cs = C.chipStats(s.chips);
            var lcd = [[t.lcd.ths, fmt(s.ths, 2), P1.ths], [t.lcd.mhz, s.freq !== null && s.freq !== undefined ? String(s.freq) : "–", P1.mhz],
                [t.lcd.jth, fmt(s.jth, 1), P1.jth],
                [t.lcd.w, fmt(s.w, 0), P1.w], [t.lcd.tmax, s.tmax !== null && s.tmax !== undefined ? String(s.tmax) : "–", P1.tmax],
                [t.lcd.err, cs ? fmt(cs.avg, 2) : "–", P1.err, cs && cs.avg > 2.5 ? AMB : ""],
                [t.lcd.rej, C.pct(s.pool && s.pool.rejPct), P1.rej]];
            var mw = function (k) { return "<span class=\"mb" + (mode === k ? " on" : "") + "\">" + esc(t.modes[k]) + "<i></i></span>"; };
            var master = function (cls, lit, txt, tip) {
                return a("#/vystrahy", "ms " + cls + (lit ? " lit" : ""), esc(txt).replace("\n", "<br>"), txt.replace("\n", " "), tip);
            };
            /* 0.8.1 (Libor 11. 12.): MASTER WARN / CAUT once, on the left; free space on the right */
            return "<header class=\"gs\">" + master("w", warnLit, t.warn, P1.warn) + master("c", cautLit, t.caut, P1.caut) +
                "<div class=\"lcds\">" + lcd.map(function (x) {
                    return "<div" + tipA(x[2]) + "><span>" + esc(x[0]) + "</span><b" + (x[3] ? " style=\"color:" + x[3] + "\"" : "") + ">" + esc(x[1]) + "</b></div>";
                }).join("") + "</div>" +
                a("#/vykon", "modes", ["low", "mid", "high", "boost", "standby"].map(mw).join(""), t.pages.vykon, P1.modes) +
                "<span class=\"gap\"></span>" + flags() +
                "<button type=\"button\" class=\"lo\" data-a=\"logout\"" + tipA(P1.logout) + ">" + esc(t.logout) + "</button></header>";
        }
        /* 0.8.2 (Libor 11. 12.): language by flag, next to ODHLÁSIT */
        function flags() {
            var f = function (l, svg) {
                return "<button type=\"button\" class=\"fl" + (st.lang === l ? " on" : "") + "\" data-a=\"lang-" + l + "\" aria-label=\"" +
                    esc(LANG_NAMES[l]) + "\"" + (st.lang === l ? " aria-pressed=\"true\"" : "") + tipA(LANG_NAMES[l]) + ">" + svg + "</button>";
            };
            return "<span class=\"fls\">" + f("cs", FLAG_CS) + f("en", FLAG_EN) + "</span>";
        }
        function disp(href, title, inner, cap, cls, tip) {
            return a("#/" + href, "dp", "<div class=\"sq" + (cls ? " " + cls : "") + "\"><span class=\"dt\">" + esc(title) + "</span>" + inner + "</div><span class=\"cap\">" + esc(cap) + " ›</span>", title, tip || T().tip[href]);
        }
        function cockpit() {
            var s = st.s || {chips: [], pool: {}}, t = T(), D = t.d;
            var tgt = s.fan && s.fan.target && s.workmode >= 0 ? s.fan.target[s.workmode] : 0, lim = C.powerLimits(s);
            var part = !!st.load && !st.oldAt; /* krok 218: not all has come – nothing that is only a default */
            var vy = disp("vykon", D.vykon,
                "<div class=\"gw\" style=\"width:78%\">" + C.gaugeSvg((s.ths || 0) / TH_MAX, null, null, t.gauge) +
                "<div class=\"gn\"><b>" + fmt(s.ths, 2) + "</b><i>TH/s</i></div></div>" +
                "<div class=\"gs1\">" + D.avg + " " + fmt(s.avgThs, 2) + "</div>" +
                /* 0.8.12 (Libor 17. 12.): the common chip rail voltage (estats PS[5], mV) between MHz and J/TH */
                "<div class=\"row2\"><span>" + (s.freq ? s.freq + " MHz" : "–") + "</span><span>" + (s.rail ? s.rail + " mV" : "– mV") + "</span><span>" +
                fmt(s.jth, 1) + " J/TH</span></div>", D.vykon);
            var te = disp("teploty", D.teploty,
                "<div class=\"th3\"><div>" + C.thermoSvg(s.tmax, D.max) + "<b style=\"color:" + tcol(s.tmax) + "\">" + (s.tmax !== null && s.tmax !== undefined ? s.tmax : "–") + "°C</b><i>" + D.max + "</i></div>" +
                "<div>" + C.thermoSvg(s.tavg, D.mean) + "<b style=\"color:" + tcol(s.tavg) + "\">" + (s.tavg !== null && s.tavg !== undefined ? s.tavg : "–") + "°C</b><i>" + D.mean + "</i></div>" +
                "<div>" + C.segSvg((s.fanPct || 0) / 100, D.vent) + "<b>" + (s.fanPct !== null && s.fanPct !== undefined ? s.fanPct : "–") + " %</b><i>" + D.vent + "</i></div></div>" +
                "<div class=\"gs1\">" + (part ? "–" : fill(D.protect, {t: tgt || 90})) + "</div>", D.teploty);
            /* 0.8.20 krok 102 (Libor 19. 12. 18:45): volts in the dial (bigger figure), watts in the bar */
            var zd = disp("zdroj", D.zdroj,
                "<div class=\"zr\"><div class=\"gw\" style=\"flex:1\">" + C.voltGaugeSvg(s.vin, D.vin) +
                "<div class=\"gn gv\"><b style=\"color:" + C.voltCol(s.vin || 0, true) + "\">" + fmt(s.vin, 2) + "</b><i>V " + esc(D.vin) + "</i></div></div>" +
                "<div>" + C.wattBarSvg(s.w, D.pwr) + "<b class=\"zw\" style=\"color:" + C.wattCol(s.w || 0, true) + "\">" + fmt(s.w, 0) + " W</b><i>" + D.pwr + "</i></div></div>" +
                "<div class=\"gs1\">" + (part ? "–" : lim.search ? (lim.amber > W_SEARCH ? fill(D.guardL, {g: fmt(lim.amber - 0.6, 1), l: lim.amber - 2}) : D.guardS) : lim.guarded ? D.guard : s.power === "boost" && s.tune && s.tune.profile && s.tune.profile.unguarded ? t.ci.onlyT : isLocked() ? D.guardFree : D.guardOff) + "</div>", D.zdroj);
            /* 0.8.11 (Libor 12. 12.): the chips at the top, under them the errors of all, best, worst */
            var cs = C.chipStats(s.chips), pc = function (v) { return fmt(v, 2) + " %"; };
            var ci = disp("cipy", D.cipy, "<div class=\"cg\">" + (s.chips.length ? s.chips.map(function (c) {
                var warm = c.temp >= 99 || c.err > 2.5;
                return "<div class=\"cc" + (warm ? " w" : "") + "\"><i>" + t.chip + c.n + "</i><b>" + c.temp + "°</b></div>";
            }).join("") : "<p class=\"nt\">–</p>") + "</div>" + (cs ? kv([
                [D.errAvg, pc(cs.avg), cs.avg > 2.5 ? AMB : G],
                [D.best, fill(D.chipShort, {c: cs.best.n}) + " · " + pc(cs.best.err), G],
                [D.worst, fill(D.chipShort, {c: cs.worst.n}) + " · " + pc(cs.worst.err), cs.worst.err > 2.5 ? AMB : G]]) : ""), D.cipy, "top");
            var q = s.net && s.net.qual !== null ? s.net.qual : null;
            var bars = [0, 1, 2, 3].map(function (i) {
                return "<span style=\"height:" + (14 + i * 10) + "px;background:" + (q !== null && q > i * 25 ? G : DIM) + "\"></span>";
            }).join("");
            /* 0.8.12 (Libor 17. 12.): POOL and SÍŤ are two displays; krok 190: the real shares */
            var sg = C.signV2(s), R = t.tip.r, ap = (s.pools || []).filter(function (x) { return x.active; })[0];
            var po = disp("sit", D.poolCap, kv(C.poolRowsNow(s).map(function (x, i) {
                return [fill(D.poolN, {n: i + 1}), x.name || "–", x.pct > 0 ? CY : null, (x.name ? x.name + " – " : "") + R.poolN, x.pct === null ? "" : " · " + x.pct + " %"];
            }).concat([
                [D.bestSh, C.bigShort(ap && ap.best), G, R.best],
                [D.acc, s.pool.acc !== undefined ? String(s.pool.acc) : "–", G, R.acc],
                [D.rej, s.pool.rej !== undefined ? String(s.pool.rej) : "–", null, R.rej],
                [D.ping, C.poolPing(s, ap, s.pool.ping) !== null ? C.poolPing(s, ap, s.pool.ping) + " ms" : "–", null, ap && C.isV2(ap.url) ? t.ps.v2.ping : R.ping]])) +
                /* krok 187 (Libor 24. 12. 13:10): under the answer time, big, in the colour of pool 1; violet while
                   the connection comes back (krok 193) */
                (sg ? "<div class=\"nip v2\" data-tip=\"" + esc(sg === "on" ? R.v2 : R.v2again) + "\"><b style=\"color:" + (sg === "on" ? CY : VI) + "\">STRATUM V2</b></div>" : ""), D.poolCap, sg ? "top v2" : "top", t.tip.pool);
            var qc = q === null ? null : q >= 60 ? G : q >= 35 ? AMB : RED;
            var si = disp("sit", D.sit, "<div class=\"net\"><div class=\"bars\">" + bars + "</div><div><i>" + D.wifi + "</i>" +
                "<b data-tip=\"" + esc(R.dbm) + "\">" + (s.net && s.net.level !== null ? s.net.level + " dBm" : "–") + "</b>" +
                "<b data-tip=\"" + esc(R.qual) + "\"" + (qc ? " style=\"color:" + qc + "\"" : "") + ">" + (q !== null ? q + " %" : "–") + "</b></div></div>" +
                /* 0.8.15 (Libor 19. 12.): the IP address under its label, bigger; the signal higher */
                "<div class=\"nip\"><i>" + esc(D.ip) + "</i><b data-tip=\"" + esc(R.ip) + "\">" + esc(win.location && win.location.hostname || "–") + "</b></div>", D.sit);
            /* 0.8.12 (Libor 17. 12.): DEN · ZDRAVÍ moved to the pedestal (bottom left), five displays here */
            return "<div class=\"row6\">" + vy + te + zd + ci + po + si + "</div>" + (part ? "" : pedestal());
        }
        /* DEN · ZDRAVÍ: the Nano clock decides the night mode; the browser clock only when the Nano has none */
        function denBody() {
            var s = st.s || {chips: [], pool: {}}, t = T(), D = t.d;
            var nt = st.s && st.s.night, now = nowF(), ck = s.fan && s.fan.clock, hh = ck ? ck.h : now.getHours(), mm = ck ? ck.m : now.getMinutes();
            var bands = C.dayBands(nt).map(function (b) {
                return "<span style=\"flex:" + (b.to - b.from) + ";background:" + (b.night ? "#1c3a5a" : "#1e4a2c") + "\"></span>";
            }).join("");
            var trips = s.health && s.health.kinds.safety ? s.health.kinds.safety.today : 0;
            return "<b class=\"clk\">" + (hh < 10 ? "0" : "") + hh + ":" + (mm < 10 ? "0" : "") + mm + "</b>" +
                "<div class=\"band\">" + bands + "<em style=\"left:" + ((hh + mm / 60) / 24 * 100).toFixed(1) + "%\"></em></div>" +
                "<div class=\"gs1\" style=\"color:" + CY + "\">" + (nt && nt.mode >= 0 ? fill(D.night, {m: t.modeName[["low", "mid", "high", "standby"][nt.mode] || "low"].toUpperCase(), f: nt.from, t: nt.to}) : D.nightOff) + "</div>" +
                "<div class=\"gs1\" style=\"color:" + (trips ? AMB : G) + "\">" + (trips ? fill(D.healthN, {n: trips}) : D.health0) + "</div>" + wearBar(s.flash, D);
        }
        /* krok 240 (Libor 30. 12.): how much of the flash is worn, a horizontal bar under the rest */
        function wearBar(f, D) {
            var col = !f ? null : f.ro || f.pct >= 90 ? RED : f.pct >= 70 ? AMB : G;
            var p = !f ? "–" : f.pct > 0 && f.pct < 0.1 ? "&lt; " + fmt(0.1, 1) : fmt(f.pct, f.pct < 10 ? 1 : 0);
            var tip = !f ? "" : f.ro ? D.wearRoTip : fill(D.wearTip, {p: p, n: f.ec, l: f.life, b: f.bad});
            return "<div class=\"wear\"" + (tip ? tipA(tip) : "") + "><span>" + D.wear + "</span><span class=\"wb\">" +
                (f ? "<i style=\"width:" + (f.ro ? 100 : f.pct).toFixed(1) + "%;background:" + col + "\"></i>" : "") + "</span><span" + (col ? " style=\"color:" + col + "\"" : "") + ">" +
                (f && f.ro ? D.wearRo : p + (f ? " %" : "")) + "</span></div>";
        }
        function pedestal() {
            var s = st.s || {chips: [], pool: {}}, t = T(), L = t.lamps, al = st.load ? {warn: [], caut: []} : C.alerts(st.s, t, +nowF() / 1000);
            var low = s.tune && s.tune.low, auto = s.tune && s.tune.auto;
            var TL = t.tip.l, lk = ["pool", "wifi", "chips", "boost", "guard", "fan", "night", "chipErr", "fuse", "standby", "search", "wifiReset"], li = 0;
            var lamp = function (txt, col) {
                var tip = TL[lk[li++]], sty = col ? "color:" + col + ";border-color:" + col : "";
                /* krok 88 (Libor 19. 12.): a light lit amber or red opens Výstrahy, where it says why */
                if (col === RED || col === AMB)
                    return "<a href=\"#/vystrahy\" class=\"lp\"" + tipA(tip) + " style=\"" + sty + "\">" + esc(txt) + "</a>";
                return "<span class=\"lp\"" + tipA(tip) + " style=\"" + sty + "\">" + esc(txt) + "</span>";
            };
            var poolOk = s.pool.status !== undefined && s.pool.status !== null && !al.caut.some(function (x) { return x.key === "pool"; });
            var lamps = [lamp(L.pool, poolOk ? G : null), lamp(L.wifi, s.net && s.net.qual >= 30 ? G : null),
                lamp(L.chips, s.chips.length && s.chipsWorking === 12 ? G : null), lamp(L.boost, s.power === "boost" ? G : null),
                lamp(low && low.n ? L.guard + " −" + low.n : L.guard, low && low.state === "run" ? G : null),
                lamp(L.fan, s.fan && !s.fan.fixed ? G : null),
                lamp(s.night && s.night.mode >= 0 ? L.night + " " + s.night.from + "–" + s.night.to : L.night, s.night && s.night.mode >= 0 ? CY : null),
                lamp(L.chipErr, al.caut.some(function (x) { return /^err/.test(x.key); }) ? AMB : null),
                lamp(L.fuse, low && (low.state === "stop" || low.state === "wait") ? RED : null),
                lamp(L.standby, s.power === "standby" ? CY : null),
                lamp(L.search, auto && /^(run|use|chip)$/.test(auto.state) ? G : null),
                lamp(L.wifiReset, s.health && s.health.kinds.wifi && s.health.kinds.wifi.today ? AMB : null)];
            var P0 = t.ped;
            var day = C.today(s.hist, +nowF());
            /* 0.8.12 (Libor 17. 12.): uptime, energy and restarts for the day, week and month; the
               pool numbers are on the POOL display */
            var ST = t.tip.st, pr = C.periods(s.days, s.histNow || Math.floor(+nowF() / 1000));
            var kwh = function (v) { return fmt(v, 2) + " kWh"; };
            var stat = kv([[P0.elapsed, C.upText(s.elapsed), null, ST.elapsed],
                [P0.eDay, pr ? kwh(pr.e.d) : s.hist ? kwh(day.kwh) : "–", G, ST.eDay],
                [P0.eWeek, pr ? kwh(pr.e.w) : "–", G, ST.eWeek], [P0.eMonth, pr ? kwh(pr.e.m) : "–", G, ST.eMonth],
                [P0.rDay, pr ? String(pr.r.d) : "–", null, ST.rDay],
                [P0.rWeek, pr ? String(pr.r.w) : "–", null, ST.rWeek], [P0.rMonth, pr ? String(pr.r.m) : "–", null, ST.rMonth]]);
            var hist = s.hist && day.n ? C.histSvg(day, new Date(+nowF()).getHours(), P0) + "<p class=\"nt\">" + esc(fill(P0.histAvg, {v: fmt(day.ths, 2), p: day.pool !== null ? fmt(day.pool, 2) : "–"})) + "</p>"
                : note(P0.histNone);
            return "<div class=\"ped\"><div class=\"p3\">" +
                "<div class=\"pd\"><span class=\"dt\"" + tipA(t.tip.lamps) + ">" + esc(P0.lamps) + "</span><div class=\"lamps\">" + lamps.join("") + "</div></div>" +
                "<div class=\"pd\"" + tipA(t.tip.hist) + "><span class=\"dt\">" + esc(P0.hist) + "</span>" + hist + "</div>" +
                "<div class=\"pd\"" + tipA(t.tip.stat) + "><span class=\"dt\">" + esc(P0.stat) + "</span>" + stat + "</div></div>" +
                "<div class=\"p3\">" + a("#/den", "pd lk dn", "<span class=\"dt\">" + esc(t.d.den) + " ›</span>" + denBody(), t.d.den, t.tip.den) +
                a("#/svetlo", "pd lk", "<span class=\"dt\">" + esc(P0.light) + " ›</span>" + lightTile(s, t.sv), P0.light, t.tip.plight) +
                a("#/system", "pd lk", "<span class=\"dt\">" + esc(P0.sys) + " ›</span>" + kv([[P0.fw, "SolarHash " + C.VERSION, G],
                    [t.sy.paid, s.prof || st.locked ? (isLocked() ? t.sy.paidNo : t.sy.paidYes) : "–", isLocked() ? null : G]]
                    .concat(s.signal ? [[t.sg.row].concat(sigState(s.signal, t.sg))] : [])), P0.sys, t.tip.psys) + "</div></div>";
        }
        /* 0.8.1 (Libor 11. 12.): the Výkon page in the cockpit style – the numbers in tiles, the
           tested power widget (modes, Boost, night mode) below in a panel, restyled by the page CSS */
        function vkTiles() {
            var s = st.s || {}, t = T(), E = t.vk, low = s.tune && s.tune.low, prof = s.tune && s.tune.profile;
            var lowBad = low && (low.state === "stop" || low.state === "wait");
            return "<div class=\"g6\">" + big(E.mode, s.power ? t.modes[s.power] : "–", "", G) + big(E.ths, fmt(s.ths, 2), "TH/s", G) +
                big(E.w, fmt(s.w, 1), "W", s.w >= C.powerLimits(s).amber ? AMB : W) + big(E.eff, fmt(s.jth, 1), "J/TH") +
                big(E.point, prof ? prof.freq ? prof.freq + " MHz" : E.fac : E.noPoint, prof ? prof.volt + " mV" : "") +
                big(E.guard, low && low.n ? "−" + low.n : "0", "MHz", lowBad ? RED : low && low.n ? AMB : G) + "</div>";
        }
        function pVykon() {
            var E = T().vk;
            return panel(12, E.now, "<div id=\"shc-vk\">" + vkTiles() + "</div>") +
                "<section class=\"pn s12\"><h2>" + esc(E.ctl) + "</h2><div id=\"shc-power\"></div></section>";
        }
        function pTeploty() {
            var s = st.s, t = T(), E = t.te, f = s && s.fan, rk = s ? C.runSet(s) : -1, wm = rk === 3 ? 2 : rk;
            var u = f && f.use && f.use.mode === wm ? f.use : null;
            if (!st.fanForm && f) st.fanForm = u ? {target: u.target, fixed: u.fixed} : {target: f.target[wm >= 0 ? wm : 2], fixed: f.fixed};
            var ff = st.fanForm || {target: 0, fixed: 0}, opts = "", v;
            opts += "<option value=\"0\"" + (ff.target === 0 ? " selected" : "") + ">" + esc(fill(E.def, {t: s && s.tavg !== null ? 90 : 90})) + "</option>";
            for (v = 70; v <= 100; v += 1) opts /* krok 231: down to 70 (SH_FAN_T_MIN) */ += "<option value=\"" + v + "\"" + (ff.target === v ? " selected" : "") + ">" + v + " °C</option>";
            var dOpts = "<option value=\"0\"" + (!ff.fixed ? " selected" : "") + ">" + esc(E.auto) + "</option>";
            /* 0.8.12 (Libor 17. 12.): fixed duty in 5 % steps (was 10 %) */
            [40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100].forEach(function (p) { dOpts += "<option value=\"" + p + "\"" + (ff.fixed === p ? " selected" : "") + ">" + esc(fill(E.fixed, {p: p})) + "</option>"; });
            var chips = s ? s.chips.map(function (c) {
                return "<div class=\"tc\" style=\"border-color:" + (c.temp >= 99 ? AMB : "#1d2a22") + "\"><i>" + t.chip + c.n + "</i><b style=\"color:" + tcol(c.temp) + "\">" + c.temp + "°</b></div>";
            }).join("") : "";
            return panel(12, E.now, "<div class=\"g4\">" + big(E.hot, s && s.tmax !== null ? s.tmax : "–", "°C", s && tcol(s.tmax)) +
                    big(E.avg, s && s.tavg !== null ? s.tavg : "–", "°C", G) + big(E.board, s && s.board !== null ? s.board : "–", "°C") +
                    big(E.fan, s && s.fanPct !== null ? s.fanPct + " %" : "–", s && s.fanRpm !== null ? s.fanRpm + " " + t.rpm : "", G) + "</div>") +
                panel(6, E.set, "<div class=\"g2\"><label>" + esc(E.target) + "<select id=\"shc-ft\">" + opts + "</select></label>" +
                    "<label>" + esc(E.duty) + "<select id=\"shc-fd\">" + dOpts + "</select></label></div>" + note(E.targetHint) +
                    note(fill(E.useFor, {m: rk >= 0 ? t.ci.mn[rk] : "–"})) + (u ? note(fill(E.useNow, {f: C.fanText(u, t)}), G) : "") +
                    "<div class=\"bt\">" + btn("fan-use", E.use, true) + "</div>" + msgLine()) +
                panel(6, E.prot, kv(E.pr.map(function (r) { return [r[0], r[1]]; }))) +
                panel(12, E.chips, "<div class=\"g12\">" + chips + "</div>");
        }
        /* krok 78 (Libor 18. 12.): the fan in manual tuning – sent with Použít, a profile keeps it */
        function fanNow(s, rk) {
            var f = s && s.fan, wm = rk === 3 ? 2 : rk, rp = C.runProfile(s || {});
            if (f && f.use && f.use.mode === wm) return {target: f.use.target, fixed: f.use.fixed};
            if (rp && rp.fan) return {target: rp.fan.target || 0, fixed: rp.fan.fixed || 0};
            return f ? {target: f.target[wm >= 0 ? wm : 2] || 0, fixed: f.fixed || 0} : {target: 0, fixed: 0};
        }
        K.fanNow = fanNow;
        function fanCtl(s, t, rk) {
            var E = t.ci, TE = t.te, ff = st.fanWant || fanNow(s, rk), v;
            var to = "<option value=\"0\"" + (!ff.target ? " selected" : "") + ">" + esc(E.fanDef) + "</option>";
            for (v = 70; v <= 100; v++) to += "<option value=\"" + v + "\"" + (ff.target === v ? " selected" : "") + ">" + v + " °C</option>";
            var fo = "<option value=\"0\"" + (!ff.fixed ? " selected" : "") + ">" + esc(TE.auto) + "</option>";
            [40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100].forEach(function (p) { fo += "<option value=\"" + p + "\"" + (ff.fixed === p ? " selected" : "") + ">" + esc(fill(TE.fixed, {p: p})) + "</option>"; });
            return "<div><span>" + esc(E.fanL) + "</span><div class=\"g2\"><select id=\"shc-cft\" aria-label=\"" + esc(TE.target) + "\"" + tipA(E.tFan) + ">" + to + "</select>" +
                "<select id=\"shc-cfd\" aria-label=\"" + esc(TE.duty) + "\"" + tipA(E.tFan) + ">" + fo + "</select></div></div>";
        }
        function pmBtn(id, label, tip, sign) {
            return "<button type=\"button\" class=\"pm\" data-a=\"" + id + "\" aria-label=\"" + esc(label) + "\"" + (st.busy ? " disabled" : "") + tipA(tip) + ">" + sign + "</button>";
        }
        /* 0.8.5 (ADR-0034): the five profiles; each can be used, edited, renamed, deleted.
           ADR-0046 (Libor 17. 12.): five for every mode – a tab per mode, the running one marked;
           only the running mode is tuned and saved, the others can be made active, renamed, deleted */
        /* krok 76: the long name of the place (core_miner's file) over the short one of the profile */
        function profName(p, n, tab) {
            var ln = p && tab >= 0 && st.s && st.s.pnames ? st.s.pnames[C.SET_LETTERS[tab] + n] : "";
            return ln || (p && p.name ? p.name : fill(T().ci.profDef, {n: n}));
        }
        function profTab() {
            var s = st.s || {}, rk = C.runSet(s);
            /* the test of the supply runs its own modes: the user's profiles are those of the Boost */
            if (st.profTab < 0 && srcOn(st.raw.src) && s.tune && s.tune.boost && s.prof && s.prof.sets[3].active) return 3;
            return st.profTab >= 0 ? st.profTab : rk >= 0 ? rk : 3;
        }
        /* ADR-0054: not paid – as the chip tuning widget read it, or as mm_miner's list says */
        function isLocked() { return !!(st.locked || (st.s && st.s.prof && st.s.prof.locked)); }
        function profHtml() {
            var s = st.s || {}, t = T(), E = t.ci, pp = s.prof;
            if (!pp) return "";
            var rk = C.runSet(s), tab = profTab(), set = pp.sets[tab], here = tab === rk;
            /* 0.8.33 (Libor 22. 12.: "to přece musí být skryté a až se zaplatí tak se to objeví"):
             * without the paid mode no manual profile is shown; the Boost of the search stays */
            if (isLocked()) {
                if (!pp.hasSets) return "";
                var sb = pp.boost ? note(fill(E.searchBoost, {f: pp.boost.f || "–", v: pp.boost.v || "–", g: C.searchLimit(s) + 2})) : "";
                return "<section class=\"pn pf\">" + autoHtml() + sb + "</section>";
            }
            var tabs = pp.hasSets ? "<div class=\"seg ptab\">" + [0, 1, 2, 3].map(function (k) {
                return btn("ptab-" + k, t.modes[C.SET_KEYS[k]] + (k === rk ? " ●" : ""), k === tab, tipA(k === rk ? E.tTabRun : E.tTabOther));
            }).join("") + "</div>" : "";
            var act = set.active ? set.slots[set.active - 1] : null;
            /* 0.8.49 (Libor 23. 12. 22:53: "který profil teda je aktivní ?"): only what runs says it is active */
            var au = act ? tunOf(pp, tab, set.active) : null, actTun = !!(au && au.on);
            var testing = srcOn(st.raw.src);
            var real    = { v : s.rail || "–", f : s.freq || "–", w : fmt(s.w, 0) };
            var off     = here && !testing && notRuns();
            var pName   = act ? set.active + " " + profName(act, set.active, tab) +
                            (actTun ? " · " + tunName(pp, tab, set.active, au) : "")
                      : tab === 3 && pp.boost ? E.searchName
                                              : E.factory;
            var head    = testing ? "<div id=\"shc-psrc\">" +
                            note(fill(E.srcHead, { t : Math.ceil(srcLeft(st.raw.src) / 60) }), VI) +
                            "</div>"
                       : !pp.hasSets ? ""
                       : off
                       ? note(fill(E.runNot,
                                      Object.assign({
                                       m : E.mn[tab],
                                       p : pName,
                                       t : C.runProfile(s).v
                                      },
                                              real)),
                                 AMB)
                       : note(fill(here ? E.runHead : E.otherHead, { m : E.mn[tab], p : pName }) +
                                         (here && s.rail ? " " + fill(E.runReal, real) : ""),
                              here ? G : CY);
            var rows = set.slots.map(function (p, i) {
                var n = i + 1, tags = "";
                if (!p) return "<div class=\"pr\"><b>" + n + "</b><span class=\"pe\">" + esc(E.empty) + "</span></div>";
                var k = p.off.filter(function (o) { return o; }).length;
                if (set.active === n)
                    tags += testing && !actTun ? "<em class=\"tg v\">" + esc(E.tagAfter) + "</em>"
                               : actTun ? "<em class=\"tg\">" + esc(E.tunOrig) + "</em>"
                               : off    ? "<em class=\"tg v\">" + esc(E.notYet) + "</em>"
                                        : "<em class=\"tg on\">" + esc(E.running) + "</em>";
                if (set.edit === n) tags += "<em class=\"tg\">" + esc(E.editing) + "</em>";
                var info = [p.f ? p.f + " MHz" : "", p.v ? p.v + " mV" : "", k ? fill(E.offN, {n: k}) : E.offNone, pp.strong === 0 ? E.withO : p.t ? E.onlyT : E.withG,
                    pp.hasSets ? (p.fan ? fill(E.fanP, {f: C.fanText(p.fan, t)}) : E.fanNone) : ""].filter(Boolean).join(" · ");
                /* 0.8.49 (Libor 23. 12. 22:58): the chosen profile cannot be used again; in manual tuning it leads back */
                var use = set.active === n && !(here && (set.edit || st.chipMode === "manual"))
                    ? "<button type=\"button\" class=\"b\" data-a=\"prof-use-" + n + "\" disabled style=\"cursor:not-allowed\"" + tipA(actTun ? E.tUseTun : E.tUseRun) + ">" + esc(E.pUse) + "</button>"
                    : testing && here ? offBtn("prof-use-" + n, E.pUse, E.tSrc)
                    : btn("prof-use-" + n, E.pUse, false, tipA(here ? E.tUse : fill(E.tUseOther, {m: E.mn[tab]})));
                var btns = st.renSlot === n
                    ? "<input id=\"shc-rn\" maxlength=\"60\" value=\"" + esc(profName(p, n, tab) === fill(E.profDef, {n: n}) && !p.name ? "" : profName(p, n, tab)) + "\" aria-label=\"" + esc(E.name) + "\">" +
                        btn("prof-renok-" + n, E.pRenOk, true) + btn("prof-renno-" + n, E.cancel, false)
                    : use +
                        (testing && tab === 3 ? offBtn("prof-edit-" + n, E.pEdit, E.tSrc) : here ? btn("prof-edit-" + n, E.pEdit, false, tipA(E.tEdit)) : "") +
                        btn("prof-ren-" + n, E.pRen, false, tipA(E.tRen)) +
                        btn("prof-drop-" + n, st.dropSure === n ? E.pDropSure : E.pDrop, st.dropSure === n, tipA(E.tDrop));
                return "<div class=\"pr\"><b>" + n + "</b><div class=\"pi\"><span><strong>" + esc(profName(p, n, tab)) + "</strong>" + tags + "</span>" +
                    "<i>" + esc(info) + "</i>" + measRow(tab, p.f, p.v, p.off) + (st.dropSure === n && set.active === n ? "<i class=\"w\">" +
                        esc(fill(tab === 3 ? E.dropActive : E.dropActiveM, {n: n, m: E.mn[tab]})) + "</i>" : "") +
                    "</div><div class=\"pb\">" + btns + "</div></div>" + tunRow(pp, set, p, n, tab, here);
            }).join("");
            if (pp.strong === 0) head += note(E.weak, AMB) + "<div class=\"bt\"><a class=\"b\" href=\"#/zdroj\">" + esc(t.pages.zdroj) + "</a></div>";
            var b = pp.boost, extra = tab === 3 && b && !set.active ? note(fill(E.searchBoost, {f: b.f || "–", v: b.v || "–", g: C.searchLimit(st.s) + 2})) : "";
            if (tab === 3 && pp.hasSets) extra += autoHtml();
            var fac = tab < 3 && set.active ? "<div class=\"bt\">" + btn("prof-factory", fill(E.pFactory, {m: t.modes[C.SET_KEYS[tab]]}), false, tipA(E.tFactory)) + "</div>" : "";
            var only = pp.hasSets && !here ? note(fill(E.onlyRun, {m: E.mn[tab]})) : "";
            return "<section class=\"pn pf\"><h2>" + esc(pp.hasSets ? E.profTs[tab] : E.profT) + "</h2>" + tabs + head + rows + extra + fac + only + "</section>";
        }
        /* 0.8.48 (Libor 22. 12.: "jakoby podsložka", 23. 12. 22:20): the tuned chips as a row under their profile */
        function tunOf(pp, tab, n) { return C.tunedOf(pp, tab, n); }
        /* ADR-0067: "Laděný", with its number when there are more of them */
        function tunNo(pp, tab, n, u) { return u && (u.i > 1 || C.tunedList(pp, tab, n).length > 1) ? " " + u.i : ""; }
        /* krok 178 (Libor 24. 12. 9:59): a tuned one has a name of its own */
        function tunName(pp, tab, n, u) {
            var ln = u && st.s && st.s.pnames ? st.s.pnames[C.SET_LETTERS[tab] + n + "t" + u.i] : "";
            return ln || T().ci.tun + tunNo(pp, tab, n, u);
        }
        function offBtn(id, text, tip) {
            return "<button type=\"button\" class=\"b\" data-a=\"" + id + "\" disabled style=\"cursor:not-allowed\"" + tipA(tip) + ">" + esc(text) + "</button>";
        }
        function tunBusy() {
            var s = st.s || {};
            return !!(s.tune && s.tune.auto && /^(run|use|chip)$/.test(s.tune.auto.state));
        }
        function tunRow(pp, set, p, n, tab, here) {
            return C.tunedList(pp, tab, n).map(function (u) { return tunRow1(pp, set, p, n, tab, here, u); }).join("");
        }
        /* ADR-0071 (Libor 24. 12. 10:12): what it really did here, to choose by */
        function measRow(tab, f, v, off) {
            var E = T().ci, m = C.pstatOf(st.s && st.s.pstat, tab, f, v, off);
            if (!st.s || !st.raw.pstat) return "";
            if (!m) return "<i class=\"mer\">" + esc(E.measNone) + "</i>";
            var d = new Date(m.at * 1000);
            return "<i class=\"mer on\"" + tipA(fill(E.tMeas, {m: m.min, d: d.getDate() + ". " + (d.getMonth() + 1) + "."})) + ">" +
                esc(fill(E.meas, {t: fmt(m.ths, 2), w: fmt(m.w, 1), j: fmt(m.jth, 1), e: m.err === null ? "–" : fmt(m.err, 2), c: m.tmax})) + "</i>";
        }
        function tunRow1(pp, set, p, n, tab, here, u) {
            var E = T().ci, id = n + "-" + u.i, tuning = !!(st.s && st.s.tune && st.s.tune.auto && st.s.tune.auto.state === "chip");
            var d = u.off.map(function (o, i) { return o - (p.off[i] || 0); }), lo = Math.min.apply(null, d), hi = Math.max.apply(null, d), sg = function (x) { return (x > 0 ? "+" : x < 0 ? "−" : "") + Math.abs(x); };
            var act = set.active === n, sure = st.dropSure === "t" + id, testing = srcOn(st.raw.src), can = (here || testing) && act && !tunBusy() && !set.edit; /* 0.8.51: also during the test */
            var tag = !u.on                 ? "<em class=\"tg\">" + esc(E.tunOff) + "</em>"
                    : act && testing        ? "<em class=\"tg v\">" + esc(E.tagAfter) + "</em>"
                    : act && here && tuning ? "<em class=\"tg v\">" + esc(E.tagTun) + "</em>"
                    : act ? here ? runTag() : "<em class=\"tg on\">" + esc(E.running) + "</em>"
                          : "<em class=\"tg\">" + esc(E.tunWith) + "</em>";
            return "<div class=\"pr sub\"><b>↳</b><div class=\"pi\"><span><strong>" + esc(tunName(pp, tab, n, u)) + "</strong>" + tag + "</span><i>" +
                esc((lo || hi ? fill(E.tunRange, {a: sg(lo), b: sg(hi)}) : E.tunSame) + (u.mv && u.mv !== p.v ? " · " + u.mv + " mV" : "")) + "</i>" + measRow(tab, p.f, u.mv || p.v, u.off) + "</div><div class=\"pb\">" +
                (st.renSlot === "t" + id ? "<input id=\"shc-rn\" maxlength=\"60\" value=\"" + esc(tunName(pp, tab, n, u)) + "\" aria-label=\"" + esc(E.name) + "\">" +
                    btn("prof-trenok-" + id, E.pRenOk, true) + btn("prof-renno-" + n, E.cancel, false) + "</div></div>" :
                (can ? btn("prof-" + (u.on ? "toff-" : "ton-") + id, u.on ? E.tunOffB : E.tunOnB, false, tipA(u.on ? E.tTunOff : E.tTunOn)) : "") +
                (testing && tab === 3 && u.on ? offBtn("prof-edit-" + n, E.pEdit, E.tSrc) : here && u.on && !tunBusy() ? btn("prof-edit-" + n, E.pEdit, false, tipA(E.tTunEdit)) : "") +
                btn("prof-tren-" + id, E.pRen, false, tipA(E.tTunRen)) +
                /* krok 219 (Libor 27. 12.: "laděné profily nejdou smazat"): also under a profile that does not run */
                (!tunBusy() && !set.edit ? btn("prof-tdrop-" + id, sure ? E.pDropSure : E.pDrop, sure, tipA(E.tTunDrop)) : "") + "</div></div>");
        }
        /* ADR-0082: one tuned of a search result, with its buttons */
        function autoTunRow(u) {
            var E = T().ci, pp = st.s.prof, set = pp.sets[3], fits = C.autoFits(pp, u), act = fits && C.runSet(st.s) === 3 && set.active === 0;
            var sg = function (x) { return (x > 0 ? "+" : x < 0 ? "−" : "") + Math.abs(x); };
            var lo = Math.min.apply(null, u.off), hi = Math.max.apply(null, u.off), sure = st.dropSure === "a" + u.i, can = !tunBusy() && !st.busy && !set.edit;
            var tag = !u.on ? "<em class=\"tg\">" + esc(E.tunOff) + "</em>" : act ? runTag() : "";
            var info = (lo || hi ? fill(E.tunRange, {a: sg(lo), b: sg(hi)}) : E.tunSame) + " · " + u.f + " MHz · " + (u.mv || u.v) + " mV" + (fits ? "" : " · " + fill(E.autoTunAfter, {f: u.f}));
            return "<div class=\"pr sub\"><b>↳</b><div class=\"pi\"><span><strong>" + esc(T().ci.tun + (pp.tauto.length > 1 ? " " + u.i : "")) + "</strong>" + tag + "</span><i>" + esc(info) + "</i></div><div class=\"pb\">" +
                (act && can ? btn("auto-" + (u.on ? "toff-" : "ton-") + u.i, u.on ? E.tunOffB : E.tunOnB, false, tipA(u.on ? E.tTunOff : E.tTunOn)) : "") +
                (act && can && u.on && !pp.locked && set.slots.indexOf(null) >= 0 ? btn("auto-keep-" + u.i, E.autoKeep, false, tipA(E.tAutoKeep)) : "") +
                (can ? btn("auto-tdrop-" + u.i, sure ? E.pDropSure : E.pDrop, sure, tipA(E.tTunDrop)) : "") + "</div></div>";
        }
        function autoAct(op, i) {
            var E = T().ci, pp = st.s && st.s.prof, sh = "/api/v1/solarhash";
            var u = pp && (pp.tauto || []).filter(function (x) { return x.i === i; })[0];
            if (!u) return Promise.resolve();
            if (op === "tdrop" && st.dropSure !== "a" + i) { st.dropSure = "a" + i; st.msg = ""; render(); return Promise.resolve(); }
            st.dropSure = 0;
            if (op === "keep") { /* into a free place of the Boost, as every other one (ADR-0096) */
                var to = pp.sets[3].slots.indexOf(null) + 1, k = st.s.autos.map(function (q, j) { return {d: q.v === u.v ? q.f - u.f : -1, j: j}; })
                    .filter(function (x) { return x.d >= 0 && x.d <= 20; }).sort(function (x, y) { return x.d - y.d; })[0];
                var nm = C.profName(fill(E.autoKept, {n: k ? k.j + 1 : u.i}));
                if (!to || nm.err) { st.msg = E.full; st.msgErr = true; render(); return Promise.resolve(); }
                return act(write(sh, tune("slot-store-" + to + "-t-" + nm.hex).body)
                    .then(function () { return write(sh, {command: "sh-pname", parameter: nm.long ? "set-b" + to + "-" + nm.long : "del-b" + to}); })
                    .then(function () { manualClear(); st.nameForm = null; st.profTab = -1; }), fill(E.pSaved, {n: to, m: E.mn[3]}));
            }
            return act(write(sh, tune("tuned-" + {ton: "on", toff: "off", tdrop: "drop"}[op] + "-b0-" + i).body).then(function () { manualClear(); }),
                fill(E.autoTunDone[op], {m: E.mn[3]}));
        }
        /* ADR-0046: the Boost's five automatic profiles – the best results of Najít Boost; Použít tests
           the point and makes it the Boost (the job of the Výkon page) */
        function autoHtml() {
            var s = st.s || {}, t = T(), E = t.ci, a = s.autos || [], rk = C.runSet(s), prof = s.tune && s.tune.profile;
            var job = s.tune && s.tune.auto && /^(run|use|chip)$/.test(s.tune.auto.state);
            var can = (rk === 2 || rk === 3) && !job && !st.busy;
            /* krok 220 (Libor 27. 12.: "proč mi ukazuje 2 aktivní body"): a result saved as a profile has the
               same MHz and mV; when a numbered profile runs, no result does */
            var own = !(s.prof && s.prof.sets && s.prof.sets[3] && s.prof.sets[3].active);
            var run = rk === 3 && own && prof && s.fan ? P.runningPoint(a, prof.freq, prof.volt, s.fan.target[2]) : null;
            /* ADR-0082: a tuned one stays under the result it was made from (the nearest point of the same rail) */
            var pp = s.prof, under = {}, left = [];
            (pp && pp.tauto || []).forEach(function (u) {
                var best = -1;
                a.forEach(function (q, i) {
                    var d = q.f - u.f;
                    if (q.v === u.v && d >= 0 && d <= 20 && (best < 0 || d < a[best].f - u.f || d === a[best].f - u.f && q === run)) best = i;
                });
                if (best < 0) left.push(u);
                else (under[best] = under[best] || []).push(u);
            });
            var rows = a.length ? a.map(function (q, i) {
                var now = q === run;
                var info = [q.fr ? fill(E.autoMhz, {r: q.fr, f: q.f}) : q.f + " MHz", q.v + " mV", fill(E.fanP, {f: q.fan ? E.fanAuto + " · " + q.fan + " °C" : E.fanAuto}),
                    fmt(q.ths, 3) + " TH/s", fmt(q.w, 1) + " W", fmt(q.jth, 2) + " J/TH", fill(E.errors, {e: fmt(q.e, 2)})].join(" · ");
                return "<div class=\"pr\"><b>A" + (i + 1) + "</b><div class=\"pi\"><span><strong>" + esc(fill(E.autoName, {n: i + 1})) + "</strong>" +
                    (now ? "<em class=\"tg on\">" + esc(E.running + (prof.freq !== q.f ? " · " + fill(E.runLow, {f: prof.freq, d: q.f - prof.freq}) : "")) + "</em>" : "") + "</span><i>" + esc(info) + "</i>" + (now && s.ths && s.w && s.freq ? "<i class=\"mer on\">" + esc(fill(E.autoNow, {r: s.freq, t: fmt(s.ths, 2), w: fmt(s.w, 1), j: fmt(s.w / s.ths, 2)})) + "</i>" : "") + "</div><div class=\"pb\">" +
                    (now ? "" : "<button type=\"button\" class=\"b\" data-a=\"auto-use-" + esc(q.key) + "\"" + (can ? "" : " disabled") + tipA(E.tAutoUse) + ">" + esc(E.pUse) + "</button>") +
                    "</div></div>" + (under[i] || []).map(autoTunRow).join("");
            }).join("") : note(E.autoNone);
            if (left.length) rows += note(E.autoOld) + left.map(autoTunRow).join("");
            return "<h3 class=\"pa\">" + esc(E.autoT) + "</h3>" + rows + (a.length && !can && !job ? note(E.autoNeedHigh) : "") +
                (job ? note(E.autoJob, CY) : "");
        }
        /* save the manual tuning: as a new profile, or back into the one being edited – of the running mode */
        function saveHtml() {
            var E = T().ci, pp = st.s && st.s.prof, rk = C.runSet(st.s || {});
            if (!pp || rk < 0) return "";
            var set = pp.sets[rk], ed = set.edit && set.slots[set.edit - 1] ? set.edit : 0, free = set.slots.indexOf(null) >= 0;
            var nm = st.nameForm !== null ? st.nameForm : ed ? profName(set.slots[ed - 1], ed, rk) : "";
            /* the edit of a tuned profile goes back to the tuned one, since 0.8.50 with its voltage */
            var tu = ed ? tunOf(pp, rk, ed) : null, tun = tu && tu.on && set.active === ed;
            return "<div class=\"sv\">" + (tun ? note(fill(E.tunEdit, {n: ed}), CY) : "") + (ed && !tun ? note(fill(E.editHead, {n: ed, name: profName(set.slots[ed - 1], ed, rk)}), CY) : "") +
                (pp.hasSets ? note(fill(E.saveIn, {m: E.mn[rk]})) : "") +
                "<label>" + esc(E.name) + " <input id=\"shc-pn\" maxlength=\"60\" value=\"" + esc(nm) + "\"></label>" +
                (tun ? btn("prof-tsave-" + ed, E.tunSave, true, tipA(E.tTunSave)) : "") +
                (ed ? btn("prof-save-" + ed, fill(E.saveTo, {n: ed}), !tun, tipA(E.tSaveTo)) : "") +
                (free ? btn("prof-new", ed ? E.saveAsNew : E.saveNew, !ed, tipA(E.tSaveNew)) : "") +
                (ed ? btn("prof-cancel", E.cancel, false, tipA(E.tCancel)) : "") +
                (free ? "" : note(E.full, AMB)) + "</div>";
        }
        K.profHtml = profHtml;
        function pCipy() {
            var s = st.s || {chips: []}, t = T(), E = t.ci, man = st.chipMode === "manual" && !isLocked();
            var avg = s.chips.length ? s.chips.reduce(function (x, c) { return x + c.ghs; }, 0) / s.chips.length : 0;
            var pending = st.chipWant && st.chipSent ? st.chipWant.filter(function (o, i) { return o !== st.chipSent[i]; }).length : 0;
            var voltPending = man && st.voltWant !== null && st.voltWant !== st.voltSent, vShow = voltPending ? st.voltWant : s.rail;
            if (voltPending) pending++;
            /* ADR-0046: what drives the chips is the running mode's profile, or the factory */
            var rk = C.runSet(s), rp = C.runProfile(s), by = rp || (rk === 3 && s.tune && s.tune.profile) ? (rk === 3 ? E.byBoost : E.byProfile) : E.byFactory;
            var tiles = s.chips.map(function (c, i) {
                var frac = Math.max(0, Math.min(1, c.ghs / 700)), d = avg ? (c.ghs / avg - 1) * 100 : 0;
                var off = st.chipWant ? st.chipWant[i] : 0, vl = Math.round(Math.max(0, Math.min(1, (c.mv - 270) / 60)) * 14);
                return "<div class=\"tile\"><div class=\"tt\"><span>" + t.chipT + c.n + "</span><i style=\"color:" + (c.err > 2.5 ? AMB : M) + "\">" +
                    esc(fill(E.errors, {e: fmt(c.err, 2)})) + "</i></div><div class=\"tm\"><div class=\"tv\">" + C.thermoSvg(c.temp, "°C") + "<b>" + c.temp + "°C</b></div>" +
                    "<div class=\"gw\" style=\"width:176px\">" + C.gaugeSvg(frac, null, null, "TH/s") + "<div class=\"gn\"><b>" + fmt(c.ghs / 1000, 3) + "</b><i>TH/s</i></div>" +
                    "<div class=\"gd\" style=\"color:" + (d >= 0 ? G : AMB) + "\">" + esc(fill(E.vsAvg, {d: (d >= 0 ? "+" : "−") + fmt(Math.abs(d), 1)})) + "</div></div>" +
                    "<div class=\"tv\">" + C.segSvg(vl / 14, "mV") + "<b>" + c.mv + "mV</b></div></div>" +
                    (C.lowV(s.chips, i) ? "<p class=\"lv\"" + tipA(E.tLowV) + ">" + esc(fill(E.lowV, {d: C.lowV(s.chips, i)})) + "</p>" : "") +
                    "<div class=\"tf\">" + (man ? "<button type=\"button\" class=\"pm\" data-a=\"chip-" + i + "--2\" aria-label=\"−2 MHz\"" + (st.busy ? " disabled" : "") + tipA(E.tMinus) + ">−</button>" : "") +
                    "<div><b style=\"color:" + (off ? AMB : W) + "\">" + Math.round(c.mhz) + " MHz</b><i>" + esc(man ? fill(E.shift, {o: (off > 0 ? "+" : "") + off}) : by) + "</i></div>" +
                    (man ? "<button type=\"button\" class=\"pm\" data-a=\"chip-" + i + "-2\" aria-label=\"+2 MHz\"" + (st.busy ? " disabled" : "") + tipA(E.tPlus) + ">+</button>" : "") + "</div></div>";
            }).join("");
            var status = st.msg ? "" : pending ? fill(E.stPending, {n: pending}) : man ? E.stManual : E.stAuto;
            var prof = s.tune && s.tune.profile;
            return "<div class=\"chd\"><p class=\"nt\">" + esc(E.sub) + "</p><div class=\"seg\">" +
                btn("chips-auto", E.auto, !man, tipA(E.tAuto)) + btn("chips-manual", E.manual, man, tipA(E.tManual)) + "</div></div>" +
                /* 0.8.5 (Libor 11. 12. 18:57): the chips first, then the controls, the profiles and the
                   descriptions at the bottom; no summary row (the cockpit bar above shows it) */
                "<div id=\"shc-win\">" + winHtml() + "</div>" +
                "<div class=\"tiles" + (C.winStage(st.win, st.applyN) < 2 ? " old" : "") + "\">" + tiles + "</div>" +
                "<section class=\"pn\"><h2>" + esc(E.common) + "</h2><div class=\"cm\">" +
                (man ? "<div><span>" + esc(E.volt) + "</span><div class=\"tf vr\">" + pmBtn("volt--26", "−26 mV", E.tVoltM, "−") +
                    "<div><b style=\"color:" + (voltPending ? AMB : W) + "\">" + (vShow || "–") + " mV</b><i>" + esc(voltPending ? fill(E.voltNow, {v: s.rail || "–"}) : "") + "</i></div>" +
                    pmBtn("volt-26", "+26 mV", E.tVoltP, "+") + "</div></div>" +
                    "<div><span>" + esc(E.allChips) + "</span><div class=\"tf vr\">" + pmBtn("chips-all--2", "−2 MHz", E.tAllM, "−") +
                    "<div><b>±2 MHz</b></div>" + pmBtn("chips-all-2", "+2 MHz", E.tAllP, "+") + "</div></div>"
                    : "<div><span>" + esc(E.volt) + "</span><b>" + (s.rail || "–") + " mV</b></div>") +
                "<div><span>" + esc(E.base) + "</span><b>" + (rp && rp.f ? rp.f + " MHz" : rk === 3 && prof && prof.freq ? prof.freq + " MHz" : esc(E.factory)) + "</b></div>" +
                (man ? fanCtl(s, t, rk) : "<div><span>" + esc(E.fanL) + "</span><b>" + esc(rp && rp.fan ? fill(E.fanP, {f: C.fanText(rp.fan, t)}) :
                    s.fan ? (s.fan.fixed ? s.fan.fixed + " %" : E.fanAuto + " · " + (s.fan.target[rk === 3 || rk < 0 ? 2 : rk] || 90) + " °C") : "–") + "</b></div>") +
                (man ? "<div class=\"bt\">" + btn("chips-apply", E.apply, true, tipA(E.tApply)) +
                    btn("chips-reset", E.reset, false, tipA(E.tReset)) +
                    (st.manualAt || editing() ? btn("chips-discard", E.discard, false, tipA(E.tDiscard)) : "") + "</div>" : "") +
                "</div>" + note(status) + msgLine() + "<div id=\"shc-cd\">" + cdHtml() + "</div>" +
                (man ? saveHtml() : "") + "</section>" +
                "<div id=\"shc-ct\"></div>" + /* krok 126: chip-by-chip tuning (ADR-0051); 0.8.50 (Libor 23. 12. 23:17): under the common controls */
                (man ? "<section class=\"pn wr\"><h2>" + esc(E.warnT) + "</h2>" + note(E.warn, AMB) + "</section>" : "") +
                profHtml() +
                (man ? "<section class=\"pn mh\"><h2>" + esc(E.manHelpT) + "</h2><ul>" +
                    E.manHelp.map(function (x) { return "<li>" + esc(x) + "</li>"; }).join("") + "</ul></section>" : "") +
                note(E.commonNote);
        }
        /* 0.8.38: the running time of the test's step – left of it ("s"), or spent in it while the
           load goes up ("el"); the Nano's file can be a few seconds old */
        function srcTimes(j) {
            var now = +nowF(), was = st.srcT, key = j.state + "|" + j.n;
            var end = now + (j.s !== undefined ? +j.s : (+j.min || 0) * 60) * 1000, from = now - (+j.el || 0) * 1000;
            if (was && was.key === key) {
                if (Math.abs(end - was.end) < 15000) end = Math.min(end, was.end);
                if (Math.abs(from - was.from) < 15000) from = Math.min(from, was.from);
            }
            st.srcT = {key: key, end: end, from: from};
        }
        /* 0.8.51: the test runs; how long to its end (level 1, with 27 V also level 2; the load goes up
           about 5 min) */
        function srcOn(j) { return !!j && /^(warm|settle|load|hold)$/.test(j.state); }
        function srcLeft(j) {
            var at = st.srcT, now = +nowF(), two = j.mv >= 27000, UP = 300, rest = {warm: 180 + UP + 300, settle: UP + 300, load: 300, hold: 0};
            var step = !at ? 0 : j.state === "load" ? Math.max(30, UP - (now - at.from) / 1000) : Math.max(0, (at.end - now) / 1000);
            return Math.max(60, step + rest[j.state] + (two && j.n !== 2 ? 180 + UP + 300 : 0));
        }
        function srcEta(j, S) { return fill(S.eta, {t: Math.ceil(srcLeft(j) / 60)}); }
        function srcText(j, S, N, key, v) {
            var at = st.srcT, now = +nowF();
            var sec = !at ? 0 : j.state === "load" ? (now - at.from) / 1000 : Math.max(0, (at.end - now) / 1000);
            return S[key].replace("{t}", P ? P.clock(sec) : C.mmss(sec * 1000)).replace("{w}", j.w)
                .replace("{n}", N[j.n === 2 ? "high" : "mid"]).replace("{v}", st.lang === "cs" ? v.replace(".", ",") : v);
        }
        /* ADR-0056, 0.8.37 (Libor 22. 12. 18:40): the test of a supply without PD and what it
           measured; "m" = [[W, lowest mV, most mA, 1 passed / 2 failed] x 2] */
        function srcPanel(j, S, N) {
            var X = S.st, v = (j.mv / 1000).toFixed(1), m = j.m || [];
            var num = function (x, d) { return fmt(x, d); };
            var key = j.state === "mid" && j.mv < 27000 ? "midv" : j.state;
            var text = srcText(j, S, N, key, v);
            var running = j.state === "settle" || j.state === "load" || j.state === "hold";
            var done = j.state === "full" || j.state === "mid" || j.state === "low" || j.state === "aborted";
            var cols = [0, 1].map(function (i) {
                var d = m[i] || [0, 0, 0, 0], now = running && j.n === i + 1;
                var r = d[3] === 1 ? [X.ok, G] : d[3] === 2 ? [X.bad, RED] : now ? [X.run, VI] :
                    j.state === "warm" || running && i === 1 ? [X.wait, M] : ["–", M];
                /* a stored verdict without values (the Nano went off, or an older test) */
                var has = d[1] > 0;
                return "<div><h3>" + esc(i ? X.l2 : X.l1) + "</h3>" + kv([
                    [X.need, "≥ " + (i ? 151 : 109) + " W"],
                    [X.w, has && d[0] ? num(d[0], 0) + " W" : X.none],
                    [X.vmin, has ? num(d[1] / 1000, 2) + " V" : X.none],
                    [X.amax, has && d[2] ? num(d[2] / 1000, 2) + " A" : X.none],
                    [X.res, r[0], r[1]]]) + "</div>";
            }).join("");
            var old = j.state === "full" && !(m[0] && m[0][1] > 0);
            return panel(12, X.t, "<div id=\"shc-src\">" + note(text, j.state === "full" ? G : j.state === "low" || j.state === "weak" ? RED : srcOn(j) ? VI : AMB) + (srcOn(j) ? note(srcEta(j, S), VI) : "") + "</div>" +
                (old ? note(X.old) : "") + kv([[X.idle, num(j.mv / 1000, 1) + " V"]]) + "<div class=\"srct\">" + cols + "</div>" +
                (done ? "<div class=\"bt\">" + btn("src-again", st.srcSure ? X.sure : X.again, st.srcSure) + "</div>" : "") +
                note(X.hint) + msgLine());
        }
        /* ADR-0070 (Libor 24. 12. 9:57): the owner says the supply is stronger than the original one */
        function supplyPanel(s, U) {
            if (!s.prof || s.prof.strong === null) return "";
            var on = s.prof.strong === 1;
            return panel(12, U.t, note(on ? U.isStrong : U.isOrig, on ? AMB : G) + note(U.warn, AMB) +
                (st.supSure ? note(U.sure, RED) : "") + "<div class=\"bt\">" +
                (on ? btn("supply-orig", U.toOrig) : btn("supply-strong", st.supSure ? U.yes : U.toStrong, st.supSure) + (st.supSure ? btn("supply-no", U.no) : "")) + "</div>" + msgLine());
        }
        /* ADR-0084 (Libor 27. 12.: "zvyšování výkonu chci po krocích … prostě si to určím sám") */
        function limitPanel(s, U) {
            if (!s.prof || s.prof.strong !== 1 || s.prof.lim === null) return "";
            if (isLocked()) return panel(12, U.limT, note(U.limFree));
            var now = s.prof.lim, w = C.limOk(st.limWant) ? st.limWant : now;
            return panel(12, U.limT, note(U.limHow) + kv([[U.limNow, now + " W", G]].concat(w !== now ? [[U.limNew, w + " W", VI]] : [])) +
                "<div class=\"bt\">" + (w > C.LIM_MIN ? btn("lim-down", U.limMinus) : "") + (w < C.LIM_MAX ? btn("lim-up", U.limPlus) : "") +
                (w !== now ? btn("lim-save", fill(U.limSave, {w: w}), true) + btn("lim-no", U.no) : "") + "</div>" +
                (w > now ? note(U.limUp, AMB) : w < now ? note(U.limDown) : "") + (w === C.LIM_MAX ? note(U.limTop, AMB) : ""));
        }
        function pZdroj() {
            var s = st.s || {}, t = T(), E = t.zd, low = s.tune && s.tune.low, trips = s.health && s.health.kinds.safety;
            var j = st.raw.src, noPd = j && j.v === 1 && t.src[j.state === "mid" && j.mv < 27000 ? "midv" : j.state];
            return panel(12, E.now, "<div class=\"g4\">" + big(E.vin, fmt(s.vin, 2), "V", G) + big(E.pw, fmt(s.w, 1), "W", G) +
                    big(E.cur, s.amps ? "≈ " + fmt(s.amps, 2) : "–", "A") + big(E.ad, noPd ? t.src.st.nopd : "140", noPd ? "" : "W (28 V × 5 A)") + "</div>") +
                (noPd ? srcPanel(j, t.src, t.modes) : "") + supplyPanel(s, E.su) + limitPanel(s, E.su) +
                panel(6, E.guard, kv([[E.onNow, C.powerLimits(s).orig ? E.onOrig : C.powerLimits(s).guarded ? E.onG : E.onT, G]].concat((C.powerLimits(s).orig ? E.grO : E.gr).map(function (r) { var o = C.powerLimits(s).orig, l = o ? C.LIM_MIN : C.searchLimit(s), m = l > C.LIM_MIN ? l : C.LIM_MIN - 1; /* ADR-0100: a stronger supply keeps its marks */ return [r[0], fill(r[1], {a: C.fmt(o ? l + 0.8 : m + 1.4, 1), b: C.fmt(o ? 143 : m + 4.4, 1), c: C.fmt(o ? l - 0.1 : m - 0.6, 1)})]; })).concat([[E.now2, low && low.state === "run" && low.n ? fill(E.lowNow, {n: low.n}) : E.lowNone, G]]))) +
                panel(6, E.fuse, kv((isLocked() ? E.frFree : E.fr).map(function (r) { var w = s.prof && s.prof.strong === 1 && C.searchLimit(s) > C.LIM_MIN; return [r[0], fill(r[1], {f: w ? 172 : 150, h: w ? 174 : 165})]; }).concat([[E.tripsToday, trips ? String(trips.today) : "0", trips && trips.today ? AMB : G]])));
        }
        /* 0.8.12 (Libor 17. 12.): pool on the left, Wi-Fi on the right with its signal, SSID, IP, MAC;
           no summary panel above (the numbers are in the two cards) */
        function pSit() {
            var s = st.s || {pool: {}}, t = T(), E = t.si, R = t.tip.r, q = s.net && s.net.qual !== null && s.net.qual !== undefined ? +s.net.qual : null;
            var qc = q === null ? W : q >= 60 ? G : q >= 35 ? AMB : RED;
            var bars = [0, 1, 2, 3].map(function (i) {
                return "<span style=\"height:" + (14 + i * 10) + "px;background:" + (q !== null && q > i * 25 ? qc : DIM) + "\"></span>";
            }).join("");
            var sig = "<div class=\"net wsig\"><div class=\"bars\">" + bars + "</div><div><i>" + esc(E.sigShort) + "</i>" +
                "<b data-tip=\"" + esc(R.dbm) + "\">" + (s.net && s.net.level !== null && s.net.level !== undefined ? s.net.level + " dBm" : "–") + "</b>" +
                "<b data-tip=\"" + esc(R.qual) + "\" style=\"color:" + qc + "\">" + (q !== null ? q + " %" : "–") + "</b></div></div>";
            return panel(6, t.ps.title, poolHtml() +
                    "<div class=\"bt\"><a class=\"b\" href=\"#/pooly\">" + esc(E.edit) + "</a></div>") +
                panel(6, E.wifi, sig + kv([[E.ssid, s.wifi && s.wifi.ssid ? s.wifi.ssid : "–", CY, E.tSsid],
                    [E.ip, win.location && win.location.hostname || "–", null, R.ip],
                    [E.iface, s.net && s.net.iface || "–", null, E.tIface], [E.mac, s.mac || "–", null, E.tMac]]) +
                    "<div class=\"bt\">" + btn("usb-reset", E.restart) + "</div>" + note(E.restartNote) +
                    /* 0.8.52 (Libor 24. 12. 8:21): the change of the Wi-Fi is in the Wi-Fi panel */
                    "<h3 class=\"sub\">" + esc(E.change) + "</h3>" + wnetHtml(s));
        }
        /* 0.8.18 krok 92 (ADR-0050): the change of the Wi-Fi with the way back */
        function wnetHtml(s) {
            var w = s && s.wnet, N = T().wn;
            if (!w) return later(NEXT.wifi, "") + msgLine();
            var left = Math.max(0, w.s - Math.floor((+nowF() - (st.at ? +st.at : +nowF())) / 1000));
            if (w.state === "join") return note(fill(N.joining, {t: P.clock(left)}), VI) + "<div class=\"bt\">" + btn("wn-back", N.back) + "</div>" + msgLine();
            if (w.state === "keep")
                return note(fill(N.wait, {ip: w.ip, t: P.clock(left)}), AMB) +
                    "<div class=\"bt\"><a class=\"b on\" href=\"https://" + esc(w.ip) + "/sh-cockpit.html#/sit\">" + esc(fill(N.open, {ip: w.ip})) + "</a>" +
                    btn("wn-keep", N.keep, true) + btn("wn-back", N.back) + "</div>" + msgLine();
            var done = w.state === "kept" ? note(N.kept, G) : w.state === "back" ? note(N[{fail: "backFail", time: "backTime", user: "backUser"}[w.why] || "backUser"], w.why === "user" ? null : AMB) : "";
            return done + "<div class=\"g2\"><label>" + esc(N.ssid) + "<input type=\"text\" id=\"shc-ws\" maxlength=\"32\" autocomplete=\"off\"></label>" +
                "<label>" + esc(N.pass) + "<input type=\"password\" id=\"shc-wp\" maxlength=\"63\" autocomplete=\"new-password\"></label></div>" +
                "<div class=\"bt\">" + btn("wn-join", N.join, true) + "</div>" + note(N.how) + msgLine();
        }
        function pDen() {
            var s = st.s || {}, t = T(), E = t.dn, h = s.health, now = nowF(), ck = s.fan && s.fan.clock;
            var x = ((ck ? ck.h : now.getHours()) + (ck ? ck.m : now.getMinutes()) / 60) / 24 * 100;
            var bands = C.dayBands(s.night).map(function (b) {
                return "<span style=\"flex:" + (b.to - b.from) + ";background:" + (b.night ? CY : G) + "\"></span>";
            }).join("");
            var kinds = P.HEALTH_KINDS, today = h ? ["start", "safety", "chip", "wifi"].map(function (k) {
                var v = h.kinds[k] ? h.kinds[k].today : 0;
                return big(t.hk[k], v, "", k === "start" ? W : v ? AMB : G);
            }).join("") : "";
            return panel(12, E.day, "<div class=\"tl\">" + bands + "<em style=\"left:" + x.toFixed(1) + "%\"></em></div>" +
                    "<div class=\"tlx\"><span>0:00</span><span>6:00</span><span>12:00</span><span>18:00</span><span>24:00</span></div>" + note(E.dayNote)) +
                (h ? panel(12, E.today, "<div class=\"g4\">" + today + "</div>") : "") +
                panel(6, E.health, h ? kv(kinds.map(function (k) {
                    var v = h.kinds[k] || {today: 0, total: 0};
                    return [t.hk[k], v.today + " / " + v.total, k !== "start" && v.today ? AMB : null];
                })) + "<div class=\"bt\">" + btn("health-clear", E.clear) + "</div>" + (st.healthSure ? note(E.sure, AMB) : "") + msgLine() : "<p class=\"nt\">–</p>") +
                panel(6, E.meaning, kinds.map(function (k) { return "<p class=\"nt\"><b>" + esc(t.hk[k]) + "</b> – " + esc(t.hd[k]) + "</p>"; }).join(""));
        }
        function pVystrahy() {
            var t = T(), E = t.vy, al = C.alerts(st.s, t, +nowF() / 1000), h = st.s && st.s.health;
            var list = function (items, col) {
                /* krok 88 (Libor 19. 12.): in the colour of what lights, why it lights and what happened */
                return items.length ? items.map(function (x) {
                    var why = x.why !== undefined ? x.why : C.alertWhy(x.key, t);
                    return "<div class=\"al\" style=\"color:" + col + ";border-color:" + col + "\"><b" + (x.key === "fuse-wait" ? " id=\"shc-fw\"" : "") + ">" + esc(x.text) + "</b>" +
                        (why ? "<span class=\"alw\">" + esc(why) + "</span>" : "") +
                        (x.key === "fuse-stop" ? "<div class=\"bt\">" + btn("reapply", t.al.reapply, true) + "</div>" : "") + "</div>";
                }).join("") : "";
            };
            var lo = C.lampsOnly(st.s, t), lit = al.warn.length || al.caut.length || lo.length;
            var logRows = h && h.last.length ? h.last.slice().reverse().map(function (e) {
                var d = new Date(e.t * 1000), p = function (n) { return (n < 10 ? "0" : "") + n; };
                return [p(d.getDate()) + ". " + p(d.getMonth() + 1) + ". " + p(d.getHours()) + ":" + p(d.getMinutes()), (t.hk[e.kind] || e.kind) + C.why(e.why, st.lang, t)];
            }) : null;
            return panel(12, E.now, lit ? list(al.warn, RED) + list(al.caut, AMB) + list(lo, AMB) + "<div class=\"bt\">" + btn("ack", E.ack, false) + "</div>" +
                    (st.ackDone ? note(E.acked) : "") : note(E.none, G)) +
                panel(6, E.warnT, kv(E.rulesW.map(function (r) { return [r, ""]; }))) +
                panel(6, E.cautT, kv(E.rulesC.map(function (r) { return [r, ""]; }))) +
                panel(12, E.log, logRows ? kv(logRows) : note(E.logNone));
        }
        /* krok 242 (ADR-0103, Libor 30. 12. "musí to být jednoduché na nastavení pro uživatele a taky ať si vybere, co mu
           tam bude chodit"): three steps, then what is sent */
        function sigForm(E, g) {
            var url = "https://signal.me/#p/" + C.SIG_BOT;
            if (st.sigSvg === undefined) st.sigSvg = P && P.qrSvg ? P.qrSvg(url) : "";
            return "<div class=\"sgs\"><div><h3 class=\"sub\">" + esc(E.s1) + "</h3><div class=\"sgq\">" + st.sigSvg + "</div>" +
                note(fill(E.s1t, {n: C.SIG_BOT.replace(/^(\+34)(\d{3})(\d\d)(\d\d)(\d\d)$/, "$1 $2 $3 $4 $5")})) + "<div class=\"bt\"><a class=\"b\" href=\"" + url + "\" target=\"_blank\" rel=\"noopener noreferrer\">" + esc(E.open) + "</a></div></div>" +
                "<div><h3 class=\"sub\">" + esc(E.s2) + "</h3><p class=\"sgm\">" + esc(C.SIG_SAY) + "</p>" + note(E.s2t) + "<div class=\"bt\">" + btn("sg-copy", st.sigCopied ? E.copied : E.copy) + "</div>" + note(E.hide) + "</div>" +
                "<div><h3 class=\"sub\">" + esc(E.s3) + "</h3>" + note(E.s3t) +
                "<div class=\"g2 g1\"><label>" + esc(E.key) + "<input type=\"text\" id=\"shc-gk\" maxlength=\"600\" autocomplete=\"off\" spellcheck=\"false\"></label>" +
                "<label>" + esc(E.to) + "<input type=\"tel\" id=\"shc-gt\" maxlength=\"40\" autocomplete=\"off\" placeholder=\"" + (g.to ? "… " + esc(g.to) : st.lang === "en" ? "+44 7700 900123" : "+420 777 123 456") + "\"></label>" +
                "<label>" + esc(E.name) + "<input type=\"text\" id=\"shc-gn\" maxlength=\"16\" autocomplete=\"off\" value=\"" + esc(g.name) + "\"></label></div>" +
                (g.to ? note(E.keepNote) : "") + "<div class=\"bt\">" + btn("sg-save", E.save, true) + btn("sg-back", E.back) + "</div></div></div>" + sigMsg() +
                "<p class=\"nt\">" + esc(E.help) + " <a href=\"" + C.SIG_WEB + "\" target=\"_blank\" rel=\"noopener noreferrer\">" + esc(E.web) + "</a>.</p>" + note(E.note);
        }
        function sigLast(E, g) {
            var d = new Date(g.at * 1000), p = function (n) { return (n < 10 ? "0" : "") + n; };
            var when = p(d.getHours()) + ":" + p(d.getMinutes());
            if (d.toDateString() !== nowF().toDateString()) when = d.getDate() + ". " + (d.getMonth() + 1) + ". " + when;
            if (g.last === "wait") {
                var left = st.sigEnd ? Math.ceil((st.sigEnd - +nowF()) / 1000) : 0;
                return left > 0 ? note(fill(E.wait, {t: P.clock(left)}), VI) : note(E.waitLong, AMB);
            }
            var k = E.last[g.last] ? g.last : /tls/.test(g.last) ? "tls" : "net";
            return note(fill(E.last[k], {t: when}), k === "ok" ? G : k === "-" ? null : k === "refused" ? RED : AMB);
        }
        /* the state in a word, also on the main page: [text, colour] */
        function sigState(g, E) {
            return !g.to ? [E.none, null] : !g.on ? [E.off, AMB] : /^(ok|-|wait)$/.test(g.last) ? [E.on, G] : [E.fail, AMB];
        }
        /* krok 245 (Libor 30. 12. 23:19: "přidal bych ho na stránku systém pod email"): closed it is a few lines, the
           three steps and the choice open by a button */
        function sigPart(s) {
            var g = s.signal, E = T().sg;
            if (!g) return ""; /* an older firmware */
            var w = sigState(g, E), h = "<div class=\"don\"><h3 class=\"pa\">" + esc(E.title) + "</h3>";
            if (st.sigEdit) return h + sigForm(E, g) + "</div>";
            if (!g.to) return h + note(E.intro) + kv([[E.state, w[0], w[1]]]) + "<div class=\"bt\">" + btn("sg-edit", E.set, true) + "</div>" + sigMsg() + "</div>";
            var row = function (lab, id, on) {
                return "<div class=\"sor\"><span>" + esc(lab) + "</span>" + btn("sg-" + id + "-on", E.yes, on) + btn("sg-" + id + "-off", E.no, !on) + "</div>";
            };
            return h + "<div class=\"bt\">" + btn("sg-on", E.on, g.on) + btn("sg-off", E.off, !g.on) + "</div>" + (g.on ? "" : note(E.offNote, AMB)) +
                "<div id=\"shc-sg\">" + sigLast(E, g) + "</div>" + kv([[E.to3, fill(E.ends, {n: g.to})]]) +
                "<div class=\"bt\">" + (g.on ? btn("sg-pick", st.sigPick ? E.pickHide : E.pick, st.sigPick) + btn("sg-test", E.test) : "") + btn("sg-edit", E.change) + btn("sg-del", E.del) + "</div>" +
                (st.sigSure ? note(E.sure, RED) : "") + sigMsg() +
                (g.on && st.sigPick ? "<div class=\"sgr\">" + C.SIG.map(function (k) { return row(E.kinds[k], k, g.ev[k]); }).join("") + row(E.end, "end", g.end) + "</div>" : "") + note(E.note) + "</div>";
        }
        /* the answer to a click stands where the click was: here, or at the password */
        function sigMsg() { return st.msgSig ? msgLine() : ""; }
        /* after a test: the result is read every 3 s, at most 45 s */
        function sigWait() {
            st.sigN = 15;
            st.sigEnd = +nowF() + 45000;
            var next = function () {
                if (!(st.sigN > 0)) return;
                st.sigN--;
                K.refresh().then(function () {
                    if (!st.s || !st.s.signal || st.s.signal.last !== "wait") st.sigN = 0;
                    if (!(st.sigN > 0)) { st.sigEnd = 0; render(); return; }
                    setT(next, 3000);
                }, function () { setT(next, 3000); });
            };
            setT(next, 1500);
        }
        function pSvetlo() {
            var s = st.s || {}, t = T(), E = t.sv, led = s.led;
            if (!st.ledForm && led) st.ledForm = {effect: led.effect, bright: led.bright || 100, color: P.ledShown(led)};
            var f = st.ledForm || {effect: 1, bright: 100, color: "#3ddc84"};
            var sw = ["#3ddc84", "#ffffff", "#33d6ff", "#ffb000", "#ff5a4f", "#b06cff"].map(function (c) {
                return "<button type=\"button\" class=\"sw" + (f.color.toLowerCase() === c ? " on" : "") + "\" data-a=\"col-" + c.slice(1) + "\" aria-label=\"" + c + "\"><span style=\"background:" + c + "\"></span></button>";
            }).join("") + "<label class=\"cpk\">" + "<input type=\"color\" id=\"shc-col\" value=\"" + esc(f.color) + "\"></label>";
            var eff = E.effects.map(function (n, i) { return "<option value=\"" + i + "\"" + (f.effect === i ? " selected" : "") + ">" + esc(n) + "</option>"; }).join("");
            var br = [10, 25, 50, 75, 100].map(function (b) { return "<option value=\"" + b + "\"" + (f.bright === b ? " selected" : "") + ">" + b + " %</option>"; }).join("");
            var dark = led && led.mode === 1;
            return panel(6, E.light, "<div class=\"bt\">" + btn("led-day", E.day, led && !dark) + btn("led-dark", E.dark, dark) + "</div>" +
                    (dark ? note(E.darkNote) : "<div class=\"sws\">" + sw + "</div><div class=\"g2\"><label>" + esc(E.effect) + "<select id=\"shc-le\">" + eff + "</select></label>" +
                    "<label>" + esc(E.bright) + "<select id=\"shc-lb\">" + br + "</select></label></div><div class=\"bt\">" + btn("led-save", E.save, true) + "</div>") + msgLine()) +
                panel(6, E.lamp, "<div class=\"bt\">" + btn("lamp-60", fill(E.lampOn, {s: "1 min"}), false) + btn("lamp-180", fill(E.lampOn, {s: "3 min"})) + btn("lamp-0", E.lampOff) + "</div>" + note(E.darkNote)) +
                panel(6, E.byState, stateLight(s, E)) +
                panel(6, E.sounds, soundPanel(s, E));
        }
        /* 0.8.33 krok 137: a voluntary contribution, any amount. LNURL-pay of lsanek@coinos.io
           (https://coinos.io/.well-known/lnurlp/lsanek) in the capitals the QR code needs. No
           link to the paid mode: that one pays an invoice made for this Nano (ADR-0054) */
        function donate(E) {
            if (st.donSvg === undefined) st.donSvg = P && P.qrSvg ? P.qrSvg(DONATE_LNURL) : "";
            return "<div class=\"don\"><h3 class=\"pa\">" + esc(E.donT) + "</h3>" + note(E.donText) + st.donSvg +
                "<p class=\"nt\"><b>" + esc(DONATE_ADDR) + "</b></p><div class=\"bt\">" +
                "<a class=\"b\" href=\"" + DONATE_WEB + "\" target=\"_blank\" rel=\"noopener noreferrer\">" + esc(E.donWeb) + "</a>" +
                "<a class=\"b\" href=\"lightning:" + DONATE_LNURL + "\">" + esc(E.donOpen) + "</a></div>" +
                note(E.donHint) + note(E.donNote) + "</div>";
        }
        /* Libor 24. 12. 10:48: questions by e-mail with the code of the device in the subject */
        function mailPanel(s, M) {
            var sub = C.mailSubject(s.nanoId);
            return "<div class=\"don\"><h3 class=\"pa\">" + esc(M.t) + "</h3>" + note(M.how) + kv([[M.to, SUPPORT_MAIL, CY], [M.sub, sub]]) + "<div class=\"bt\">" +
                "<a class=\"b on\" href=\"mailto:" + SUPPORT_MAIL + "?subject=" + encodeURIComponent(sub) + "\">" + esc(M.write) + "</a>" +
                btn("mail-to", st.mailCopied === "to" ? M.copied : M.copyTo) + btn("mail-sub", st.mailCopied === "sub" ? M.copied : M.copySub) + "</div>" + note(M.hint) +
                (s.nanoId ? "" : note(M.noId, AMB)) + "</div>";
        }
        /* krok 210: the records are read only on the Systém page, each of them once */
        K.crashLoad = function () {
            var x = st.bb = st.bb || {rec: {}};
            if (x.busy) return x.p;
            x.at = +nowF();
            x.busy = true;
            x.p = postRead({command: "sh-bbox", parameter: "list"}).then(function (j) {
                var m = /CRASH\[([0-9 ]*)\]/.exec(j && j.STATUS && j.STATUS[0] && j.STATUS[0].Msg || "");
                if (!m) throw {message: "sh-bbox"};
                var ids = m[1].split(" ").filter(Boolean).slice(0, 8);
                return ids.reduce(function (p, id) {
                    return p.then(function () {
                        if (x.rec[id]) return null;
                        return fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-crash-" + id + ".csv"}, 15000).then(function (r) {
                            if (!r.ok) throw {message: "HTTP " + r.status, login: r.status === 401 || r.status === 403};
                            return r.text();
                        }).then(function (t) { x.rec[id] = {text: t, d: C.parseCrash(t)}; });
                    });
                }, Promise.resolve()).then(function () { x.ids = ids; x.err = false; });
            }).catch(function (e) { x.err = true; if (e && e.login) st.login = true; }).then(function () { x.busy = false; if (st.view === "system") render(); });
            return x.p;
        };
        /* krok 211: the files of the diary from the newest one back, as many as the range needs; a full
           file never changes, so only the newest one is read again */
        function runFile(name) {
            return fetchT("/runlog", {method: "POST", cache: "no-store", body: name}, 30000).then(function (r) {
                if (r.status === 404) return ""; /* deleted since the list */
                if (!r.ok) throw {message: "HTTP " + r.status, login: r.status === 401 || r.status === 403};
                return r.text();
            });
        }
        K.diaryLoad = function (days) {
            var x = st.dy = st.dy || {f: {}, days: 1, show: 25};
            x.days = days || x.days;
            if (x.busy) { x.again = true; return x.p; }
            x.busy = true; x.at = +nowF(); x.again = false;
            x.p = postRead({command: "sh-bbox", parameter: "diary"}).then(function (j) {
                var m = /DIARY\[(\d+) (\d+) (\d+)\]/.exec(j && j.STATUS && j.STATUS[0] && j.STATUS[0].Msg || "");
                if (!m) throw {message: "sh-bbox"};
                var first = +m[1], last = +m[2], n = last, most = x.days === 1 ? 3 : x.days === 7 ? 10 : 99, to = Math.max(first, last - most + 1);
                x.first = first; x.last = last;
                Object.keys(x.f).forEach(function (k) { if (+k < first || +k > last) delete x.f[k]; });
                if (!last) { x.d = C.parseDiary([]); return null; }
                function next() {
                    if (n < to) return null;
                    var k = n--, had = x.f[k] !== undefined && k !== last;
                    x.done = last - k + 1; x.todo = last - to + 1;
                    return (had ? Promise.resolve(x.f[k]) : runFile("sh-diary-" + k + ".csv")).then(function (t) {
                        x.f[k] = t;
                        if (!had && k !== last && st.view === "system") render();
                        return next();
                    });
                }
                return Promise.resolve(next()).then(function () {
                    x.d = C.parseDiary(Object.keys(x.f).map(Number).sort(function (a, b) { return a - b; }).map(function (k) { return x.f[k]; }));
                });
            }).then(function () { x.err = false; }, function (e) { x.err = true; if (e && e.login) st.login = true; }).then(function () {
                x.busy = false; x.done = 0;
                if (x.again) return K.diaryLoad();
                if (st.view === "system") render();
                return null;
            });
            return x.p;
        };
        function stamp(t) { return new Date(t * 1000).toLocaleString(st.lang === "en" ? "en-GB" : "cs-CZ", {day: "numeric", month: "numeric", hour: "2-digit", minute: "2-digit"}); }
        function diaryPart(B) {
            var x = st.dy || {f: {}, days: 1, show: 25}, d = x.d, out = "<div class=\"bt\">" + btn("dy-1", B.r1, x.days === 1) + btn("dy-7", B.r7, x.days === 7) + btn("dy-30", B.r30, x.days === 30) + btn("dy-all", B.all) + "</div>" + note(B.allNote) +
                (x.busy && (!d || x.done > 1) ? note(x.done ? fill(B.loadN, {n: x.done, m: x.todo}) : B.load, VI) : "") + (x.err ? note(B.fail, AMB) : "");
            if (!d) return out;
            if (!d.m.length && !d.e.length) return out + note(B.empty);
            var t1 = d.to || Math.floor(+nowF() / 1000), t0 = t1 - x.days * 86400, m = d.m.filter(function (r) { return r.t >= t0; }), ev = d.e.filter(function (e) { return !e.s || e.s >= t0; });
            var marks = ev.filter(function (e) { return e.t && C.diaryEvent(e, B).crash; }).map(function (e) { return e.t; });
            if (m.length) out += "<div class=\"bbg\">" + [["w", B.w, "W", 0, G], ["ths", B.ths, "TH/s", 2, VI], ["c", B.c, "°C", 0, AMB], ["v", B.v, "V", 2, CY], ["err", B.err, "%", 2, "#ff8a65"], ["q", B.q, "", 0, "#6f8fff"]].map(function (k) {
                return C.diaryChart(m, k[0], t0, t1, k[1], k[2], k[3], k[4], B, marks);
            }).join("") + "</div>" + note(B.leg + (d.from ? " " + fill(B.since, {t: stamp(d.from)}) + "." : ""));
            out += "<h3 class=\"sub\">" + esc(B.evT) + "</h3>" + (ev.length ? "<ul class=\"bbe\">" + ev.slice(0, x.show).map(function (e) {
                var w = C.diaryEvent(e, B);
                return "<li><time>" + esc(e.t ? stamp(e.t) : "–") + "</time><span" + (w.col ? " class=\"" + w.col + "\"" : "") + ">" + esc(w.text) + "</span></li>";
            }).join("") + "</ul>" + (ev.length > x.show ? "<div class=\"bt\">" + btn("dy-more", fill(B.more, {n: ev.length - x.show})) + "</div>" : "") : note(B.evNone, G));
            return out;
        }
        /* everything in one file: the diary and the records before a crash */
        K.diaryAll = function () {
            var was = st.dy ? st.dy.days : 1;
            return K.diaryLoad(30).then(function () { return K.crashLoad(); }).then(function () {
                var x = st.dy, c = st.bb;
                if (x.err || c.err) return;
                /* krok 231: first every event in words, oldest first, then the records as they are */
                var B = T().sy.bb, story = x.d ? x.d.e.slice().reverse().map(function (e) { return (e.t ? new Date(e.t * 1000).toLocaleString(st.lang === "en" ? "en-GB" : "cs-CZ") : "–") + ";" + C.diaryEvent(e, B).text; }) : [];
                saveText("SolarHash-cerna-skrinka-vse.csv", "SolarHash " + C.VERSION + ";" + (st.s && st.s.nanoId || "") + "\n" + B.evT + "\n" + story.join("\n") + "\n\n" + Object.keys(x.f).map(Number).sort(function (a, b) { return a - b; }).map(function (k) { return C.dropReads(x.f[k]); }).join("") +
                    (c.ids || []).map(function (id) { return "\nCRASH;" + id + "\n" + c.rec[id].text; }).join(""));
                x.days = was; render();
            });
        };
        function crashPanel(B) {
            var x = st.bb || {rec: {}};
            return panel(12, B.t, note(B.how) + diaryPart(B) + "<h3 class=\"sub\">" + esc(B.crT) + "</h3>" + (x.ids && x.ids.length ? note(B.crHow) : "") + (x.ids ? "" : x.err ? "" : note(B.load, VI)) + (x.err ? note(B.fail, AMB) : "") + (x.ids && !x.ids.length ? note(B.none, G) : "") +
                (x.ids || []).map(function (id) {
                    var r = x.rec[id], d = r && r.d, on = x.open === id;
                    var stamp = function (t) { return new Date(t * 1000).toLocaleString(st.lang === "en" ? "en-GB" : "cs-CZ", {day: "numeric", month: "numeric", year: "numeric", hour: "2-digit", minute: "2-digit"}); };
                    var when = !d ? B.bad : d.at ? stamp(d.at) : d.boot ? fill(B.upAgain, {t: stamp(d.boot)}) : B.noTime;
                    return "<div class=\"bbr\"><button type=\"button\" class=\"bbh\" data-a=\"crash-" + id + "\" aria-expanded=\"" + on + "\"><b>" + esc(d ? B.short[d.why] : "–") + "</b><span>" + esc(when + (d ? " · " + fill(B.ran, {t: d.up < 3600 ? C.mmss(d.up * 1000) + " min" : C.upText(d.up)}) : "")) +
                        "</span><i>" + (on ? "▾" : "▸") + "</i></button>" + (on ? crashBody(B, id, d) : "") + "</div>";
                }).join(""));
        }
        function crashBody(B, id, d) {
            var get = "<div class=\"bt\">" + btn("crashget-" + id, B.get, true) + "</div>" + note(fill(B.send, {m: SUPPORT_MAIL}));
            if (!d) return get;
            return "<h3 class=\"sub\">" + esc(B.what) + "</h3>" + note(fill(B.why[d.why], {r: d.code}) + " " + C.crashSeen(d).map(function (s) { return fill(B.seen[s[0]], s[1]); }).join(" "), "#e8f0ea") +
                "<div class=\"bbg\">" + C.crashLine(d, "w", B.w, "W", 0, G, B) + C.crashLine(d, "v", B.v, "V", 2, CY, B) + C.crashLine(d, "c", B.c, "°C", 0, AMB, B) + "</div>" +
                (d.msgs.length ? "<h3 class=\"sub\">" + esc(B.sys) + "</h3><pre class=\"bbk\">" + d.msgs.slice(-6).map(function (m) { return esc(m.text); }).join("\n") + "</pre>" : "") + get;
        }
        function saveText(name, text) {
            if (opt.save) return opt.save(name, text);
            var u = win.URL.createObjectURL(new win.Blob([text], {type: "text/csv;charset=utf-8"})), l = doc.createElement("a");
            l.href = u;
            l.download = name;
            doc.body.appendChild(l);
            l.click();
            doc.body.removeChild(l);
            setT(function () { win.URL.revokeObjectURL(u); }, 60000);
        }
        /* the Nano's own page (self-signed https) may have no clipboard API: then the old way */
        function copyText(text, done) {
            var nav = win.navigator;
            if (nav && nav.clipboard && nav.clipboard.writeText) return nav.clipboard.writeText(text).then(done, function () { /* select it by hand */ });
            if (!doc.createElement || !doc.body) return Promise.resolve();
            var t = doc.createElement("textarea");
            t.value = text;
            doc.body.appendChild(t);
            t.select();
            if (doc.execCommand && doc.execCommand("copy")) done();
            doc.body.removeChild(t);
            return Promise.resolve();
        }
        /* ADR-0087: the owner turns the activation on himself; ADR-0076: or it comes back from the backup of the Nano */
        function actvLine() {
            var x = st.actv, E = T().ap;
            if (!x) return "";
            if (x.phase === "scan") return note(fill(E.aRun, {p: Math.floor(x.p * 100), t: C.mmss(+nowF() - x.at)}), VI);
            return x.phase === "send" ? note(x.self ? E.aSet : E.aSend, VI) : note(E[{ok: "aOk", none: "aNone", fail: "aFail"}[x.phase] || "aBad"], x.phase === "ok" ? G : AMB);
        }
        function actvPart(s, E) {
            if (s.activated !== false && !st.actv) return "";
            var run = st.actv && (st.actv.phase === "scan" || st.actv.phase === "send");
            return "<h3 class=\"sub\">" + esc(E.aT) + "</h3>" + (s.activated === false ? note(E.aWhy) + "<div class=\"bt\">" + btn("act-self", E.aSelf, true, run ? " disabled" : "") + "<label class=\"b\">" + esc(E.aPick) +
                "<input type=\"file\" id=\"shc-act\" accept=\".bin\" class=\"hid\"" + (run ? " disabled" : "") + "></label></div>" : "") +
                "<div id=\"shc-actl\">" + actvLine() + "</div>" + (s.activated === false ? note(E.aNote) : "");
        }
        K.actFile = function (file) {
            function show() {
                var n = doc.getElementById && doc.getElementById("shc-actl");
                if (n) n.innerHTML = actvLine(); else render();
            }
            st.actv = {phase: "scan", p: 0, at: +nowF()};
            render();
            return C.findActivation(file, function (p) { st.actv.p = p; show(); }).then(function (yes) {
                if (!yes) { st.actv = {phase: "none"}; return null; }
                return actvWrite(false);
            }, function () { st.actv = {phase: "bad"}; }).then(function () { return K.refresh(true); });
        };
        function actvWrite(self) {
            st.actv = {phase: "send", self: self};
            render();
            return write("/api/v1/solarhash", {command: "sh-app", parameter: "restore-activation"}).then(function () { st.actv = {phase: "ok"}; },
                function (e) { st.actv = {phase: "fail"}; if (e && e.login) st.login = true; });
        }
        /* ADR-0076: a Nano with the factory password shows only the change of it */
        function firstPass() {
            var t = T(), E = t.sy, F = t.fp;
            return panel(12, F.t, note(F.why, AMB) + "<div class=\"g2\"><label>" + esc(E.nw) + "<input type=\"password\" id=\"shc-p1\" autocomplete=\"new-password\"></label>" +
                "<label>" + esc(E.nw2) + "<input type=\"password\" id=\"shc-p2\" autocomplete=\"new-password\"></label></div>" +
                "<div class=\"bt\">" + btn("pw-first", E.change, true) + btn("logout", t.logout) + "</div>" + msgLine() + note(F.keep)) +
                panel(12, E.lang, "<div class=\"bt\">" + btn("lang-cs", LANG_NAMES.cs.toUpperCase(), st.lang === "cs") + btn("lang-en", LANG_NAMES.en.toUpperCase(), st.lang === "en") + "</div>");
        }
        function pSystem() {
            var s = st.s || {}, t = T(), E = t.sy, f = s.fan, clock = f && f.clock ? (f.clock.h < 10 ? "0" : "") + f.clock.h + ":" + (f.clock.m < 10 ? "0" : "") + f.clock.m : "–";
            return panel(6, E.fw, kv([[E.ver, "SolarHash " + C.VERSION, G], [E.build, s.ver || "–"]]) + "<div class=\"bt\"><a class=\"b on\" href=\"#/aktualizace\">" + esc(E.upd) + "</a></div>" + donate(E)) +
                panel(6, E.nano, kv([[E.up, C.upText(s.elapsed)], [E.clock, clock + (st.zone ? " · " + st.zone : ""), G], [E.board, s.board !== null && s.board !== undefined ? s.board + " °C" : "–"], [E.ml.id, s.nanoId || "–"]]) +
                    /* 0.8.12 (Libor 17. 12.): the Nano restart clearly red */
                    "<div class=\"bt\"><button type=\"button\" class=\"b dng\" data-a=\"reboot\"" + (st.busy ? " disabled" : "") + ">" + esc(E.reboot) + "</button></div>" +
                    note(st.rebootSure ? E.rebootSure : E.rebootNote, st.rebootSure ? RED : null) + mailPanel(s, E.ml) + sigPart(s)) +
                panel(6, E.login, "<div class=\"g3\"><label>" + esc(E.old) + "<input type=\"password\" id=\"shc-p0\" autocomplete=\"current-password\"></label>" +
                    "<label>" + esc(E.nw) + "<input type=\"password\" id=\"shc-p1\" autocomplete=\"new-password\"></label>" +
                    "<label>" + esc(E.nw2) + "<input type=\"password\" id=\"shc-p2\" autocomplete=\"new-password\"></label></div>" +
                    "<div class=\"bt\">" + btn("pw", E.change, true) + btn("logout", t.logout) + "</div>" + (st.msgSig ? "" : msgLine())) +
                (s.app ? panel(6, t.ap.title, "<div class=\"bt\">" + btn("app-on", t.ap.on, s.app.on) + btn("app-off", t.ap.off, !s.app.on) + "</div>" + note(t.ap.note) +
                    (s.app.seen.length ? note(fill(t.ap.seen, {l: s.app.seen.join(", ")})) : "") + actvPart(s, t.ap)) : "") +
                panel(6, E.lang, "<div class=\"bt\">" + btn("lang-cs", LANG_NAMES.cs.toUpperCase(), st.lang === "cs") + btn("lang-en", LANG_NAMES.en.toUpperCase(), st.lang === "en") + "</div>") +
                crashPanel(E.bb);
        }
        /* 0.8.4 (Libor 11. 12.: "všechno má být na našich stránkách"): pools */
        /* 0.8.9 (Libor 12. 12.): a list of up to 8 pools kept in the Nano; one main, at most two backups
           ticked; the Save button on top */
        function plState() {
            var s = st.s || {poolRows: [{}, {}, {}]}, d = st.raw.dash || {};
            if (!st.plist && st.raw.plist && st.raw.dash) {
                var l = C.parsePoolList(st.raw.plist) || [null, null, null, null, null, null, null, null];
                st.plSeed = l.every(function (x) { return !x; }) && s.poolRows.some(function (r) { return r.url; });
                if (st.plSeed) l = s.poolRows.map(function (r, i) { return r.url ? {url: r.url, user: r.worker, pass: String(d["passwd" + (i + 1)] || "x")} : null; })
                    .filter(Boolean).concat([null, null, null, null, null, null, null, null]).slice(0, 8);
                st.plist = l;
                st.plSel = C.poolChoice(l, s.poolRows);
            }
            return st.plist;
        }
        /* 0.9.0: the percents being typed: {on, pct: {place in the list: %}}, first as the Nano has them */
        function plSplit() {
            var s = st.s, x = s && s.split, l = st.plist;
            if (!st.plPct && x && l) {
                var pct = {};
                if (x.state === "on") l.forEach(function (p, i) {
                    s.poolRows.forEach(function (q, k) { if (p && q.url === p.url && q.worker === p.user && x.p[k]) pct[i] = x.p[k].pct; });
                });
                st.plPct = {on: x.state === "on", pct: pct};
            }
            return st.plPct || {on: false, pct: {}};
        }
        /* the typed percents into st.plPct */
        function plRead() {
            var sm = plSplit();
            Object.keys(sm.on ? (st.plist || []) : []).forEach(function (i) {
                var e = doc && doc.getElementById && doc.getElementById("shc-pc-" + i);
                if (e && e.value !== undefined) sm.pct[i] = Number(e.value);
            });
            return sm;
        }
        /* krok 192 (Libor 24. 12. 13:58: "tak to tam musí být popsané jak to udělat") */
        function v2Guide(E, t) {
            var b = {add: E.add, ok: E.ok, main: E.colMain, back: E.colBack, apply: E.apply, re: E.restartNow, conn: t.ps.title};
            return "<h3 class=\"sub0 plhow\">" + esc(E.v2T) + "</h3>" + note(E.v2Intro) + "<ol class=\"v2g\">" + E.v2Steps.map(function (x, i) {
                return "<li>" + esc(fill(x, b)) + (i ? "" : "<code>" + esc(C.V2_EXAMPLE) + "</code>") + "</li>";
            }).join("") + "</ol>";
        }
        function pPooly() {
            var s = st.s || {poolRows: [{}, {}, {}]}, t = T(), E = t.po, l = plState();
            if (!l) return panel(12, t.ps.title, poolHtml()) + panel(12, E.form, note("…"));
            var spl = s.split, sm = plSplit();
            var sel = st.plSel || {main: -1, back: []}, cur = C.poolChoice(l, s.poolRows), n = l.filter(Boolean).length;
            var rows = l.map(function (p, i) {
                if (!p) return "";
                var inN = cur.main === i ? E.rMain : cur.back.indexOf(i) >= 0 ? fill(E.rBack, {n: cur.back.indexOf(i) + 1}) : "";
                var isM = sel.main === i, isB = sel.back.indexOf(i) >= 0;
                var pc = !sm.on ? "" : isM || isB ? "<label class=\"plp\"><input type=\"number\" min=\"0\" max=\"99\" step=\"1\" inputmode=\"numeric\" id=\"shc-pc-" + i + "\" value=\"" + esc(String(sm.pct[i] || 0)) + "\" aria-label=\"" + esc(E.colPct) + "\"> %</label>" : "<span></span>";
                return "<div class=\"plr" + (isM ? " m" : isB ? " k" : "") + (sm.on ? " p" : "") + "\">" +
                    "<button type=\"button\" class=\"ck r" + (isM ? " on" : "") + "\" data-a=\"pl-main-" + i + "\" aria-label=\"" + esc(E.colMain) + "\"" + tipA(E.tMain) + ">" + (isM ? "◉" : "○") + "</button>" +
                    "<button type=\"button\" class=\"ck" + (isB ? " on" : "") + "\" data-a=\"pl-back-" + i + "\" aria-label=\"" + esc(E.colBack) + "\"" + tipA(E.tBack) + ">" + (isB ? "☑" : "☐") + "</button>" + pc +
                    "<div class=\"pli\"><b>" + esc(C.poolText(p.url, true)) + "</b><i>" + esc(p.user) + (C.isV2(p.url) ? "" : " · " + esc(E.passSet)) + "</i>" +
                    (C.isV2(p.url) ? "<em class=\"tg\">" + esc(E.v2tag) + "</em>" : "") +
                    (inN ? "<em class=\"tg on\">" + esc(fill(E.inNano, {r: inN})) + "</em>" : "") + "</div>" +
                    "<div class=\"pb\">" + btn("pl-edit-" + i, E.edit) + btn("pl-del-" + i, st.plDel === i + 1 ? E.delSure : E.del, st.plDel === i + 1) + "</div></div>";
            }).join("");
            var ed = st.plEdit, form = "";
            if (ed !== null && ed !== undefined) {
                var p0 = ed >= 0 && l[ed] ? l[ed] : {url: "", user: "", pass: ""};
                form = "<div class=\"prow\"><h3>" + esc(ed >= 0 ? fill(E.editT, {n: ed + 1}) : E.newT) + "</h3><div class=\"g3\">" +
                    "<label>" + esc(E.url) + "<input type=\"text\" id=\"shc-lu\" value=\"" + esc(p0.url) + "\" placeholder=\"stratum+tcp://\" autocomplete=\"off\"></label>" +
                    "<label>" + esc(E.worker) + "<input type=\"text\" id=\"shc-lw\" value=\"" + esc(p0.user) + "\" autocomplete=\"off\"></label>" +
                    "<label>" + esc(E.pass) + "<input type=\"password\" id=\"shc-lk\" value=\"\" placeholder=\"" + esc(ed >= 0 ? E.passKeep : "x") + "\" autocomplete=\"new-password\"></label>" +
                    "</div><div class=\"bt\">" + btn("pl-ok", E.ok, true) + btn("pl-no", E.cancel) + "</div></div>";
            }
            var top = "<div class=\"bt\">" + btn("pl-apply", E.apply, true, tipA(E.tApply)) + btn("pl-add", E.add) +
                (st.poolSaved ? btn("reboot", E.restartNow) : "") + "</div>" + (st.rebootSure ? note(t.sy.rebootSure, AMB) : "") + msgLine();
            var psum = [sel.main].concat(sel.back).reduce(function (x, i) { return x + (i >= 0 && l[i] ? +sm.pct[i] || 0 : 0); }, 0);
            var how = !spl ? "" : "<h3 class=\"sub0 plhow\">" + esc(E.mode) + "</h3><div class=\"seg\">" + btn("pl-one", E.one, !sm.on) + btn("pl-split", E.split, sm.on) + "</div>" +
                (sm.on ? note(fill(psum === 100 ? E.sum : E.sumBad, {s: psum}), psum === 100 ? G : RED) : "") + (spl.state === "wait" ? note(E.splitWait, AMB) : "");
            /* the list to edit first (this is its page), the connection below */
            return panel(12, fill(E.list, {n: n}), top + (st.plSeed ? note(E.seed, AMB) : "") +
                    how + "<div class=\"plh" + (sm.on ? " p" : "") + "\"><span>" + esc(E.colMain) + "</span><span>" + esc(E.colBack) + "</span>" + (sm.on ? "<span>" + esc(E.colPct) + "</span>" : "") + "</div>" + rows + form +
                    note(sm.on ? E.splitHow : E.howTo) + note(E.note) + v2Guide(E, t)) +
                panel(12, t.ps.title, poolHtml());
        }
        /* 0.8.4: firmware update on our page (the same /api/v1/upgrade as the Canaan page) */
        function upLine() {
            var E = T().up, u = st.up || {};
            if (u.phase === "send") return "<p class=\"cd v\">" + esc(fill(E.sending, {p: u.p || 0})) + "</p><div class=\"bar\"><i style=\"width:" + (u.p || 0) + "%\"></i></div>";
            if (u.phase === "write") return "<p class=\"cd v\">" + esc(E.writing) + "</p><div class=\"bar\"><i style=\"width:100%\"></i></div>";
            if (u.phase === "restart") return "<p class=\"cd v\">" + esc(fill(E.restart, {t: C.mmss(+nowF() - u.at)})) + "</p>";
            if (u.phase === "done") return "<p class=\"cd\">" + esc(fill(E.done, {v: u.ver || ""})) + "</p>";
            return "";
        }
        K.upLine = upLine;
        function pAktualizace() {
            var s = st.s || {}, t = T(), E = t.up, f = st.upFile;
            var busy = st.up && (st.up.phase === "send" || st.up.phase === "write");
            return panel(12, E.now, kv([[E.ver, "SolarHash " + C.VERSION, G], [T().sy.build, s.ver || "–"]])) +
                /* the browser's own file button would speak the browser's language: ours instead */
                panel(12, E.file, note(E.pick) + "<div class=\"bt\"><label class=\"b\">" + esc(E.choose) +
                    "<input type=\"file\" id=\"shc-up\" accept=\".zip,.aup\" class=\"hid\"" + (busy ? " disabled" : "") + "></label></div>" +
                    (st.upZip === 1 ? note(fill(E.zipRun, {f: st.upFrom}), VI) :
                        note(f ? fill(E.chosen, {f: f.name, s: fmt(f.size / 1048576, 1)}) + (st.upFrom ? ". " + fill(E.zipIn, {f: st.upFrom}) : "") : E.none)) +
                    "<div class=\"bt\">" + "<button type=\"button\" class=\"b on\" data-a=\"up-send\"" + (busy || st.busy || st.upZip === 1 ? " disabled" : "") + ">" + esc(E.send) + "</button></div>" +
                    (st.upSure && f ? note(fill(E.sure, {f: f.name}), AMB) : "") + "<div id=\"shc-cd\">" + upLine() + "</div>" + msgLine() + note(E.note));
        }
        var PAGES = {vykon: pVykon, teploty: pTeploty, cipy: pCipy, zdroj: pZdroj, sit: pSit, den: pDen, vystrahy: pVystrahy, svetlo: pSvetlo, system: pSystem,
            pooly: pPooly, aktualizace: pAktualizace};

        /* 0.8.6 (Libor 11. 12. 19:06: the profile name was gone after the 10 s redraw): what the
           user typed and where the cursor was survive a redraw; after a successful action the
           page's own values win (st.forget) */
        function typed() {
            var out = [], l = el.querySelectorAll ? el.querySelectorAll("input[id], select[id], textarea[id]") : [], i;
            if (st.forget) { st.forget = false; return out; }
            for (i = 0; i < l.length; i++) {
                var x = l[i], dirty;
                if (x.type === "file") continue;
                dirty = x.options ? Array.prototype.some.call(x.options, function (o) { return o.selected !== o.defaultSelected; })
                    : x.value !== x.defaultValue;
                var foc = doc.activeElement === x;
                if (dirty || foc) out.push({id: x.id, v: x.value, dirty: dirty, foc: foc, a: foc ? x.selectionStart : null, b: foc ? x.selectionEnd : null});
            }
            return out;
        }
        function retype(kept) {
            kept.forEach(function (k) {
                var n = doc.getElementById && doc.getElementById(k.id);
                if (!n) return;
                if (k.dirty) n.value = k.v;
                if (k.foc && n.focus) {
                    /* krok 110 (Libor 19. 12. 22:18): focus without scrolling – the old focus() pulled
                       the page down to the input (Uložit profil) after every 8 s redraw */
                    try { n.focus({preventScroll: true}); } catch (e) { n.focus(); }
                    try { if (k.a !== null && n.setSelectionRange) n.setSelectionRange(k.a, k.b); } catch (e) { /* select, number */ }
                }
            });
        }
        K.typed = typed;
        function render() {
            var t = T(), v = st.view, body;
            C.dec = st.lang === "en" ? "." : ",";
            if (doc.documentElement) doc.documentElement.lang = st.lang;
            if (st.login && !st.s) {
                el.innerHTML = "<div class=\"ck\"><p class=\"msg err\">" + esc(t.login) + " <a href=\"/login.html\">" + esc(t.loginBtn) + "</a></p></div>";
                return;
            }
            if (st.s && st.s.app && st.s.app.factory) {
                var typedPw = typed();
                el.innerHTML = "<div class=\"ck\"><div class=\"grid\">" + firstPass() + "</div></div>";
                retype(typedPw);
                return;
            }
            /* keep the power widget alive across renders of the Výkon page */
            var keep = v === "vykon" && doc.getElementById && doc.getElementById("shc-power") && doc.getElementById("shc-vk");
            body = v ? "<div class=\"dh\">" + a("#/", "bk", esc(t.back)) + "<h1>" + esc(t.pages[v]) + "</h1></div>" +
                (v === "cipy" ? PAGES[v]() : "<div class=\"grid\">" + PAGES[v]() + "</div>") : cockpit();
            var stale = st.err ? "<p class=\"msg err\">" + esc(st.at ? fill(t.stale, {t: st.at.toLocaleTimeString ? st.at.toLocaleTimeString() : ""}) : t.neterr) + "</p>" : "";
            if (st.load) stale += "<p class=\"msg\" id=\"shc-load\" style=\"color:" + VI + "\">" + esc(loadText()) + "</p>";
            if (keep && st.power) {
                /* only the header and status change; the widget keeps its own DOM */
                var hd = doc.getElementById("shc-head"), vk = doc.getElementById("shc-vk");
                if (hd) hd.innerHTML = header() + stale + poverBanner();
                if (vk) vk.innerHTML = vkTiles();
                return;
            }
            var kept = typed(), sx = win.pageXOffset || 0, sy = win.pageYOffset || 0;
            el.innerHTML = "<div class=\"ck\"><div id=\"shc-head\">" + header() + stale + poverBanner() + "</div>" + body + "</div>";
            retype(kept);
            /* krok 110 (Libor 19. 12. 22:18: "ať stránky zůstanou tam, kde jsou"): the redraw keeps
               the place the page was scrolled to (a page change still goes to the top) */
            if (win.scrollTo && ((win.pageYOffset || 0) !== sy || (win.pageXOffset || 0) !== sx)) win.scrollTo(sx, sy);
            /* 0.8.4: one power widget for the whole visit (0.8.0-0.8.3 mounted a new one on every
               visit of the Výkon page and the old ones kept reading the Nano) */
            if (v === "vykon" && P && P.mount) {
                var pe = doc.getElementById && doc.getElementById("shc-power");
                if (pe && doc.createElement && pe.parentNode && pe.parentNode.replaceChild) {
                    if (!st.pwBox) {
                        st.pwBox = doc.createElement("div");
                        st.pwBox.id = "shc-power";
                        st.power = P.mount(st.pwBox, {fetch: fetchF, lang: function () { return st.lang; }, only: "power"});
                    }
                    pe.parentNode.replaceChild(st.pwBox, pe);
                } else if (pe && !st.power) st.power = P.mount(pe, {fetch: fetchF, lang: function () { return st.lang; }, only: "power"});
            }
            if (v === "cipy" && P && P.mount) mountChipTune();
            if (v === "system" && !(st.bb && (st.bb.busy || +nowF() - st.bb.at < 30000))) K.crashLoad();
            if (v === "system" && !(st.dy && (st.dy.busy || +nowF() - st.dy.at < 120000))) K.diaryLoad();
        }
        K.render = render;
        /* krok 126 (Libor 22. 12.: "proč je ladění čipu ve výkonu a ne v čipech"): the tuning panel of the
           power widget on the Chips page; one for the whole visit, fed with the cockpit's estats */
        function mountChipTune() {
            var ce = doc.getElementById && doc.getElementById("shc-ct");
            if (!ce) return;
            var swap = doc.createElement && ce.parentNode && ce.parentNode.replaceChild;
            if (!st.ctBox) {
                st.ctBox = swap ? doc.createElement("div") : ce;
                st.ctBox.id = "shc-ct";
                st.ct = P.mount(st.ctBox, {fetch: fetchF, lang: function () { return st.lang; }, only: "chiptune", fed: true,
                    /* ADR-0054: without the paid mode the manual tuning stays closed */
                    onLic: function (unlocked) { st.locked = !unlocked; render(); }});
            }
            if (swap) ce.parentNode.replaceChild(st.ctBox, ce);
            if (st.raw.estats) st.ct.feed(st.raw.estats);
        }

        /* ---- actions ---- */
        function val(id) { var e = doc.getElementById && doc.getElementById(id); return e ? e.value : ""; }
        function tune(p) { return {url: "/api/v1/solarhash", body: {command: "sh-tune", parameter: p}}; }
        /* what the page shows as wanted goes to the Nano; manual tuning watches only 105 degC */
        function applyManual() {
            var cmds = [], want = st.chipWant.slice(), v = st.voltWant, rail = st.s && st.s.rail;
            /* krok 78: the fan chosen on the Čipy page, when it differs from what runs */
            var fe = doc.getElementById && doc.getElementById("shc-cft"), fx = doc.getElementById && doc.getElementById("shc-cfd"), fw = null;
            if (fe && fx && st.s) {
                var cur = fanNow(st.s, C.runSet(st.s)), nt = +fe.value || 0, nf = +fx.value || 0;
                st.fanWant = {target: nt, fixed: nf};
                if (nt !== cur.target || nf !== cur.fixed) fw = {command: "sh-fan", parameter: "use-" + (nf || "auto") + "-" + (nt || "def")};
            }
            var pre = fw ? write("/api/v1/solarhash", fw) : Promise.resolve();
            if (v !== null && v !== st.voltSent) cmds.push("volt-" + v);
            cmds = cmds.concat(C.chipCommands(st.chipSent, st.chipWant));
            if (cmds.length) cmds.push("guard-0");
            return pre.then(function () { return writes(cmds.map(tune)); }).then(function () {
                st.chipSent = want;
                if (v !== null) { st.voltSent = v; st.voltTarget = rail && v > rail + 13 ? v : 0; }
                if (cmds.length) { manualSet(want); st.applyN = st.win ? st.win.n : 0; }
                else if (fw) return fanChanged(); /* krok 246 */
            });
        }
        function plCmd(p) { return {url: "/api/v1/solarhash", body: {command: "sh-pools", parameter: p}}; }
        function plAct(op, i) {
            var t = T(), E = t.po, l = plState(), sel = st.plSel || (st.plSel = {main: -1, back: []});
            st.msg = "";
            if (!l) return Promise.resolve();
            var sm = plRead();
            if (op === "one" || op === "split") {
                sm.on = op === "split"; st.poolSaved = false;
                var chosen = [sel.main].concat(sel.back).filter(function (x) { return x >= 0; });
                if (sm.on && !chosen.some(function (x) { return sm.pct[x] > 0; })) /* equal parts to begin with, the rest to the main one */
                    chosen.forEach(function (x, k) { var e = Math.floor(100 / chosen.length); sm.pct[x] = chosen.length < 2 ? 0 : k ? e : 100 - e * (chosen.length - 1); });
                render(); return Promise.resolve();
            }
            if (op === "main") { sel.main = i; sel.back = sel.back.filter(function (x) { return x !== i; }); render(); return Promise.resolve(); }
            if (op === "back") {
                var k = sel.back.indexOf(i);
                if (k >= 0) sel.back.splice(k, 1);
                else if (sel.back.length >= 2) { st.msg = E.twoBack; st.msgErr = true; }
                else { sel.back.push(i); if (sel.main === i) sel.main = -1; }
                render(); return Promise.resolve();
            }
            if (op === "add") {
                if (l.indexOf(null) < 0) { st.msg = E.full; st.msgErr = true; render(); return Promise.resolve(); }
                st.plEdit = -1; render(); return Promise.resolve();
            }
            if (op === "edit") { st.plEdit = i; st.plDel = 0; render(); return Promise.resolve(); }
            if (op === "no") { st.plEdit = null; render(); return Promise.resolve(); }
            if (op === "del" && st.plDel !== i + 1) { st.plDel = i + 1; render(); return Promise.resolve(); }
            if (op === "del") {
                st.plDel = 0;
                var drop = function () {
                    l[i] = null;
                    if (sel.main === i) sel.main = -1;
                    sel.back = sel.back.filter(function (x) { return x !== i; });
                };
                if (st.plSeed) { drop(); render(); return Promise.resolve(); }
                return act(writes([plCmd("del-" + (i + 1))]).then(drop), E.listDel);
            }
            if (op === "ok") {
                var to = st.plEdit >= 0 ? st.plEdit : l.indexOf(null), old = st.plEdit >= 0 ? l[st.plEdit] : null;
                var row = {url: val("shc-lu").trim(), worker: val("shc-lw").trim(), pass: val("shc-lk") || (old ? old.pass : "x")}; /* empty: the stored one, a new pool x */
                var pf = C.poolForm([row], [!!old]);
                if (!Array.isArray(pf)) { st.msg = fill(E.e[pf.e], {n: to + 1}); st.msgErr = true; render(); return Promise.resolve(); }
                if (/\s/.test(row.url + row.worker + row.pass)) { st.msg = fill(E.e.chars, {n: to + 1}); st.msgErr = true; render(); return Promise.resolve(); }
                var ent = {url: row.url, user: row.worker, pass: row.pass || "x"};
                var put = function () { l[to] = ent; st.plEdit = null; };
                if (st.plSeed) { put(); render(); return Promise.resolve(); }
                return act(writes([plCmd("set-" + (to + 1) + "-" + C.hexA(ent.url) + "-" + C.hexA(ent.user) + "-" + C.hexA(ent.pass))]).then(put), E.listSaved);
            }
            /* apply: the list first (when it was only on this page), then main + backups as pool1..3 */
            if (sel.main < 0 || !l[sel.main]) { st.msg = E.needMain; st.msgErr = true; render(); return Promise.resolve(); }
            var pick = [sel.main].concat(sel.back.filter(function (x) { return l[x]; }).sort(function (a, b) { return a - b; }));
            var list = pick.map(function (x, k) { return {slot: k + 1, url: l[x].url, worker: l[x].user, pass: l[x].pass}; });
            /* 0.9.0: the percents; when the pools are those the Nano has, nothing needs a restart */
            var sc = null, d0 = st.raw.dash || {}, rows0 = st.s && st.s.poolRows || [];
            if (sm.on) {
                var c0 = C.splitCmd(pick.map(function (x) { return {url: l[x].url, user: l[x].user, pct: +sm.pct[x] || 0}; }));
                if (c0.e) { st.msg = E.splitE[c0.e]; st.msgErr = true; render(); return Promise.resolve(); }
                sc = c0.cmd;
            } else if (st.s && st.s.split && st.s.split.state !== "off") sc = "off";
            var sameP = !st.plSeed && rows0.every(function (q, k) {
                var p = list[k];
                return p ? q.url === p.url && q.worker === p.worker && String(d0["passwd" + (k + 1)] || "") === String(p.pass || "") : !q.url;
            });
            var spw = sc ? [{url: "/api/v1/solarhash", body: {command: "sh-split", parameter: sc}}] : [];
            if (sameP && sc) return act(writes(spw).then(function () { st.poolSaved = false; }), E.savedNow);
            var seed = st.plSeed ? l.map(function (p, k) { return p ? plCmd("set-" + (k + 1) + "-" + C.hexA(p.url) + "-" + C.hexA(p.user) + "-" + C.hexA(p.pass)) : null; }).filter(Boolean) : [];
            st.poolSaved = false;
            return act(writes(seed).then(function () {
                st.plSeed = false;
                return fetchT("/api/v1/pools", {method: "POST", cache: "no-store", headers: {"Content-Type": "application/x-www-form-urlencoded"},
                    body: C.poolBody(list)}, 15000);
            }).then(function (resp) {
                if (resp.status === 401 || resp.status === 403) throw {login: true};
                if (!resp.ok) throw {message: E.e.server};
                return writes(spw);
            }).then(function () {
                st.poolSaved = true;
            }), E.saved);
        }
        K.plState = plState;
        function profAct(op, n, nth) {
            var t = T(), E = t.ci, pp = st.s && st.s.prof, rk = C.runSet(st.s || {}), tab = profTab(), here = tab === rk;
            var set = pp ? pp.sets[tab] : null, p = set && n ? set.slots[n - 1] : null;
            /* ADR-0046: a command for another mode names it ("slot-l-use-3"); the running one does not */
            var pre = "slot-" + (here ? "" : C.SET_LETTERS[tab] + "-"), mn = E.mn[tab];
            st.msg = "";
            if (op === "ren") { st.renSlot = n; st.dropSure = 0; render(); return Promise.resolve(); }
            if (op === "tren") { st.renSlot = "t" + n + "-" + nth; st.dropSure = 0; render(); return Promise.resolve(); }
            if (op === "renno") { st.renSlot = 0; render(); return Promise.resolve(); }
            if (op === "drop" && st.dropSure !== n) { st.dropSure = n; st.renSlot = 0; render(); return Promise.resolve(); }
            if (op === "tdrop" && st.dropSure !== "t" + n + "-" + nth) { st.dropSure = "t" + n + "-" + nth; st.renSlot = 0; render(); return Promise.resolve(); }
            st.dropSure = 0;
            function bad() { st.msg = E.nameErr; st.msgErr = true; render(); return Promise.resolve(); }
            /* krok 76: the long name beside the profile (core_miner's file); none = deleted */
            function pname(k, place, nmo) {
                var key = C.SET_LETTERS[k] + place;
                return write("/api/v1/solarhash", {command: "sh-pname", parameter: nmo && nmo.long ? "set-" + key + "-" + nmo.long : "del-" + key});
            }
            function auto() {
                manualClear(); st.chipMode = "auto"; st.chipSent = null; st.chipWant = null; st.voltWant = null; st.voltSent = null; st.nameForm = null;
            }
            if (op === "renok") {
                var rn = C.profName(val("shc-rn"));
                if (rn.err) return bad();
                st.renSlot = 0;
                return act(write("/api/v1/solarhash", tune(pre + "name-" + n + "-" + rn.hex).body)
                    .then(function () { return pname(tab, n, rn); }), fill(E.pRenamed, {n: n}));
            }
            if (op === "trenok") { /* only the long name; empty: "Laděný" again */
                var tn = C.profName(val("shc-rn"));
                if (tn.err) return bad();
                st.renSlot = 0;
                return act(pname(tab, n + "t" + nth, tn), E.tunRenamed);
            }
            if (op === "drop") return act(write("/api/v1/solarhash", tune(pre + "drop-" + n).body)
                .then(function () { return pname(tab, n, null); }).then(function () { return pname(tab, n + "t", null); }), fill(E.pDropped, {n: n}));
            if (op === "factory")
                return act(write("/api/v1/solarhash", tune(pre + "use-0").body).then(function () { if (here) { auto(); st.voltTarget = 0; cdStart(10000, "cdFactory", "cdFactoryDone"); } }),
                    fill(E.pFactoryDone, {m: mn}));
            if (op === "use")
                return act(write("/api/v1/solarhash", tune(pre + "use-" + n).body).then(function () {
                    if (!here) return;
                    auto(); st.voltTarget = p && p.v ? p.v : 0; cdStart(10000, "cdUse", "cdUsed", {n: n});
                }), fill(here ? E.pUsed : E.pUsedOther, {n: n, m: mn}));
            if (op === "ton" || op === "toff" || op === "tdrop")
                return (function () {
                    var u = C.tunedList(pp, tab, n).filter(function (x) { return x.i === nth; })[0], src = srcOn(st.raw.src), runs = here && set.active === n && !src, was = u && u.on, cur = tunOf(pp, tab, n);
                    return act(write("/api/v1/solarhash", tune("tuned-" + {ton: "on", toff: "off", tdrop: "drop"}[op] + "-" + C.SET_LETTERS[tab] + n + "-" + nth).body).then(function () {
                        return op === "tdrop" && st.s.pnames && st.s.pnames[C.SET_LETTERS[tab] + n + "t" + nth] ? pname(tab, n + "t" + nth, null) : null;
                    }).then(function () {
                        if (!runs || op !== "ton" && !was) return; /* only what runs changes */
                        auto();
                        if (u) swStart(n, op === "ton", p, u, cur && cur.on ? cur : null, tunNo(pp, tab, n, u));
                    }), op === "tdrop" ? fill(E.tunSet, {n: n, i: tunNo(pp, tab, n, u), s: was && runs ? E.tunS[2] : E.tunS[3]}) :
                        src && set.active === n ? fill(E.tunLater, {p: fill(E.swP[op === "ton" ? 1 : 0], {n: n, i: tunNo(pp, tab, n, u)})}) : fill(E.tunSaved2, {n: n}));
                })();
            if (op === "tsave") /* the wanted MHz first, then what runs becomes the tuned one (tuned-keep) */
                return act((st.chipWant ? applyManual() : Promise.resolve()).then(function () {
                    return write("/api/v1/solarhash", tune("tuned-keep").body);
                }).then(function () { auto(); st.profTab = -1; }), fill(E.tunSaved, {n: n}));
            if (op === "edit") {
                if (!here || !p) return Promise.resolve();
                var from = pp.toff[n] || p.off, tl = tunOf(pp, tab, n), v = tl && tl.on && tl.mv || p.v; /* 0.8.48: the edit runs with the tuned chips, 0.8.50: and their rail */
                return act(write("/api/v1/solarhash", tune("slot-edit-" + n).body).then(function () {
                    st.chipMode = "manual"; st.chipSent = from.slice(); st.chipWant = from.slice();
                    st.voltSent = v || null; st.voltWant = v || null; st.voltTarget = v || 0; st.nameForm = profName(p, n, tab);
                    manualSet(from.slice());
                }), fill(E.pEdited, {n: n}));
            }
            if (op === "cancel") {
                /* 0.8.15 (Libor 19. 12.: "zrušil jsem úpravu a režim se přepnul"): back to the mode's
                 * own profile at once (the firmware follows the edit with no factory in between);
                 * factory only when the mode has none */
                var ca = pp && rk >= 0 && pp.sets[rk] ? pp.sets[rk].active : 0, cp = ca ? pp.sets[rk].slots[ca - 1] : null;
                return act(write("/api/v1/solarhash", tune(ca ? "slot-use-" + ca : "off").body).then(function () {
                    manualClear(); st.chipMode = "auto"; st.chipSent = null; st.chipWant = null; st.voltWant = null; st.voltSent = null;
                    st.voltTarget = cp && cp.v ? cp.v : 0; st.nameForm = null;
                    if (ca) cdStart(3000, "cdUse", "cdUsed", {n: ca});
                    else cdStart(BOOST_DELAY_MS, "cdProf", "cdProfDone", {m: E.mn[rk >= 0 ? rk : 3]});
                }), ca ? t.ci.discarded : fill(E.pCancel, {m: E.mn[rk >= 0 ? rk : 3]}));
            }
            /* save: the wanted settings first (Apply), then exactly what runs into a place of the running mode */
            if (!pp || rk < 0) return Promise.resolve();
            var rs = pp.sets[rk], to = op === "save" ? n : rs.slots.indexOf(null) + 1, nm = C.profName(val("shc-pn"));
            st.nameForm = val("shc-pn");
            if (nm.err) return bad();
            if (!to) { st.msg = E.full; st.msgErr = true; render(); return Promise.resolve(); }
            return act((st.chipWant ? applyManual() : Promise.resolve()).then(function () {
                return write("/api/v1/solarhash", tune("slot-store-" + to + "-t-" + nm.hex).body);
            }).then(function () { return pname(rk, to, nm); }).then(function () { return op === "save" ? pname(rk, to + "t", null) : null; }).then(function () { auto(); st.profTab = -1; }), fill(E.pSaved, {n: to, m: E.mn[rk]}));
        }
        K.act = function (id) {
            st.msgSig = /^sg-/.test(id); /* krok 245: where the answer is written */
            var t = T(), sh = "/api/v1/solarhash", s = st.s;
            if (id === "logout") sset("sh_last", "");
            if (id === "logout")
                return fetchT("/api/v1/session", {method: "DELETE"}, 8000).catch(function () { return null; })
                    .then(function () { if (win.location) win.location.href = "/login.html"; });
            if (id === "lang-cs" || id === "lang-en") {
                st.lang = id.slice(5); sset("sh_lang", st.lang); render();
                if (st.power && st.power.refresh) st.power.refresh(); /* the widget redraws in the new language */
                return Promise.resolve();
            }
            if (id === "chips-manual" && isLocked()) { /* ADR-0054: say why, and show where to unlock */
                st.msg = t.ci.paidOnly; st.msgErr = false; render();
                var lp = doc.getElementById && doc.getElementById("shc-ct");
                if (lp && lp.scrollIntoView) lp.scrollIntoView({behavior: "smooth", block: "start"});
                return Promise.resolve();
            }
            if (id === "src-again") { /* ADR-0056: forget the result and test again, on the second click */
                if (!st.srcSure) { st.srcSure = 1; st.msg = ""; render(); return Promise.resolve(); }
                st.srcSure = 0;
                return act(write(sh, tune("src-test").body));
            }
            st.srcSure = 0;
            var dy = /^dy-(1|7|30|all|more)$/.exec(id);
            if (dy && st.dy) {
                if (dy[1] === "all") return K.diaryAll();
                if (dy[1] === "more") { st.dy.show += 50; render(); return Promise.resolve(); }
                st.dy.show = 25; st.dy.days = +dy[1]; render();
                return K.diaryLoad(+dy[1]);
            }
            var cr = /^crash(get)?-(\d+)$/.exec(id);
            if (cr && st.bb) {
                if (cr[1]) saveText("SolarHash-cerna-skrinka-" + cr[2] + ".csv", (st.bb.rec[cr[2]] || {}).text || "");
                else { st.bb.open = st.bb.open === cr[2] ? "" : cr[2]; render(); }
                return Promise.resolve();
            }
            if (id === "mail-to" || id === "mail-sub")
                return copyText(id === "mail-to" ? SUPPORT_MAIL : C.mailSubject(st.s && st.s.nanoId), function () { st.mailCopied = id.slice(5); render(); });
            st.mailCopied = "";
            if (/^lim-(up|down|save|no)$/.test(id)) { /* ADR-0084 */
                var lnow = st.s && st.s.prof && st.s.prof.lim, lw = C.limOk(st.limWant) ? st.limWant : lnow;
                st.msg = "";
                if (!C.limOk(lnow)) return Promise.resolve();
                if (id === "lim-save") return act(write(sh, tune("limit-" + lw).body).then(function () { st.limWant = null; }), fill(t.zd.su.limSaved, {w: lw}));
                lw += id === "lim-up" ? C.LIM_STEP : id === "lim-down" ? -C.LIM_STEP : 0;
                st.limWant = id === "lim-no" || !C.limOk(lw) ? null : lw;
                render(); return Promise.resolve();
            }
            if (id === "supply-no") { st.supSure = 0; render(); return Promise.resolve(); }
            if (id === "supply-strong" || id === "supply-orig") { /* ADR-0070: over 140 W on the second click only */
                if (id === "supply-strong" && !st.supSure) { st.supSure = 1; st.msg = ""; render(); return Promise.resolve(); }
                st.supSure = 0;
                return act(write(sh, tune(id).body), id === "supply-strong" ? t.zd.su.setStrong : t.zd.su.setOrig);
            }
            st.supSure = 0;
            if (id === "chips-auto" || id === "chips-manual") { st.chipMode = id.slice(6); st.msg = ""; render(); return Promise.resolve(); }
            var m = /^chip-(\d+)-(-?\d+)$/.exec(id);
            if (m && st.chipWant) {
                var i = +m[1];
                st.chipWant[i] = Math.max(-100, Math.min(100, st.chipWant[i] + (+m[2])));
                st.msg = ""; render(); return Promise.resolve();
            }
            if (id === "chips-discard") { /* krok 77: back to the stored profile now, no waiting for the limit */
                var dpp = s && s.prof, drk = C.runSet(s || {}), dn = dpp && drk >= 0 && dpp.sets[drk] ? dpp.sets[drk].active : 0;
                var dp = dn ? dpp.sets[drk].slots[dn - 1] : null;
                return act(write(sh, tune(dn ? "slot-use-" + dn : "off").body).then(function () {
                    manualClear(); st.chipMode = "auto"; st.chipSent = null; st.chipWant = null; st.voltWant = null; st.voltSent = null;
                    st.voltTarget = dp && dp.v ? dp.v : 0; st.nameForm = null;
                    if (dn) cdStart(10000, "cdUse", "cdUsed", {n: dn}); else cdStart(10000, "cdFactory", "cdFactoryDone");
                }), t.ci.discarded);
            }
            if (id === "chips-reset" && st.chipWant) { st.chipWant = st.chipWant.map(function () { return 0; }); render(); return Promise.resolve(); }
            /* 0.8.5 (ADR-0034): rail voltage in 26 mV steps, all chips ±2 MHz, profiles */
            var mv = /^volt-(-?26)$/.exec(id);
            if (mv && s) {
                var v0 = st.voltWant !== null ? st.voltWant : s.rail;
                if (v0) st.voltWant = Math.max(3200, Math.min(4000, v0 + (+mv[1])));
                st.msg = ""; render(); return Promise.resolve();
            }
            var ma = /^chips-all-(-?2)$/.exec(id);
            if (ma && st.chipWant) {
                st.chipWant = st.chipWant.map(function (o) { return Math.max(-100, Math.min(100, o + (+ma[1]))); });
                st.msg = ""; render(); return Promise.resolve();
            }
            if (id === "chips-apply" && st.chipWant)
                return act(applyManual(), t.ci.sent);
            var mp = /^prof-(use|edit|ren|renok|renno|drop|save|ton|toff|tdrop|tren|trenok|tsave)-([1-5])(?:-([1-5]))?$/.exec(id);
            if (id === "prof-new" || id === "prof-cancel" || id === "prof-factory" || mp) return profAct(mp ? mp[1] : id.slice(5), mp ? +mp[2] : 0, mp && +mp[3] || 0);
            var at = /^auto-(ton|toff|tdrop|keep)-([1-5])$/.exec(id); /* ADR-0082 */
            if (at) return autoAct(at[1], +at[2]);
            var au = /^auto-use-(\d+-\d+(?:-\d+)?)$/.exec(id); /* ADR-0046: an automatic profile = Použít */
            if (au)
                return act(write(sh, tune("use-" + au[1]).body).then(function () {
                    manualClear(); st.chipMode = "auto"; st.chipSent = null; st.chipWant = null; st.voltWant = null; st.voltSent = null; st.nameForm = null;
                    if (st.ct && st.ct.again) st.ct.again();
                }), t.ci.autoStarted);
            var pt = /^ptab-([0-3])$/.exec(id); /* ADR-0046 */
            if (pt) { st.profTab = +pt[1]; st.renSlot = 0; st.dropSure = 0; st.msg = ""; render(); return Promise.resolve(); }
            if (id === "chips-extend" && st.manualAt) /* sh-tune ping restarts the firmware's 15 min */
                return act(write(sh, {command: "sh-tune", parameter: "ping"}).then(function () { manualSet(st.chipSent.slice()); }), t.ci.extended);
            if (id === "fan-use" && s && s.fan) { /* krok 78: the running mode's fan now (RAM) */
                var ft = +val("shc-ft") || 0, fd = +val("shc-fd") || 0, rku = C.runSet(s);
                var fcur = fanNow(s, rku);
                st.fanForm = {target: ft, fixed: fd};
                return act(write(sh, {command: "sh-fan", parameter: "use-" + (fd || "auto") + "-" + (ft || "def")})
                    .then(function () { return ft !== fcur.target || fd !== fcur.fixed ? fanChanged() : null; }), /* krok 246 */
                    fill(t.te.useDone, {m: rku >= 0 ? t.ci.mn[rku] : "–"}));
            }
            if (id === "fan-save" && s && s.fan) {
                var want2 = {target: [s.fan.target[0], s.fan.target[1], +val("shc-ft") || 0], fixed: +val("shc-fd") || 0, night: null};
                st.fanForm = {target: want2.target[2], fixed: want2.fixed};
                var fc = SH.fanCommands(s.fan, want2);
                return act(writes(fc.map(function (p) { return {url: sh, body: {command: "sh-fan", parameter: p}}; })));
            }
            /* krok 242 (ADR-0103) */
            if (id !== "sg-del" && st.sigSure) st.sigSure = 0;
            if (id === "sg-copy") return copyText(C.SIG_SAY, function () { st.sigCopied = 1; render(); });
            if (id === "sg-edit" || id === "sg-back") { st.sigEdit = id === "sg-edit"; st.msg = ""; st.forget = true; render(); return Promise.resolve(); }
            if (id === "sg-pick") { st.sigPick = !st.sigPick; st.msg = ""; render(); return Promise.resolve(); }
            if (id === "sg-del") {
                if (!st.sigSure) { st.sigSure = 1; render(); return Promise.resolve(); }
                st.sigSure = 0;
                return act(write(sh, {command: "sh-signal", parameter: "del"}));
            }
            if (id === "sg-save") {
                var G0 = T().sg, has = st.s && st.s.signal && st.s.signal.to, raw = val("shc-gk"), rawTo = val("shc-gt");
                var gk = C.sigKey(raw), gt = C.sigTo(rawTo) || (rawTo.trim() ? "" : C.sigToIn(raw)), why = "";
                if (!gk && (raw.trim() || !has)) why = G0.badKey;
                else if (!gt && (rawTo.trim() || !has)) why = G0.badTo;
                if (why) { st.msg = why; st.msgErr = true; render(); return Promise.resolve(); }
                return act(write(sh, {command: "sh-signal", parameter: "set-" + (st.lang === "en" ? "en" : "cs") + "-" + C.hexUtf8(gt) + "-" + C.hexUtf8(gk) + "-" + C.hexUtf8(C.sigName(val("shc-gn")))}))
                    .then(function () { if (!st.msgErr) { st.sigEdit = false; st.sigPick = true; sigWait(); render(); } });
            }
            var sgm = /^sg-(on|off|test|(?:end|heat|stop|chips|pool|guard|boot|block|err)-(?:on|off))$/.exec(id);
            if (sgm) return act(write(sh, {command: "sh-signal", parameter: sgm[1]})).then(function () { if (id === "sg-test" && !st.msgErr) { sigWait(); render(); } });
            if (id === "health-clear") {
                if (!st.healthSure) { st.healthSure = 1; render(); return Promise.resolve(); }
                st.healthSure = 0;
                return act(write(sh, {command: "sh-health", parameter: "clear"}));
            }
            if (id === "usb-reset") return act(write(sh, {command: "sh-wifi", parameter: "usb-reset"}));
            /* 0.8.9: the pool list */
            var mpl = /^pl-(main|back|edit|del)-([0-7])$/.exec(id);
            if (mpl || /^pl-(one|split|add|ok|no|apply)$/.test(id)) return plAct(mpl ? mpl[1] : id.slice(3), mpl ? +mpl[2] : -1);
            if (id === "up-send") {
                var file = st.upFile;
                if (!file) { st.msg = t.up.noFile; st.msgErr = true; render(); return Promise.resolve(); }
                if (!/\.aup$/i.test(file.name)) { st.msg = t.up.badFile; st.msgErr = true; render(); return Promise.resolve(); }
                if (!st.upSure) { st.upSure = 1; st.msg = ""; render(); return Promise.resolve(); }
                st.upSure = 0;
                return upload(file);
            }
            if (id === "ack") {
                var al = C.alerts(s, t, +nowF() / 1000);
                st.acked = al.warn.map(function (x) { return x.key; }); st.ackedC = al.caut.map(function (x) { return x.key; });
                sset("sh_ack_w", JSON.stringify(st.acked)); sset("sh_ack_c", JSON.stringify(st.ackedC));
                st.ackDone = true; render();
                /* ADR-0047: the Nano's light goes dark too (its own keys, kept in core_miner) */
                if (!s || !s.light) return Promise.resolve();
                return writes([{url: sh, body: {command: "sh-light", parameter: "ack-w"}}, {url: sh, body: {command: "sh-light", parameter: "ack-c"}}])
                    .then(function () { return K.refresh(true); }, function () { /* the page's acknowledgement stands */ });
            }
            if (id === "sl-sched") { /* krok 75 */
                var lf = /^(\d\d):(\d\d)$/.exec(val("shc-lf")), lt = /^(\d\d):(\d\d)$/.exec(val("shc-lt"));
                if (!lf || !lt || lf[0] === lt[0] || +lf[1] > 23 || +lt[1] > 23 || +lf[2] > 59 || +lt[2] > 59) {
                    st.msg = t.sv.schBad; st.msgErr = true; render(); return Promise.resolve();
                }
                return act(write(sh, {command: "sh-light", parameter: "sched-" + lf[1] + lf[2] + "-" + lt[1] + lt[2]}));
            }
            if (id === "sl-nosched" || id === "sl-exc-on" || id === "sl-exc-off")
                return act(write(sh, {command: "sh-light", parameter: id === "sl-nosched" ? "sched-off" : id.slice(3)}));
            if (id === "wn-keep" || id === "wn-back") /* krok 92 */
                return act(write(sh, {command: "sh-wnet", parameter: id.slice(3)}));
            if (id === "wn-join") {
                var N = T().wn, ws = val("shc-ws"), wp = val("shc-wp"), sh2 = C.hexUtf8(ws);
                if (!sh2.length || sh2.length > 64) { st.msg = N.badSsid; st.msgErr = true; render(); return Promise.resolve(); }
                if (wp && (wp.length < 8 || wp.length > 63 || !/^[\x20-\x7e]+$/.test(wp))) { st.msg = N.badPass; st.msgErr = true; render(); return Promise.resolve(); }
                var par = "join-" + sh2 + "-" + C.hexUtf8(wp);
                var pe = doc.getElementById && doc.getElementById("shc-wp"); if (pe) pe.value = "";
                return act(write(sh, {command: "sh-wnet", parameter: par}), N.sent);
            }
            var som = /^so-(on|off|tone|bell|test-[a-z]+|[a-z]+-(?:on|off))$/.exec(id); /* krok 91, 100, 106 */
            if (id === "act-self") return st.actv && /^(scan|send)$/.test(st.actv.phase) ? null : actvWrite(true).then(function () { return K.refresh(true); });
            if (id === "app-on" || id === "app-off") return act(write(sh, {command: "sh-app", parameter: id.slice(4)}));
            if (som) return act(write(sh, {command: "sh-sound", parameter: som[1]}));
            if (id === "sl-on" || id === "sl-off") /* ADR-0047 */
                return act(write(sh, {command: "sh-light", parameter: id === "sl-on" ? "on" : "off"}));
            if (id === "led-day" || id === "led-dark")
                return act(write("/api/v1/led", {command: "ledmode", parameter: id === "led-dark" ? "1" : "0"}));
            var col = /^col-([0-9a-f]{6})$/.exec(id);
            if (col && st.ledForm) { st.ledForm.color = "#" + col[1]; render(); return Promise.resolve(); }
            if (id === "led-save" && st.ledForm) {
                var picked = val("shc-col");
                if (/^#[0-9a-f]{6}$/i.test(picked)) st.ledForm.color = picked;
                st.ledForm.effect = +val("shc-le"); st.ledForm.bright = +val("shc-lb") || 100;
                var arg = P.ledArg(st.ledForm.effect, st.ledForm.bright, s && s.led ? s.led.temper : 0, st.ledForm.color);
                if (!arg) return Promise.resolve();
                return act(write("/api/v1/led", {command: "ledset", parameter: arg}));
            }
            var lp = /^lamp-(\d+)$/.exec(id);
            if (lp) return act(write("/api/v1/led", {command: "nightlamp", parameter: +lp[1] > 0 ? "1-" + lp[1] : "0-0"}));
            if (id === "reapply") { /* after three times 105 degC */
                var rrk = C.runSet(s || {}), ract = s && s.prof && rrk >= 0 && s.prof.sets[rrk] ? s.prof.sets[rrk].active : 0;
                return act(write(sh, tune(rrk === 3 || !ract ? "boost-on" : "slot-use-" + ract).body), t.al.reapplied);
            }
            if (id === "reboot") {
                if (!st.rebootSure) { st.rebootSure = 1; render(); return Promise.resolve(); }
                st.rebootSure = 0;
                return act(write("/api/v1/system/reboot", null, 0, "POST", true));
            }
            if (id === "pw-first") {
                var n1 = val("shc-p1"), nb = n1 === C.FACTORY_PASS ? t.fp.same : C.passwordCheck(C.FACTORY_PASS, n1, val("shc-p2"), t);
                if (nb) { st.msg = nb; st.msgErr = true; render(); return Promise.resolve(); }
                st.busy = true; st.msg = ""; render();
                return write("/api/v1/password", {command: "password", parameter: C.FACTORY_PASS + "," + n1}, 0, "POST", true).then(function () {
                    /* the old login ends with the old password */
                    st.busy = false;
                    if (win.location) win.location.href = "/login.html";
                }, function (e) {
                    st.busy = false; st.msg = e && e.login ? t.login : t.sy.pwBad; st.msgErr = true; if (e && e.login) st.login = true;
                    render();
                });
            }
            if (id === "pw") {
                var p0 = val("shc-p0"), p1 = val("shc-p1"), p2 = val("shc-p2"), bad = C.passwordCheck(p0, p1, p2, t);
                if (bad) { st.msg = bad; st.msgErr = true; render(); return Promise.resolve(); }
                return act(write("/api/v1/password", {command: "password", parameter: p0 + "," + p1}).catch(function (e) {
                    throw {message: t.sy.pwBad, login: e && e.login};
                }), t.sy.pwOk);
            }
            return Promise.resolve();
        };
        /* 0.8.4: the firmware upload, with progress (XMLHttpRequest: fetch has no upload progress) */
        function upload(file) {
            var t = T(), XHR = opt.xhr || root.XMLHttpRequest, FD = opt.formData || root.FormData;
            return new Promise(function (done) {
                var x = new XHR(), form = new FD();
                form.append("file", file, file.name);
                st.up = {phase: "send", p: 0, from: st.s && st.s.ver};
                st.msg = ""; render();
                x.open("POST", "/api/v1/upgrade", true);
                x.timeout = 0;
                if (x.upload) {
                    x.upload.onprogress = function (e) {
                        if (!e.lengthComputable) return;
                        st.up.p = Math.floor(e.loaded * 100 / e.total);
                        var cd = doc.getElementById && doc.getElementById("shc-cd");
                        if (cd) cd.innerHTML = upLine(); else render();
                    };
                    x.upload.onload = function () { st.up = {phase: "write", from: st.up.from}; render(); };
                }
                x.onload = function () {
                    var msg = "", res;
                    try { var j = JSON.parse(x.responseText); msg = j && j.STATUS && j.STATUS[0] && j.STATUS[0].Msg || ""; } catch (e) { msg = ""; }
                    res = C.upResult(msg);
                    if (x.status === 401) { st.up = null; st.login = true; st.msg = t.login; st.msgErr = true; }
                    else if (x.status < 200 || x.status >= 300 || res && !res.ok) {
                        st.up = null; st.msgErr = true;
                        st.msg = fill(t.up.failed, {r: res && t.up.why[res.code] ? t.up.why[res.code] : msg || ("HTTP " + x.status)});
                    } else if (x.status === 202 || !res) {
                        st.up = {phase: "restart", at: +nowF(), from: st.up && st.up.from}; st.msg = t.up.notReported; st.msgErr = true;
                    } else {
                        st.up = {phase: "restart", at: +nowF(), from: st.up && st.up.from}; st.msg = t.up.ok; st.msgErr = false;
                    }
                    render(); done();
                };
                x.onerror = function () { st.up = null; st.msg = t.up.lost; st.msgErr = true; render(); done(); };
                x.send(form);
            });
        }
        K.upload = upload;
        /* ADR-0085: an .aup as it is, a .zip searched for it; a later choice wins over one still being read */
        K.upPick = function (f) {
            var E = T().up, turn = st.upTurn = (st.upTurn || 0) + 1;
            st.upSure = 0; st.msg = ""; st.upFrom = ""; st.upZip = 0; st.upFile = f;
            if (!f || !/\.zip$/i.test(f.name)) { render(); return Promise.resolve(); }
            st.upFile = null; st.upFrom = f.name; st.upZip = 1; render();
            return C.zipAup(f).then(function (a) { if (turn === st.upTurn) st.upFile = a; }, function (e) {
                if (turn === st.upTurn) { st.upFrom = ""; st.msg = {no: E.zipNo, many: E.zipMany}[e] || E.zipBad; st.msgErr = true; }
            }).then(function () { if (turn === st.upTurn) { st.upZip = 0; render(); } });
        };
        el.addEventListener("change", function (ev) {
            var tg = ev.target;
            if (tg && tg.id === "shc-act" && tg.files && tg.files[0]) K.actFile(tg.files[0]);
            if (tg && tg.id === "shc-up") K.upPick(tg.files && tg.files[0] || null);
            if (tg && /^shc-pc-\d$/.test(tg.id || "")) { plRead(); render(); } /* 0.9.0: the sum of the percents */
        });
        el.addEventListener("click", function (ev) {
            var b = ev.target && ev.target.closest ? ev.target.closest("[data-a]") : null;
            if (!b || b.disabled) return;
            ev.preventDefault && ev.preventDefault();
            K.act(b.getAttribute("data-a"));
        });
        return K;
    };

    if (typeof module !== "undefined" && module.exports) module.exports = C;
    else root.SHCockpit = C;
})(typeof window !== "undefined" ? window : this);
