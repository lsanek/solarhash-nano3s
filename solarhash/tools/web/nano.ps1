# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S – the installer for Windows.
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Instalace SolarHash přes USB: nejdřív záloha celé paměti Nana, pak nahrání a kontrola; návrat ze zálohy.
#
#   nano.ps1 instalace    backup (read twice and compared), then the firmware with a read-back check
#   nano.ps1 navrat       writes a backup back
# Nothing is written to the Nano before a whole and checked backup of it is on the disk.
param([ValidateSet('instalace', 'navrat')][string]$Akce = 'instalace',
      [ValidateSet('cz', 'en')][string]$Jazyk = 'cz')

$ErrorActionPreference = 'Stop'
$Size = 268435456                      # the whole SPI NAND of the Nano 3S (256 MB)
$ToolLimitMin = 30                     # one reading or writing; it takes a few minutes
$WaitLimitMin = 30                     # until the Nano is connected
$Root = Split-Path -Parent $PSScriptRoot
$Dir = Join-Path $Root 'zaloha'
$Fw = Join-Path $Root 'firmware'
$Log = Join-Path $Root 'prubeh.log'
$Cli = Join-Path (Join-Path (Join-Path $PSScriptRoot 'k230') 'bin') 'k230_flash_cli.exe'
$Zadig = Join-Path (Join-Path $PSScriptRoot 'zadig') 'zadig.exe'
$Bak = 'Nano3S-puvodni.bin'

# the Czech text, or the English one for -Jazyk en
function T($cz, $en) { if ($Jazyk -eq 'en') { $en } else { $cz } }
$Yes = T 'a' 'y'
function Say($text, $color = 'Gray') { Write-Host $text -ForegroundColor $color }
function Note($text) {
    try { Add-Content -LiteralPath $Log -Encoding UTF8 -Value ("{0:yyyy-MM-dd HH:mm:ss}  {1}" -f (Get-Date), $text) } catch { }
}
function Stop-Now($text) {
    Say ''
    Say "STOP: $text" 'Red'
    Say (T 'Když si nevíte rady, pošlete fotku tohoto okna na firmware@solarhash.cz. Zálohu nikdy neposílejte.' 'If you are stuck, send a photo of this window to firmware@solarhash.cz. Never send the backup.')
    Note "STOP: $text"
    exit 1
}
function Get-Hash256($path) { (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash }

# ---- the Nano on USB --------------------------------------------------------
# What Windows sees; the state and the driver tell why the tool does not see it.
function Get-NanoUsb {
    @(Get-CimInstance -ClassName Win32_PnPEntity -Filter "DeviceID LIKE 'USB\\VID_29F1&PID_0230%'" -ErrorAction SilentlyContinue |
            Where-Object { $_.DeviceID -notlike '*&MI_*' })   # an interface of the same device is not another Nano
}
function Test-ToolSeesNano {
    $ErrorActionPreference = 'Continue'
    $list = (& $Cli devices 2>&1 | Out-String)
    return ([regex]::Matches($list, '29F1:0230')).Count
}

function Show-Steps {
    Say ''
    Say (T 'Připojte Nano k počítači:' 'Connect the Nano to the computer:') 'Yellow'
    Say (T '  1. Odpojte Nano od napájení.' '  1. Disconnect the Nano from power.')
    Say (T '  2. Vytáhněte z Nana malý Wi-Fi přijímač.' '  2. Pull the small Wi-Fi receiver out of the Nano.')
    Say (T '  3. Propojte Nano s počítačem kabelem, který má na obou koncích velké USB (USB-A).' '  3. Connect the Nano to the computer with a cable with large USB (USB-A) on both ends.')
    Say (T '  4. Sponkou stiskněte a držte skryté tlačítko, zapněte napájení a pak tlačítko pusťte.' '  4. Press and hold the hidden button with a paper clip, switch the power on, then release the button.')
}

function Install-Driver {
    Say ''
    Say (T 'Nano je připojené, jen Windows k němu poprvé potřebují ovladač.' 'The Nano is connected, Windows only needs a driver for it the first time.') 'Yellow'
    Say (T 'Otevřu program Zadig. Windows se zeptají na povolení, potvrďte ho.' 'I will open the Zadig program. Windows asks for permission, confirm it.')
    Say (T '  1. Nahoře v řádku má být vybrané zařízení s USB ID 29F1 0230.' '  1. The device with USB ID 29F1 0230 must be selected in the line at the top.')
    Say (T '  2. Klikněte na velké tlačítko Install Driver a počkejte na konec.' '  2. Click the large Install Driver button and wait until it finishes.')
    Say (T 'Jiné zařízení nevybírejte. Tady pak budu pokračovat sám.' 'Do not pick any other device. I will then continue here by myself.')
    Note (T 'spouštím Zadig' 'starting Zadig')
    try { [void](Start-Process -FilePath $Zadig -WorkingDirectory (Split-Path -Parent $Zadig) -PassThru) } catch {
        Say (T 'Zadig se nespustil. Otevřete ho ručně: složka nastroje, zadig, zadig.exe.' 'Zadig did not start. Open it by hand: folder nastroje, zadig, zadig.exe.') 'Yellow'
    }
}

# Waits until exactly one Nano is ready; the customer presses nothing.
function Wait-Nano {
    Show-Steps
    Say ''
    Say (T "Čekám na Nano (nejdéle $WaitLimitMin minut, konec je zavření okna)..." "Waiting for the Nano (at most $WaitLimitMin minutes, close the window to quit)...") 'Cyan'
    $from = Get-Date
    $hint = $false
    $driver = $false
    while ($true) {
        $n = @(Get-NanoUsb).Count
        if ($n -gt 1) { Stop-Now (T 'je připojených víc Nan najednou. Nechte jen jedno a spusťte to znovu' 'more than one Nano is connected. Leave only one and run this again') }
        $seen = Test-ToolSeesNano
        if ($seen -eq 1) { Say (T 'Nano je připojené.' 'The Nano is connected.') 'Green'; Note (T 'Nano nalezeno' 'Nano found'); return }
        if ($n -eq 1 -and -not $driver) {
            Start-Sleep -Seconds 3         # Windows may be just putting the known driver on
            if ((Test-ToolSeesNano) -ne 1) { Install-Driver; $driver = $true }
        }
        $sec = [int]((Get-Date) - $from).TotalSeconds
        if ($n -eq 0 -and $sec -ge 60 -and -not $hint) {
            $hint = $true
            Say ''
            Say (T 'Počítač Nano zatím nevidí. Zkuste:' 'The computer does not see the Nano yet. Try:') 'Yellow'
            Say (T '  - postup výše ještě jednou (tlačítko musí být stisknuté už při zapnutí napájení),' '  - the steps above once more (the button must already be pressed when you switch the power on),')
            Say (T '  - jinou USB zásuvku v počítači, ne rozbočovač,' '  - another USB socket of the computer, not a hub,')
            Say (T '  - jiný kabel; některé kabely jen nabíjejí.' '  - another cable; some cables only charge.')
        }
        if ($sec -ge $WaitLimitMin * 60) { Stop-Now (T 'Nano se nepřipojilo. Nic se nezměnilo, můžete to spustit znovu' 'the Nano did not connect. Nothing was changed, you can run this again') }
        Start-Sleep -Seconds 2
    }
}

# ---- the tool ---------------------------------------------------------------
# Runs it in this window, so its progress is live. Returns the exit code, -1 when over the time limit.
function Invoke-Tool([string]$arguments, [string]$workDir) {
    $i = New-Object System.Diagnostics.ProcessStartInfo
    $i.FileName = $Cli
    $i.Arguments = $arguments
    $i.WorkingDirectory = $workDir
    $i.UseShellExecute = $false
    $p = [System.Diagnostics.Process]::Start($i)
    if (-not $p.WaitForExit($ToolLimitMin * 60000)) {
        try { $p.Kill() } catch { }
        Note (T "nástroj neskončil do $ToolLimitMin minut: $arguments" "the tool did not finish within $ToolLimitMin minutes: $arguments")
        return -1
    }
    return $p.ExitCode
}

# Reads the whole memory into <dir>\<file>; true when it is complete.
function Read-Memory($dir, $file) {
    $path = Join-Path $dir $file
    for ($try = 1; $try -le 3; $try++) {
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path }
        $code = Invoke-Tool "read --read-file $file --address 0 --size 0x10000000 --medium-type SPI_NAND" $dir
        if ($code -eq 0 -and (Test-Path -LiteralPath $path) -and (Get-Item -LiteralPath $path).Length -eq $Size) { return $true }
        Note (T "čtení $file, pokus $try nedoběhl (kód $code)" "reading $file, try $try did not finish (code $code)")
        Say (T "Čtení nedoběhlo (pokus $try ze 3)." "The reading did not finish (try $try of 3).") 'Yellow'
        if ($try -lt 3) { Wait-Nano }
    }
    return $false
}

function Write-Memory($file, $workDir, $what) {
    for ($try = 1; $try -le 3; $try++) {
        Note (T "$what, pokus $try" "$what, try $try")
        $code = Invoke-Tool "flash 0 $file --medium-type SPI_NAND --verify" $workDir
        if ($code -eq 0) { Note (T "${what}: hotovo, zápis ověřen" "${what}: done, writing verified"); return }
        Note (T "$what, pokus $try neprošel (kód $code)" "$what, try $try failed (code $code)")
        Say ''
        Say (T "Zápis nebo jeho kontrola neprošly (pokus $try ze 3)." "The writing or its check failed (try $try of 3).") 'Yellow'
        Say (T 'Nano není zničené: do tohoto režimu jde uvést vždy.' 'The Nano is not broken: it can always be put into this mode.') 'Yellow'
        if ($try -lt 3) { Wait-Nano }
    }
    Stop-Now (T 'zápis se třikrát nepovedl. Zkuste jiný kabel nebo jinou USB zásuvku a spusťte to znovu' 'the writing failed three times. Try another cable or another USB socket and run this again')
}

# ---- the backups ------------------------------------------------------------
# Every whole backup has its own folder zaloha\<date>\ with the file and its checksum.
function Get-Backups {
    if (-not (Test-Path -LiteralPath $Dir)) { return @() }
    @(Get-ChildItem -LiteralPath $Dir -Directory | Sort-Object Name | Where-Object {
            (Test-Path -LiteralPath (Join-Path $_.FullName $Bak)) -and (Test-Path -LiteralPath (Join-Path $_.FullName "$Bak.sha256"))
        })
}
function Test-Backup($folder) {
    $f = Join-Path $folder $Bak
    if ((Get-Item -LiteralPath $f).Length -ne $Size) { return $false }
    $want = ((Get-Content -LiteralPath "$f.sha256" -TotalCount 1) -split '\s+')[0]
    return (Get-Hash256 $f) -eq $want
}
function Test-K230Header($path) {
    $stream = [IO.File]::OpenRead($path)
    try {
        $head = New-Object byte[] 4
        [void]$stream.Read($head, 0, 4)
    } finally { $stream.Close() }
    return [Text.Encoding]::ASCII.GetString($head) -eq 'K230'
}

function New-Backup {
    $to = Join-Path $Dir (Get-Date -Format 'yyyy-MM-dd_HHmmss')
    New-Item -ItemType Directory -Force -Path $to | Out-Null
    $free = $null
    try { $free = ([IO.DriveInfo]::new([IO.Path]::GetPathRoot($to))).AvailableFreeSpace } catch { }
    if ($free -ne $null -and $free -lt 2 * $Size + 100MB) { Stop-Now (T 'na disku není aspoň 700 MB volného místa' 'there is not at least 700 MB of free space on the disk') }

    Say ''
    Say (T 'Záloha, čtení 1 ze 2 (několik minut, nic neodpojujte)...' 'Backup, reading 1 of 2 (a few minutes, disconnect nothing)...') 'Cyan'
    if (-not (Read-Memory $to 'cteni1.tmp')) { Stop-Now (T 'paměť Nana se nepodařilo přečíst. Do Nana se nic nezapsalo' 'the memory of the Nano could not be read. Nothing was written to the Nano') }
    Say ''
    Say (T 'Záloha, čtení 2 ze 2 (kontrolní)...' 'Backup, reading 2 of 2 (check)...') 'Cyan'
    if (-not (Read-Memory $to 'cteni2.tmp')) { Stop-Now (T 'paměť Nana se nepodařilo přečíst podruhé. Do Nana se nic nezapsalo' 'the memory of the Nano could not be read the second time. Nothing was written to the Nano') }
    $one = Join-Path $to 'cteni1.tmp'
    $two = Join-Path $to 'cteni2.tmp'
    Say (T 'Porovnávám obě čtení...' 'Comparing the two readings...')
    $hash = Get-Hash256 $one
    if ($hash -ne (Get-Hash256 $two)) {
        Remove-Item -LiteralPath $one, $two
        Stop-Now (T 'obě čtení se liší, záloha by nebyla spolehlivá. Do Nana se nic nezapsalo. Zkuste jinou USB zásuvku nebo kabel' 'the two readings differ, the backup would not be reliable. Nothing was written to the Nano. Try another USB socket or cable')
    }
    if (-not (Test-K230Header $one)) { Stop-Now (T 'přečtený obsah nevypadá jako paměť Nana 3S. Do Nana se nic nezapsalo' 'what was read does not look like the memory of a Nano 3S. Nothing was written to the Nano') }
    Move-Item -LiteralPath $one -Destination (Join-Path $to $Bak)
    Remove-Item -LiteralPath $two
    Set-Content -LiteralPath (Join-Path $to "$Bak.sha256") -Encoding ASCII -Value "$hash  $Bak"
    Note (T "záloha hotová: $to, SHA256 $hash" "backup done: $to, SHA256 $hash")
    Say (T "Záloha je hotová: $to" "The backup is done: $to") 'Green'
}

# ---- the two jobs -----------------------------------------------------------
function Invoke-Install {
    $img = @(Get-ChildItem -LiteralPath $Fw -Filter '*.kdimg')
    if ($img.Count -ne 1) { Stop-Now (T 've složce firmware má být jeden soubor .kdimg. Stáhněte ZIP znovu a celý ho rozbalte' 'the firmware folder must hold one .kdimg file. Download the ZIP again and extract all of it') }
    Say (T "SolarHash pro Avalon Nano 3S: $($img[0].BaseName)" "SolarHash for Avalon Nano 3S: $($img[0].BaseName)") 'Cyan'
    Say (T 'Udělám zálohu celé paměti Nana, nahraju SolarHash a zápis zkontroluju. Trvá to asi 5 až 10 minut.' 'I will back up the whole memory of the Nano, write SolarHash and check the writing. It takes about 5 to 10 minutes.')
    Say (T 'Notebook připojte k nabíječce a nenechte ho uspat.' 'Plug a laptop into its charger and do not let it sleep.')
    Say ''
    Say (T 'Kontroluju stažený firmware...' 'Checking the downloaded firmware...')
    $want = ((Get-Content -LiteralPath (Join-Path $Fw 'SHA256.txt') -TotalCount 1) -split '\s+')[0]
    if ((Get-Hash256 $img[0].FullName) -ne $want) { Stop-Now (T 'firmware se stáhl poškozený. Stáhněte ZIP znovu' 'the firmware was damaged in the download. Download the ZIP again') }
    Say (T 'Firmware je v pořádku.' 'The firmware is fine.') 'Green'

    $old = @(Get-Backups)
    $need = $true
    if ($old.Count -gt 0) {
        Say ''
        Say (T 'Ve složce zaloha už záloha je. Je z Nana, které máte teď před sebou?' 'There already is a backup in the zaloha folder. Is it from the Nano you have in front of you now?') 'Yellow'
        $need = (Read-Host (T 'a = ano, použít ji / Enter = ne, udělat novou' 'y = yes, use it / Enter = no, make a new one')) -ne $Yes
        if (-not $need) {
            Say (T 'Kontroluju zálohu...' 'Checking the backup...')
            if (-not (Test-Backup $old[0].FullName)) { Say (T 'Záloha je poškozená, udělám novou.' 'The backup is damaged, I will make a new one.') 'Yellow'; $need = $true }
        }
    }
    Wait-Nano
    if ($need) { New-Backup }

    Say ''
    Say (T 'Teď nahraju SolarHash. Původní obsah paměti se přepíše, máte ho v záloze.' 'Now I will write SolarHash. The original content of the memory is overwritten, you have it in the backup.') 'Yellow'
    if ((Read-Host (T 'Pokračovat? a = ano' 'Continue? y = yes')) -ne $Yes) { Stop-Now (T 'nahrávání jste zrušili. Do Nana se nic nezapsalo' 'you cancelled the writing. Nothing was written to the Nano') }
    Say ''
    Say (T 'Nahrávám a kontroluju (několik minut). Neodpojujte kabel ani napájení.' 'Writing and checking (a few minutes). Do not disconnect the cable or the power.') 'Cyan'
    Write-Memory "firmware\$($img[0].Name)" $Root (T "nahrání $($img[0].Name)" "writing $($img[0].Name)")

    Say ''
    Say (T 'HOTOVO. SolarHash je v Nanu a zápis je zkontrolovaný.' 'DONE. SolarHash is in the Nano and the writing is checked.') 'Green'
    Say (T '  1. Odpojte napájení Nana a USB kabel.' '  1. Disconnect the power of the Nano and the USB cable.')
    Say (T '  2. Vraťte do Nana Wi-Fi přijímač a zapněte napájení.' '  2. Put the Wi-Fi receiver back into the Nano and switch the power on.')
    Say ''
    Say (T 'PO ZAPNUTÍ POČKEJTE 70 MINUT: Nano se kalibruje. Do té doby nejde hledat Boost, ladit čipy ani přepnout režim. Nevypínejte ho, začalo by znovu. Těží přitom normálně.' 'AFTER SWITCHING ON WAIT 70 MINUTES: the Nano calibrates itself. Until then you cannot search for the Boost, tune the chips or change the mode. Do not switch it off, it would begin again. It mines normally meanwhile.') 'Yellow'
    Say ''
    Say (T 'Složku zaloha si zkopírujte ještě jinam. Je v ní čitelně heslo k vaší Wi-Fi, nikomu ji neposílejte.' 'Copy the zaloha (backup) folder somewhere else too. Your Wi-Fi password is readable in it, send it to nobody.') 'Yellow'
    Say ''
    Say (T 'TEĎ POKRAČUJTE V NÁVODU: připojení Nana k Wi-Fi' 'NOW CONTINUE IN THE MANUAL: connecting the Nano to Wi-Fi') 'Cyan'
    Say (T 'Návod se otevře v prohlížeči přímo na kroku 2. Tam je i přihlášení, heslo a nastavení poolu.' 'The manual opens in the browser right at step 2. Login, password and pool setup are there too.')
    Say (T 'Kdyby se neotevřel, dvakrát klikněte na soubor NAVOD v této složce.' 'If it does not open, double-click the file MANUAL-EN in this folder.')
    [void](Read-Host (T 'Stiskněte Enter a návod se otevře' 'Press Enter to open the manual'))
    try { Start-Process -FilePath (Join-Path $PSScriptRoot (T 'krok2.html' 'step2.html')) } catch { }
}

function Invoke-Return {
    $all = @(Get-Backups)
    if ($all.Count -eq 0) { Stop-Now (T 've složce zaloha žádná záloha není. Zkopírujte ji sem z místa, kam jste si ji uložili' 'there is no backup in the zaloha folder. Copy it here from where you saved it') }
    Say (T 'Návrat k původnímu firmwaru ze zálohy' 'Return to the original firmware from a backup') 'Cyan'
    $pick = $all[0]
    if ($all.Count -gt 1) {
        Say ''
        Say (T 'Zálohy (první je nejstarší):' 'Backups (the first one is the oldest):')
        for ($i = 0; $i -lt $all.Count; $i++) { Say ("  {0}. {1}" -f ($i + 1), $all[$i].Name) }
        $no = 0
        if (-not [int]::TryParse((Read-Host (T 'Napište číslo zálohy z tohoto Nana' 'Type the number of the backup of this Nano')), [ref]$no) -or $no -lt 1 -or $no -gt $all.Count) {
            Stop-Now (T 'takové číslo v seznamu není. Nic se nezapsalo' 'there is no such number in the list. Nothing was written')
        }
        $pick = $all[$no - 1]
    }
    Say (T 'Kontroluju zálohu...' 'Checking the backup...')
    if (-not (Test-Backup $pick.FullName)) { Stop-Now (T 'záloha je poškozená. Nic se nezapsalo' 'the backup is damaged. Nothing was written') }
    Say (T "Záloha $($pick.Name) je v pořádku." "The backup $($pick.Name) is fine.") 'Green'
    Say ''
    Say (T 'Celá paměť Nana se přepíše touto zálohou. Nastavení ze SolarHash se ztratí.' 'The whole memory of the Nano is overwritten with this backup. The SolarHash settings are lost.') 'Yellow'
    Say (T 'Použijte jen zálohu ze stejného Nana.' 'Use only a backup of the same Nano.') 'Yellow'
    if ((Read-Host (T 'Pokračovat? a = ano' 'Continue? y = yes')) -ne $Yes) { Stop-Now (T 'návrat jste zrušili. Nic se nezapsalo' 'you cancelled the return. Nothing was written') }
    Wait-Nano
    Say ''
    Say (T 'Nahrávám a kontroluju (několik minut). Neodpojujte kabel ani napájení.' 'Writing and checking (a few minutes). Do not disconnect the cable or the power.') 'Cyan'
    Write-Memory $Bak $pick.FullName (T "návrat ze zálohy $($pick.Name)" "return from the backup $($pick.Name)")
    Say ''
    Say (T 'HOTOVO. V Nanu je zpátky obsah ze zálohy a zápis je zkontrolovaný.' 'DONE. The content of the backup is back in the Nano and the writing is checked.') 'Green'
    Say (T 'Odpojte napájení a USB kabel, vraťte Wi-Fi přijímač a Nano zapněte.' 'Disconnect the power and the USB cable, put the Wi-Fi receiver back and switch the Nano on.')
}

try {
    if (-not (Test-Path -LiteralPath $Cli)) {
        Stop-Now (T 'chybí nástroje. Klikněte na stažený ZIP pravým tlačítkem, zvolte Extrahovat vše a spusťte to z nové složky' 'the tools are missing. Right-click the downloaded ZIP, choose Extract All and run it from the new folder')
    }
    if ($Akce -eq 'instalace') { Invoke-Install } else { Invoke-Return }
} catch {
    Stop-Now $_.Exception.Message
}
