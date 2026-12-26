# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S – the installer for Windows.
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Instalace SolarHash přes USB: nejdřív záloha celé paměti Nana, pak nahrání a kontrola; návrat ze zálohy.
#
#   nano.ps1 instalace    backup (read twice and compared), then the firmware with a read-back check
#   nano.ps1 navrat       writes a backup back
# Nothing is written to the Nano before a whole and checked backup of it is on the disk.
param([ValidateSet('instalace', 'navrat')][string]$Akce = 'instalace')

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

function Say($text, $color = 'Gray') { Write-Host $text -ForegroundColor $color }
function Note($text) {
    try { Add-Content -LiteralPath $Log -Encoding UTF8 -Value ("{0:yyyy-MM-dd HH:mm:ss}  {1}" -f (Get-Date), $text) } catch { }
}
function Stop-Now($text) {
    Say ''
    Say "STOP: $text" 'Red'
    Say 'Když si nevíte rady, pošlete fotku tohoto okna na firmware@solarhash.cz. Zálohu nikdy neposílejte.'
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
    Say 'Připojte Nano k počítači:' 'Yellow'
    Say '  1. Odpojte Nano od napájení.'
    Say '  2. Vytáhněte z Nana malý Wi-Fi přijímač.'
    Say '  3. Propojte Nano s počítačem kabelem, který má na obou koncích velké USB (USB-A).'
    Say '  4. Sponkou stiskněte a držte skryté tlačítko, zapněte napájení a pak tlačítko pusťte.'
}

function Install-Driver {
    Say ''
    Say 'Nano je připojené, jen Windows k němu poprvé potřebují ovladač.' 'Yellow'
    Say 'Otevřu program Zadig. Windows se zeptají na povolení, potvrďte ho.'
    Say '  1. Nahoře v řádku má být vybrané zařízení s USB ID 29F1 0230.'
    Say '  2. Klikněte na velké tlačítko Install Driver a počkejte na konec.'
    Say 'Jiné zařízení nevybírejte. Tady pak budu pokračovat sám.'
    Note 'spouštím Zadig'
    try { [void](Start-Process -FilePath $Zadig -WorkingDirectory (Split-Path -Parent $Zadig) -PassThru) } catch {
        Say 'Zadig se nespustil. Otevřete ho ručně: složka nastroje, zadig, zadig.exe.' 'Yellow'
    }
}

# Waits until exactly one Nano is ready; the customer presses nothing.
function Wait-Nano {
    Show-Steps
    Say ''
    Say "Čekám na Nano (nejdéle $WaitLimitMin minut, konec je zavření okna)..." 'Cyan'
    $from = Get-Date
    $hint = $false
    $driver = $false
    while ($true) {
        $n = @(Get-NanoUsb).Count
        if ($n -gt 1) { Stop-Now 'je připojených víc Nan najednou. Nechte jen jedno a spusťte to znovu' }
        $seen = Test-ToolSeesNano
        if ($seen -eq 1) { Say 'Nano je připojené.' 'Green'; Note 'Nano nalezeno'; return }
        if ($n -eq 1 -and -not $driver) {
            Start-Sleep -Seconds 3         # Windows may be just putting the known driver on
            if ((Test-ToolSeesNano) -ne 1) { Install-Driver; $driver = $true }
        }
        $sec = [int]((Get-Date) - $from).TotalSeconds
        if ($n -eq 0 -and $sec -ge 60 -and -not $hint) {
            $hint = $true
            Say ''
            Say 'Počítač Nano zatím nevidí. Zkuste:' 'Yellow'
            Say '  - postup výše ještě jednou (tlačítko musí být stisknuté už při zapnutí napájení),'
            Say '  - jinou USB zásuvku v počítači, ne rozbočovač,'
            Say '  - jiný kabel; některé kabely jen nabíjejí.'
        }
        if ($sec -ge $WaitLimitMin * 60) { Stop-Now 'Nano se nepřipojilo. Nic se nezměnilo, můžete to spustit znovu' }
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
        Note "nástroj neskončil do $ToolLimitMin minut: $arguments"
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
        Note "čtení $file, pokus $try nedoběhl (kód $code)"
        Say "Čtení nedoběhlo (pokus $try ze 3)." 'Yellow'
        if ($try -lt 3) { Wait-Nano }
    }
    return $false
}

function Write-Memory($file, $workDir, $what) {
    for ($try = 1; $try -le 3; $try++) {
        Note "$what, pokus $try"
        $code = Invoke-Tool "flash 0 $file --medium-type SPI_NAND --verify" $workDir
        if ($code -eq 0) { Note "${what}: hotovo, zápis ověřen"; return }
        Note "$what, pokus $try neprošel (kód $code)"
        Say ''
        Say "Zápis nebo jeho kontrola neprošly (pokus $try ze 3)." 'Yellow'
        Say 'Nano není zničené: do tohoto režimu jde uvést vždy.' 'Yellow'
        if ($try -lt 3) { Wait-Nano }
    }
    Stop-Now 'zápis se třikrát nepovedl. Zkuste jiný kabel nebo jinou USB zásuvku a spusťte to znovu'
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
    if ($free -ne $null -and $free -lt 2 * $Size + 100MB) { Stop-Now 'na disku není aspoň 700 MB volného místa' }

    Say ''
    Say 'Záloha, čtení 1 ze 2 (několik minut, nic neodpojujte)...' 'Cyan'
    if (-not (Read-Memory $to 'cteni1.tmp')) { Stop-Now 'paměť Nana se nepodařilo přečíst. Do Nana se nic nezapsalo' }
    Say ''
    Say 'Záloha, čtení 2 ze 2 (kontrolní)...' 'Cyan'
    if (-not (Read-Memory $to 'cteni2.tmp')) { Stop-Now 'paměť Nana se nepodařilo přečíst podruhé. Do Nana se nic nezapsalo' }
    $one = Join-Path $to 'cteni1.tmp'
    $two = Join-Path $to 'cteni2.tmp'
    Say 'Porovnávám obě čtení...'
    $hash = Get-Hash256 $one
    if ($hash -ne (Get-Hash256 $two)) {
        Remove-Item -LiteralPath $one, $two
        Stop-Now 'obě čtení se liší, záloha by nebyla spolehlivá. Do Nana se nic nezapsalo. Zkuste jinou USB zásuvku nebo kabel'
    }
    if (-not (Test-K230Header $one)) { Stop-Now 'přečtený obsah nevypadá jako paměť Nana 3S. Do Nana se nic nezapsalo' }
    Move-Item -LiteralPath $one -Destination (Join-Path $to $Bak)
    Remove-Item -LiteralPath $two
    Set-Content -LiteralPath (Join-Path $to "$Bak.sha256") -Encoding ASCII -Value "$hash  $Bak"
    Note "záloha hotová: $to, SHA256 $hash"
    Say "Záloha je hotová: $to" 'Green'
}

# ---- the two jobs -----------------------------------------------------------
function Invoke-Install {
    $img = @(Get-ChildItem -LiteralPath $Fw -Filter '*.kdimg')
    if ($img.Count -ne 1) { Stop-Now 've složce firmware má být jeden soubor .kdimg. Stáhněte ZIP znovu a celý ho rozbalte' }
    Say "SolarHash pro Avalon Nano 3S: $($img[0].BaseName)" 'Cyan'
    Say 'Udělám zálohu celé paměti Nana, nahraju SolarHash a zápis zkontroluju. Trvá to asi 5 až 10 minut.'
    Say 'Notebook připojte k nabíječce a nenechte ho uspat.'
    Say ''
    Say 'Kontroluju stažený firmware...'
    $want = ((Get-Content -LiteralPath (Join-Path $Fw 'SHA256.txt') -TotalCount 1) -split '\s+')[0]
    if ((Get-Hash256 $img[0].FullName) -ne $want) { Stop-Now 'firmware se stáhl poškozený. Stáhněte ZIP znovu' }
    Say 'Firmware je v pořádku.' 'Green'

    $old = @(Get-Backups)
    $need = $true
    if ($old.Count -gt 0) {
        Say ''
        Say 'Ve složce zaloha už záloha je. Je z Nana, které máte teď před sebou?' 'Yellow'
        $need = (Read-Host 'a = ano, použít ji / Enter = ne, udělat novou') -ne 'a'
        if (-not $need) {
            Say 'Kontroluju zálohu...'
            if (-not (Test-Backup $old[0].FullName)) { Say 'Záloha je poškozená, udělám novou.' 'Yellow'; $need = $true }
        }
    }
    Wait-Nano
    if ($need) { New-Backup }

    Say ''
    Say 'Teď nahraju SolarHash. Původní obsah paměti se přepíše, máte ho v záloze.' 'Yellow'
    if ((Read-Host 'Pokračovat? a = ano') -ne 'a') { Stop-Now 'nahrávání jste zrušili. Do Nana se nic nezapsalo' }
    Say ''
    Say 'Nahrávám a kontroluju (několik minut). Neodpojujte kabel ani napájení.' 'Cyan'
    Write-Memory "firmware\$($img[0].Name)" $Root "nahrání $($img[0].Name)"

    Say ''
    Say 'HOTOVO. SolarHash je v Nanu a zápis je zkontrolovaný.' 'Green'
    Say '  1. Odpojte napájení Nana a USB kabel.'
    Say '  2. Vraťte do Nana Wi-Fi přijímač a zapněte napájení.'
    Say ''
    Say 'Složku zaloha si zkopírujte ještě jinam. Je v ní čitelně heslo k vaší Wi-Fi, nikomu ji neposílejte.' 'Yellow'
    Say ''
    Say 'TEĎ POKRAČUJTE V NÁVODU: připojení Nana k Wi-Fi' 'Cyan'
    Say 'Návod se otevře v prohlížeči přímo na kroku 2. Tam je i přihlášení, heslo a nastavení poolu.'
    Say 'Kdyby se neotevřel, dvakrát klikněte na soubor NAVOD v této složce.'
    [void](Read-Host 'Stiskněte Enter a návod se otevře')
    try { Start-Process -FilePath (Join-Path $PSScriptRoot 'krok2.html') } catch { }
}

function Invoke-Return {
    $all = @(Get-Backups)
    if ($all.Count -eq 0) { Stop-Now 've složce zaloha žádná záloha není. Zkopírujte ji sem z místa, kam jste si ji uložili' }
    Say 'Návrat k původnímu firmwaru ze zálohy' 'Cyan'
    $pick = $all[0]
    if ($all.Count -gt 1) {
        Say ''
        Say 'Zálohy (první je nejstarší):'
        for ($i = 0; $i -lt $all.Count; $i++) { Say ("  {0}. {1}" -f ($i + 1), $all[$i].Name) }
        $no = 0
        if (-not [int]::TryParse((Read-Host 'Napište číslo zálohy z tohoto Nana'), [ref]$no) -or $no -lt 1 -or $no -gt $all.Count) {
            Stop-Now 'takové číslo v seznamu není. Nic se nezapsalo'
        }
        $pick = $all[$no - 1]
    }
    Say 'Kontroluju zálohu...'
    if (-not (Test-Backup $pick.FullName)) { Stop-Now 'záloha je poškozená. Nic se nezapsalo' }
    Say "Záloha $($pick.Name) je v pořádku." 'Green'
    Say ''
    Say 'Celá paměť Nana se přepíše touto zálohou. Nastavení ze SolarHash se ztratí.' 'Yellow'
    Say 'Použijte jen zálohu ze stejného Nana.' 'Yellow'
    if ((Read-Host 'Pokračovat? a = ano') -ne 'a') { Stop-Now 'návrat jste zrušili. Nic se nezapsalo' }
    Wait-Nano
    Say ''
    Say 'Nahrávám a kontroluju (několik minut). Neodpojujte kabel ani napájení.' 'Cyan'
    Write-Memory $Bak $pick.FullName "návrat ze zálohy $($pick.Name)"
    Say ''
    Say 'HOTOVO. V Nanu je zpátky obsah ze zálohy a zápis je zkontrolovaný.' 'Green'
    Say 'Odpojte napájení a USB kabel, vraťte Wi-Fi přijímač a Nano zapněte.'
}

try {
    if (-not (Test-Path -LiteralPath $Cli)) {
        Stop-Now 'chybí nástroje. Klikněte na stažený ZIP pravým tlačítkem, zvolte Extrahovat vše a spusťte to z nové složky'
    }
    if ($Akce -eq 'instalace') { Invoke-Install } else { Invoke-Return }
} catch {
    Stop-Now $_.Exception.Message
}
