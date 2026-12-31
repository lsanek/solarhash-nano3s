// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware for the Avalon Nano 3S – power switch (0.6.0/0.6.1, ADR-0013).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Panel Výkon na stránce čipů: Low/Mid/High/Boost/Pohotovost, noční výkon, Světlo, Boost
 *     s odpočtem a stav hlídače čipů.
 *
 * The power panel of the chip page (sh-chips.html; 0.7.2, Libor 3. 12.: only there, no longer
 * on the main page): Low / Mid / High / Boost / Standby and the night power (Low or Mid at night).
 *
 * Data: GET  /api/v1/estats?parameter=all       (WORKMODE, SoftOFF, rail voltage) every 15 s
 *       POST /api/v1/solarhash {"command":"sh-tune"}   (stored profile, BOOST[on|off]) every 60 s
 *       POST /api/v1/solarhash {"command":"sh-fan"}    (NMODE night power, NIGHT hours) every 60 s
 *       POST /api/v1/solarhash {"command":"sh-health"} (0.7.3 Nano health, ADR-0021) every 60 s;
 *       write sh-health clear (two clicks)
 * Writes: POST /api/v1/mode   {"command":"workmode","parameter":"0|1|2"}   (Canaan)
 *         POST /api/v1/system {"command":"softoff|softon","parameter":"now"} (Canaan)
 *         POST /api/v1/solarhash sh-tune boost-on|boost-off, sh-fan nightmode-off|<0|1>-<od>-<do>
 *         POST /api/v1/solarhash sh-tune autotest-start|autotest-new|autotest-stop|use-<MHz>-<mV>[-<fan>]
 * Boost table (0.7.0): POST /runlog body "sh-boost.json" (results of the firmware's autotest);
 * 0.7.1 (ADR-0016): the router serves it to the logged-in page (0.7.0: 401), countdown from
 * ETA[s], how the last job ended from LAST[..] and "why", warning per point for the user's fan
 * target and before the night power. Light panel (0.7.1, Libor 3. 12.): the Canaan LED settings
 * of the app – POST /api/v1/led ledmode | ledset | nightlamp (Canaan), state from estats
 * Sysinfo LED / LEDUser. The SDK stores the brightness but drives the LEDs with the colour only,
 * so the panel darkens the colour itself (ledArg / ledShown).
 * 0.7.2 (ADR-0017, Libor 4. 12.): the test searches the Boost itself (fan target, frequency,
 * voltage); the panel shows the one point it found with its fan target and "Použít", the chips
 * left out of the error limit with how to tune them by hand, the steps of the search under
 * "Podrobnosti", and while it runs what it does now with a countdown to the next 26 mV step
 * (STEP[..], WIN[..] of the sh-tune read; read every 15 s while a job runs). The hash chip
 * watchdog (ADR-0018, CHIPS[..] of the same read): a restart or "unplug the Nano" is said.
 * A write can stall 6-31 s inside the Nano (27. 11.): 35 s per request, a lost one is
 * repeated (all writes are idempotent). 0.7.3 (ADR-0020): reads are no longer logged, the logs
 * are in RAM; still once a minute.
 * 0.7.8 (ADR-0025, Libor 5. 12.): the power limit of the search is 140 W (ADR-0093; before 138, 148) ("cap" of the file,
 * lower after the adapter switched the Nano off: "cut"); a search that was cut (restart, power,
 * stop, night mode: "go" 1) goes on with "Pokračovat" (autotest-start) or starts over with
 * "Začít od nuly" (autotest-new, two clicks).
 * 0.7.9 (ADR-0026): Použít goes lower by 1 MHz steps (krok 231, at most 20) when the point takes more power than in
 * the search; the page says "teď Boost o N MHz níž".
 * 0.7.11 (ADR-0028): the power guard of the running Boost (LOW[..] of the sh-tune read) said in words.
 * 0.7.10 (ADR-0027, Libor 10. 12.): Použít shows its step (1/4 cool .. 4/4 check) and the time
 * left (PH, ETA, TRY of AUTO[use]); Použít at every measurement that passed; the long texts are
 * short points under "Jak Najít Boost a Použít fungují".
 */
(function (root) {
    "use strict";

    var TXT = {
        cs: {
            title: "Výkon",
            names: {low: "Úsporný", mid: "Střední", high: "Vysoký", boost: "Boost", standby: "Pohotovost"}, /* 0.8.2: Czech in Czech */
            subs: {low: "~63 W · tovární", mid: "~93 W · tovární", high: "~133 W · tovární",
                   boost: "váš profil", standby: "netěží, v síti"},
            now: "Teď: {s}", stopped: "těžba zastavená ochranou (kód {r})", unknown: "zjišťuji…",
            running: "běží {t}",
            boostWait: "Boost zapnutý – profil se použije asi 2 min po rozběhu těžby",
            boostRamp: "Boost se nasazuje – napětí po krocích 26 mV (asi do 1 min)",
            boostRetry: "Boost po zásahu pojistky příkonu čeká – vrátí se sám za {t}",
            boostStop: "Boost stojí: čip měl třikrát 105 °C – zapnete ho tlačítkem Boost",
            night: "Noční režim", nightOff: "vypnutý", nightOn: "{m}", from: "od", to: "do", save: "Uložit",
            nightHint: "V těchto hodinách Nano samo přepne na zvolený režim, potom vrátí režim nastavený předtím. Nezávisí na ventilátoru.",
            nightNow: "noční výkon: {m} do {t}:00, pak zpět",
            profile: "Boost = uložený profil {f} MHz / {v} mV (nad 133 W).",
            profileFac: "Boost = uložený profil: tovární frekvence, {v} mV (nad 133 W).",
            noProfile: "Boost: v Nanu není uložený profil.",
            hint: "Úsporný, Střední a Vysoký jsou tovární režimy (~63 / 93 / 133 W). Boost je váš uložený profil nad 133 W. Pohotovost: Nano netěží, ale zůstane v síti a čeká na příkaz. První přepnutí do režimu, který Nano ještě nezná, spustí kalibraci Canaanu (až asi hodinu).",
            sending: "posílám do Nana… (Nano někdy odpoví až po 30 s)", done: "Nano přijalo – přepíná",
            err: "Nano příkaz nepřijalo", login: "nejste přihlášeni",
            testing: "Vysoký – probíhá hledání Boostu", applying: "Vysoký – nastavuji Boost",
            noPdTip: "Zdroj bez PD tohle zkouškou neprošel – podrobnosti na stránce Zdroj.",
            lic: {title: "Placený režim", ok: "Placený režim je odemčený. Děkujeme.", id: "Kód tohoto Nana (uveďte ho při reklamaci): {id}",
                text: "Placená verze se odemkne příspěvkem od 5 000 sats. Kolik přidáte navíc, je dobrovolné a jde to na další vylepšování firmwaru. Děkujeme.",
                what: "Odemkne ruční ladění, vlastní profily a automatické ladění čipů. Tovární režimy a automatický Boost do 140 W jsou zdarma.",
                amount: "Částka (sats)", pay: "Zaplatit přes Lightning", low: "Nejméně {n} sats.",
                asking: "Nano se spojuje se serverem…",
                scan: "Naskenujte QR kód Lightning peněženkou a zaplaťte {n} sats. Nano platbu ověří samo.",
                left: "Faktura platí ještě {t}.", copy: "Kopírovat fakturu", copied: "Zkopírováno",
                wallet: "Otevřít v peněžence", walletHint: "„Otevřít v peněžence“ funguje jen na zařízení s nainstalovanou Lightning peněženkou. Jinak QR kód naskenujte telefonem nebo fakturu zkopírujte.", cancel: "Zrušit",
                expired: "Faktura vypršela. Vytvořte novou.",
                eTime: "Nano ještě nemá nastavený čas. Zkuste to za minutu.",
                eAnswer: "Server odpověděl jinak, než má. Zkuste to později.",
                eServer: "solarhash.cz teď neodpovídá, placený režim nejde koupit ani obnovit. Nic neplaťte a zkuste to později.",
                eKey: "Tato verze firmwaru placený režim odemknout neumí ({e}). Nic neplaťte.",
                eNone: "K tomuto Nanu zatím žádná platba není.",
                temp: "Zaplaceno, děkujeme. Nano je odemčené ještě {t} a natrvalo se odemkne samo, jakmile odpoví solarhash.cz.",
                owed: "Zaplaceno, ale solarhash.cz zatím neposlal licenci a 24 hodin uplynulo. Nano se odemkne natrvalo samo, jakmile web odpoví. Neplaťte znovu.",
                retry: "Zkusit teď", restore: "Už jsem zaplatil – obnovit",
                eNet: "Nano se nedostalo na coinos.io ({e}). Zkontrolujte internet a zkuste to znovu."},
            chipRestart: "Hlídač čipů: {c} – těžba restartována (Pohotovost a zpět), pokus {n} ze 3.",
            lowRun: "Hlídání příkonu: Boost jede o {n} MHz níž ({f} MHz), aby nepřekročil mez příkonu. Když bude rezerva, vrátí se sám.",
            lowWait: "Pojistka příkonu vrátila Vysoký. Boost se vrátí sám za {t}, o {n} MHz níž ({f} MHz).",
            lowStop: "Boost stojí: nejteplejší čip měl třikrát 105 °C. Zapnete ho tlačítkem Boost.",
            chipGaveUp: "{c} ani po 3 restartech těžby. Odpojte Nano ze zásuvky na 10 s a zapojte znovu.",
            chipDead: "čip {c} nedával výsledky", chipShort: "Nano našlo méně než 12 čipů",
            hl: {
                title: "Zdraví Nana", ok: "dnes bez potíží", todayIs: "dnes: {l}",
                kinds: {start: "starty", unclean: "konec bez vypnutí (výpadek proudu, pád)", chip: "restarty čipů",
                        gave: "hlídač čipů to vzdal", wifi: "restarty Wi-Fi adaptéru", boot: "restart Nana kvůli Wi-Fi",
                        safety: "zásahy pojistky (příkon, teplota)"},
                today: "dnes", total: "celkem", last: "Poslední události", noTime: "čas neznámý (hodiny Nana ještě nebyly nastavené)",
                none: "Zatím žádná událost.", clear: "Vynulovat počty", sure: "Opravdu vynulovat? Klepněte znovu.",
                hint: "Nano si zapisuje každý start, konec bez vypnutí, restart čipů, restart Wi-Fi a zásah pojistky – jen když se to stane, ne průběžně, takže paměť Nana nezatěžuje. Podle toho se opravuje i po restartu: hlídač čipů restartuje těžbu nejvýš 12× za den; když ani to nepomůže, čeká, až Nano odpojíte ze zásuvky, nebo na Vynulovat. Vynulovat: všechny počty od nuly, hlídač čipů to zkusí znovu."
            },
            led: {
                title: "Světlo (LED)", day: "Den", dark: "Tma", dayHint: "světlo podle nastavení níže",
                darkHint: "LED zhasnuté, displej v nočním režimu",
                fx: ["Zhasnuto", "Svítí", "Bliká", "Dýchá", "Duha"], effect: "Efekt", color: "Barva", bright: "Jas",
                save: "Uložit světlo", lamp: "Lampička", lamp3: "na 3 min", lamp10: "na 10 min", lampOff: "zhasnout",
                hint: "Stejná nastavení jako v aplikaci Avalon. Nano je pamatuje i po restartu. Lampička jde jen v režimu Tma.",
                unknown: "stav světla zatím neznám"
            },
            ct: {
                title: "Ladění po čipech", tuning: "Teď: ladím čipy",
                intro: "Hledá nejvíc TH/s s chybami každého čipu pod 0,5 %. Čím víc chyb dovolíte, tím víc TH/s zůstane. Jde na to ve třech krocích: 1. čipy po jednom na {f} %, 2. všechny najednou k 0,5 %, 3. doladění po jednom. Čip, který má chyb málo, MHz ve druhém kroku dostane navíc (nejvýš 40 MHz). Ubírá nejdřív 4 MHz, a když chyby klesají, po 10 MHz (nejvýš 68 MHz). Po každé změně 4 min čeká a 2 min měří. Čip, který už Nano zná z dřívějška, první krok přeskočí. Když ubírání čipu nepomáhá, MHz mu vrátí. Při malé toleranci výkon o pár procent klesne; doladíte ho pak sami napětím nebo teplotou. Napětí ani uložený profil nemění, výsledek uloží jako „Laděný“ pod profil. Skončí samo: buď je hotovo, nebo se výsledek ve 2. a 3. kroku 30 minut nezlepšil a dál už by se jen točilo dokola. Uloží vždycky nejlepší naměřený stav, ne ten poslední. Zastavit ho můžete kdykoli, uloží se také. Trvá asi 3 až 6 hodin, Nano celou dobu těží.",
                log: {btn: "Stáhnout deník ladění", wait: "Stahuji deník ladění.", none: "Deník zatím není, čipy se ještě neladily.", ok: "Deník stažen: {n} měření.", fail: "Deník se nepodařilo stáhnout", file: "SolarHash-ladeni-cipu",
                    head: ["Čas", "Krok", "Čip", "Příkon W", "Čip {c} změna MHz", "Čip {c} chyby %", "Čip {c} °C", "Čip {c} mV", "Větev mV", "Výsledek"],
                    ph: {base: "výchozí měření", down: "jeden čip", all: "všechny čipy najednou", check: "závěrečné měření", volt: "napětí větve", move: "vyrovnání čipů", up: "přidání MHz"},
                    res: {ok: "změřeno", keep: "lepší, necháno", goal: "čip je pod cílem", flat: "ubírání nepomáhá", span: "čip je na mezi", cut: "zastavila pojistka", hot: "pojistka: horko", power: "pojistka: příkon", err: "pojistka: moc chyb, čip {c}", dead: "pojistka: neodpovídá čip {c}"}},
                start: "Ladit čipy", sure: "Opravdu? Ladění potrvá asi 3 až 6 hodin. Klepněte znovu.",
                kind: "Co má ladění dělat", kinds: {hold: "Stejný výkon, méně chyb", more: "Víc TH/s, vyšší příkon", least: "Nejméně chyb, nižší výkon"},
                holdIntro: "TH/s i příkon zůstanou, čipy se srovnají. Začne z toho, co právě běží. Napětí nemění. Čipům s více chybami MHz ubere a čipům s méně chybami přidá, dokud nemají všechny skoro stejnou chybovost (rozdíl do 0,2 %). Součet MHz se nemění. Průměr chyb přitom klesne jen málo. Po každé změně 4 min čeká a 2 min měří. Co nepomůže, ubere TH/s nebo zvedne příkon, hned vrátí. Nakonec výsledek změří. Uloží ho jako „Laděný“ pod profil, jen když je lepší než na začátku. Dřívější Laděné zůstanou, pod jedním profilem jich může být 5 (Boost z hledání má jen jeden). Jinak zůstane všechno, jak bylo. Zastavit ho můžete kdykoli, potvrzené zlepšení se uloží. Trvá asi půl hodiny, Nano celou dobu těží.",
                holdSure: "Opravdu? Ladění potrvá asi půl hodiny. Klepněte znovu.",
                moreIntro: "Přidá TH/s za cenu vyššího příkonu, na jedno spuštění nejvýš o tolik, kolik nahoře vyberete (teď {n} W). Začne z toho, co právě běží. Čipům přidá MHz, čipům s málo chybami víc. Když by chyb bylo v průměru přes 1,5 %, zvedne napětí o 26 mV a část MHz ubere, aby se do vybraných wattů vešlo. Co nepřinese víc TH/s, hned vrátí. Pak ladění skončí. Další watty přidá, až ho spustíte znovu. Při 1 W se často nic lepšího nenajde, rozdíl je malý. Nejvýš jde do 172 W, s originálním zdrojem do 140 W. Boost z hledání se silnějším zdrojem do 168 W. Po každé změně 4 min čeká a 2 min měří, nakonec změří výsledek. Uloží ho jako nový „Laděný“ pod profil, jen když je TH/s víc než na začátku. Dřívější Laděné zůstanou, takže se můžete vrátit; pod jedním profilem jich může být 5 (Boost z hledání má jen jeden). Zastavit ho můžete kdykoli. Trvá asi 20 až 35 minut, Nano celou dobu těží.",
                moreAdd: "Přidat nejvýš",
                moreSure: "Opravdu? Zvedne příkon nejvýš o {n} W, potrvá asi 20 až 60 minut. Klepněte znovu.",
                moreWait: "Přidáno {d} W, teď {w} W. Samo dál nepřidá. Další watty přidáte tak, že vyberete kolik a ladění spustíte znovu.", moreTop: "Přidáno {d} W, teď {w} W. Dál už to nejde, {t} W je nejvyšší mez.",
                same: "Vyrovnávám chybovost čipů, součet MHz i napětí zůstávají: {l}.", up: "Přidávám MHz: {l}.", upVolt: "Zvedám napětí: zkouším {v} mV, na začátku bylo {p} mV.",
                moreMv: "Napětí: na začátku {p} mV, teď {v} mV.", wlim: "Příkon smí jít nejvýš na {w} W.", atLim: "Už na začátku byl příkon skoro na mezi {w} W, víc TH/s se do ní nevejde.",
                atOrig: " Výš to jde jen se silnějším zdrojem, který potvrdíte na stránce Zdroj.",
                volt: "Krok 1 ze 2 – napětí. Zkouším {v} mV, profil má {p} mV.", move: "Krok 2 ze 2 – vyrovnávám chybovost čipů, součet MHz zůstává: {l}.", holdCheck: "Závěrečné měření výsledku.",
                holdErrs: "Chybovost čipů: před laděním {a} %, teď {b} %.", holdThs: "Výkon: před laděním {a} TH/s, teď {b} TH/s.", holdMv: "Napětí: v profilu {p} mV, teď {v} mV.",
                holdStop: "Ladění čipů zastaveno dřív, než něco přineslo. Všechno zůstalo jako předtím.",
                stop: "Zastavit ladění", need: "Ladí to, co právě běží (profil, Boost i tovární režim). Tovární režim se nejdřív uloží jako profil „Tovární“ na volné místo a ladění se uloží pod něj.", noprofile: "Ladění se nespustilo: rozdělané ruční ladění nejdřív uložte jako profil, nebo uvolněte jedno z 5 míst.", full: "Pod tímto profilem už je 5 Laděných. Než spustíte další ladění, některý smažte v seznamu profilů.",
                base: "Měřím výchozí chybovost.", stage: ["", "Etapa 1 ze 3 – po jednom na {f} %. ", "Etapa 2 ze 3 – všechny najednou k 0,5 %. ", "Etapa 3 ze 3 – doladění po jednom. "],
                down: "Čip {c}: teď ubírám {d} MHz, celkem {t} MHz.", one: "Ladím čip {c}.",
                stall: "Výsledek se nezlepšil už {a} z {b}. Když to tak zůstane, ladění samo skončí a uloží nejlepší naměřený stav.",
                last: ["", "Výsledek se {b} nezlepšil, další ladění by nepomohlo. Vracím nejlepší naměřený stav a naposledy ho měřím, pak ladění skončí.", "Poslední kroky byly horší. Vracím nejlepší naměřený stav a naposledy ho měřím, pak ladění skončí."],
                why: ["", "Skončilo samo, protože se výsledek {b} nezlepšil. Uložil se nejlepší naměřený stav.", "Uložil se nejlepší naměřený stav, poslední kroky byly horší.", "Nic lepšího se nenašlo, všechno zůstalo jako před laděním."],
                over: "Čipy, které zůstaly nad 0,5 %: {l}. Ubrat jim víc už nepomáhá, nebo jsou na mezi. Méně chyb přinese vyšší napětí, víc TH/s vyšší dovolené chyby.", all: "Teď měním najednou: {l}.", tol: "Kolik chyb čip smí mít", check: "Závěrečné měření všech čipů.",
                errs: "Chybovost čipů: před laděním {a} %, teď {b} %. Pod 0,5 % je {n} z 12 čipů.", watts: "Příkon: před laděním {a} W, po ladění {b} W.",
                row: "čip {c}: {a} → {b} %", res: ["", "", " – ubírání mu nepomáhá, MHz zůstaly", " – je na mezi 68 MHz", " – zastavila pojistka"],
                pause: "Čeká, až zase poběží profil (noční režim, pojistka, restart).",
                starting: "Spouštím ladění.",
                settle: "Ustálení po změně: běží {a} z {b}, zbývá {t}.", sample: "Měření chyb čipů: běží {a} z {b}, zbývá {t}.",
                next: "Další krok za {t}.", paused: "Pozastaveno už {a}.", night: "Noční režim: ladění bude pokračovat samo v {h}:00, za {t}.",
                total: "Celé ladění běží {a}.", left: "Zbývá asi {t}.", kept: "Potvrzených změn: {n}.", done: "Ladění čipů hotové.", stopped: "Ladění čipů zastaveno, potvrzené změny zůstaly.",
                tunedOn: "„Laděný“ pod tímto profilem: zapnutý.", tunedOff: "„Laděný“ pod tímto profilem: vypnutý, běží profil tak, jak byl uložen.",
                on: "Zapnout laděný", off: "Vypnout laděný", drop: "Vrátit vše", dropSure: "Opravdu smazat laděné posuny? Klepněte znovu.",
                chip: "čip {c}: {o} MHz"
            },
            lc: {
                title: "Křivky čipů – co se Nano naučilo", none: "Zatím žádná data. Nano se učí samo při těžbě, první body budou asi za 6 minut.",
                avg: "Průměr teď", under: "Pod 0,5 %", worst: "Nejhorší čip", count: "Měření", of: "{n} z 12", chip: "Čip {c}",
                rail: "Napětí větve", now: "teď", goal: "cíl 0,5 %", y: "chybovost", x: "MHz (nejnižší bod čipu)",
                errNow: "Chybovost teď", atMhz: "při {f} MHz", step: "Ubrání 4 MHz", pp: "p. b.", goalAt: "Pod 0,5 % při", temp: "Teplota", data: "Podklady",
                points: "{p} bodů, {n} měření", guess: "odhad", known: "změřeno",
                st: {ok: "pod cílem", tune: "ladit", flat: "nereaguje", far: "jen zlepší", few: "málo dat"},
                say: {ok: "Čip je pod cílem.", tune: "Ubírání MHz mu pomáhá.", flat: "Ubírání MHz mu skoro nepomáhá. Zkuste jiné napětí nebo teplotu.",
                      few: "Na odhad je zatím málo bodů. Doplní je ladění čipů."},
                far: "Ubírání MHz mu pomáhá, ale pod 0,5 % to podle odhadu nestačí. Po ubrání 68 MHz by měl asi {e} %.",
                better: "Při {a} mV má u {f} MHz o {d} p. b. méně chyb než při {b} mV.", worse: "Při {a} mV má u {f} MHz o {d} p. b. víc chyb než při {b} mV.",
                same: "Při {a} mV a {b} mV má u {f} MHz chyby stejné.",
                tuning: "ladí se", nowAt: "teď {f} MHz", noRail: "Teď běží {v} mV. Na tomhle napětí ještě není nic změřeno, první body budou asi po 6 minutách klidného běhu. Dřívější měření ukážou tlačítka s jiným napětím.", hint: "Tečka = změřený bod, větší tečka = víc měření. Tečkovaně = odhad. Světle modrá = kde čip běží teď. „Jen zlepší“ = chyb ubude, ale pod 0,5 % nejspíš ne. „Nereaguje“ = ubrání MHz chyby nemění. Klepnutím na čip dole ho otevřete."
            },
            bt: {
                title: "Boost – nejlepší nastavení najde firmware",
                cali: "Nano se po instalaci kalibruje. Trvá to asi 70 minut, zbývá asi {m} min. Do té doby nejde hledat Boost, ladit čipy ani přepnout režim. Těží přitom normálně. Nevypínejte ho a nerestartujte, kalibrace by začala znovu.",
                none: "Zatím nic změřeno. Klepněte na „Najít Boost“.",
                measure: "Najít Boost", sure: "Opravdu? Hledání trvá asi 5,5 h (až 7 h, když čipy ztrácejí výpočty), ventilátor bude chvílemi hlučnější. Klepněte znovu.",
                resume: "Pokračovat v hledání ({n} bodů změřeno)", resumeSure: "Pokračovat? Změřené body zůstanou, hledání naváže na krok, kde skončilo. Klepněte znovu.",
                fresh: "Začít od nuly", freshSure: "Opravdu zahodit změřené body a začít od nuly? Klepněte znovu.",
                goOn: "Hledání není dokončené ({n} bodů změřeno, krok {i}). Pokračovat naváže, kde skončilo – změřené body se neměří znovu.",
                cut: "Adaptér vypnul Nano u kroku odhadem {cut} W – strop hledání je teď {cap} W.",
                nightSoon: "Pozor: v {t}:00 začíná noční režim a hledání ukončí.", stop: "Zastavit hledání",
                run: "Hledám Boost – {ph} {f} MHz / {v} mV, ventilátor {fan} °C (krok {i}). Zbývá asi {m}.",
                ph: {fill: "dorovnávám frekvenci pod strop {cap} W a hranici chyb", measure: "měřím 5 min", final: "finále (3 nejlepší střídavě po 15 min)",
                     down: "vítěz ztrácí výpočty – zkouším o 16 MHz níž, 25 min"},
                step: "Napětí: další krok na {to} mV za {s} s.", win: "Tento krok ještě {s} s.",
                runLeft: "Do konce hledání asi {t}.", useLeftS: "Do konce Použít {t}.", overS: "Trvá to déle, než byl odhad. Běží už {t}, čekám na další krok.",
                runNote: "Nano po celou dobu těží. Přepnutí režimu (i nočním režimem) nebo Zastavit hledání ho ukončí a vrátí tovární nastavení; změřené body zůstanou a hledání pak může pokračovat.",
                min: "{m} min", lessMin: "minuta",
                using: "Nastavuji Boost {f} MHz / {v} mV{fan}.",
                usePh: {cool: "Krok 1/4: chladím čipy (ventilátor 50 %)", ramp: "Krok 2/4: zvyšuji napětí po 26 mV každých 10 s",
                        warm: "Krok 3/4: ventilátor postupně na {t} °C, čekám, až se teplota ustálí", check: "Krok 4/4: kontrola příkonu a teploty (1 min)"},
                useLeft: "Zbývá asi {m}.",
                useTry: "Bod bral víc W, než smí – zkouším o {d} MHz níž ({f} MHz).",
                usingFan: ", ventilátor {t} °C",
                ended: {done: "Hledání hotové {d}.", stopped: "Hledání zastaveno {d}.", aborted: "Hledání přerušeno {d}: {w}.",
                        lost: "Hledání přerušil restart nebo výpadek napájení Nana ({d})."},
                noneFinal: "Hledání našlo použitelná nastavení, ale žádné neprošlo závěrečným měřením 2× 15 minut do {cap} W. Vyberte si je tlačítkem Použít. Nano ho vyzkouší, a když je potřeba, samo ubere pár MHz.",
                noneKept: "Žádné nastavení neprošlo (chyby čipů, nejteplejší čip v průměru do 100 °C, u cíle 100 °C do 101 °C, průměr do stropu {cap} W).",
                best: "Boost: {f} MHz / {v} mV, ventilátor {fan} °C",
                bestVals: "{w} W · {ths} TH/s · {jth} J/TH · chyby {e} % · nejteplejší čip {t} °C (průměr {ta} °C)",
                bestMore: "Výsledek z {n} měření. TH/s = rychlost čipů bez jejich chyb; když Nano za závěrečná měření ověřilo míň, platí to menší číslo. Hlavní stránka ukazuje {spd} TH/s, tedy i s chybami. Čipy jedou v průměru {fr} MHz (zadané {f} MHz je základ). Nejhorší posuzovaný čip {c}: {ew} % chyb.",
                weak: "Čip {c} má {e} % chyb – při hledání vynechán (nejhorší čipy se hodnotí jen do 10 %).",
                weakHow: "Doladění ručně: na stránce čipů mu snižte frekvenci o 10 MHz, počkejte 5 min a opakujte, dokud chyby neklesnou pod 1 %. Ručně: kokpit, stránka Čipy, přepínač Ruční.",
                old: "Výsledek je ze starého hledání (do 0.7.5) – to řadilo body podle rychlosti čipů, která nevidí ztracené výpočty (4. 12.: 466 MHz ukázalo 6,99 TH/s, ověřeně 5,93). Nepoužívejte ho, klepněte na „Najít Boost“.",
                why: {mode: "změnil se režim (ručně nebo nočním režimem)", power: "zasáhla pojistka příkonu",
                      hot: "zasáhla pojistka teploty", reset: "Nano nebo těžba se restartovaly", mining: "Nano přestalo těžit",
                      rail: "napětí nebylo, kde mělo být", data: "chyběla data z Nana", refused: "Nano odmítlo nastavení",
                      user: "zastaveno", limit: "?", save: "?", none: "žádné nastavení neprošlo", ok: ""},
                whyOld: "zasáhla pojistka nebo se změnil režim",
                use: {limit: "Boost nezměněn: bod se nevešel do stropu Boostu a 103 °C ani o 20 MHz níž.",
                      mode: "Boost nezměněn: změnil se režim.", save: "Boost vypnut: bod se nepodařilo bezpečně uložit (během ukládání zasáhla pojistka, změnil se režim nebo uložený bod nesouhlasil). Klepněte na Použít znovu.",
                      other: "Boost nezměněn: {w}."},
                useBtn: "Použít", cur: "teď Boost",
                /* 0.8.11 (Libor 12. 12.: "profily nalezené Boostem ať se dají taky mazat") */
                delBtn: "Smazat", delSure: "Opravdu smazat?", delHint: "Smazat jde, když hledání neběží a nečeká na Pokračovat. Smaže všechny řádky s tímto nastavením; Boost, který právě běží, smazat nejde.",
                curLow: "teď Boost o {d} MHz níž ({f} MHz) – při Použít bral bod víc W než při hledání",
                details: "Profily Boostu – všech {n} měření, u každého Použít", /* 0.8.4: Libor 11. 12. "málo viditelné" */
                chips: "Čipy v nejlepším bodě (průměr finálových měření)",
                chipCols: ["čip", "TH/s ověř.", "proti průměru", "chyby", "°C", "mV", "MHz skut."],
                chipNote: "Čip pod 90 % průměru ztrácí výpočty – jeho číslo je žlutě. Ručně ho doladíte v kokpitu na stránce Čipy.",
                cols: ["MHz", "MHz skut.", "mV", "vent. °C", "W", "TH/s", "J/TH", "chyby", "°C max / prům.", "nejhorší čip", "TH/s hl. str.", "", "", "", ""],
                kind: {measure: "měření", final: "finále", down: "níž"},
                verdict: {kept: "v pořádku", errors: "chyby", hot: "horko", power: "nad stropem", reverted: "pojistka", nodata: "bez dat", lost: "ztrácí výpočty"},
                needHigh: "Hledat a používat Boost jde jen v režimu Vysoký nebo Boost, když Nano těží.",
                hint: "",
                howTitle: "Jak Najít Boost a Použít fungují",
                how: ["Najít Boost začne od továrního režimu Vysoký a zkouší vyšší frekvenci a napětí – nejvýš do stropu, který máte na stránce Zdroj (140 W pro originální adaptér, výš ho zvedáte sami) a nejteplejší čip do 100 °C.",
                      "Kde čipy dělají moc chyb, tam neměří a jde dál. Zkouší i cíle ventilátoru 85, 90, 95 a 100 °C.",
                      "Na konci porovná 3 nejlepší nastavení střídavě po 15 min a vybere to, které reálně dá poolu nejvíc (ověřené TH/s).",
                      "Trvá asi 5,5 h. Když se přeruší (restart, výpadek, Zastavit, noční režim), Pokračovat naváže, kde skončilo.",
                      "Použít: 1. ventilátor 50 % na 1 min schladí čipy, 2. napětí nahoru po 26 mV každých 10 s, 3. cíl ventilátoru postupně na cíl bodu, 4. minuta kontroly, pak uloží jako Boost.",
                      "Když bod ten den bere víc W, Použít zkouší po 1 MHz níž, dokud se nevejde (nejvýš o 20 MHz; každý pokus trvá několik minut). Použít jde u výsledku i u každého měření, které prošlo (Podrobnosti hledání).",
                      "MHz je základ, čipy jedou na 4 bodech nad ním – „MHz skut.“ je jejich průměr. Vaše nastavení ventilátoru se při hledání nemění."],
            }
        },
        en: {
            title: "Power",
            names: {low: "Low", mid: "Mid", high: "High", boost: "Boost", standby: "Standby"},
            subs: {low: "~63 W · factory", mid: "~93 W · factory", high: "~133 W · factory",
                   boost: "your profile", standby: "not mining, online"},
            now: "Now: {s}", stopped: "mining stopped by a protection (code {r})", unknown: "checking…",
            running: "running for {t}",
            boostWait: "Boost on – the profile applies about 2 min after mining starts",
            boostRamp: "Boost being applied – voltage in 26 mV steps (about 1 min)",
            boostRetry: "Boost waits after the power fuse – it comes back by itself in {t}",
            boostStop: "Boost stopped: a chip had 105 °C three times – switch it on with the Boost button",
            night: "Night mode", nightOff: "off", nightOn: "{m}", from: "from", to: "until", save: "Save",
            nightHint: "In these hours the Nano switches to the chosen mode itself and then restores the mode set before. Independent of the fan.",
            nightNow: "night power: {m} until {t}:00, then back",
            profile: "Boost = stored profile {f} MHz / {v} mV (above 133 W).",
            profileFac: "Boost = stored profile: factory frequency, {v} mV (above 133 W).",
            noProfile: "Boost: no profile stored in the Nano.",
            hint: "Low, Mid and High are the factory modes (~63 / 93 / 133 W). Boost is your stored profile above 133 W. Standby: the Nano stops mining but stays online and waits for a command. The first switch to a mode the Nano does not know yet runs the Canaan calibration (up to about an hour).",
            sending: "sending to the Nano… (the Nano sometimes answers only after 30 s)", done: "accepted by the Nano – switching",
            err: "the Nano did not accept the command", login: "not logged in",
            testing: "High – searching Boost", applying: "High – applying Boost",
            noPdTip: "The supply without PD has not passed the test for this – see the Supply page.",
            lic: {title: "Paid mode", ok: "Paid mode is unlocked. Thank you.", id: "Code of this Nano (quote it in a complaint): {id}",
                text: "The paid version unlocks with a contribution from 5,000 sats. Anything you add on top is voluntary and goes into further improvement of the firmware. Thank you.",
                what: "It unlocks manual tuning, your own profiles and automatic chip tuning. The factory modes and the automatic Boost up to 140 W are free.",
                amount: "Amount (sats)", pay: "Pay with Lightning", low: "At least {n} sats.",
                asking: "The Nano is contacting the server…",
                scan: "Scan the QR code with a Lightning wallet and pay {n} sats. The Nano checks the payment itself.",
                left: "The invoice is valid for {t} more.", copy: "Copy invoice", copied: "Copied",
                wallet: "Open in wallet", walletHint: "\"Open in wallet\" works only on a device with a Lightning wallet. Otherwise scan the QR code with a phone or copy the invoice.", cancel: "Cancel",
                expired: "The invoice has expired. Make a new one.",
                eTime: "The Nano has no clock yet. Try again in a minute.",
                eAnswer: "The server answered in an unexpected way. Try again later.",
                eServer: "solarhash.cz does not answer now, the paid mode cannot be bought or restored. Do not pay, try again later.",
                eKey: "This firmware version cannot unlock the paid mode ({e}). Do not pay.",
                eNone: "There is no payment for this Nano yet.",
                temp: "Paid, thank you. The Nano is unlocked for {t} more and unlocks for good by itself as soon as solarhash.cz answers.",
                owed: "Paid, but solarhash.cz has not sent the license yet and the 24 hours are over. The Nano unlocks for good by itself as soon as the web answers. Do not pay again.",
                retry: "Try now", restore: "I have already paid – restore",
                eNet: "The Nano could not reach coinos.io ({e}). Check the internet and try again."},
            chipRestart: "Chip watchdog: {c} – mining restarted (standby and back), attempt {n} of 3.",
            lowRun: "Power guard: Boost runs {n} MHz lower ({f} MHz) to stay under the power limit. It goes back up by itself when there is room.",
            lowWait: "The power fuse put High back. Boost comes back by itself in {t}, {n} MHz lower ({f} MHz).",
            lowStop: "Boost stopped: the hottest chip had 105 °C three times. Switch it on with the Boost button.",
            chipGaveUp: "{c} even after 3 restarts of the mining. Unplug the Nano for 10 s and plug it in again.",
            chipDead: "chip {c} gave no results", chipShort: "the Nano found fewer than 12 chips",
            hl: {
                title: "Nano health", ok: "no trouble today", todayIs: "today: {l}",
                kinds: {start: "starts", unclean: "ended without a stop (power cut, crash)", chip: "chip restarts",
                        gave: "chip watchdog gave up", wifi: "Wi-Fi dongle restarts", boot: "Nano restart for Wi-Fi",
                        safety: "safety took over (power, temperature)"},
                today: "today", total: "total", last: "Last events", noTime: "time unknown (the Nano's clock was not set yet)",
                none: "No event yet.", clear: "Clear the counts", sure: "Really clear? Click again.",
                hint: "The Nano records every start, end without a stop, chip restart, Wi-Fi restart and safety action – only when it happens, never on a timer, so the flash is not worn. It repairs itself by it after a restart too: the chip watchdog restarts the mining at most 12 times a day; when even that does not help, it waits until you unplug the Nano or click Clear. Clear: every count from zero, the chip watchdog tries again."
            },
            led: {
                title: "Light (LED)", day: "Day", dark: "Dark", dayHint: "light as set below",
                darkHint: "LEDs off, display in night mode",
                fx: ["Off", "Steady", "Blink", "Breathe", "Rainbow"], effect: "Effect", color: "Colour", bright: "Brightness",
                save: "Save light", lamp: "Night lamp", lamp3: "for 3 min", lamp10: "for 10 min", lampOff: "off",
                hint: "The same settings as in the Avalon app. The Nano keeps them after a restart. The night lamp works only in Dark.",
                unknown: "light state not known yet"
            },
            ct: {
                title: "Chip-by-chip tuning", tuning: "Now: tuning the chips",
                intro: "Looks for the most TH/s with the errors of every chip below 0.5 %. The more errors you allow, the more TH/s remain. Three stages: 1. the chips one by one to {f} %, 2. all together towards 0.5 %, 3. the rest one by one. The first step is 4 MHz, once the errors fall 10 MHz (68 MHz at most). After every change it waits 4 min and measures 2 min. A chip the Nano knows from before skips the first stage. When lowering does not help a chip, its MHz go back. The hash rate therefore drops by a few percent; you make it up afterwards with the voltage or the temperature. Neither the voltage nor the saved profile changes, the result is kept as \"Tuned\" under the profile. It ends by itself: either it is finished, or the result did not get better for 30 minutes in stage 2 or 3 and it would only go round in circles. It always keeps the best state measured, not the last one. You can stop it any time, that is kept too. Takes about 3 to 6 hours, the Nano mines all the time.",
                start: "Tune the chips", sure: "Sure? Tuning takes about 3 to 6 hours. Tap again.",
                kind: "What the tuning is for", kinds: {hold: "Same hash rate and power, fewer errors", more: "More TH/s, more power", least: "Fewest errors, lower hash rate"},
                holdIntro: "The TH/s and the power stay, the chips even out. It begins with what runs now. The voltage does not change. The chips with more errors lose MHz, those with fewer get them, until all have nearly the same errors (within 0.2 %). The sum of the MHz stays. The mean errors fall only a little. After every change it waits 4 min and measures 2 min. What does not help, costs TH/s or takes more power goes back at once. At the end the result is measured. It is kept as \"Tuned\" under the profile, only when it is better than at the start. The tuned ones from before stay, up to 5 under one profile (the Boost of the search has only one). Otherwise everything stays as it was. You can stop it any time, a confirmed gain is kept. Takes about half an hour, the Nano mines all the time.",
                holdSure: "Sure? Tuning takes about half an hour. Tap again.",
                moreIntro: "Adds TH/s for more power, every time you start it at most as much as you pick above ({n} W now). It begins with what runs now. The chips get MHz, those with few errors more. When the mean errors would go over 1.5 %, it raises the voltage by 26 mV and takes a part of the MHz away, so that it fits into the watts you picked. What brings no more TH/s goes back at once. Then the tuning ends. It adds more watts when you start it again. With 1 W it often finds nothing better, the difference is small. It goes up to 172 W at most, with the original supply to 140 W. The Boost of the search with a stronger supply to 168 W. After every change it waits 4 min and measures 2 min, at the end it measures the result. It is kept as a new \"Tuned\" under the profile, only when there are more TH/s than at the start. The earlier ones stay, so you can go back; up to 5 under one profile (the Boost of the search has only one). You can stop it any time. Takes about 20 to 35 minutes, the Nano mines all the time.",
                moreAdd: "Add at most",
                moreSure: "Sure? It raises the power by {n} W at most and takes about 20 to 60 minutes. Tap again.",
                moreWait: "{d} W added, {w} W now. It adds nothing more by itself. For more watts pick how many and start the tuning again.", moreTop: "{d} W added, {w} W now. It can go no further, {t} W is the highest limit.",
                same: "Evening out the errors of the chips, the sum of the MHz and the voltage stay: {l}.", up: "Adding MHz: {l}.", upVolt: "Raising the voltage: trying {v} mV, it was {p} mV at the start.",
                moreMv: "Voltage: {p} mV at the start, {v} mV now.", wlim: "The power may go up to {w} W.", atLim: "The power was almost at the limit of {w} W from the start, there is no room for more TH/s.",
                atOrig: " Higher only with a stronger supply that you confirm on the Supply page.",
                volt: "Step 1 of 2 – the voltage. Trying {v} mV, the profile has {p} mV.", move: "Step 2 of 2 – evening out the errors of the chips, the sum of the MHz stays: {l}.", holdCheck: "Final measurement of the result.",
                holdErrs: "Chip errors: {a} % before the tuning, {b} % now.", holdThs: "Hash rate: {a} TH/s before the tuning, {b} TH/s now.", holdMv: "Voltage: {p} mV in the profile, {v} mV now.",
                holdStop: "Chip tuning stopped before it gained anything. Everything stayed as it was.",
                log: {btn: "Download the tuning journal", wait: "Downloading the tuning journal.", none: "No journal yet, the chips have not been tuned.", ok: "Journal downloaded: {n} measurements.", fail: "The journal could not be downloaded", file: "SolarHash-chip-tuning",
                    head: ["Time", "Step", "Chip", "Power W", "Chip {c} MHz change", "Chip {c} errors %", "Chip {c} deg C", "Chip {c} mV", "Rail mV", "Result"],
                    ph: {base: "first measurement", down: "one chip", all: "all chips together", check: "last measurement", volt: "rail voltage", move: "evening out the chips", up: "more MHz"},
                    res: {ok: "measured", keep: "better, kept", goal: "the chip is below the goal", flat: "lowering does not help", span: "the chip is at its limit", cut: "stopped by a safety", hot: "safety: too hot", power: "safety: wall power", err: "safety: too many errors, chip {c}", dead: "safety: chip {c} does not answer"}},
                stop: "Stop tuning", need: "Tunes whatever runs now (a profile, Boost or a factory mode). A factory mode is first saved as a profile in a free place and the tuning is kept under it.", noprofile: "Tuning did not start: save the unsaved manual tuning as a profile first, or free one of the 5 places.", full: "There are already 5 tuned ones under this profile. Delete one in the list of profiles before you start another tuning.",
                base: "Measuring the starting errors.", stage: ["", "Stage 1 of 3 – one by one to {f} %. ", "Stage 2 of 3 – all together towards 0.5 %. ", "Stage 3 of 3 – the rest one by one. "],
                down: "Chip {c}: now taking {d} MHz off, {t} MHz in total.", one: "Tuning chip {c}.",
                stall: "No better result for {a} of {b}. If it stays so, the tuning ends by itself and keeps the best state measured.",
                last: ["", "No better result for {b}, more tuning would not help. Going back to the best state measured and measuring it a last time, then the tuning ends.", "The last steps were worse. Going back to the best state measured and measuring it a last time, then the tuning ends."],
                why: ["", "It ended by itself, the result did not get better for {b}. The best state measured was kept.", "The best state measured was kept, the last steps were worse.", "Nothing better was found, everything stayed as before the tuning."],
                over: "Chips that stayed above 0.5 %: {l}. Lowering them more does not help, or they are at the limit. A higher voltage brings fewer errors, more allowed errors bring more TH/s.", all: "Now changing together: {l}.", tol: "Errors a chip may have", check: "Final measurement of all chips.",
                errs: "Chip errors: {a} % before the tuning, {b} % now. {n} of 12 chips are below 0.5 %.", watts: "Power: {a} W before the tuning, {b} W after.",
                row: "chip {c}: {a} → {b} %", res: ["", "", " – lowering does not help it, its MHz stayed", " – at the 68 MHz limit", " – stopped by a safety"],
                pause: "Waiting for the profile to run again (night mode, safety, restart).",
                starting: "Starting the tuning.",
                settle: "Settling after the change: {a} of {b}, {t} left.", sample: "Measuring the chips' errors: {a} of {b}, {t} left.",
                next: "Next step in {t}.", paused: "Paused for {a}.", night: "Night mode: the tuning goes on by itself at {h}:00, in {t}.",
                total: "Tuning has been running for {a}.", left: "About {t} left.", kept: "Changes kept: {n}.", done: "Chip tuning finished.", stopped: "Chip tuning stopped, the confirmed changes stayed.",
                tunedOn: "\"Tuned\" under this profile: on.", tunedOff: "\"Tuned\" under this profile: off, the profile runs as saved.",
                on: "Tuned on", off: "Tuned off", drop: "Undo all", dropSure: "Really delete the tuned offsets? Tap again.",
                chip: "chip {c}: {o} MHz"
            },
            lc: {
                title: "Chip curves – what the Nano has learned", none: "No data yet. The Nano learns by itself while mining, the first points come in about 6 minutes.",
                avg: "Average now", under: "Below 0.5 %", worst: "Worst chip", count: "Measurements", of: "{n} of 12", chip: "Chip {c}",
                rail: "Rail voltage", now: "now", goal: "goal 0.5 %", y: "errors", x: "MHz (lowest point of the chip)",
                errNow: "Errors now", atMhz: "at {f} MHz", step: "4 MHz less", pp: "pp", goalAt: "Below 0.5 % at", temp: "Temperature", data: "Based on",
                points: "{p} points, {n} measurements", guess: "estimate", known: "measured",
                st: {ok: "below goal", tune: "tune", flat: "no reaction", far: "improves only", few: "little data"},
                say: {ok: "The chip is below the goal.", tune: "Fewer MHz help this chip.", flat: "Fewer MHz hardly help this chip. Try another voltage or temperature.",
                      few: "Too few points for an estimate yet. The chip tuning adds them."},
                far: "Fewer MHz help this chip, but by the estimate not enough for 0.5 %. With 68 MHz less it would have about {e} %.",
                better: "At {a} mV and {f} MHz it has {d} pp fewer errors than at {b} mV.", worse: "At {a} mV and {f} MHz it has {d} pp more errors than at {b} mV.",
                same: "At {a} mV and {b} mV its errors at {f} MHz are the same.",
                tuning: "tuning", nowAt: "now {f} MHz", noRail: "It runs at {v} mV now. Nothing is measured at this voltage yet, the first points come after about 6 minutes of a steady run. The buttons with another voltage show the earlier measurements.", hint: "Dot = a measured point, a bigger dot = more measurements. Dotted = estimate. Light blue = where the chip runs now. “Improves only” = fewer errors, but likely not below 0.5 %. “No reaction” = fewer MHz do not change the errors. Tap a chip below to open it."
            },
            bt: {
                title: "Boost – the firmware finds the best setting",
                cali: "The Nano is calibrating after the installation. It takes about 70 minutes, about {m} min left. Until then you cannot search for the Boost, tune the chips or change the mode. It mines normally meanwhile. Do not switch it off or restart it, the calibration would begin again.",
                none: "Nothing measured yet. Click \"Find Boost\".",
                measure: "Find Boost", sure: "Sure? The search takes about 5.5 h (up to 7 h when the chips lose hashes), the fan will be louder at times. Click again.",
                resume: "Go on with the search ({n} points measured)", resumeSure: "Go on? The measured points stay, the search continues from the step where it ended. Click again.",
                fresh: "Start from scratch", freshSure: "Really throw the measured points away and start from scratch? Click again.",
                goOn: "The search is not finished ({n} points measured, step {i}). Go on continues where it ended – measured points are not measured again.",
                cut: "The adapter switched the Nano off at a step of about {cut} W – the limit of the search is {cap} W now.",
                nightSoon: "Note: the night mode starts at {t}:00 and ends the search.", stop: "Stop the search",
                run: "Searching Boost – {ph} {f} MHz / {v} mV, fan {fan} °C (step {i}). About {m} left.",
                ph: {fill: "filling the frequency under the {cap} W limit and the error limit", measure: "measuring 5 min", final: "final (the best 3 alternately, 15 min each)",
                     down: "the winner loses hashes – trying 16 MHz lower, 25 min"},
                step: "Voltage: next step to {to} mV in {s} s.", win: "This step {s} s more.",
                runLeft: "The search ends in about {t}.", useLeftS: "Use ends in {t}.", overS: "It takes longer than estimated. Running for {t}, waiting for the next step.",
                runNote: "The Nano keeps mining. A mode switch (also by the night mode) or Stop the search ends it and restores the factory settings.",
                min: "{m} min", lessMin: "a minute",
                using: "Applying Boost {f} MHz / {v} mV{fan}.",
                usePh: {cool: "Step 1/4: cooling the chips (fan 50 %)", ramp: "Step 2/4: voltage up in 26 mV steps every 10 s",
                        warm: "Step 3/4: fan step by step to {t} °C, waiting until the temperature holds", check: "Step 4/4: checking power and temperature (1 min)"},
                useLeft: "About {m} left.",
                useTry: "The point took more W than allowed – trying {d} MHz lower ({f} MHz).",
                usingFan: ", fan {t} °C",
                ended: {done: "Search finished {d}.", stopped: "Search stopped {d}.", aborted: "Search aborted {d}: {w}.",
                        lost: "A restart or a power cut of the Nano interrupted the search ({d})."},
                noneFinal: "The search found usable settings, but none passed the last measurement of 2× 15 minutes within {cap} W. Choose one with Use. The Nano tries it and, if needed, takes off a few MHz by itself.",
                noneKept: "No setting passed (chip errors, hottest chip up to 100 °C on average, 101 °C with the 100 °C target, average up to the {cap} W limit).",
                best: "Boost: {f} MHz / {v} mV, fan {fan} °C",
                bestVals: "{w} W · {ths} TH/s · {jth} J/TH · errors {e} % · hottest chip {t} °C (average {ta} °C)",
                bestMore: "Result of {n} measurements. TH/s = the speed of the chips less their errors; when the Nano verified less over the last measurements, the lower number counts. The main page shows {spd} TH/s, errors included. The chips run {fr} MHz on average ({f} MHz set is the base). Worst judged chip {c}: {ew} % errors.",
                weak: "Chip {c} has {e} % errors – left out of the search (the worst chips only have to stay under 10 %).",
                weakHow: "Tune it by hand: on the chip page lower its frequency by 10 MHz, wait 5 min and repeat until its errors are below 1 %. By hand: cockpit, Chips page, Manual switch.",
                old: "The result is from an old search (up to 0.7.5) – it ranked the points by GHSspd, which does not see lost hashes (4 Dec: 466 MHz showed 6.99 TH/s, verified 5.93). Do not use it, click \"Find Boost\".",
                why: {mode: "the mode changed (by hand or by the night mode)", power: "the power safety took over",
                      hot: "the temperature safety took over", reset: "the Nano or the mining restarted", mining: "the Nano stopped mining",
                      rail: "the voltage was not where it was set", data: "no data from the Nano", refused: "the Nano refused a setting",
                      user: "stopped", limit: "?", save: "?", none: "no setting passed", ok: ""},
                whyOld: "a safety took over or the mode changed",
                use: {limit: "Boost unchanged: the point did not fit under the limit of the Boost and 103 °C, not even 20 MHz lower.",
                      mode: "Boost unchanged: the mode changed.", save: "Boost off: the point could not be saved safely (a safety, a mode change or a mismatch while saving). Click Use again.",
                      other: "Boost unchanged: {w}."},
                useBtn: "Use", cur: "Boost now",
                delBtn: "Delete", delSure: "Really delete?", delHint: "Deleting works when no search runs or waits for Go on. It deletes every row with this setting; the Boost running now cannot be deleted.",
                curLow: "Boost now {d} MHz lower ({f} MHz) – at Use the point took more W than in the search",
                details: "Boost profiles – all {n} measurements, Use at each",
                chips: "Chips at the best point (average of the final measurements)",
                chipCols: ["chip", "TH/s verif.", "vs average", "errors", "°C", "mV", "MHz real"],
                chipNote: "A chip under 90 % of the average loses hashes – its number is yellow. Tune it by hand in the cockpit on the Chips page.",
                cols: ["MHz", "MHz real", "mV", "fan °C", "W", "TH/s", "J/TH", "errors", "°C max / avg", "worst chip", "TH/s main p.", "", "", "", ""],
                kind: {measure: "measure", final: "final", down: "lower"},
                verdict: {kept: "ok", errors: "errors", hot: "hot", power: "over the limit", reverted: "safety", nodata: "no data", lost: "loses hashes"},
                needHigh: "Searching and using Boost only in High or Boost while the Nano mines.",
                hint: "",
                howTitle: "How Find Boost and Use work",
                how: ["Find Boost starts from the factory High and tries higher frequencies and voltages – at most up to the limit on the Supply page (140 W for the original adapter, you raise it yourself) and the hottest chip up to 100 °C.",
                      "Where the chips make too many errors it does not measure and moves on. It also tries the fan targets 85, 90, 95 and 100 °C.",
                      "At the end it compares the best 3 settings alternately for 15 min each and picks the one that really gives the pool the most (verified TH/s).",
                      "It takes about 5.5 h. When it is cut (restart, power cut, Stop, night mode), Go on continues where it ended.",
                      "Use: 1. fan at 50 % for 1 min cools the chips, 2. voltage up in 26 mV steps every 10 s, 3. fan target step by step to that of the point, 4. one minute of checking, then saved as Boost.",
                      "When the point takes more W that day, Use tries 1 MHz lower at a time until it fits (at most 20 MHz; each try takes a few minutes). Use is offered at the result and at every measurement that passed (Details of the search).",
                      "MHz is the base, the chips run on 4 points above it – \"MHz real\" is their average. Your fan settings do not change during the search."],
            }
        }
    };

    var MODE_OF = {low: 0, mid: 1, high: 2, boost: 2};
    var SOFTOFF_API = 4;

    var P = {
        TXT: TXT,
        SOFTOFF_API: SOFTOFF_API,
        /* estats|all JSON -> {workmode, softoff, railMv} or null */
        parseEstats: function (e) {
            var s = e && e.STATS && e.STATS[0], m = s && s.MMID0Summary;
            if (!m || !m.Hashinfo || !m.Sysinfo) return null;
            return {cali: m.Hashinfo.ADJ === 0 ? +m.Hashinfo.BAR || 0 : null, /* ADR-0091: Canaan calibrates this mode, % */
                    workmode: m.Hashinfo.WORKMODE, softoff: m.Sysinfo.SoftOFF || 0,
                    railMv: m.Sysinfo.PS && m.Sysinfo.PS[5] ? m.Sysinfo.PS[5] : null,
                    led: P.parseLed(m.Sysinfo.LED, m.Sysinfo.LEDUser)};
        },
        /* 0.7.1 estats "LED":"<mode>-<running effect>", "LEDUser":"<effect>-<bright>-<temper>-<r>-<g>-<b>"
           -> {mode 0 day | 1 dark, run, effect, bright, temper, rgb:[r,g,b]} or null */
        parseLed: function (led, user) {
            var a = /^(\d+)-(\d+)$/.exec(String(led || "")), u = /^(\d+)-(\d+)-(\d+)-(\d+)-(\d+)-(\d+)$/.exec(String(user || ""));
            if (!a || !u) return null;
            return {mode: +a[1], run: +a[2], effect: +u[1], bright: +u[2], temper: +u[3], rgb: [+u[4], +u[5], +u[6]]};
        },
        /* the colour the user chose and the brightness -> ledset argument; the SDK lights the
           stored colour as it is, so the brightness is applied to the colour here */
        ledArg: function (effect, bright, temper, hex) {
            var m = /^#?([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(hex || ""), b = Math.max(1, Math.min(100, bright | 0));
            if (!m || typeof effect !== "number" || !(effect >= 0 && effect <= 4) || Math.floor(effect) !== effect) return null;
            var c = [1, 2, 3].map(function (i) { return Math.round(parseInt(m[i], 16) * b / 100); });
            return [effect | 0, b, Math.max(0, Math.min(65535, temper | 0))].concat(c).join("-");
        },
        /* the stored LEDUser text of a parsed state (to match a remembered choice) */
        ledKey: function (led) {
            return led ? [led.effect, led.bright, led.temper].concat(led.rgb).join("-") : "";
        },
        /* stored state -> what the panel shows: the colour at full brightness, as "#rrggbb"
           (rounded: the page remembers the exact colour it chose, see ledPick) */
        ledShown: function (led) {
            var b = led && led.bright > 0 ? Math.min(100, led.bright) : 100, rgb = led ? led.rgb : [255, 255, 255];
            return "#" + rgb.map(function (v) {
                var x = Math.min(255, Math.round(v * 100 / b));
                return (x < 16 ? "0" : "") + x.toString(16);
            }).join("");
        },
        /* sh-tune read: "PROFILE[mode 2 volt 3756 freq 422 off] BOOST[on] AUTO[..]" -> {profile, boost, auto}
           or null. AUTO: 0.7.0/0.7.1 "run <i>/<n>", 0.7.2 "run <i>" with PH, AT, RAIL, STEP, WIN */
        parseTune: function (resp) {
            var st = resp && resp.STATUS && resp.STATUS[0];
            /* 0.8.5 (ADR-0034): while a search runs the read leaves PROFILE out when it does not fit */
            if (!st || st.STATUS === "E" || !/PROFILE\[|BOOST\[/.test(st.Msg || "")) return null;
            var p = /PROFILE\[mode (\d) volt (\d+) freq (\d+)/.exec(st.Msg), b = /BOOST\[(on|off)\]/.exec(st.Msg);
            var au = /AUTO\[(idle|use|chip|run (\d+)(?:\/(\d+))?)\]/.exec(st.Msg);
            var eta = /ETA\[(\d+)\]/.exec(st.Msg), last = /LAST\[(test|use):([a-z]+)\]/.exec(st.Msg);
            var auto = au ? (au[2] !== undefined ? {state: "run", i: +au[2]} : {state: au[1]}) : null;
            if (auto && au[3] !== undefined) auto.n = +au[3];
            if (auto && eta) auto.eta = +eta[1];
            if (auto && last) auto.last = {job: last[1], why: last[2]};
            var ph = /PH\[([a-z]+)\]/.exec(st.Msg), at = /AT\[(\d+) (\d+) (\d+)\]/.exec(st.Msg);
            var step = /STEP\[(\d+) (\d+)\]/.exec(st.Msg), win = /WIN\[(\d+)\]/.exec(st.Msg);
            if (auto && ph) auto.ph = ph[1];
            if (auto && at) auto.at = {f: +at[1], v: +at[2], fan: +at[3]};
            if (auto && step) auto.step = {to: +step[1], s: +step[2]};
            if (auto && win) auto.win = +win[1];
            var tr = /TRY\[(\d+)\]/.exec(st.Msg); /* 0.7.10: Použít tries a lower frequency */
            if (auto && tr) auto.tryF = +tr[1];
            /* 0.7.2 hash chip watchdog (ADR-0018) */
            var ch = /CHIPS\[(ok|restart (\d+) chip (\d+)|gave-up chip (\d+))\]/.exec(st.Msg);
            /* 0.7.11 power guard of the running Boost (ADR-0028): LOW[n], LOW[n wait m], LOW[n stop];
               0.8.16 krok 85: LOW[n wait m s] (the seconds for a live countdown) */
            var lw = /LOW\[(\d+)(?: (wait) (\d+)(?: (\d+))?| (stop)| (ramp))?\]/.exec(st.Msg);
            /* 0.8.12: " t" in PROFILE[..] = the stored Boost watches only 105 degC (no guard, no 150 W fuse) */
            var ung = /PROFILE\[[^\]]* t(?: s\d)?\]/.test(st.Msg);
            /* ADR-0052: " s<n>" = a manual place runs; without it the Boost of the search */
            var sl = /PROFILE\[[^\]]* s(\d)\]/.exec(st.Msg);
            return {
                profile: p ? {mode: +p[1], volt: +p[2], freq: +p[3], unguarded: ung, slot: sl ? +sl[1] : 0} : null,
                boost: b ? b[1] === "on" : true,
                boostKnown: !!b,
                auto: auto,
                chips: !ch ? null : ch[1] === "ok" ? {state: "ok"} : ch[2] !== undefined ?
                    {state: "restart", n: +ch[2], chip: +ch[3]} : {state: "gave-up", chip: +ch[4]},
                low: !lw ? null : {n: +lw[1], state: lw[2] ? "wait" : lw[5] ? "stop" : lw[6] ? "ramp" : "run", m: lw[3] !== undefined ? +lw[3] : 0,
                    s: lw[4] !== undefined ? +lw[4] : lw[3] !== undefined ? +lw[3] * 60 : 0}
            };
        },
        /* krok 191: the journal of the chip tuning (sh_ct_run.c journal(): time, phase, chip, 0.1 W, 12x MHz,
           12x failed share, 12x degC, 12x mV, result) -> {name, n, csv} for a spreadsheet: a head, local time,
           errors in %; Czech with ";" and a decimal comma. null = no line in it */
        ctCsv: function (text, en, L) {
            var sep = en ? "," : ";", rows = [], first = null, two = function (v) { return (v < 10 ? "0" : "") + v; };
            var num = function (v, d) { v = (+v).toFixed(d); return en ? v : v.replace(".", ","); };
            var twelve = function (f) { for (var c = [], i = 0; i < 12; i++) c.push(f(i)); return c; };
            String(text || "").split("\n").forEach(function (l) {
                var a = l.trim().split(","), m;
                if (a.length !== 53 || !/^\d{9,11}$/.test(a[0])) return; /* cut by a restart */
                var t = new Date(+a[0] * 1000), blind = twelve(function (i) { return +a[28 + i]; }).every(function (v) { return !v; });
                first = first || t;
                m = /^(ok|keep)-(\d+)$/.exec(a[52]) || /^(err|dead)-(\d+)$/.exec(a[52]) || [0, a[52], 0];
                var k = a[1] === "down" && m[1] === "ok" ? "goal" : m[1], rail = (m[1] === "ok" || m[1] === "keep") && +m[2];
                var day = en ? t.getFullYear() + "-" + two(t.getMonth() + 1) + "-" + two(t.getDate()) : t.getDate() + "." + (t.getMonth() + 1) + "." + t.getFullYear();
                rows.push([day + " " + two(t.getHours()) + ":" + two(t.getMinutes()) + ":" + two(t.getSeconds())]
                    .concat([L.ph[a[1]] || a[1], +a[2] ? a[2] : "", blind ? "" : num(a[3] / 10, 1)],
                        twelve(function (i) { return a[4 + i]; }),
                        twelve(function (i) { return blind ? "" : num(a[16 + i] * 100, 3); }),
                        twelve(function (i) { return blind ? "" : a[28 + i]; }),
                        twelve(function (i) { return blind ? "" : a[40 + i]; }),
                        [rail || "", (L.res[k] || m[1]).replace("{c}", m[2])]));
            });
            if (!first) return null;
            var head = [];
            L.head.forEach(function (h) { head = head.concat(/\{c\}/.test(h) ? twelve(function (i) { return h.replace("{c}", i + 1); }) : [h]); });
            var line = function (r) { return r.map(function (v) { v = String(v); return v.indexOf(sep) >= 0 ? "\"" + v + "\"" : v; }).join(sep); };
            return {n: rows.length, csv: "\ufeff" + [head].concat(rows).map(line).join("\r\n") + "\r\n",
                name: L.file + "-" + first.getFullYear() + "-" + two(first.getMonth() + 1) + "-" + two(first.getDate()) + "-" + two(first.getHours()) + two(first.getMinutes()) + ".csv"};
        },
        /* sh-fan read -> {mode: -1 off | 0 | 1, from, to, known} (night power, own hours 0.6.2;
           0.6.1 sent "NMODE[off]" without hours) */
        parseNight: function (resp) {
            var st = resp && resp.STATUS && resp.STATUS[0], msg = st && st.STATUS !== "E" ? String(st.Msg || "") : "";
            if (!/TARGET\[/.test(msg)) return null;
            var n = /NMODE\[(off|\d)(?: (\d+)-(\d+))?\]/.exec(msg);
            return {
                mode: n && n[1] !== "off" ? +n[1] : -1,
                from: n && n[2] !== undefined ? +n[2] : 22,
                to: n && n[3] !== undefined ? +n[3] : 7,
                known: !!n
            };
        },
        /* 0.7.1: stored fan target of work mode 2 from the sh-fan read, degC; null = calibration (90) */
        /* 0.7.3 (ADR-0021) " HEALTH[start 1/5 unclean 0/1 chip 0/3 gave 0/0 wifi 2/7 boot 0/0 safety 0/1]
           LAST[chip 1796374800 chip 12 ...]" -> {kinds: {start: {today, total}, ..}, last: [{kind, t, why}]} or null */
        parseHealth: function (resp) {
            var st = resp && resp.STATUS && resp.STATUS[0];
            var m = st && st.STATUS !== "E" && st.Msg ? /HEALTH\[([^\]]*)\]/.exec(st.Msg) : null;
            if (!m) return null;
            var h = {kinds: {}, last: []}, re = /(\w+) (\d+)\/(\d+)/g, x;
            while ((x = re.exec(m[1]))) h.kinds[x[1]] = {today: +x[2], total: +x[3]};
            var rl = /LAST\[(\w+) (\d+) ?([^\]]*)\]/g;
            while ((x = rl.exec(st.Msg))) h.last.push({kind: x[1], t: +x[2], why: x[3]});
            return h;
        },
        HEALTH_KINDS: ["unclean", "chip", "gave", "wifi", "boot", "safety", "start"],
        parseFan2: function (resp) {
            var st = resp && resp.STATUS && resp.STATUS[0], msg = st && st.STATUS !== "E" ? String(st.Msg || "") : "";
            var m = /TARGET\[[^\]]*\b2:(\d+)/.exec(msg);
            return m ? +m[1] : null;
        },
        /* 0.7.1: seconds -> "{m} min" rounded up, under 90 s "a minute" */
        leftText: function (s, B) {
            return s < 90 ? B.lessMin : B.min.replace("{m}", Math.ceil(s / 60));
        },
        /* 0.8.16 krok 85 (Libor 18. 12.: "každý úkon ať odpočítává čas"): seconds -> "m:ss" or "h:mm:ss" */
        clock: function (s) {
            s = Math.max(0, Math.round(+s || 0));
            var h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60), x = s % 60;
            return (h ? h + ":" + (m < 10 ? "0" : "") : "") + m + ":" + (x < 10 ? "0" : "") + x;
        },
        /* sh-boost.json -> object or null. 0.7.6 ("v":4, ADR-0023): {state, why, when, start, best: {f,v,fan,n,
           w,ths,eths,spd,nv,fr,jth,t,ta,e,ew,c,weak:[{c,e}]} | null, points:[.. + k, ok, why]}; ths = verified
           nonces, spd = GHSspd (main page), fr = real average MHz. Older files (0.7.3-0.7.5 ranked by GHSspd,
           4. 12.: 466 MHz chosen with 20 % fewer verified hashes) get old: true */
        parseBoost: function (text) {
            try {
                var j = typeof text === "string" ? JSON.parse(text) : text;
                if (!j || !Array.isArray(j.points)) return null;
                j.old = j.v !== 4;
                if (j.old) j.best = null;
                return j;
            } catch (e) { return null; }
        },
        /* 0.7.6: the chips of a point, [[ghs, e, t, mv, fr], ..] -> folded table ("" without); esc and
           fmtN of the panel */
        /* ADR-0054 paid mode: the read of sh-lic; null: a firmware without it */
        parseLic: function (resp) {
            var st = resp && resp.STATUS && resp.STATUS[0];
            var m = st && st.STATUS !== "E" && /LIC\[(on|off)\] STATE\[([a-z]+)\] MIN\[(\d+)\](?: ID\[([0-9a-f]{8})\])?/.exec(st.Msg || "");
            return m ? {unlocked: m[1] === "on", state: m[2], min: +m[3], id: m[4] || ""} : null;
        },
        /* QR code (ISO/IEC 18004), error correction M: rows of booleans. A Lightning invoice in capitals
           goes as alphanumeric, krok 242: a link in small letters as bytes (printable ASCII); checked by a decoder. */
        qr: function (text) {
            var ALNUM = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
            var ECC = [10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26,
                       26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28];
            var BLK = [1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16,
                       17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49];
            var i, j, k, x, y, v, raw, ndata, bits = [];
            var bytes = false;
            for (i = 0; i < text.length; i++) {
                if (text.charCodeAt(i) < 32 || text.charCodeAt(i) > 126) return null;
                if (ALNUM.indexOf(text.charAt(i)) < 0) bytes = true;
            }
            function push(val, n) { for (var b = n - 1; b >= 0; b--) bits.push((val >>> b) & 1); }
            for (v = 1; v <= 40; v++) {
                raw = (16 * v + 128) * v + 64;
                if (v >= 2) { k = Math.floor(v / 7) + 2; raw -= (25 * k - 10) * k - 55; if (v >= 7) raw -= 36; }
                ndata = Math.floor(raw / 8) - ECC[v - 1] * BLK[v - 1];
                var cc = bytes ? (v <= 9 ? 8 : 16) : v <= 9 ? 9 : v <= 26 ? 11 : 13;
                if (4 + cc + (bytes ? 8 * text.length : 11 * Math.floor(text.length / 2) + 6 * (text.length % 2)) <= ndata * 8) break;
            }
            if (v > 40) return null;
            push(bytes ? 4 : 2, 4);
            push(text.length, cc);
            if (bytes) for (i = 0; i < text.length; i++) push(text.charCodeAt(i), 8);
            else {
                for (i = 0; i + 1 < text.length; i += 2) push(ALNUM.indexOf(text.charAt(i)) * 45 + ALNUM.indexOf(text.charAt(i + 1)), 11);
                if (text.length % 2) push(ALNUM.indexOf(text.charAt(text.length - 1)), 6);
            }
            push(0, Math.min(4, ndata * 8 - bits.length));
            while (bits.length % 8) bits.push(0);
            for (i = 0; bits.length < ndata * 8; i++) push(i % 2 ? 0x11 : 0xEC, 8);
            var data = [];
            for (i = 0; i < bits.length; i += 8) data.push(parseInt(bits.slice(i, i + 8).join(""), 2));
            /* Reed-Solomon over GF(256), polynomial 0x11D, block by block, then interleaved */
            function mul(a, b) { var z = 0; for (var n = 7; n >= 0; n--) { z = (z << 1) ^ ((z >>> 7) * 0x11D); z ^= ((b >>> n) & 1) * a; } return z; }
            var ne = ECC[v - 1], nb = BLK[v - 1], div = [], root2 = 1;
            for (i = 0; i < ne; i++) div.push(i === ne - 1 ? 1 : 0);
            for (i = 0; i < ne; i++) {
                for (j = 0; j < ne; j++) { div[j] = mul(div[j], root2); if (j + 1 < ne) div[j] ^= div[j + 1]; }
                root2 = mul(root2, 2);
            }
            var total = Math.floor(raw / 8), nshort = nb - total % nb, slen = Math.floor(total / nb), blocks = [], at = 0;
            for (i = 0; i < nb; i++) {
                var dat = data.slice(at, at + slen - ne + (i < nshort ? 0 : 1)), rem = [];
                at += dat.length;
                for (j = 0; j < ne; j++) rem.push(0);
                dat.forEach(function (b) {
                    var f = b ^ rem.shift();
                    rem.push(0);
                    for (var n = 0; n < ne; n++) rem[n] ^= mul(div[n], f);
                });
                if (i < nshort) dat.push(0);
                blocks.push(dat.concat(rem));
            }
            var all = [];
            for (i = 0; i < blocks[0].length; i++)
                for (j = 0; j < nb; j++)
                    if (i !== slen - ne || j >= nshort) all.push(blocks[j][i]);
            /* the grid: function patterns first, then the codewords in the zigzag, then the mask */
            var size = 4 * v + 17, m = [], fn = [];
            for (y = 0; y < size; y++) { m.push(new Array(size).fill(false)); fn.push(new Array(size).fill(false)); }
            function set(px, py, dark) { m[py][px] = !!dark; fn[py][px] = true; }
            for (i = 0; i < size; i++) { set(6, i, i % 2 === 0); set(i, 6, i % 2 === 0); }
            [[3, 3], [size - 4, 3], [3, size - 4]].forEach(function (c) {
                for (var dy = -4; dy <= 4; dy++)
                    for (var dx = -4; dx <= 4; dx++) {
                        var d = Math.max(Math.abs(dx), Math.abs(dy)), px = c[0] + dx, py = c[1] + dy;
                        if (px >= 0 && px < size && py >= 0 && py < size) set(px, py, d !== 2 && d !== 4);
                    }
            });
            var pos = [];
            if (v > 1) {
                k = Math.floor(v / 7) + 2;
                var step = v === 32 ? 26 : Math.ceil((v * 4 + 4) / (k * 2 - 2)) * 2;
                for (i = size - 7; pos.length < k - 1; i -= step) pos.unshift(i);
                pos.unshift(6);
            }
            pos.forEach(function (px, a) {
                pos.forEach(function (py, b) {
                    var last = pos.length - 1;
                    if ((a === 0 && b === 0) || (a === 0 && b === last) || (a === last && b === 0)) return;
                    for (var dy = -2; dy <= 2; dy++)
                        for (var dx = -2; dx <= 2; dx++) set(px + dx, py + dy, Math.max(Math.abs(dx), Math.abs(dy)) !== 1);
                });
            });
            function format(mask) { /* level M = 00 */
                var r = mask, n, b;
                for (n = 0; n < 10; n++) r = (r << 1) ^ ((r >>> 9) * 0x537);
                var f = ((mask << 10) | r) ^ 0x5412;
                for (n = 0; n <= 5; n++) set(8, n, (f >>> n) & 1);
                set(8, 7, (f >>> 6) & 1); set(8, 8, (f >>> 7) & 1); set(7, 8, (f >>> 8) & 1);
                for (n = 9; n < 15; n++) set(14 - n, 8, (f >>> n) & 1);
                for (b = 0; b < 8; b++) set(size - 1 - b, 8, (f >>> b) & 1);
                for (b = 8; b < 15; b++) set(8, size - 15 + b, (f >>> b) & 1);
                set(8, size - 8, 1);
            }
            format(0);
            if (v >= 7) {
                var r = v;
                for (i = 0; i < 12; i++) r = (r << 1) ^ ((r >>> 11) * 0x1F25);
                var vb = (v << 12) | r;
                for (i = 0; i < 18; i++) {
                    var a2 = size - 11 + i % 3, b2 = Math.floor(i / 3), d2 = (vb >>> i) & 1;
                    set(a2, b2, d2); set(b2, a2, d2);
                }
            }
            var bit = 0;
            for (var right = size - 1; right >= 1; right -= 2) {
                if (right === 6) right = 5;
                for (var vert = 0; vert < size; vert++)
                    for (j = 0; j < 2; j++) {
                        x = right - j;
                        y = ((right + 1) & 2) === 0 ? size - 1 - vert : vert;
                        if (!fn[y][x] && bit < all.length * 8) { m[y][x] = !!((all[bit >>> 3] >>> (7 - (bit & 7))) & 1); bit++; }
                    }
            }
            var MASK = [
                function (px, py) { return (px + py) % 2 === 0; }, function (px, py) { return py % 2 === 0; },
                function (px) { return px % 3 === 0; }, function (px, py) { return (px + py) % 3 === 0; },
                function (px, py) { return (Math.floor(px / 3) + Math.floor(py / 2)) % 2 === 0; },
                function (px, py) { return px * py % 2 + px * py % 3 === 0; },
                function (px, py) { return (px * py % 2 + px * py % 3) % 2 === 0; },
                function (px, py) { return ((px + py) % 2 + px * py % 3) % 2 === 0; }];
            function flip(mask) {
                for (var py = 0; py < size; py++)
                    for (var px = 0; px < size; px++) if (!fn[py][px] && MASK[mask](px, py)) m[py][px] = !m[py][px];
            }
            function penalty() {
                var p = 0, dark = 0, py, px, line, col, both = function (t) {
                    p += (t.match(/0{5,}|1{5,}/g) || []).reduce(function (s0, g) { return s0 + g.length - 2; }, 0);
                    var q = "0000" + t + "0000", n = -1;
                    while ((n = q.indexOf("1011101", n + 1)) >= 0)
                        if (q.substr(n - 4, 4) === "0000" || q.substr(n + 7, 4) === "0000") p += 40;
                };
                for (py = 0; py < size; py++) {
                    line = ""; col = "";
                    for (px = 0; px < size; px++) {
                        line += m[py][px] ? "1" : "0"; col += m[px][py] ? "1" : "0";
                        if (m[py][px]) dark++;
                        if (py && px && m[py][px] === m[py - 1][px] && m[py][px] === m[py][px - 1] && m[py][px] === m[py - 1][px - 1]) p += 3;
                    }
                    both(line); both(col);
                }
                return p + Math.floor(Math.abs(dark * 20 - size * size * 10) / (size * size)) * 10;
            }
            var best = 0, bestP = Infinity;
            for (i = 0; i < 8; i++) {
                flip(i); format(i);
                var pn = penalty();
                if (pn < bestP) { bestP = pn; best = i; }
                flip(i);
            }
            flip(best); format(best);
            return m;
        },
        /* the code as SVG, black on white with the quiet zone of 4 modules */
        qrSvg: function (text) {
            var m = P.qr(text);
            if (!m) return "";
            var n = m.length + 8, d = "";
            m.forEach(function (row, y) {
                row.forEach(function (on, x) { if (on) d += "M" + (x + 4) + " " + (y + 4) + "h1v1h-1z"; });
            });
            return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + n + " " + n + "\" shape-rendering=\"crispEdges\" role=\"img\" aria-label=\"QR\">" +
                "<rect width=\"" + n + "\" height=\"" + n + "\" fill=\"#fff\"/><path d=\"" + d + "\" fill=\"#000\"/></svg>";
        },
        chipsHtml: function (chips, B, open, esc, fmtN) {
            if (!Array.isArray(chips) || !chips.length) return "";
            var known = chips.filter(function (c) { return Array.isArray(c) && c[0] >= 0; });
            var avg = known.length ? known.reduce(function (s, c) { return s + c[0]; }, 0) / known.length : 0;
            var h = "<details class=\"shp-det shp-chips\"" + (open ? " open" : "") + "><summary>" + esc(B.chips) +
                "</summary><table class=\"shp-tbl\"><tr>" + B.chipCols.map(function (c) { return "<th>" + esc(c) + "</th>"; }).join("") + "</tr>";
            chips.forEach(function (c, i) {
                if (!Array.isArray(c)) return;
                var rel = c[0] >= 0 && avg > 0 ? c[0] / avg * 100 : null;
                var low = rel !== null && rel < 90;
                h += "<tr" + (low ? " class=\"low\"" : "") + "><td>" + (i + 1) + "</td><td>" + (c[0] >= 0 ? fmtN(c[0] / 1000, 3) : "?") +
                    "</td><td>" + (rel === null ? "?" : fmtN(rel, 0) + " %") + "</td><td>" + fmtN(c[1], 2) + " %</td><td>" + c[2] +
                    "</td><td>" + c[3] + "</td><td>" + c[4] + "</td></tr>";
            });
            return h + "</table><div class=\"shp-hint\">" + esc(B.chipNote) + "</div></details>";
        },
        /* 0.7.8: a search of this firmware that can go on (cut by a restart, a stop, the night mode) */
        /* 0.8.11: the night power modes in firmware order (sh-fan nightmode-<0..3>) */
        NMODES: ["low", "mid", "high", "standby"],
        canGoOn: function (b) {
            return !!(b && !b.old && b.go === 1 && b.state !== "done");
        },
        /* "use-<f>-<v>[-<fan>]" argument of a point */
        useArg: function (p) {
            return p.f + "-" + p.v + (p.fan ? "-" + p.fan : "");
        },
        /* the sh-fan argument for a night form: "off" or "<mode>-<from>-<to>" */
        nightArg: function (mode, from, to) {
            return mode < 0 ? "off" : mode + "-" + from + "-" + to;
        },
        /* what runs now: low | mid | high | boost | standby | stopped | null */
        powerState: function (m, tune) {
            if (!m) return null;
            if (m.softoff === SOFTOFF_API) return "standby";
            if (m.softoff) return "stopped";
            if (m.workmode === 0) return "low";
            if (m.workmode === 1) return "mid";
            if (m.workmode !== 2) return null;
            return tune && tune.boost && tune.profile && tune.profile.mode === 2 ? "boost" : "high";
        },
        /* the profile really runs: rail at the profile voltage (estats PS[5]) */
        boostRuns: function (m, tune) {
            return !!(m && tune && tune.profile && m.railMv && Math.abs(m.railMv - tune.profile.volt) <= 40);
        },
        /* requests for a switch, in order: [{url, body}] */
        powerCommands: function (have, tune, want, runs) {
            var c = [], sys = "/api/v1/system", mode = "/api/v1/mode", sh = "/api/v1/solarhash";
            /* Boost shown but not running (suspended by a safety trip): boost-on re-arms it */
            if (want === have && !(want === "boost" && !runs)) return c;
            if (want === "standby") return [{url: sys, body: {command: "softoff", parameter: "now"}}];
            if (have === "standby" || have === "stopped") c.push({url: sys, body: {command: "softon", parameter: "now"}});
            if (want === "boost") c.push({url: sh, body: {command: "sh-tune", parameter: "boost-on"}});
            if (want === "high" && tune && tune.boost && tune.profile)
                c.push({url: sh, body: {command: "sh-tune", parameter: "boost-off"}});
            if (MODE_OF[have] !== MODE_OF[want])
                c.push({url: mode, body: {command: "workmode", parameter: String(MODE_OF[want])}});
            return c;
        },
        /* ADR-0059: sh-learn.json {"v":1,"mv":,"mhz":[12],"pts":[[mv,chip,mhz,0.001 %,n,degC],..]} ->
         * what the page draws. Errors here in %. */
        curves: function (d, tol) {
            var P = this, rails = [], total = 0;
            if (!d || d.v !== 1 || !d.pts || !d.pts.length) return null;
            d.pts.forEach(function (p) {
                var r = rails.filter(function (x) { return Math.abs(x.mv - p[0]) <= 6; })[0];
                if (!r) { r = {mv: p[0], n: 0, chips: []}; for (var i = 0; i < 12; i++) r.chips.push([]); rails.push(r); }
                if (!r.chips[p[1] - 1]) return;
                r.chips[p[1] - 1].push({f: p[2], e: p[3] / 1000, n: p[4], t: p[5]});
                r.n += p[4];
                total += p[4];
            });
            rails.sort(function (a, b) { return a.mv - b.mv; });
            rails.forEach(function (r) { r.chips = r.chips.map(function (c) { return P.curve(c, 0, tol); }); });
            return {rails: rails, total: Math.round(total / 12), mv: d.mv || 0, mhz: d.mhz || []};
        },
        /* krok 220: what runs now, from estats: the rail (PS[5]) and the lowest MHz of every chip, or null */
        live: function (e) {
            try {
                var r = e.STATS[0], mv = +r.MMID0Summary.Sysinfo.PS[5], f = r.HBinfo.HB_0_Info.CF0_0;
                return mv > 0 && f && f.length === 12 ? {mv: mv, mhz: f.slice()} : null;
            } catch (x) { return null; }
        },
        /* the curves with that rail and MHz; a rail not measured yet comes among the others, empty */
        liveCurves: function (cv, live) {
            if (!live) return cv;
            var rails = cv.rails.slice(), r = {mv: live.mv, n: 0, chips: []}, i;
            if (!rails.some(function (x) { return Math.abs(x.mv - live.mv) <= 6; })) {
                for (i = 0; i < 12; i++) r.chips.push(this.curve([]));
                rails.push(r);
                rails.sort(function (a, b) { return a.mv - b.mv; });
            }
            return {rails: rails, total: cv.total, mv: live.mv, mhz: live.mhz};
        },
        /* one chip on one rail: the points, a curve that never falls with the MHz, and the estimate */
        curve: function (pts, base, tol) { /* base: the MHz before the tuning, else the highest measured; tol: the tolerated errors, % */
            tol = tol || 0.5;
            pts = pts.slice().sort(function (a, b) { return a.f - b.f; });
            var fit = [], n = 0, i, k;
            pts.forEach(function (p) {
                n += p.n;
                fit.push({f: [p.f], e: p.e, w: Math.min(p.n, 20)});
                while ((k = fit.length) > 1 && fit[k - 2].e > fit[k - 1].e) {
                    var b = fit.pop(), a = fit[k - 2];
                    a.e = (a.e * a.w + b.e * b.w) / (a.w + b.w);
                    a.w += b.w;
                    a.f = a.f.concat(b.f);
                }
            });
            var line = [];
            fit.forEach(function (g) { g.f.forEach(function (f) { line.push({f: f, e: g.e}); }); });
            var c = {pts: pts, line: line, n: n, st: "few", slope: null, goal: null, far: null};
            if (!pts.length) return c;
            var lo = line[0], use = pts.slice(0, 4), sw = 0, sf = 0, se = 0, a = 0, b = 0;
            use.forEach(function (p) { var w = Math.min(p.n, 20); sw += w; sf += w * p.f; se += w * p.e; });
            use.forEach(function (p) { var w = Math.min(p.n, 20); a += w * (p.f - sf / sw) * (p.e - se / sw); b += w * (p.f - sf / sw) * (p.f - sf / sw); });
            if (b > 0) c.slope = Math.max(0, a / b);
            if (lo.e < tol) { /* measured: the highest MHz still below the goal */
                c.st = "ok";
                c.goal = lo.f;
                for (i = 1; i < line.length; i++) {
                    if (line[i].e < tol) c.goal = line[i].f;
                    else {
                        c.goal = Math.floor(line[i - 1].f + (tol - line[i - 1].e) / (line[i].e - line[i - 1].e) * (line[i].f - line[i - 1].f));
                        break;
                    }
                }
            } else if (c.slope !== null) {
                /* the firmware gives up on a chip that loses less than 0.1 pp in 12 MHz */
                c.st = c.slope * 12 < 0.1 ? "flat" : "tune";
                if (c.st === "tune") {
                    c.goal = Math.floor(lo.f - (lo.e - tol * 0.9) / c.slope);
                    k = (base || pts[pts.length - 1].f) - 68; /* the tuning takes no more */
                    if (c.goal < k) { c.goal = null; c.far = lo.e - Math.max(0, lo.f - k) * c.slope; c.st = "far"; }
                }
            }
            return c;
        },
        /* errors of a curve at f, null outside of what was measured */
        curveAt: function (c, f) {
            var l = c.line, i;
            if (!l.length || f < l[0].f || f > l[l.length - 1].f) return null;
            for (i = 1; i < l.length; i++)
                if (f <= l[i].f) return l[i].f === l[i - 1].f ? l[i].e : l[i - 1].e + (f - l[i - 1].f) / (l[i].f - l[i - 1].f) * (l[i].e - l[i - 1].e);
            return l[0].e;
        },
        /* is the hour inside [from, to) (over midnight) – same rule as the firmware */
        inWindow: function (h, from, to) {
            if (from === to || h < 0) return false;
            return from < to ? h >= from && h < to : h >= from || h < to;
        }
    };

    var CSS = ".shp{margin:0 0 16px;padding:12px 14px;border-radius:12px;border:1px solid rgba(128,128,128,.35)}" +
        ".shp-ctl.shp-go{color:#bfa0ff}.shp h2{font-size:17px;margin:0 0 4px;font-weight:600}.shp .shp-ctl{font-weight:600;margin:4px 0 8px}#shp-ctlive{white-space:pre-line}" +
        ".shp .shp-btns{display:flex;gap:8px;flex-wrap:wrap;margin:0 0 8px}" +
        ".shp button{min-width:118px;padding:8px 12px;text-align:left;line-height:1.25;border-radius:8px;cursor:pointer;" +
        "border:1px solid rgba(128,128,128,.5);background:transparent;color:inherit;font:inherit}" +
        ".shp button small{display:block;opacity:.7;font-size:12px}" +
        ".shp button.on{border-color:#3ddc84;box-shadow:inset 0 0 0 1px #3ddc84;font-weight:600}" +
        ".shp button:disabled{opacity:.45;cursor:not-allowed}" +
        ".shp label{font-size:13px;opacity:.8;margin-right:8px}.shp select{font:inherit;padding:5px 8px;border-radius:8px;" +
        "border:1px solid rgba(128,128,128,.5);background:transparent;color:inherit}.shp select option{color:#000}" +
        ".shp .shp-hint{font-size:12px;opacity:.75;margin-top:8px}.shp .shp-st{font-size:13px;margin-left:10px}" +
        /* ADR-0054: the QR code stays black on white in every look */
        ".shp .shp-qr{max-width:320px;margin:10px 0}.shp .shp-qr svg{display:block;width:100%;height:auto;border-radius:6px}" +
        ".shp .shp-pr{font-family:monospace;font-size:11px;word-break:break-all;max-width:560px;opacity:.75;margin-bottom:6px}" +
        ".shp .shp-lic input{width:9em;font:inherit;padding:4px 6px}.shp .shp-lic a.shp-small{display:inline-block;text-decoration:none;color:inherit;border:1px solid currentColor;border-radius:8px;padding:9px 14px;font-size:13px;vertical-align:top}" +
        ".shp .shp-st.err{color:#e5484d}.shp .shp-night{margin-top:4px}" +
        ".shp button.shp-small{min-width:0;padding:5px 12px;text-align:center}" +
        ".shp button.shp-del{color:#e5484d;border-color:#5a2326}" +
        ".shp .shp-led{margin-top:12px;border-top:1px solid rgba(128,128,128,.3);padding-top:8px}" +
        ".shp .shp-led input[type=color]{width:44px;height:30px;border:0;background:none;vertical-align:middle}" +
        ".shp .shp-led input[type=range]{vertical-align:middle}.shp .shp-row{margin:6px 0}" +
        ".shp .shp-boost{margin-top:14px;border-top:1px solid rgba(128,128,128,.3);padding-top:10px}" +
        ".shp .shp-lk{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin:0 0 12px}.shp .shp-lk>div{border:1px solid #1d2a22;border-radius:10px;padding:8px 12px;background:#0c1510}" +
        ".shp .shp-lk small{display:block;font-size:12px;color:#8fa397}.shp .shp-lk b{font-size:20px;font-weight:600;font-variant-numeric:tabular-nums;white-space:nowrap}" +
        ".shp .shp-lr{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin:0 0 10px;font-size:13px;color:#8fa397}" +
        ".shp .shp-lm{display:grid;grid-template-columns:minmax(0,2.2fr) minmax(200px,1fr);gap:14px;align-items:start}.shp .shp-lp{border:1px solid #1d2a22;border-radius:10px;background:#08100b;padding:6px}" +
        ".shp .shp-lp svg,.shp .shp-lg svg{display:block;width:100%;height:auto}.shp .shp-ld h4{margin:4px 0 8px;font-size:18px;font-weight:600}" +
        ".shp .shp-lc i{font-style:normal;font-weight:400;font-size:11px;border:1px solid;border-radius:20px;padding:1px 7px;vertical-align:middle;white-space:nowrap}" +
        ".shp .shp-ld dl{display:grid;grid-template-columns:auto 1fr;gap:5px 12px;margin:0;font-size:13px}.shp .shp-ld dt{color:#8fa397}.shp .shp-ld dd{margin:0;text-align:right;font-variant-numeric:tabular-nums}" +
        ".shp .shp-ld small{color:#8fa397;font-size:12px}.shp .shp-ld p{font-size:13px;line-height:1.5;margin:10px 0 0}" +
        ".shp .shp-lg{display:grid;grid-template-columns:repeat(6,minmax(0,1fr));gap:8px;margin-top:12px}.shp .shp-lg button{min-width:0;width:100%;padding:7px 9px;text-align:left}" +
        ".shp .shp-lg span{display:flex;justify-content:space-between;align-items:center;gap:4px}.shp .shp-lg i{font-size:10px;padding:0 6px}.shp .shp-lg svg{margin:4px 0}" +
        ".shp .shp-lg .v{justify-content:flex-end;font-size:12px;font-variant-numeric:tabular-nums;white-space:nowrap}.shp .shp-lg s{color:#8fa397;text-decoration:none}" +
        ".shp-lring.on{animation:shpring 1.6s ease-in-out infinite}@keyframes shpring{50%{stroke-opacity:.2}}@media (prefers-reduced-motion:reduce){.shp-lring.on{animation:none}}" +
        "@media (max-width:900px){.shp .shp-lm{grid-template-columns:minmax(0,1fr)}.shp .shp-lg{grid-template-columns:repeat(3,minmax(0,1fr))}.shp .shp-lk{grid-template-columns:1fr 1fr}}" +
        "@media (max-width:480px){.shp .shp-lg{grid-template-columns:1fr 1fr}.shp .shp-lk b{font-size:17px}}" +
        ".shp h3{font-size:15px;margin:0 0 6px;font-weight:600}.shp .shp-tbl{border-collapse:collapse;margin-top:8px;font-size:13px}" +
        ".shp .shp-tbl th,.shp .shp-tbl td{padding:4px 10px;text-align:right;border-bottom:1px solid rgba(128,128,128,.25);white-space:nowrap}" +
        ".shp .shp-tbl tr.on td,.shp .shp-tbl tr.ok td{color:#3ddc84}.shp .shp-best{margin-top:10px;font-size:14px}" +
        ".shp .shp-cur{color:#3ddc84;font-weight:600}.shp .shp-weak{margin-top:6px;color:#f5a524}.shp .shp-det{margin-top:10px}" +
        ".shp .shp-how li{margin:4px 0;font-size:13px;line-height:1.45}.shp ul.shp-how{margin:6px 0 0;padding-left:20px}" +
        ".shp .shp-det summary{cursor:pointer;font-size:13px;opacity:.85}.shp .shp-chipwd{margin-top:8px;color:#f5a524}" +
        ".shp .shp-chipwd.err{color:#e5484d;font-weight:600}" +
        ".shp .shp-tbl tr.low td{color:#f5a524}.shp .shp-chips{margin-top:6px}" +
        ".shp .shp-hl{margin-top:10px}.shp .shp-hl.warn>button{color:#f5a524}.shp .shp-hl .shp-tbl td:first-child{text-align:left}";

    /* mount the widget into an element; opt.lang() -> "cs" | "en", opt.fetch, opt.now() -> Date,
       opt.fed: the page hands over estats (W.feed) and the sh-fan read (W.feedFan), the widget
       itself only reads sh-tune once a minute (0.6.3: fewer requests on the chip page) */
    /* krok 214 (Libor 25. 12. 9:04: "tak vysoké TH/s tam nejde nastavit"): what a point gives. The verified TH/s of
       a 5 min window are luck by +-10 % (7,65 for a real 6,7), so: the speed of the chips less their errors,
       and the verified ones only of the final, 2x 15 min, when they are lower */
    P.useful = function (q) {
        var u = +q.spd > 0 ? q.spd * (1 - (+q.e || 0) / 100) : +q.ths || 0;
        return (q.k === "final" || q.k === "down" || q.why === "lost") && q.nv && +q.ths > 0 ? Math.min(u, +q.ths) : u;
    };
    /* the measurement the running Boost came from: Použít may have gone up to 20 MHz lower (ADR-0026) */
    P.runningPoint = function (pts, f, v, fan) {
        var hit = null;
        (pts || []).forEach(function (q) {
            var d = q.f - f;
            if (q.ok && (q.k === "measure" || q.k === "final") && q.v === v && (+q.fan || 0) === (+fan || 0) && d >= 0 && d <= 20 && (!hit || d < hit.f - f)) hit = q;
        });
        return hit;
    };
    P.mount = function (el, opt) {
        opt = opt || {};
        var doc = el.ownerDocument || root.document;
        var fetchF = opt.fetch || root.fetch.bind(root), lang = opt.lang || function () { return "cs"; };
        var setT = opt.setTimeout || root.setTimeout, AC = root.AbortController;
        var state = {est: null, tune: null, night: null, busy: false, status: "", err: false, readAt: 0,
            boost: null, boostAt: 0, boostSeen: "", sure: 0, dropSure: "", dropAt: 0, fan2: null, etaAt: 0, useFv: "", ledOpen: false, ledDraft: null, ledPick: null,
            health: null, hlOpen: false, hsure: 0, src: null,
            ticker: null};
        var W = {};
        try { state.ledPick = JSON.parse(root.localStorage.getItem("sh_led_pick")); } catch (e) { state.ledPick = null; }

        if (doc && !doc.getElementById("shp-css") && doc.createElement) {
            var st = doc.createElement("style");
            st.id = "shp-css";
            st.textContent = CSS;
            (doc.head || doc.body).appendChild(st);
        }
        el.className = (el.className ? el.className + " " : "") + "shp";

        function fetchT(url, o, ms) {
            o = o || {};
            if (!AC) return fetchF(url, o);
            var ac = new AC(), k, oo = {};
            for (k in o) oo[k] = o[k];
            oo.signal = ac.signal;
            var t = setT(function () { ac.abort(); }, ms);
            return fetchF(url, oo).then(function (r) { root.clearTimeout && root.clearTimeout(t); return r; },
                function (e) { root.clearTimeout && root.clearTimeout(t); throw e; });
        }
        var RETRY = [1500, 3000];
        /* 0.7.4: a retry is 1 or 2 bytes longer (spaces after the JSON). 4. 12. every write
           that hung 30 s had a body of exactly 45 B and the same request sent again hung
           again; a request of another length went through (ADR-0022). */
        function post(url, body, ms, attempt) {
            attempt = attempt || 0;
            return fetchT(url, {method: "POST", cache: "no-store", headers: {"Content-Type": "application/json"},
                /* krok 97: a 45-byte body never goes out (ADR-0022), not even the first time */
                body: JSON.stringify(body) + new Array(attempt + 1).join(" ") + (JSON.stringify(body).length === 45 ? " " : "")}, ms || 8000).then(function (r) {
                if (r.status === 401 || r.status === 403) throw {login: true, message: "HTTP " + r.status};
                if (r.status >= 500) throw {retry: true, message: "HTTP " + r.status};
                if (!r.ok) throw {message: "HTTP " + r.status};
                return r.json();
            }, function (e) {
                throw {retry: true, message: e && e.message || String(e)};
            }).catch(function (e) {
                if (e && e.retry && attempt < RETRY.length)
                    return W.wait(RETRY[attempt]).then(function () { return post(url, body, ms, attempt + 1); });
                throw e;
            });
        }
        W.wait = function (ms) { return new Promise(function (r) { setT(r, ms); }); };

        function esc(s) {
            return String(s).replace(/[&<>"]/g, function (c) { return {"&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;"}[c]; });
        }
        function render() {
            var T = TXT[lang()] || TXT.cs, s = P.powerState(state.est, state.tune), html, line;
            line = s === "stopped" ? T.stopped.replace("{r}", state.est.softoff) : s ? T.names[s] + " (" + T.subs[s] + ")" : T.unknown;
            /* 0.7.11 (ADR-0028): the line follows what mm_miner does with the Boost (LOW[..]) */
            var gl = s === "boost" && state.tune.low;
            if (gl && gl.state === "stop") line = T.boostStop;
            else if (gl && gl.state === "wait") line = T.boostRetry.replace("{t}", P.clock(gl.s - since()));
            else if (gl && gl.state === "ramp") line = T.boostRamp;
            else if (s === "boost" && !P.boostRuns(state.est, state.tune)) line = T.boostWait;
            if (line === T.boostWait || line === T.boostRamp) line += " (" + T.running.replace("{t}", P.clock(lineFor(line))) + ")";
            else state.lineKey = null;
            var au0 = state.tune && state.tune.auto;
            if (au0 && au0.state === "run" && (s === "high" || s === "boost")) line = T.testing;
            if (au0 && au0.state === "use" && (s === "high" || s === "boost")) line = T.applying;
            if (au0 && au0.state === "chip" && (s === "high" || s === "boost")) line = T.ct.tuning;
            var n = state.night, hour = (opt.now ? opt.now() : new Date()).getHours();
            if (n && n.mode >= 0 && P.inWindow(hour, n.from, n.to) && s !== "standby")
                line += " · " + T.nightNow.replace("{m}", T.names[P.NMODES[n.mode] || "low"]).replace("{t}", n.to);
            /* krok 126 (Libor 22. 12.: the tuning of chips belongs on the Chips page): that panel alone */
            if (opt.only === "chiptune") {
                paint("<span class=\"shp-st" + (state.err ? " err" : "") + "\">" + esc(state.status) + "</span>" + jobPart(T.bt) + chipTuneHtml(T.ct, T.bt, s) +
                    (state.lic && !state.lic.unlocked ? "" : curvesHtml(T.lc)));
                return;
            }
            html = "<h2>" + esc(T.title) + "</h2><div class=\"shp-ctl\" id=\"shp-now\">" + esc(T.now.replace("{s}", line)) + "</div>" +
                "<div class=\"shp-btns\">";
            ["low", "mid", "high", "boost", "standby"].forEach(function (k) {
                /* ADR-0056: a supply without PD gets what it passed in the test; "full" = as with PD */
                var noPd = state.src && state.src.state !== "full" &&
                    (k === "high" || k === "boost" || (k === "mid" && state.src.state !== "mid"));
                var dis = state.busy || !state.est || noPd || (k === "boost" && !(state.tune && state.tune.profile && state.tune.profile.mode === 2));
                html += "<button type=\"button\" data-k=\"" + k + "\"" + (k === s ? " class=\"on\"" : "") + (dis ? " disabled" : "") + (noPd ? " title=\"" + esc(T.noPdTip) + "\"" : "") + ">" +
                    esc(T.names[k]) + "<small>" + esc(T.subs[k]) + "</small></button>";
            });
            html += "</div>";
            if (n && n.known) {
                var dis = state.busy ? " disabled" : "", hours = function (id, v) {
                    var h = "<select id=\"" + id + "\"" + dis + ">";
                    for (var i = 0; i < 24; i++) h += "<option value=\"" + i + "\"" + (i === v ? " selected" : "") + ">" + (i < 10 ? "0" : "") + i + ":00</option>";
                    return h + "</select>";
                };
                html += "<div class=\"shp-night\"><label for=\"shp-nm\">" + esc(T.night) + "</label>" +
                    "<select id=\"shp-nm\"" + dis + ">" +
                    "<option value=\"-1\"" + (n.mode < 0 ? " selected" : "") + ">" + esc(T.nightOff) + "</option>" +
                    /* 0.8.11 (Libor 12. 12.): also High and Standby */
                    P.NMODES.map(function (k, i) {
                        return "<option value=\"" + i + "\"" + (n.mode === i ? " selected" : "") + ">" + esc(T.nightOn.replace("{m}", T.names[k])) + "</option>";
                    }).join("") + "</select>" +
                    " <label for=\"shp-nf\">" + esc(T.from) + "</label>" + hours("shp-nf", n.from) +
                    " <label for=\"shp-nt\">" + esc(T.to) + "</label>" + hours("shp-nt", n.to) +
                    " <button type=\"button\" id=\"shp-nsave\" class=\"shp-small\"" + dis + ">" + esc(T.save) + "</button>" +
                    "<div class=\"shp-hint\">" + esc(T.nightHint) + "</div></div>";
            }
            html += "<span class=\"shp-st" + (state.err ? " err" : "") + "\">" + esc(state.status) + "</span>";
            var cw = state.tune && state.tune.chips;
            if (cw && cw.state !== "ok") {
                var what = cw.chip ? T.chipDead.replace("{c}", cw.chip) : T.chipShort;
                html += cw.state === "restart" ?
                    "<div class=\"shp-chipwd\">" + esc(T.chipRestart.replace("{c}", what).replace("{n}", cw.n)) + "</div>" :
                    "<div class=\"shp-chipwd err\">" + esc(T.chipGaveUp.replace("{c}", what.charAt(0).toUpperCase() + what.slice(1))) + "</div>";
            }
            var lo = state.tune && state.tune.boost && state.tune.profile && state.tune.low;
            if (lo && lo.state !== "ramp") {
                var lt = lo.state === "wait" ? T.lowWait : lo.state === "stop" ? T.lowStop : T.lowRun;
                if (!state.tune.profile.freq) lt = lt.replace(" ({f} MHz)", ""); /* ADR-0092: without its own frequency */
                html += "<div class=\"shp-chipwd" + (lo.state === "run" ? "" : " err") + "\">" +
                    esc(lt.replace("{n}", lo.n).replace("{f}", state.tune.profile.freq - lo.n).replace("{t}", P.clock(lo.s - since()))) + "</div>";
            }
            html += healthHtml(T.hl);
            html += ledHtml(T.led);
            html += boostHtml(T.bt, s);
            if (opt.only !== "power") html += chipTuneHtml(T.ct, T.bt, s);
            var hint = state.tune ? (state.tune.profile ?
                (state.tune.profile.freq ? T.profile : T.profileFac).replace("{f}", state.tune.profile.freq).replace("{v}", state.tune.profile.volt) : T.noProfile) + " " : "";
            html += "<div class=\"shp-hint\">" + esc(hint + T.hint) + "</div>";
            paint(html);
        }
        /* krok 110 (Libor 19. 12. 22:18): a redraw keeps the page where it was scrolled to */
        function paint(html) {
            var w = (doc && doc.defaultView) || root, sx = (w && w.pageXOffset) || 0, sy = (w && w.pageYOffset) || 0;
            el.innerHTML = html;
            if (w && w.scrollTo && ((w.pageYOffset || 0) !== sy || (w.pageXOffset || 0) !== sx)) w.scrollTo(sx, sy);
        }
        function status(text, err) { state.status = text || ""; state.err = !!err; render(); }

        /* 0.7.2 Boost (the result of the firmware's search, ADR-0017) */
        function fmtN(v, d) { return Number(v).toFixed(d).replace(".", lang() === "cs" ? "," : "."); }
        /* seconds since the last sh-tune read */
        function since() { return Math.floor((Date.now() - state.etaAt) / 1000); }
        /* the countdown lines of a running job (redrawn every second by the ticker) */
        function liveText(B, au) {
            var t = [], d = since();
            /* 0.8.16 krok 85: the time left goes down every second (before: "about {m} min") */
            /* krok 214 (Libor 25. 12. 8:58: "žádný čas to neukazuje, je tam 0:00") */
            if (au.eta !== undefined && au.eta - d <= 0) t.push(B.overS.replace("{t}", P.clock(Math.max(1, Math.floor((Date.now() - (state.jobAt || Date.now())) / 1000)))));
            else if (au.eta !== undefined && au.state === "use") t.push(B.useLeftS.replace("{t}", P.clock(au.eta - d)));
            else if (au.eta !== undefined && au.state === "run") t.push(B.runLeft.replace("{t}", P.clock(au.eta - d)));
            if (au.step && au.step.to && au.step.s - d > 0)
                t.push(B.step.replace("{to}", au.step.to).replace("{s}", au.step.s - d));
            else if (au.win && au.win - d > 0)
                t.push(B.win.replace("{s}", au.win - d));
            return t.join(" ");
        }
        /* 0.7.8: the power limit of the search, "140" without a file (ADR-0052) */
        function capText(b) {
            return fmtN(b && b.cap > 0 ? b.cap : 140, b && b.cap > 0 && b.cap % 1 ? 1 : 0);
        }
        function jobPart(B) {
            var au = state.tune && state.tune.auto, last = au && au.last;
            if (au && (au.state === "run" || au.state === "use")) return "<div class=\"shp-boost shp-job\">" + jobHtml(B, au, state.boost) + "</div>";
            return last && last.job === "use" && last.why !== "ok" ? "<div class=\"shp-st err\">" + esc(B.use[last.why] || B.use.other.replace("{w}", B.why[last.why] || last.why)) + "</div>" : "";
        }
        /* the running search or Použít, step by step with the time left. krok 213 (Libor 25. 12.: "nemůže přece
           zapnout profil na stránce čipy a ukazovat průběh na stránce výkon"): on both pages */
        function jobHtml(B, au, b) {
            var html = "";
            if (au.state === "run") {
                var left = au.eta !== undefined ? Math.max(60, au.eta - since()) : b && b.eta_s ? b.eta_s : null;
                var at = au.at || {f: "?", v: "?", fan: "?"};
                html += "<div class=\"shp-ctl shp-go\">" + esc(B.run.replace("{ph}", (B.ph[au.ph] || "").replace("{cap}", capText(b))).replace("{f}", at.f).replace("{v}", at.v)
                        .replace("{fan}", at.fan).replace("{i}", au.i + 1).replace("{m}", left ? P.leftText(left, B) : "?")) + "</div>" +
                    "<div class=\"shp-ctl shp-go\" id=\"shp-live\">" + esc(liveText(B, au)) + "</div>" +
                    "<div class=\"shp-hint\">" + esc(B.runNote) + "</div>" +
                    "<button type=\"button\" id=\"shp-bstop\" class=\"shp-small\"" + (state.busy ? " disabled" : "") + ">" + esc(B.stop) + "</button>";
            } else {
                var fv = state.useFv.split("-"), ua = au.at || {f: fv[0] || "?", v: fv[1] || "?", fan: +fv[2] || 0};
                /* 0.7.10 (ADR-0027, Libor 10. 12.: "pořád musí ukazovat, co dělá a jak dlouho"): step and time left */
                html += "<div class=\"shp-ctl shp-go\">" + esc(B.using.replace("{f}", ua.f).replace("{v}", ua.v)
                        .replace("{fan}", ua.fan ? B.usingFan.replace("{t}", ua.fan) : "")) + "</div>";
                if (au.ph && B.usePh[au.ph])
                    html += "<div class=\"shp-ctl shp-go\">" + esc(B.usePh[au.ph].replace("{t}", ua.fan || "?") + ".") + "</div>"; /* the time left: live line */
                if (au.tryF)
                    html += "<div class=\"shp-st err\">" + esc(B.useTry.replace("{d}", ua.f - au.tryF).replace("{f}", au.tryF)) + "</div>";
                html += "<div class=\"shp-ctl shp-go\" id=\"shp-live\">" + esc(liveText(B, au)) + "</div>";
            }
            return html;
        }
        /* ADR-0091 (Libor 27. 12. 19:29: "musí to tam být napsané"): after a new installation the Nano
           calibrates for 70 min; until then the rail is Canaan's and neither a search nor a tuning works.
           The first step after 10 min, then 11 of 5 min */
        P.caliLeft = function (p) { return p < 10 ? 70 : Math.max(5, Math.ceil((80 - p) / 7) * 5 + 5); };
        function caliHtml(B) {
            var c = state.est && state.est.cali;
            return typeof c === "number" ? "<div class=\"shp-st err\">" + esc(B.cali.replace("{m}", P.caliLeft(c))) + "</div>" : "";
        }
        function boostHtml(B, s) {
            var au = state.tune && state.tune.auto, running = au && au.state === "run", using = au && au.state === "use";
            var b = state.boost, busyJob = running || using, prof = state.tune && state.tune.profile;
            var canRun = (s === "high" || s === "boost") && !state.busy, html = "<div class=\"shp-boost\"><h3>" + esc(B.title) + "</h3>" + caliHtml(B);
            if (running || using) html += jobHtml(B, au, b);
            else {
                var last = au && au.last, goOn = P.canGoOn(b);
                if (b && b.state === "run") html += "<div>" + esc(B.ended.lost.replace("{d}", b.when || "?")) + "</div>";
                else if (b && !b.old && B.ended[b.state] && b.when)
                    html += "<div>" + esc(B.ended[b.state].replace("{d}", b.when).replace("{w}", b.why ? B.why[b.why] || b.why : B.whyOld)) + "</div>";
                if (b && b.old) html += "<div>" + esc(B.old) + "</div>";
                if (b && !b.old && b.state === "done" && !b.best) html += "<div>" + esc(((b.points || []).some(function (q) { return q.ok; }) ? B.noneFinal : B.noneKept).replace("{cap}", capText(b))) + "</div>";
                if (b && !b.old && b.cut > 0)
                    html += "<div class=\"shp-st err\">" + esc(B.cut.replace("{cut}", fmtN(b.cut, 1)).replace("{cap}", capText(b))) + "</div>";
                if (goOn) html += "<div>" + esc(B.goOn.replace("{n}", (b.points || []).length).replace("{i}", b.i || 0)) + "</div>";
                if (last && last.job === "use" && last.why !== "ok")
                    html += "<div class=\"shp-st err\">" + esc(B.use[last.why] || B.use.other.replace("{w}", B.why[last.why] || last.why)) + "</div>";
                var sure = state.sure && Date.now() - state.sure < 8000, nsure = state.nsure && Date.now() - state.nsure < 8000;
                html += "<button type=\"button\" id=\"shp-bmeasure\" class=\"shp-small\"" + (canRun ? "" : " disabled") + ">" +
                    esc(goOn ? (sure ? B.resumeSure : B.resume.replace("{n}", (b.points || []).length)) : sure ? B.sure : B.measure) + "</button>";
                if (goOn)
                    html += " <button type=\"button\" id=\"shp-bnew\" class=\"shp-small\"" + (canRun ? "" : " disabled") + ">" +
                        esc(nsure ? B.freshSure : B.fresh) + "</button>";
                if (sure && nightSoon() !== null) html += " <span class=\"shp-st err\">" + esc(B.nightSoon.replace("{t}", nightSoon())) + "</span>";
                if (!canRun && !state.busy) html += " <span class=\"shp-hint\">" + esc(B.needHigh) + "</span>";
            }
            var p = b && b.best;
            if (p) {
                var pu = P.useful({k: "final", nv: p.nv, ths: p.ths, spd: p.spd, e: p.e});
                var cur = prof && prof.freq === p.f && prof.volt === p.v && state.fan2 === p.fan;
                /* 0.7.9 (ADR-0026): Použít went a few MHz lower to hold the limit */
                var low = !cur && prof && state.tune.boost && prof.volt === p.v && state.fan2 === p.fan &&
                    prof.freq < p.f && p.f - prof.freq <= 20;
                html += "<div class=\"shp-best\"><b>" + esc(B.best.replace("{f}", p.f).replace("{v}", p.v).replace("{fan}", p.fan)) + "</b> " +
                    (cur ? "<span class=\"shp-cur\">" + esc(B.cur) + "</span>" :
                     low ? "<span class=\"shp-cur\">" + esc(B.curLow.replace("{d}", p.f - prof.freq).replace("{f}", prof.freq)) + "</span>" :
                        "<button type=\"button\" class=\"shp-small\" data-use=\"" + esc(P.useArg(p)) + "\"" +
                        (canRun && !busyJob ? "" : " disabled") + ">" + esc(B.useBtn) + "</button>") +
                    "<div>" + esc(B.bestVals.replace("{w}", fmtN(p.w, 1)).replace("{ths}", fmtN(pu, 3)).replace("{jth}", fmtN(pu ? p.w / pu : p.jth, 2))
                        .replace("{e}", fmtN(p.e, 2)).replace("{t}", p.t).replace("{ta}", p.ta)) + "</div>" +
                    "<div class=\"shp-hint\">" + esc(B.bestMore.replace("{n}", p.n || 2).replace("{spd}", fmtN(p.spd, 3))
                        .replace("{fr}", p.fr || "?").replace("{f}", p.f).replace("{c}", p.c).replace("{ew}", fmtN(p.ew, 2))) + "</div>";
                (p.weak || []).forEach(function (w) {
                    html += "<div class=\"shp-weak\">" + esc(B.weak.replace("{c}", w.c).replace("{e}", fmtN(w.e, 1))) + "</div>";
                });
                if (p.weak && p.weak.length) html += "<div class=\"shp-hint\">" + esc(B.weakHow) + "</div>";
                html += P.chipsHtml(p.chips, B, state.chipsOpen, esc, fmtN);
                html += "</div>";
            }
            var pts = b && !b.old && b.points ? b.points : [];
            if (pts.length) {
                html += "<details class=\"shp-det\"" + (state.detOpen ? " open" : "") + "><summary>" + esc(B.details.replace("{n}", pts.length)) +
                    "</summary><table class=\"shp-tbl\"><tr>" + B.cols.map(function (c) { return "<th>" + esc(c) + "</th>"; }).join("") + "</tr>";
                var run = state.tune && state.tune.boost && prof ? P.runningPoint(pts, prof.freq, prof.volt, state.fan2) : null; /* krok 214 */
                var offered = {}, delOk = !busyJob && !P.canGoOn(b) && !state.busy;
                var delCell = function (q) {
                    if (!q.fan) return "";
                    if (run && P.useArg(run) === P.useArg(q)) return "";
                    var fv = q.f + "-" + q.v + "-" + q.fan, sure = state.dropSure === fv && Date.now() - state.dropAt < 8000;
                    return "<button type=\"button\" class=\"shp-small shp-del\" data-drop=\"" + esc(fv) + "\"" + (delOk ? "" : " disabled") + ">" +
                        esc(sure ? B.delSure : B.delBtn) + "</button>";
                };
                pts.forEach(function (q) {
                    /* 0.7.10 (Libor 10. 12.: "proč nejde vybrat jiné měření?"): Použít at every measurement
                       that passed (within the limits), once per setting; not where errors or the limit were */
                    var key = P.useArg(q), useCell = "", runs = run && P.useArg(run) === key;
                    if (q.ok && (q.k === "measure" || q.k === "final") && !offered[key]) {
                        offered[key] = 1;
                        useCell = runs ?
                            "<span class=\"shp-cur\">" + esc(prof.freq === q.f ? B.cur : B.curLow.replace("{d}", q.f - prof.freq).replace("{f}", prof.freq)) + "</span>" :
                            "<button type=\"button\" class=\"shp-small\" data-use=\"" + esc(key) + "\"" +
                                (canRun && !busyJob ? "" : " disabled") + ">" + esc(B.useBtn) + "</button>";
                    }
                    html += "<tr" + (q.ok ? " class=\"ok\"" : "") + "><td>" + q.f + "</td><td>" + (q.fr || "?") + "</td><td>" + q.v + "</td><td>" + q.fan +
                        "</td><td>" + fmtN(q.w, 1) + "</td><td>" + fmtN(P.useful(q), 3) + "</td><td>" + fmtN(P.useful(q) ? q.w / P.useful(q) : q.jth, 2) + "</td><td>" + fmtN(q.e, 2) +
                        " %</td><td>" + q.t + " / " + q.ta + "</td><td>" + q.c + ": " + fmtN(q.ew, 2) + " %</td><td>" + fmtN(q.spd, 3) +
                        "</td><td>" + esc(B.kind[q.k] || q.k || "") + "</td><td>" + esc(B.verdict[q.why] || q.why || "") + "</td><td>" + useCell + "</td><td>" + delCell(q) + "</td></tr>";
                });
                html += "</table><div class=\"shp-hint\">" + esc(B.delHint) + "</div></details>";
            } else if (!b && !busyJob) {
                html += "<div class=\"shp-hint\">" + esc(B.none) + "</div>";
            }
            /* 0.7.10 (Libor 10. 12.: "popis je strašně nepřehledný"): short points, folded */
            html += "<details class=\"shp-det shp-how\"" + (state.howOpen ? " open" : "") + "><summary>" + esc(B.howTitle) + "</summary><ul class=\"shp-how\">" +
                B.how.map(function (t) { return "<li>" + esc(t) + "</li>"; }).join("") + "</ul></details>";
            return html + "</div>";
        }
        /* ADR-0051: chip-by-chip tuning and "Laděný" of the running profile */
        function chipTuneHtml(C, B, s) {
            C = tolTxt(C);
            var au = state.tune && state.tune.auto, running = au && au.state === "chip", c = state.ct;
            var html = "<div class=\"shp-boost\"><h3>" + esc(C.title) + "</h3>" + caliHtml(B), dis = state.busy ? " disabled" : "";
            var moved = function (off, start) {
                return (off || []).map(function (v, i) {
                    var d = v - ((start || [])[i] || 0);
                    return d ? C.chip.replace("{c}", i + 1).replace("{o}", (d > 0 ? "+" : "−") + Math.abs(d)) : "";
                }).filter(Boolean).join(", ");
            };
            if (running) {
                var old = c && (c.state === "done" || c.state === "stopped" || c.state === "noprofile" || c.state === "full");
                if (!c || old) html += "<div class=\"shp-ctl shp-go\">" + esc(C.starting) + "</div>";
                else if (c.state === "pause") html += "<div class=\"shp-st err\">" + esc(C.pause) + "</div>";
                else if (c.why && c.phase === "check") html += "<div class=\"shp-ctl shp-go\">" + esc(ctWhy(C.last, c)) + "</div>";
                else if (C[c.phase]) html += "<div class=\"shp-ctl shp-go\">" + esc(ctStep(c, C)) + "</div>";
                if (c && !old && c.stall_s >= 720 && !c.why) html += "<div class=\"shp-ctl shp-go\">" + esc(C.stall.replace("{a}", mins(c.stall_s)).replace("{b}", mins(c.stall_max))) + "</div>";
                /* 0.8.38 (Libor 22. 12. 19:50): every step shows what it does and its running time */
                html += "<div class=\"shp-ctl shp-go\" id=\"shp-ctlive\">" + esc(chipLive(C).join("\n")) + "</div>";
                if (c) html += "<div class=\"shp-ctl\">" + esc(C.kept.replace("{n}", c.kept) + " " + moved(c.conf, c.from || c.start)) + "</div>" + chipErrs(C, c);
                html += "<button type=\"button\" id=\"shp-cstop\" class=\"shp-small\"" + dis + ">" + esc(C.stop) + "</button> " + logBtn(C);
                return html + "</div>";
            }
            var t = state.tuned, canRun = (s === "low" || s === "mid" || s === "high" || s === "boost") && !state.busy && !(au && au.state !== "idle");
            if (c && (c.state === "done" || c.state === "stopped" || c.state === "noprofile" || c.state === "full")) html += "<div>" + esc(c.hold && c.why === 3 && c.state === "stopped" ? C.holdStop : C[c.state] + (c.why ? " " + ctWhy(C.why, c) : "")) + "</div>" + ctOver(C, c) + chipErrs(C, c);
            /* ADR-0089 (Libor 27. 12. 19:00): 2 W were added; the next 2 W only when it is started again */
            var step = c && c.state === "done" && c.hold === 3 && !c.why && c.kept > 0 && c.w1 > 0, topped = step && c.top > 0 && c.w1 > c.top - 10;
            if (step) html += "<div class=\"shp-st\">" + esc((topped ? C.moreTop : C.moreWait).replace("{d}", fmtN(Math.max(0, c.w1 - c.w0) / 10, 1)).replace("{w}", fmtN(c.w1 / 10, 1)).replace("{t}", Math.round(c.top / 10))) + "</div>";
            if (t) {
                var sure = state.dsure && Date.now() - state.dsure < 8000;
                html += "<div class=\"shp-ctl\">" + esc((t.on ? C.tunedOn : C.tunedOff).replace(/(Laděný|Tuned)/, "$1" + (t.nth > 1 || state.tunedN > 1 ? " " + (t.nth || 1) : ""))) + " " + esc(moved(t.off, c && c.start)) + "</div>" +
                    "<button type=\"button\" id=\"shp-ctoggle\" class=\"shp-small\"" + dis + ">" + esc(t.on ? C.off : C.on) + "</button> " +
                    "<button type=\"button\" id=\"shp-cdrop\" class=\"shp-small\"" + dis + ">" + esc(sure ? C.dropSure : C.drop) + "</button> ";
            }
            /* ADR-0054: without the paid mode only the panel that unlocks it (0.8.33: no switch of a
             * tuned profile either) */
            if (state.lic && !state.lic.unlocked) return licHtml((TXT[lang()] || TXT.cs).lic);
            var ask = state.csure && Date.now() - state.csure < 8000;
            /* ADR-0064 (Libor 23. 12. 23:07): two kinds to choose from */
            var kind = kindNow(), hold = kind !== "least"; /* ADR-0075: three kinds */
            html += "<div class=\"shp-ctl\">" + esc(C.kind) + ": <select id=\"shp-ckind\"" + (canRun ? "" : " disabled") + ">" + ["hold", "more", "least"].map(function (k) {
                return "<option value=\"" + k + "\"" + (k === kindNow() ? " selected" : "") + ">" + esc(C.kinds[k]) + "</option>";
            }).join("") + "</select></div>";
            if (state.tunedN >= 5) { html += "<div class=\"shp-st err\">" + esc(C.full) + "</div>"; canRun = false; }
            html += (kind === "more" ? addHtml(C, !canRun) : hold ? "" : tolHtml(C, !canRun)) + "<button type=\"button\" id=\"shp-cstart\" class=\"shp-small\"" + (canRun ? "" : " disabled") + ">" + esc(ask ? hold ? C[kind + "Sure"].replace("{n}", addNow()) : C.sure : C.start) + "</button>";
            html += "<div class=\"shp-hint\">" + esc((hold ? C[kind + "Intro"].replace("{n}", addNow()) : C.intro) + " " + C.need) + "</div><div class=\"shp-ctl\">" + logBtn(C) + "</div>";
            return html + "</div>" + licHtml((TXT[lang()] || TXT.cs).lic);
        }
        function logBtn(C) { return "<button type=\"button\" id=\"shp-clog\" class=\"shp-small\"" + (state.ctLog ? " disabled" : "") + ">" + esc(C.log.btn) + "</button>"; }
        function kindNow() { var c = state.ct; return state.ckind || (c && c.state === "done" && c.hold === 3 && !c.why ? "more" : "hold"); }
        /* ADR-0062: the tolerated errors in 0.1 %: of the tuning that runs, else what the user picked */
        function tolNow() {
            var c = state.ct, run = c && c.state !== "done" && c.state !== "stopped" && c.state !== "noprofile" && c.state !== "full";
            if (run && !c.hold) return c.tol || 5; /* a tuning of 0.8.47 has no number */
            return state.ctol || c && !c.hold && c.tol || 8; /* 0.8 %: Libor 23. 12. 20:10 */
        }
        /* the texts with that number instead of 0.5 % (and the goal of the first stage) */
        function tolTxt(o) {
            var t = tolNow(), n = function (v) { v = (v / 10).toFixed(v % 10 ? 1 : 0); return lang() === "en" ? v : v.replace(".", ","); };
            function f(x) {
                if (typeof x === "string") return x.replace(/\b0[.,]5 %/g, n(t) + " %").replace("{f} %", n(Math.max(10, t + 2)) + " %");
                if (Array.isArray(x)) return x.map(f);
                if (!x || typeof x !== "object") return x;
                var y = {};
                Object.keys(x).forEach(function (k) { y[k] = f(x[k]); });
                return y;
            }
            return f(o);
        }
        function tolHtml(C, off) {
            var h = "<div class=\"shp-ctl\">" + esc(C.tol) + ": <select id=\"shp-ctol\"" + (off ? " disabled" : "") + ">", v;
            for (v = 5; v <= 15; v++) h += "<option value=\"" + v + "\"" + (v === tolNow() ? " selected" : "") + ">" + fmtN(v / 10, 1) + " %</option>";
            return h + "</select></div>";
        }
        /* ADR-0094 (Libor 28. 12.: "nastavit ručně od 1 do 10 W po 1 W"): W one start of "more TH/s" may
           add: what was picked, else as the last time, else 2 */
        function addNow() {
            var c = state.ct, a = state.cadd || c && c.hold === 3 && c.add;
            return a >= 1 && a <= 10 ? a : 2;
        }
        function addHtml(C, off) {
            var h = "<div class=\"shp-ctl\">" + esc(C.moreAdd) + ": <select id=\"shp-cadd\"" + (off ? " disabled" : "") + ">", v;
            for (v = 1; v <= 10; v++) h += "<option value=\"" + v + "\"" + (v === addNow() ? " selected" : "") + ">" + v + " W</option>";
            return h + "</select></div>";
        }
        /* ADR-0058: the errors of the chips before the tuning and now */
        function chipErrs(C, c) {
            if (!c.err || !c.err0) return "";
            var pct = function (v, d) { var s = (v / 1000).toFixed(d); return lang() === "en" ? s : s.replace(".", ","); };
            var avg = function (a) { return a.reduce(function (x, y) { return x + y; }, 0) / a.length; };
            var lines = c.hold ? holdLines(C, c, pct(avg(c.err0), 2), pct(avg(c.err), 2)) : [C.errs.replace("{a}", pct(avg(c.err0), 2)).replace("{b}", pct(avg(c.err), 2))
                .replace("{n}", c.err.filter(function (v) { return v < tolNow() * 100; }).length)];
            if (!state.learn) c.err.forEach(function (v, i) {
                lines.push(C.row.replace("{c}", i + 1).replace("{a}", pct(c.err0[i], 2)).replace("{b}", pct(v, 2)) + (C.res[(c.res || [])[i]] || ""));
            });
            if (c.w0 > 0 && c.w1 > 0) lines.push(C.watts.replace("{a}", pct(c.w0 * 100, 1)).replace("{b}", pct(c.w1 * 100, 1)));
            return "<div class=\"shp-ctl\" style=\"white-space:pre-line\">" + esc(lines.join("\n")) + "</div>";
        }
        function holdLines(C, c, a, b) {
            var out = [C.holdErrs.replace("{a}", a).replace("{b}", b)];
            if (c.th0 > 0 && c.th1 > 0) out.push(C.holdThs.replace("{a}", fmtN(c.th0 / 1000, 2)).replace("{b}", fmtN(c.th1 / 1000, 2)));
            /* ADR-0075: the same power never moves the voltage; more TH/s says how far the power may go */
            if (c.mv0 > 0 && c.mv > 0 && c.hold !== 2) out.push((c.hold === 3 ? C.moreMv : C.holdMv).replace("{p}", c.mv0).replace("{v}", c.mv));
            if (c.hold === 3 && c.wlim > 0) out.push((c.why === 3 && c.w0 > (c.top || c.wlim) - 30 ? C.atLim + (c.top === 1400 ? C.atOrig : "") : C.wlim).replace("{w}", Math.round(c.wlim / 10)));
            return out;
        }
        /* ADR-0059: the panel of the curves (Libor 23. 12. 13:02: "pěknější, víc propracované") */
        var LCOL = {ok: "#3ddc84", tune: "#ffb000", flat: "#33d6ff", far: "#ffe08a", few: "#8fa397"};
        function curvePlot(L, cv, rail, i, tuning, st) {
            /* narrow screens: fewer units across, so that the texts stay readable */
            var W = el.offsetWidth && el.offsetWidth < 560 ? 360 : 640, H = W < 640 ? 250 : 300, x0 = 46, x1 = W - 14, y0 = 14, y1 = H - 40, c = rail.chips[i], fs = [], top = 1;
            var isNow = Math.abs(rail.mv - cv.mv) <= 6, now = isNow ? cv.mhz[i] : 0;
            /* ADR-0082 (Libor 27. 12. 7:35: "tam zapnutý napětí 3808 … proč tam ukazuje čáry z 3340 mV"): only the
               chosen rail is drawn, the axes fit it; another one by its button */
            c.pts.forEach(function (p) { fs.push(p.f); top = Math.max(top, p.e); });
            if (c.goal) fs.push(c.goal);
            if (now) fs.push(now);
            if (!fs.length) return "";
            var fa = Math.floor((Math.min.apply(null, fs) - 4) / 10) * 10, fb = Math.ceil((Math.max.apply(null, fs) + 4) / 10) * 10;
            if (fb - fa < 40) { fa -= 10; fb += 10; }
            var step = top > 6 ? 2 : top > 2.4 ? 1 : 0.5;
            top = Math.ceil(top * 1.08 / step) * step;
            var X = function (f) { return (x0 + (f - fa) / (fb - fa) * (x1 - x0)).toFixed(1); };
            var Y = function (e) { return (y1 - e / top * (y1 - y0)).toFixed(1); };
            var t = function (x, y, text, a, col, w) {
                return "<text x=\"" + x + "\" y=\"" + y + "\" fill=\"" + (col || "#8fa397") + "\" font-size=\"12\"" + (w ? " font-weight=\"600\"" : "") +
                    " text-anchor=\"" + (a || "middle") + "\">" + esc(text) + "</text>";
            };
            var col = LCOL[st], o = "", e, f, fst = (fb - fa) * (W < 640 ? 2 : 1) > 120 ? 20 : 10;
            var label = L.chip.replace("{c}", i + 1) + ", " + rail.mv + " mV: " + c.pts.map(function (p) { return p.f + " MHz " + fmtN(p.e, 2) + " %"; }).join(", ");
            o += "<rect x=\"" + x0 + "\" y=\"" + Y(tolNow() / 10) + "\" width=\"" + (x1 - x0) + "\" height=\"" + (y1 - Y(tolNow() / 10)).toFixed(1) + "\" fill=\"#3ddc84\" fill-opacity=\".09\"/>";
            for (e = 0; e <= top + 0.001; e += step)
                o += "<line x1=\"" + x0 + "\" x2=\"" + x1 + "\" y1=\"" + Y(e) + "\" y2=\"" + Y(e) + "\" stroke=\"" + (e ? "#1d2a22" : "#3a4f42") + "\"/>" +
                    t(x0 - 8, +Y(e) + 4, fmtN(e, step < 1 ? 1 : 0) + " %", "end");
            for (f = fa; f <= fb; f += fst) o += t(X(f), y1 + 17, f);
            o += t((x0 + x1) / 2, H - 5, L.x);
            o += "<line x1=\"" + x0 + "\" x2=\"" + x1 + "\" y1=\"" + Y(tolNow() / 10) + "\" y2=\"" + Y(tolNow() / 10) + "\" stroke=\"#3ddc84\" stroke-width=\"1.5\" stroke-dasharray=\"6 4\"/>" +
                t(x1 - 4, +Y(tolNow() / 10) + 15, L.goal, "end", "#3ddc84");
            var path = function (l) { return l.map(function (p, k) { return (k ? "L" : "M") + X(p.f) + " " + Y(p.e); }).join(""); };
            if ((c.st === "tune" || c.st === "far") && c.pts.length > 1) {
                var g = c.goal || fa, ge = Math.max(0, c.line[0].e - c.slope * (c.line[0].f - g));
                o += "<line x1=\"" + X(c.line[0].f) + "\" y1=\"" + Y(c.line[0].e) + "\" x2=\"" + X(g) + "\" y2=\"" + Y(ge) + "\" stroke=\"" + col +
                    "\" stroke-width=\"2.5\" stroke-dasharray=\"1 7\" stroke-linecap=\"round\"/>";
            }
            if (c.goal && c.st !== "few") {
                o += "<line x1=\"" + X(c.goal) + "\" x2=\"" + X(c.goal) + "\" y1=\"" + Y(tolNow() / 10) + "\" y2=\"" + y1 + "\" stroke=\"#3ddc84\" stroke-width=\"1.5\"/>" +
                    "<path d=\"M" + X(c.goal) + " " + y1 + "l-5 -8h10z\" fill=\"#3ddc84\"/>" +
                    t(+X(c.goal) + (+X(c.goal) > x1 - 90 ? -9 : 9), y1 - 6, c.goal + " MHz", +X(c.goal) > x1 - 90 ? "end" : "start", "#e6efe9", 1);
            }
            if (c.line.length > 1) {
                o += "<path d=\"" + path(c.line) + "L" + X(c.line[c.line.length - 1].f) + " " + y1 + "L" + X(c.line[0].f) + " " + y1 + "Z\" fill=\"" + col + "\" fill-opacity=\".08\"/>" +
                    "<path d=\"" + path(c.line) + "\" fill=\"none\" stroke=\"" + col + "\" stroke-width=\"2.5\" stroke-linejoin=\"round\" stroke-linecap=\"round\"/>";
            }
            c.pts.forEach(function (p) {
                var r = 3.5 + Math.min(3, Math.log(p.n) / 2);
                o += "<circle cx=\"" + X(p.f) + "\" cy=\"" + Y(p.e) + "\" r=\"" + r.toFixed(1) + "\" fill=\"" + col + "\" stroke=\"#08100b\" stroke-width=\"2\"><title>" +
                    esc(p.f + " MHz: " + fmtN(p.e, 2) + " %, " + p.t + " °C, " + p.n + "×") + "</title></circle>";
            });
            /* krok 220 (Libor 27. 12.: "musí být jinou barvou … světle modrou"): where the chip runs now is light
               blue, also between two measured points (then on the line, an empty dot); a bigger green dot is only
               a point measured more times */
            var pn = c.pts.filter(function (p) { return p.f === now; })[0], pe = pn ? pn.e : null;
            if (now && !pn) c.line.forEach(function (p, k) {
                var q = c.line[k + 1];
                if (q && now > p.f && now < q.f) pe = p.e + (q.e - p.e) * (now - p.f) / (q.f - p.f);
            });
            if (now) {
                var far = +X(now) > x1 - 120, ny = pe === null ? y1 : +Y(pe);
                o += "<circle class=\"shp-lring" + (tuning ? " on" : "") + "\" cx=\"" + X(now) + "\" cy=\"" + ny.toFixed(1) + "\" r=\"7.5\" fill=\"" + (pn ? "#33d6ff" : "#08100b") + "\" stroke=\"" + (pn ? "#08100b" : "#33d6ff") + "\" stroke-width=\"2.5\"><title>" +
                    esc(L.nowAt.replace("{f}", now)) + "</title></circle>" +
                    t(+X(now) + (far ? -13 : 13), Math.max(y0 + 10, ny + (far ? -9 : pe === null ? -10 : 5)), L.nowAt.replace("{f}", now) + (pn ? " · " + fmtN(pn.e, 2) + " %" : ""), far ? "end" : "start", "#33d6ff", 1);
            }
            return "<svg viewBox=\"0 0 " + W + " " + H + "\" role=\"img\" aria-label=\"" + esc(label) + "\">" + o + "</svg>";
        }
        function curveSpark(c, now, st) {
            var W = 120, H = 44, l = c.pts, top = 2.6, o;
            var fa = l.length ? Math.min(l[0].f, c.goal || l[0].f) - 3 : 0, fb = l.length ? l[l.length - 1].f + 3 : 1;
            if (fb - fa < 24) fa = fb - 24;
            var X = function (f) { return (3 + (f - fa) / (fb - fa) * (W - 6)).toFixed(1); };
            var Y = function (e) { return (H - 3 - Math.min(e, top) / top * (H - 7)).toFixed(1); };
            o = "<rect x=\"0\" y=\"" + Y(tolNow() / 10) + "\" width=\"" + W + "\" height=\"" + (H - Y(tolNow() / 10)).toFixed(1) + "\" fill=\"#3ddc84\" fill-opacity=\".12\"/>";
            if ((c.st === "tune" || c.st === "far") && c.pts.length > 1) o += "<line x1=\"" + X(c.line[0].f) + "\" y1=\"" + Y(c.line[0].e) + "\" x2=\"" + X(c.goal || fa) + "\" y2=\"" +
                Y(Math.max(0, c.line[0].e - c.slope * (c.line[0].f - (c.goal || fa)))) + "\" stroke=\"" + LCOL[st] + "\" stroke-width=\"2\" stroke-dasharray=\"1 5\" stroke-linecap=\"round\"/>";
            if (c.line.length > 1) o += "<path d=\"" + c.line.map(function (p, k) { return (k ? "L" : "M") + X(p.f) + " " + Y(p.e); }).join("") +
                "\" fill=\"none\" stroke=\"" + LCOL[st] + "\" stroke-width=\"2\" stroke-linejoin=\"round\"/>";
            l.forEach(function (p) {
                if (p.f === now || l.length < 3) o += "<circle cx=\"" + X(p.f) + "\" cy=\"" + Y(p.e) + "\" r=\"" + (p.f === now ? 4 : 2.5) + "\" fill=\"" + (p.f === now ? "#33d6ff" : LCOL[st]) + "\" stroke=\"#08100b\"/>";
            });
            return "<svg viewBox=\"0 0 " + W + " " + H + "\" aria-hidden=\"true\">" + o + "</svg>";
        }
        function curvesHtml(L) {
            L = tolTxt(L);
            var cv = state.learn, html = "<div class=\"shp-boost shp-lc\"><h3>" + esc(L.title) + "</h3>";
            if (state.learn === undefined) return "";
            if (!cv) return html + "<div class=\"shp-hint\">" + esc(L.none) + "</div></div>";
            /* krok 220 (Libor 27. 12.: "poběží na 3808 mV a graf ukazuje 3860 mV"): the rail and the MHz are the
               live ones of estats. The file of the learning has them only after its first whole window, so after
               a restart the page fell back to the rail measured most. The running rail is always among the
               buttons; a picked one holds until the Nano goes to another. */
            cv = P.liveCurves(cv, state.live);
            if (cv.mv && state.lcAt && Math.abs(state.lcAt - cv.mv) > 6) state.lcMv = 0;
            var rail = cv.rails.filter(function (r) { return r.mv === state.lcMv; })[0] ||
                cv.rails.filter(function (r) { return Math.abs(r.mv - cv.mv) <= 6; })[0] ||
                cv.rails.slice().sort(function (a, b) { return b.n - a.n; })[0];
            var isNow = Math.abs(rail.mv - cv.mv) <= 6, au = state.tune && state.tune.auto;
            var ct = au && au.state === "chip" && state.ct && state.ct.chip ? state.ct.chip - 1 : -1;
            /* the limit of 68 MHz counts from the MHz before this tuning */
            var t0 = isNow && state.ct && state.ct.start && state.ct.now ? state.ct : null;
            if (t0) rail.chips = rail.chips.map(function (c, i) {
                return cv.mhz[i] ? P.curve(c.pts, cv.mhz[i] + t0.start[i] - t0.now[i], tolNow() / 10) : c;
            });
            /* the point each chip runs at; without one its nearest */
            var cur = rail.chips.map(function (c, i) {
                var f = isNow ? cv.mhz[i] : 0, best = null;
                c.pts.forEach(function (p) {
                    if (!best || (f ? Math.abs(p.f - f) < Math.abs(best.f - f) : p.n > best.n)) best = p;
                });
                return best;
            });
            /* the label is about now: a chip whose curve gets below the goal at fewer MHz is to be tuned */
            var stOf = rail.chips.map(function (k, j) { return k.st === "ok" && cur[j] && cur[j].e >= tolNow() / 10 ? "tune" : k.st; });
            var have = cur.filter(Boolean), worst = -1;
            cur.forEach(function (p, i) { if (p && (worst < 0 || p.e > cur[worst].e)) worst = i; });
            var i = state.lcChip !== undefined ? state.lcChip : ct >= 0 ? ct : worst, c = rail.chips[i], p = cur[i];
            var avg = have.reduce(function (a, b) { return a + b.e; }, 0) / (have.length || 1);
            var under = have.filter(function (q) { return q.e < tolNow() / 10; }).length;
            var kpi = function (k, v, col) { return "<div><small>" + esc(k) + "</small><b" + (col ? " style=\"color:" + col + "\"" : "") + ">" + esc(v) + "</b></div>"; };
            if (have.length) html += "<div class=\"shp-lk\">" + kpi(L.avg, fmtN(avg, 2) + " %", avg < tolNow() / 10 ? LCOL.ok : LCOL.tune) + kpi(L.under, L.of.replace("{n}", under), under ? LCOL.ok : "") +
                kpi(L.worst, L.chip.replace("{c}", worst + 1) + " · " + fmtN(cur[worst].e, 2) + " %") + kpi(L.count, cv.total) + "</div>";
            html += "<div class=\"shp-lr\"><span>" + esc(L.rail) + "</span>" + cv.rails.map(function (r) {
                return "<button type=\"button\" class=\"shp-small" + (r === rail ? " on" : "") + "\" aria-pressed=\"" + (r === rail) + "\" data-lmv=\"" + r.mv + "\">" + r.mv + " mV" +
                    (Math.abs(r.mv - cv.mv) <= 6 ? " · " + esc(L.now) : "") + "</button>";
            }).join("") + "</div>";
            if (!have.length) return html + "<div class=\"shp-hint\" style=\"color:#33d6ff\">" + esc(L.noRail.replace("{v}", rail.mv)) + "</div></div>";
            var row = function (k, v, s) { return "<dt>" + esc(k) + "</dt><dd>" + esc(v) + (s ? " <small>" + esc(s) + "</small>" : "") + "</dd>"; };
            var tag = function (st, on) { return "<i style=\"color:" + LCOL[st] + ";border-color:" + LCOL[st] + "\">" + esc(on ? L.tuning : L.st[st]) + "</i>"; };
            html += "<div class=\"shp-lm\"><div class=\"shp-lp\">" + curvePlot(L, cv, rail, i, i === ct, stOf[i]) + "</div><div class=\"shp-ld\"><h4>" + esc(L.chip.replace("{c}", i + 1)) + " " + tag(stOf[i], i === ct) + "</h4><dl>";
            if (p) html += row(L.errNow, fmtN(p.e, 2) + " %", L.atMhz.replace("{f}", p.f)) + (c.slope !== null ? row(L.step, "−" + fmtN(c.slope * 4, 2) + " " + L.pp) : "") +
                (c.goal ? row(L.goalAt, c.goal + " MHz", c.st === "ok" ? L.known : L.guess) : "") + row(L.temp, p.t + " °C") +
                row(L.data, L.points.replace("{p}", c.pts.length).replace("{n}", c.n));
            html += "</dl><p>" + esc(stOf[i] === "far" ? L.far.replace("{e}", fmtN(c.far, 1)) : L.say[stOf[i]]) + "</p>";
            /* what another rail did to this chip, at MHz measured on both */
            var other = null;
            cv.rails.forEach(function (r) {
                if (r === rail) return;
                r.chips[i].pts.forEach(function (q) {
                    var here = P.curveAt(c, q.f);
                    if (here !== null && (!other || Math.abs(r.mv - rail.mv) < Math.abs(other.mv - rail.mv))) other = {mv: r.mv, f: q.f, d: here - q.e};
                });
            });
            if (other) {
                var hi = other.mv > rail.mv, d = hi ? other.d : -other.d; /* said about the higher rail */
                html += "<p>" + esc((Math.abs(d) < 0.03 ? L.same : d > 0 ? L.better : L.worse).replace("{a}", hi ? other.mv : rail.mv).replace("{b}", hi ? rail.mv : other.mv)
                    .replace("{f}", other.f).replace("{d}", fmtN(Math.abs(d), 2))) + "</p>";
            }
            html += "</div></div><div class=\"shp-lg\">" + rail.chips.map(function (k, j) {
                var q = cur[j], was = state.ct && state.ct.err0 && isNow ? state.ct.err0[j] / 1000 : null;
                return "<button type=\"button\" data-lchip=\"" + j + "\" aria-pressed=\"" + (j === i) + "\" class=\"" + (j === i ? "on" : "") + (j === ct ? " tun" : "") + "\"><span><b>" + (j + 1) + "</b>" + tag(stOf[j], j === ct) +
                    "</span>" + curveSpark(k, isNow ? cv.mhz[j] : 0, stOf[j]) + "<span class=\"v\">" + (was !== null && q && Math.abs(was - q.e) >= 0.05 ? "<s>" + fmtN(was, 2) + "</s> → " : "") +
                    (q ? fmtN(q.e, 2) + " %" : "–") + "</span></button>";
            }).join("") + "</div><div class=\"shp-hint\">" + esc(L.hint) + "</div>";
            return html + "</div>";
        }
        /* seconds since the Power page first showed this line (the Nano gives no time for it) */
        function lineFor(key) {
            if (state.lineKey !== key) { state.lineKey = key; state.lineAt = Date.now(); }
            return (Date.now() - state.lineAt) / 1000;
        }
        function mins(s) { return Math.round(s / 60) + " min"; }
        /* ADR-0063: why the tuning ends or ended, in words for the user */
        function ctWhy(list, c) { return (list[c.why] || "").replace("{b}", mins(c.stall_max || 1800)); }
        function ctOver(C, c) {
            var lim = tolNow() * 100, l = [];
            if (c.state !== "done" || !c.err || c.hold) return "";
            c.err.forEach(function (v, i) { if (v >= lim) l.push(i + 1); });
            return l.length ? "<div class=\"shp-ctl\">" + esc(C.over.replace("{l}", l.join(", "))) + "</div>" : "";
        }
        /* what the tuning does right now: the stage and how many MHz (now = tried, conf = confirmed) */
        function ctStep(c, C) {
            var now = c.now || [], conf = c.conf || [], start = c.start || [], i = c.chip - 1, l = [];
            if (c.hold && c.phase === "check") return C.holdCheck;
            if (c.phase === "volt") return (c.hold === 3 ? C.upVolt : C.volt).replace("{v}", c.mvt).replace("{p}", c.mv0);
            if (c.phase === "all" || c.phase === "move" || c.phase === "up")
                now.forEach(function (v, k) { if (v !== conf[k]) l.push((k + 1) + ": " + (v < conf[k] ? "−" : "+") + Math.abs(conf[k] - v)); });
            if (c.phase === "down" && !(conf[i] > now[i])) return (C.stage[c.stage] || "") + C.one.replace("{c}", c.chip);
            return (C.stage[c.stage] || "") + C[c.hold === 2 && c.phase === "move" ? "same" : c.phase].replace("{c}", c.chip).replace("{d}", conf[i] - now[i]).replace("{t}", start[i] - now[i])
                .replace("{l}", l.join(", ") + " MHz");
        }
        /* the running times of the chip tuning, one line each (white-space: pre-line) */
        function chipLive(C) {
            var c = state.ct, at = state.ctT, out = [], now = Date.now();
            if (!c || !at || c.state === "done" || c.state === "stopped" || c.state === "noprofile" || c.state === "full")
                return [C.total.replace("{a}", P.clock((now - (state.ctSince || now)) / 1000))];
            var left = Math.max(0, (at.end - now) / 1000), win = (c.wait_s || 240) + (c.sample_s || 120);
            if (c.state === "pause") {
                out.push(C.paused.replace("{a}", P.clock((now - at.from) / 1000)));
                var night = nightLeft();
                if (night) out.push(C.night.replace("{h}", night.to).replace("{t}", P.clock(night.s)));
            } else if (c.win_s !== undefined) {
                var sample = c.sample_s || 120, wait = c.wait_s || 240, settling = left > sample;
                var whole = settling ? wait : sample, rest = settling ? left - sample : left;
                out.push((settling ? C.settle : C.sample).replace("{a}", P.clock(whole - rest)).replace("{b}", P.clock(whole))
                    .replace("{t}", P.clock(rest)));
                if (left <= win) out.push(C.next.replace("{t}", P.clock(left)));
            }
            var total = [];
            if (at.start) total.push(C.total.replace("{a}", P.clock((now - at.start) / 1000)));
            if (c.eta_s > 0) total.push(C.left.replace("{t}", P.clock(c.state === "pause" ? c.eta_s : Math.max(0, (at.eta - now) / 1000))));
            if (total.length) out.push(total.join(" "));
            return out;
        }
        /* a tuned factory or profile mode waits out the night */
        function nightLeft() {
            var n = state.night, d = opt.now ? opt.now() : new Date(), h = d.getHours();
            if (!n || n.mode < 0 || n.from === n.to || !P.inWindow(h, n.from, n.to)) return null;
            var m = d.getMinutes ? d.getMinutes() : 0, sec = d.getSeconds ? d.getSeconds() : 0;
            return {to: n.to, s: ((n.to - h + 24) % 24) * 3600 - m * 60 - sec};
        }
        /* the ends of the running times from a status of the Nano. The file is up to 10 s old, so for
         * the same step the earliest end holds (no jumping back); a restarted step takes the new one */
        function chipTimes(c) {
            var now = Date.now(), key = [c.state, c.phase, c.chip, c.from, (c.now || []).join()].join("|");
            var was = state.ctT, same = was && was.key === key;
            var end = now + (+c.win_s || 0) * 1000, eta = now + (+c.eta_s || 0) * 1000;
            var from = now - (+c.el_s || 0) * 1000, start = c.run_s > 0 ? now - c.run_s * 1000 : 0;
            if (same && Math.abs(end - was.end) < 15000) { end = Math.min(end, was.end); eta = Math.min(eta, was.eta); }
            if (same && Math.abs(from - was.from) < 15000) from = Math.min(from, was.from);
            if (was && was.start && Math.abs(start - was.start) < 15000) start = was.start;
            state.ctT = {key: key, end: end, eta: eta, from: from, start: start};
        }
        /* while a job runs: the countdown line every second without drawing the panel again */
        function tick() {
            var au = state.tune && state.tune.auto, line = doc && doc.getElementById ? doc.getElementById("shp-live") : null;
            var job = au && (au.state === "run" || au.state === "use"), lw = state.tune && state.tune.low, wait = lw && lw.state === "wait";
            var chip = au && au.state === "chip";
            if (!job && !wait && !chip) { state.ticker = null; return; }
            var cl = chip && doc && doc.getElementById ? doc.getElementById("shp-ctlive") : null;
            if (cl) cl.textContent = chipLive((TXT[lang()] || TXT.cs).ct).join("\n");
            /* the other reads may hang for minutes when the Nano is slow: the step is asked for by itself */
            if (job && !state.asking && Date.now() - state.etaAt >= 15000) {
                state.asking = true;
                post("/api/v1/solarhash", {command: "sh-tune"}, 8000).then(function (r) { setTune(r); render(); }).catch(function () { /* asked again in a second */ })
                    .then(function () { return W.wait(3000); }).then(function () { state.asking = false; });
            }
            if (line && job) line.textContent = liveText((TXT[lang()] || TXT.cs).bt, au);
            /* 0.8.16 krok 85: the fuse wait counts down every second too */
            var nl = wait && doc && doc.getElementById ? doc.getElementById("shp-now") : null, T = TXT[lang()] || TXT.cs;
            if (nl && P.powerState(state.est, state.tune) === "boost")
                nl.textContent = T.now.replace("{s}", T.boostRetry.replace("{t}", P.clock(lw.s - since())));
            state.ticker = setT(tick, 1000);
        }
        /* 0.7.1 light panel, folded until opened */
        /* 0.7.3 Nano health (ADR-0021), folded until opened; a line of today's trouble even folded */
        function fmtTime(t, H) {
            if (!t || t < 1600000000) return H.noTime;
            var d = new Date(t * 1000), z = function (v) { return (v < 10 ? "0" : "") + v; };
            return d.getDate() + "." + (d.getMonth() + 1) + ". " + z(d.getHours()) + ":" + z(d.getMinutes());
        }
        function healthHtml(H) {
            var h = state.health;
            if (!h) return "";
            var bad = ["unclean", "chip", "gave", "wifi", "boot", "safety"].filter(function (k) { return h.kinds[k] && h.kinds[k].today > 0; });
            var line = bad.length ? H.todayIs.replace("{l}", bad.map(function (k) { return h.kinds[k].today + "× " + H.kinds[k]; }).join(", ")) : H.ok;
            var html = "<div class=\"shp-hl" + (bad.length ? " warn" : "") + "\"><button type=\"button\" id=\"shp-htoggle\" class=\"shp-small\">" +
                esc(H.title + ": " + line) + (state.hlOpen ? " ▾" : " ▸") + "</button>";
            if (!state.hlOpen) return html + "</div>";
            html += "<table class=\"shp-tbl\"><tr><th></th><th>" + esc(H.today) + "</th><th>" + esc(H.total) + "</th></tr>";
            P.HEALTH_KINDS.forEach(function (k) {
                var e = h.kinds[k] || {today: 0, total: 0};
                html += "<tr" + (e.today && k !== "start" ? " class=\"on\"" : "") + "><td>" + esc(H.kinds[k]) + "</td><td>" + e.today + "</td><td>" + e.total + "</td></tr>";
            });
            html += "</table><div><b>" + esc(H.last) + "</b></div>";
            if (!h.last.length) html += "<div class=\"shp-hint\">" + esc(H.none) + "</div>";
            h.last.forEach(function (l) {
                html += "<div>" + esc(fmtTime(l.t, H) + " – " + (H.kinds[l.kind] || l.kind) + ": " + l.why) + "</div>";
            });
            var sure = state.hsure && Date.now() - state.hsure < 8000;
            html += "<button type=\"button\" id=\"shp-hclear\" class=\"shp-small\"" + (state.busy ? " disabled" : "") + ">" +
                esc(sure ? H.sure : H.clear) + "</button><div class=\"shp-hint\">" + esc(H.hint) + "</div>";
            return html + "</div>";
        }
        /* ADR-0056: the supply without PD and its test; nothing with a PD supply */
        function readSource() {
            if (opt.only === "chiptune") return null;
            return readRunlog("sh-source.json").then(function (j) {
                if (j !== undefined) state.src = j && j.v === 1 ? j : null;
            });
        }
        function ledHtml(L) {
            var led = state.est && state.est.led, dis = state.busy ? " disabled" : "";
            var html = "<div class=\"shp-led\"><button type=\"button\" id=\"shp-ltoggle\" class=\"shp-small\">" +
                esc(L.title) + (state.ledOpen ? " ▾" : " ▸") + "</button>";
            if (!state.ledOpen) return html + "</div>";
            if (!led) return html + " <span class=\"shp-hint\">" + esc(L.unknown) + "</span></div>";
            html += "<div class=\"shp-btns shp-row\">" + ["day", "dark"].map(function (k, i) {
                return "<button type=\"button\" data-lmode=\"" + i + "\"" + (led.mode === i ? " class=\"on\"" : "") + dis + ">" +
                    esc(L[k]) + "<small>" + esc(L[k + "Hint"]) + "</small></button>";
            }).join("") + "</div>";
            if (led.mode === 0) {
                var pick = state.ledPick && state.ledPick.arg === P.ledKey(led) ? state.ledPick.hex : P.ledShown(led);
                var d = state.ledDraft || {effect: led.effect, hex: pick, bright: led.bright || 100};
                html += "<div class=\"shp-row\"><label for=\"shp-lfx\">" + esc(L.effect) + "</label><select id=\"shp-lfx\"" + dis + ">" +
                    L.fx.map(function (n, i) { return "<option value=\"" + i + "\"" + (i === d.effect ? " selected" : "") + ">" + esc(n) + "</option>"; }).join("") +
                    "</select> <label for=\"shp-lcol\">" + esc(L.color) + "</label><input type=\"color\" id=\"shp-lcol\" value=\"" + esc(d.hex) + "\"" + dis + ">" +
                    " <label for=\"shp-lbr\">" + esc(L.bright) + "</label><input type=\"range\" id=\"shp-lbr\" min=\"5\" max=\"100\" step=\"5\" value=\"" + d.bright + "\"" + dis + ">" +
                    " <span id=\"shp-lbrv\">" + d.bright + " %</span>" +
                    " <button type=\"button\" id=\"shp-lsave\" class=\"shp-small\"" + dis + ">" + esc(L.save) + "</button></div>";
            } else {
                html += "<div class=\"shp-row\"><label>" + esc(L.lamp) + "</label>" +
                    "<button type=\"button\" class=\"shp-small\" data-lamp=\"180\"" + dis + ">" + esc(L.lamp3) + "</button> " +
                    "<button type=\"button\" class=\"shp-small\" data-lamp=\"600\"" + dis + ">" + esc(L.lamp10) + "</button> " +
                    "<button type=\"button\" class=\"shp-small\" data-lamp=\"0\"" + dis + ">" + esc(L.lampOff) + "</button></div>";
            }
            return html + "<div class=\"shp-hint\">" + esc(L.hint) + "</div></div>";
        }
        /* the night power starts within 2 h: its hour, else null */
        function nightSoon() {
            var n = state.night;
            if (!n || n.mode < 0 || n.from === n.to) return null;
            var h = (opt.now ? opt.now() : new Date()).getHours();
            if (P.inWindow(h, n.from, n.to)) return null;
            return (n.from - h + 24) % 24 <= 2 ? n.from : null;
        }
        function setTune(r) {
            state.tune  = P.parseTune(r);
            state.etaAt = Date.now();
            var au = state.tune && state.tune.auto;
            var lw = state.tune && state.tune.low;
            if (!au || (au.state !== "run" && au.state !== "use")) state.jobAt = 0;
            else state.jobAt = state.jobAt || Date.now();
            if (au && au.state === "chip") state.ctSince = state.ctSince || Date.now();
            else state.ctSince = 0;
            if (((au && (au.state === "run" || au.state === "use" || au.state === "chip")) || (lw && lw.state === "wait")) && !state.ticker && doc && doc.getElementById)
                state.ticker = setT(tick, 1000);
        }
        function setFan(r) {
            var n = P.parseNight(r);
            if (n) { state.night = n; state.fan2 = P.parseFan2(r); }
        }
        function readBoost() {
            state.boostAt = Date.now();
            return fetchT("/runlog", {method: "POST", cache: "no-store", body: "sh-boost.json"}, 20000).then(function (r) {
                return r.ok ? r.text() : null;
            }).then(function (t) {
                var b = t ? P.parseBoost(t) : null;
                if (b) state.boost = b;
            }).catch(function () { /* keep the last table */ });
        }
        /* the table is read on start, every minute while the test runs and once when it ends */
        function boostDue() {
            var au = state.tune && state.tune.auto, key = au ? au.state : "";
            var due = !state.boostAt || (key === "run" && Date.now() - state.boostAt >= 60000) || key !== state.boostSeen;
            state.boostSeen = key;
            return due;
        }

        /* ADR-0051: the tuning status and the tuned chips of the running profile */
        function readRunlog(name) {
            return fetchT("/runlog", {method: "POST", cache: "no-store", body: name}, 20000).then(function (r) {
                return r.ok ? r.text() : null;
            }).then(function (t) {
                return t ? JSON.parse(t) : null;
            }).catch(function () { return undefined; });
        }
        function readChipTune(force) {
            if (opt.only === "power") return null; /* the Chips page has its own panel */
            /* on start, while the tuning runs, when a job starts or ends and after a write */
            var au = state.tune && state.tune.auto, key = au ? au.state : "";
            var due = force === true || state.ctSeen === undefined || key === "chip" || key !== state.ctSeen ||
                state.tunedN > 0 && Date.now() - (state.ctAt || 0) >= 25000; /* ADR-0067: switched or deleted in the list of profiles */
            state.ctSeen = key;
            if (!due) return null;
            state.ctAt = Date.now();
            return readRunlog("sh-chiptune.json").then(function (c) {
                if (c !== undefined) state.ct = c && c.v === 1 ? c : null;
                if (c !== undefined && state.ct) chipTimes(state.ct);
                return readRunlog("sh-profiles.json");
            }).then(function (p) {
                if (p !== undefined) state.tuned = p && p.tuned && p.tuned.off ? p.tuned : null;
                if (p !== undefined) { /* ADR-0067: how many are under the profile that runs */
                    var tk = p && p.tuned && p.tall ? "lmhb".charAt(p.tuned.set) + p.tuned.slot : "";
                    state.tunedN = tk ? Object.keys(p.tall).filter(function (k) { return k.slice(0, 2) === tk; }).length : 0;
                }
            });
        }
        /* ADR-0059: about 25 kB, new every 2 min; an older firmware has none */
        function readLearn() {
            if (opt.only !== "chiptune" || (state.lnAt && Date.now() - state.lnAt < 60000)) return null;
            state.lnAt = Date.now();
            return readRunlog("sh-learn.json").then(function (d) {
                if (d) { state.learnRaw = d; state.learn = P.curves(d, tolNow() / 10); }
            });
        }

        /* ADR-0054 paid mode. sh-lic says on/off and the state; the invoice is in sh-lic.json */
        function readLic() {
            if (opt.only === "power") return Promise.resolve();
            return post("/api/v1/solarhash", {command: "sh-lic"}, 20000).then(function (r) {
                var l = P.parseLic(r);
                if (!l) { state.lic = null; return null; }
                if (l.state === "idle" || l.state === "paid") return l;
                return readRunlog("sh-lic.json").then(function (j) {
                    if (j && j.v === 1) { l.sats = j.sats; l.left = j.left; l.pr = j.pr; l.err = j.err; l.at = Date.now(); }
                    return l;
                });
            }).then(function (l) {
                if (!l) return;
                var was = state.lic && state.lic.unlocked;
                state.lic = l;
                if (opt.onLic && was !== l.unlocked) opt.onLic(l.unlocked);
                licPoll();
            }).catch(function () { /* keep the last answer */ });
        }
        /* while an invoice waits: ask every 3 s, the countdown every second */
        function licPoll() {
            var l = state.lic;
            /* after "Zkusit teď" the license takes a moment: a few reads more */
            var again = l && (l.state === "temp" || l.state === "owed") && state.licAgain > 0;
            if (state.licTimer || !l || (!again && (l.unlocked || (l.state !== "asking" && l.state !== "wait")))) return;
            state.licTimer = setT(function () {
                state.licTimer = null;
                if (again) state.licAgain--;
                readLic().then(render);
            }, 3000);
        }
        function licHtml(L) {
            var l = state.lic;
            if (!l) return "";
            var paid = l.state === "temp" || l.state === "owed";
            var code = l.id ? "<div class=\"shp-hint shp-lid\">" + esc(L.id.replace("{id}", l.id)) + "</div>" : "";
            if (l.unlocked && !paid) return "<div class=\"shp-hint\">" + esc(L.ok) + "</div>" + code;
            var dis = state.busy ? " disabled" : "", amount = state.licAmount !== undefined ? state.licAmount : String(l.min);
            var h = "<div class=\"shp-boost shp-lic\"><h3>" + esc(L.title) + "</h3><div>" + esc(L.text) + "</div>" +
                "<div class=\"shp-hint\">" + esc(L.what) + "</div>" + code;
            if (paid) {
                var t = Math.max(0, (l.left || 0) - Math.floor((Date.now() - (l.at || Date.now())) / 1000));
                return h + "<div class=\"shp-ctl\">" + esc(l.state === "temp" ? L.temp.replace("{t}", P.clock(t)) : L.owed) + "</div>" +
                    "<button type=\"button\" id=\"shp-lrestore\" class=\"shp-small\"" + dis + ">" + esc(L.retry) + "</button></div>";
            }
            if (l.state === "asking") return h + "<div class=\"shp-ctl\">" + esc(L.asking) + "</div></div>";
            if (l.state === "wait" && l.pr) {
                if (state.licQr !== l.pr) { state.licQr = l.pr; state.licSvg = P.qrSvg(String(l.pr).toUpperCase()); }
                var left = Math.max(0, (l.left || 0) - Math.floor((Date.now() - (l.at || Date.now())) / 1000));
                h += "<div class=\"shp-ctl\">" + esc(L.scan.replace("{n}", fmtSats(l.sats))) + "</div>" +
                    "<div class=\"shp-qr\">" + state.licSvg + "</div>" +
                    "<div class=\"shp-pr\">" + esc(l.pr) + "</div>" +
                    "<div class=\"shp-hint\">" + esc(L.left.replace("{t}", P.clock(left))) + "</div>" +
                    (l.err ? "<div class=\"shp-st err\">" + esc(licErr(L, l.err)) + "</div>" : "") +
                    "<button type=\"button\" id=\"shp-lcopy\" class=\"shp-small\">" + esc(state.licCopied === l.pr ? L.copied : L.copy) + "</button> " +
                    "<a class=\"shp-small\" href=\"lightning:" + esc(l.pr) + "\">" + esc(L.wallet) + "</a> " +
                    "<button type=\"button\" id=\"shp-lcancel\" class=\"shp-small\"" + dis + ">" + esc(L.cancel) + "</button>" +
                    "<div class=\"shp-hint\">" + esc(L.walletHint) + "</div>";
                return h + "</div>";
            }
            if (l.state === "expired") h += "<div class=\"shp-st err\">" + esc(L.expired) + "</div>";
            if (l.state === "error") h += "<div class=\"shp-st err\">" + esc(licErr(L, l.err)) + "</div>";
            h += "<label class=\"shp-ctl\">" + esc(L.amount) + " <input id=\"shp-lamount\" type=\"number\" inputmode=\"numeric\" min=\"" + l.min +
                "\" max=\"1000000\" step=\"1000\" value=\"" + esc(amount) + "\"></label> " +
                "<button type=\"button\" id=\"shp-lpay\" class=\"shp-small\"" + dis + ">" + esc(L.pay) + "</button> " +
                "<button type=\"button\" id=\"shp-lrestore\" class=\"shp-small\"" + dis + ">" + esc(L.restore) + "</button>";
            if (state.licLow) h += "<div class=\"shp-st err\">" + esc(L.low.replace("{n}", fmtSats(l.min))) + "</div>";
            return h + "</div>";
        }
        function fmtSats(n) { return String(n || 0).replace(/\B(?=(\d{3})+(?!\d))/g, lang() === "cs" ? " " : ","); }
        function licErr(L, e) {
            if (e === "nokey" || e === "dna") return L.eKey.replace("{e}", e);
            var known = {time: L.eTime, answer: L.eAnswer, server: L.eServer, none: L.eNone}[e];
            return known || L.eNet.replace("{e}", e || "?");
        }
        function licSend(p) {
            /* "switching" after a write would be wrong here: the panel says itself what happens */
            return send([{url: "/api/v1/solarhash", body: {command: "sh-lic", parameter: p}}])
                .then(function () { if (!state.err) status(""); });
        }
        W.licBuy = function (sats) {
            if (state.busy || !state.lic || state.lic.unlocked) return Promise.resolve();
            var n = Number(sats);
            state.licLow = !(n >= state.lic.min && n <= 1000000 && Math.floor(n) === n);
            if (state.licLow) { render(); return Promise.resolve(); }
            return licSend("buy-" + n);
        };
        W.licRestore = function () {
            if (state.busy || !state.lic || state.lic.state === "paid") return Promise.resolve();
            state.licAgain = 3;
            state.licLow = false;
            return licSend("restore");
        };
        W.licCancel = function () { return state.busy ? Promise.resolve() : licSend("cancel"); };
        W.licCopy = function () {
            var l = state.lic, nav = root.navigator;
            if (!l || !l.pr) return;
            var done = function () { state.licCopied = l.pr; render(); };
            if (nav && nav.clipboard && nav.clipboard.writeText) { nav.clipboard.writeText(l.pr).then(done, function () { /* select it by hand */ }); return; }
            /* the Nano's own page has no clipboard API (self-signed https): the old way */
            var t = doc.createElement("textarea");
            t.value = l.pr;
            doc.body.appendChild(t);
            t.select();
            if (doc.execCommand && doc.execCommand("copy")) done();
            doc.body.removeChild(t);
        };

        function readEstats() {
            return fetchT("/api/v1/estats?parameter=all", {cache: "no-store"}, 20000).then(function (r) {
                return r.ok ? r.json() : null;
            }).then(function (e) {
                var m = P.parseEstats(e);
                if (m) state.est = m;
                state.live = P.live(e) || state.live;
            }).catch(function () { /* the next refresh tries again */ });
        }
        function readHealth() {
            return post("/api/v1/solarhash", {command: "sh-health"}, 20000).then(function (r) {
                var h = P.parseHealth(r);
                if (h) state.health = h;
            }).catch(function () { /* 0.7.2 firmware or no answer: no panel */ });
        }
        function readSettings() {
            state.readAt = Date.now();
            var p = post("/api/v1/solarhash", {command: "sh-tune"}, 20000).then(function (r) { setTune(r); })
                .catch(function (e) { if (e && e.login) status(TXT[lang()].login, true); })
                .then(function () { return opt.only !== "chiptune" && boostDue() ? readBoost() : null; })
                .then(function () { return readChipTune(); })
                .then(readLearn)
                .then(readLic)
                .then(function () { return opt.only === "chiptune" ? null : readHealth(); })
                .then(readSource);
            if (opt.fed) return p;
            return p.then(function () { return post("/api/v1/solarhash", {command: "sh-fan"}, 20000); })
                .then(function (r) { if (r) setFan(r); })
                .catch(function () { /* keep the last values */ });
        }
        /* after a write: read everything back, also on a fed page */
        function readAll() {
            state.readAt = Date.now();
            return readEstats().then(function () { return post("/api/v1/solarhash", {command: "sh-tune"}, 20000); })
                .then(function (r) { setTune(r); })
                .then(function () { return post("/api/v1/solarhash", {command: "sh-fan"}, 20000); })
                .then(function (r) { if (r) setFan(r); })
                .then(function () { return readChipTune(true); }).then(readLic).then(readHealth).then(readSource)
                .catch(function () { /* keep the last values */ }).then(render);
        }
        function settingsDue() {
            /* nothing read yet: again after 10 s, then once a minute; 0.7.2: every 15 s while a job runs
               (what it does now and the countdown) */
            var au = state.tune && state.tune.auto, job = au && (au.state === "run" || au.state === "use" || au.state === "chip");
            return !state.busy && Date.now() - state.readAt >= (!state.tune ? 10000 : job ? 15000 : 60000);
        }
        W.refresh = function () {
            var p = opt.fed ? Promise.resolve() : readEstats();
            if (settingsDue()) p = p.then(readSettings);
            return p.then(render);
        };
        /* a job was started outside this widget: read it now, not in a minute */
        W.again = function () { state.readAt = 0; return W.refresh(); };
        W.feed = function (e) {
            var m = P.parseEstats(e);
            if (m) state.est = m;
            state.live = P.live(e) || state.live;
            if (settingsDue()) readSettings().then(render);
            render();
        };
        W.lcPick = function (i) { state.lcChip = i; render(); };
        W.lcRail = function (mv) { state.lcMv = mv; state.lcAt = P.liveCurves(state.learn || {rails: [], mv: 0}, state.live).mv; render(); };
        W.feedFan = function (r) {
            var n = P.parseNight(r);
            if (n) { setFan(r); render(); }
        };
        function send(list) {
            var T = TXT[lang()] || TXT.cs;
            state.busy = true;
            status(T.sending);
            return list.reduce(function (p, c) {
                return p.then(function () {
                    return post(c.url, c.body, 35000).then(function (r) {
                        var s = r && r.STATUS && r.STATUS[0];
                        if (!s || s.STATUS === "E") throw {message: s && s.Msg || c.body.command};
                    });
                });
            }, Promise.resolve()).then(function () {
                state.busy = false;
                status(T.done);
                return readAll();
            }, function (e) {
                state.busy = false;
                status(T.err + " (" + (e && e.message || e) + ")", true);
                return readAll();
            });
        }
        W.set = function (want) {
            if (state.busy || !state.est) return Promise.resolve();
            var have = P.powerState(state.est, state.tune);
            /* 0.7.11: mm_miner said the Boost waits or is off after the fuse: Boost re-arms it,
               whatever the rail shows */
            var lw = state.tune && state.tune.low, held = lw && (lw.state === "stop" || lw.state === "wait");
            var list = P.powerCommands(have, state.tune, want, P.boostRuns(state.est, state.tune) && !held);
            return list.length ? send(list) : Promise.resolve();
        };
        W.measure = function () {
            if (state.busy) return Promise.resolve();
            if (!state.sure || Date.now() - state.sure >= 8000) { state.sure = Date.now(); render(); return Promise.resolve(); }
            state.sure = 0;
            return send([{url: "/api/v1/solarhash", body: {command: "sh-tune", parameter: "autotest-start"}}]);
        };
        W.measureNew = function () { /* 0.7.8: Začít od nuly – the kept search is dropped */
            if (state.busy) return Promise.resolve();
            if (!state.nsure || Date.now() - state.nsure >= 8000) { state.nsure = Date.now(); render(); return Promise.resolve(); }
            state.nsure = 0;
            return send([{url: "/api/v1/solarhash", body: {command: "sh-tune", parameter: "autotest-new"}}]);
        };
        W.clearHealth = function () {
            if (state.busy) return Promise.resolve();
            if (!state.hsure || Date.now() - state.hsure >= 8000) { state.hsure = Date.now(); render(); return Promise.resolve(); }
            state.hsure = 0;
            return send([{url: "/api/v1/solarhash", body: {command: "sh-health", parameter: "clear"}}]);
        };
        W.stopMeasure = function () {
            return send([{url: "/api/v1/solarhash", body: {command: "sh-tune", parameter: "autotest-stop"}}]);
        };
        /* ADR-0051 */
        var tuneCmd = function (p) { return send([{url: "/api/v1/solarhash", body: {command: "sh-tune", parameter: p}}]); };
        W.chipStart = function () {
            if (state.busy) return Promise.resolve();
            if (!state.csure || Date.now() - state.csure >= 8000) { state.csure = Date.now(); render(); return Promise.resolve(); }
            state.csure = 0;
            return tuneCmd("chiptune-start-" + (kindNow() === "least" ? tolNow() : kindNow() === "more" ? "more-" + addNow() : kindNow()));
        };
        W.setAdd = function (v) { /* ADR-0094 */
            if (!(v >= 1 && v <= 10)) return;
            state.cadd = v;
            state.csure = 0;
            render();
        };
        /* ADR-0062: the tolerated errors in 0.1 %; the curves follow */
        W.setTol = function (v) {
            if (!(v >= 5 && v <= 15)) return;
            state.ctol = v;
            state.csure = 0;
            if (state.learnRaw) state.learn = P.curves(state.learnRaw, tolNow() / 10);
            render();
        };
        W.setKind = function (k) {
            if (k !== "hold" && k !== "more" && k !== "least") return;
            state.ckind = k;
            state.csure = 0;
            render();
        };
        W.chipStop = function () { return tuneCmd("autotest-stop"); };
        /* krok 191 (Libor 24. 12. 13:18): the journal of the tuning as a file; of the one before when the new
           one has measured nothing yet */
        W.chipLog = function () {
            if (state.ctLog) return Promise.resolve();
            var L = (TXT[lang()] || TXT.cs).ct.log, get = function (name) {
                return fetchT("/runlog", {method: "POST", cache: "no-store", body: name}, 60000).then(function (r) {
                    if (r.status === 401 || r.status === 403) throw {login: true};
                    if (r.status !== 404 && !r.ok) throw {message: "HTTP " + r.status};
                    return r.ok ? r.text() : null;
                }).then(function (t) { return t && P.ctCsv(t, lang() === "en", L); });
            };
            state.ctLog = true;
            status(L.wait);
            return get("sh-chiptune.csv").then(function (f) { return f || get("sh-ct-prev.csv"); }).then(function (f) {
                state.ctLog = false;
                if (f) (opt.save || save)(f.name, f.csv);
                status(f ? L.ok.replace("{n}", f.n) : L.none, !f);
            }).catch(function (e) {
                state.ctLog = false;
                status(e && e.login ? (TXT[lang()] || TXT.cs).login : L.fail + (e && e.message ? " (" + e.message + ")" : ""), true);
            });
        };
        function save(name, text) {
            var u = root.URL.createObjectURL(new root.Blob([text], {type: "text/csv;charset=utf-8"})), a = doc.createElement("a");
            a.href = u;
            a.download = name;
            doc.body.appendChild(a);
            a.click();
            doc.body.removeChild(a);
            setT(function () { root.URL.revokeObjectURL(u); }, 60000);
        }
        W.tunedToggle = function () {
            if (state.busy || !state.tuned) return Promise.resolve();
            return tuneCmd(state.tuned.on ? "tuned-off" : "tuned-on");
        };
        W.tunedDrop = function () {
            if (state.busy) return Promise.resolve();
            if (!state.dsure || Date.now() - state.dsure >= 8000) { state.dsure = Date.now(); render(); return Promise.resolve(); }
            state.dsure = 0;
            return tuneCmd("tuned-drop");
        };
        /* 0.8.11: delete a setting from the results – two clicks, not the Boost running now */
        W.drop = function (fv) {
            var m = /^(\d+)-(\d+)-(\d+)$/.exec(fv || "");
            if (state.busy || !m) return Promise.resolve();
            if (state.dropSure !== fv || Date.now() - state.dropAt > 8000) {
                state.dropSure = fv;
                state.dropAt = Date.now();
                render();
                return Promise.resolve();
            }
            state.dropSure = "";
            return send([{url: "/api/v1/solarhash", body: {command: "sh-tune", parameter: "pt-drop-" + fv}}]).then(function () {
                return readBoost().then(render);
            });
        };
        W.use = function (fv) {
            if (!/^\d+-\d+(-\d+)?$/.test(fv)) return Promise.resolve();
            state.useFv = fv;
            return send([{url: "/api/v1/solarhash", body: {command: "sh-tune", parameter: "use-" + fv}}]);
        };
        W.setNight = function (mode, from, to) {
            if (state.busy) return Promise.resolve();
            if (mode >= 0 && from === to) { status(TXT[lang()].err + " (" + TXT[lang()].from + " = " + TXT[lang()].to + ")", true); return Promise.resolve(); }
            return send([{url: "/api/v1/solarhash", body: {command: "sh-fan", parameter: "nightmode-" + P.nightArg(mode, from, to)}}]);
        };
        function ledDraftNow() {
            var g = function (id) { var e = doc.getElementById(id); return e ? e.value : ""; };
            var fx = parseInt(g("shp-lfx"), 10), br = parseInt(g("shp-lbr"), 10);
            return {effect: fx >= 0 ? fx : 1, hex: g("shp-lcol") || "#ffffff", bright: br > 0 ? br : 100};
        }
        /* 0.7.1 light: Canaan commands on /api/v1/led */
        W.ledMode = function (m) {
            if (state.busy || (m !== 0 && m !== 1)) return Promise.resolve();
            state.ledDraft = null;
            return send([{url: "/api/v1/led", body: {command: "ledmode", parameter: String(m)}}]);
        };
        W.ledSet = function (effect, hex, bright) {
            var led = state.est && state.est.led, arg = P.ledArg(effect, bright, led ? led.temper : 0, hex);
            if (state.busy || !arg || !led || led.mode !== 0) return Promise.resolve();
            return send([{url: "/api/v1/led", body: {command: "ledset", parameter: arg}}]).then(function () {
                if (!state.err) {
                    state.ledPick = {arg: arg, hex: hex.toLowerCase()};
                    try { root.localStorage.setItem("sh_led_pick", JSON.stringify(state.ledPick)); } catch (e) { /* page memory only */ }
                }
                state.ledDraft = null;
                render();
            });
        };
        W.lamp = function (sec) {
            if (state.busy) return Promise.resolve();
            return send([{url: "/api/v1/led", body: {command: "nightlamp", parameter: sec > 0 ? "1-" + sec : "0-0"}}]);
        };
        W.render = render;
        W.state = state;

        if (el.addEventListener) {
            el.addEventListener("click", function (ev) {
                var b = ev.target && ev.target.closest ? ev.target.closest("button") : null;
                if (!b || b.disabled) return;
                if (b.id === "shp-bmeasure") {
                    W.measure();
                } else if (b.id === "shp-cstart") {
                    W.chipStart();
                } else if (b.id === "shp-lpay") {
                    W.licBuy((doc.getElementById("shp-lamount") || {}).value);
                } else if (b.id === "shp-lrestore") {
                    W.licRestore();
                } else if (b.id === "shp-lcancel") {
                    W.licCancel();
                } else if (b.id === "shp-lcopy") {
                    W.licCopy();
                } else if (b.getAttribute("data-lchip")) {
                    W.lcPick(+b.getAttribute("data-lchip"));
                } else if (b.getAttribute("data-lmv")) {
                    W.lcRail(+b.getAttribute("data-lmv"));
                } else if (b.id === "shp-cstop") {
                    W.chipStop();
                } else if (b.id === "shp-clog") {
                    W.chipLog();
                } else if (b.id === "shp-ctoggle") {
                    W.tunedToggle();
                } else if (b.id === "shp-cdrop") {
                    W.tunedDrop();
                } else if (b.id === "shp-bnew") {
                    W.measureNew();
                } else if (b.id === "shp-bstop") {
                    W.stopMeasure();
                } else if (b.getAttribute("data-drop")) {
                    W.drop(b.getAttribute("data-drop"));
                } else if (b.getAttribute("data-use")) {
                    W.use(b.getAttribute("data-use"));
                } else if (b.id === "shp-nsave") {
                    var g = function (id) { return parseInt(doc.getElementById(id).value, 10); };
                    W.setNight(g("shp-nm"), g("shp-nf"), g("shp-nt"));
                } else if (b.getAttribute("data-k")) {
                    W.set(b.getAttribute("data-k"));
                } else if (b.id === "shp-htoggle") {
                    state.hlOpen = !state.hlOpen;
                    render();
                } else if (b.id === "shp-hclear") {
                    W.clearHealth();
                } else if (b.id === "shp-ltoggle") {
                    state.ledOpen = !state.ledOpen;
                    render();
                } else if (b.getAttribute("data-lmode")) {
                    W.ledMode(+b.getAttribute("data-lmode"));
                } else if (b.getAttribute("data-lamp")) {
                    W.lamp(+b.getAttribute("data-lamp"));
                } else if (b.id === "shp-lsave") {
                    var d = ledDraftNow();
                    W.ledSet(d.effect, d.hex, d.bright);
                }
            });
            /* the panel is drawn again every 15 s: keep what the user is choosing */
            var onEdit = function (ev) {
                var id = ev.target && ev.target.id;
                if (id === "shp-lamount") { state.licAmount = ev.target.value; return; }
                if (id === "shp-ckind") { if (ev.type === "change") W.setKind(ev.target.value); return; }
                if (id === "shp-cadd") { if (ev.type === "change") W.setAdd(+ev.target.value); return; }
                if (id === "shp-ctol") { if (ev.type === "change") W.setTol(+ev.target.value); return; }
                if (id !== "shp-lfx" && id !== "shp-lcol" && id !== "shp-lbr") return;
                state.ledDraft = ledDraftNow();
                var v = doc.getElementById("shp-lbrv");
                if (v) v.textContent = state.ledDraft.bright + " %";
            };
            el.addEventListener("input", onEdit);
            el.addEventListener("change", onEdit);
            /* 0.7.2: the details of the search stay open across the redraws */
            el.addEventListener("toggle", function (ev) {
                if (ev.target && ev.target.className === "shp-det") state.detOpen = !!ev.target.open;
                if (ev.target && ev.target.className === "shp-det shp-chips") state.chipsOpen = !!ev.target.open;
                if (ev.target && ev.target.className === "shp-det shp-how") state.howOpen = !!ev.target.open;
            }, true);
        }
        render();
        if (opt.fed) {
            readSettings().then(render);
        } else if (opt.autoRefreshMs !== 0) {
            var every = opt.autoRefreshMs || 15000;
            var loop = function () {
                W.refresh().then(function () {
                    if (!root.document || !root.document.hidden) setT(loop, every);
                    else setT(loop, every * 4);
                });
            };
            loop();
        }
        return W;
    };

    if (typeof module !== "undefined" && module.exports) module.exports = P;
    else root.SHPower = P;
})(typeof window !== "undefined" ? window : this);
