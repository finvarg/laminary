param(
    [string]$CircleSource = 'C:\Users\peter\Documents\ChatGPT\Ian Canada\bare-transmitter\vendor\circle-master',
    [string]$BootSource = 'C:\Users\peter\Documents\ChatGPT\Ian Canada\bare-transmitter\build\pi3bplus',
    [string]$ArmBin = 'C:\Users\peter\Documents\ChatGPT\Ian Canada\endpoint\tools\bin'
)
$ErrorActionPreference='Stop'
$root = $PSScriptRoot
$shared = Join-Path (Split-Path $root) 'pi-zero-2'
$build = Join-Path $root 'build'
$circle = Join-Path $build 'circle'
$env:PATH = "$ArmBin;$env:PATH"
New-Item -ItemType Directory -Force $build | Out-Null
if (!(Test-Path (Join-Path $circle 'Rules.mk'))) {
    Copy-Item -LiteralPath $CircleSource -Destination $circle -Recurse
}

$rules = Join-Path $circle 'Rules.mk'
$ruleText = [IO.File]::ReadAllText($rules)
$ruleText = [regex]::Replace($ruleText, '(?m)^\t@(?:echo -n "  WC.*|wc -c < .*|for %I in .*%~zI)\r?\n', '')
$ruleText = $ruleText.Replace('ifneq ($(strip $(shell $(LD) --help | grep -F no-warn-rwx-segments | wc -l)),0)', 'ifneq (1,0)')
[IO.File]::WriteAllText($rules,$ruleText)
$layoutFile = Join-Path $circle 'Config2.mk'
$layout = "DEFINE += -DKERNEL_MAX_SIZE=4194304 -DARM_ALLOW_MULTI_CORE`n"
$stamp = Join-Path $circle '.endpoint-layout'
$force = @()
if (!(Test-Path $stamp) -or [IO.File]::ReadAllText($stamp) -cne $layout) {
    $force = @('-B')
}
[IO.File]::WriteAllText($layoutFile,$layout)
foreach ($dir in 'lib','lib/usb','lib/input','lib/fs','lib/sched','lib/net') {
    Push-Location (Join-Path $circle $dir)
    try {
        $recipe = (Get-Item makefile).FullName
        $makefile = [IO.File]::ReadAllText($recipe)
        $patched = $makefile.Replace('@rm -f $@','@if exist $@ del /q $@')
        if ($patched -cne $makefile) {[IO.File]::WriteAllText($recipe,$patched)}
        & mingw32-make @force -j8 AARCH=64 RASPPI=3 SHELL=cmd.exe
        if ($LASTEXITCODE) {throw "Circle build failed in $dir"}
    } finally { Pop-Location }
}
[IO.File]::WriteAllText($stamp,$layout)

$html = [IO.File]::ReadAllText((Join-Path $shared 'web/index.html'))
$version=[regex]::Match($html,'<title>Laminary Endpoint (\d+\.\d+\.\d+)</title>').Groups[1].Value
if (!$version) {throw 'Endpoint version missing from the page title'}
$cSources=@('platform/audio.c','platform/network.c','platform/audio_hw.c','platform/http.c','platform/upnp.c',
    'src/pcm.c','src/w5500.c','src/config.c','src/ip_store.c','platform/sd_card.c')
$inputs=@('web/index.html')+$cSources+@('platform/runtime.h','platform/audio_hw.h','platform/upnp.h',
    'src/pcm.h','src/config.h','src/ip_store.h','src/w5500.h')
$metadata=@('Pi 3B+ native Ethernet')
foreach ($file in $inputs) {$metadata+=(Get-FileHash (Join-Path $shared $file)).Hash}
foreach ($file in @('main.cpp','lan.cpp','build.ps1')) {$metadata+=(Get-FileHash (Join-Path $root $file)).Hash}
foreach ($file in @('lib/libcircle.a','lib/net/libnet.a','lib/usb/libusb.a','lib/sched/libsched.a')) {
    $metadata+=(Get-FileHash (Join-Path $circle $file)).Hash
}
$digest=[Security.Cryptography.SHA256]::Create()
try{$buildId=([BitConverter]::ToString($digest.ComputeHash([Text.Encoding]::UTF8.GetBytes($metadata -join "`n")))).Replace('-','').Substring(0,12).ToLowerInvariant()}
finally{$digest.Dispose()}
$html=$html.Replace('Pi Zero 2 W ARM64','Pi 3B+ ARM64')
$html=$html.Replace('<span id="build-id" class="muted"></span>',('<span id="build-id" class="muted"> · build {0}</span>' -f $buildId))
$html=$html.Replace('d.ethernet_mbps ?','d.ethernet_mbps === null ? "Built-in Ethernet" : d.ethernet_mbps ?')
$html=$html.Replace('<span>SPI clock</span><span id="clock">','<span>Network interface</span><span id="clock">')
$html=$html.Replace('show("clock", (d.spi / 1e6).toFixed(2) + " MHz");','show("clock", "LAN7515");')
$html=$html.Replace('<form data-key="spi">','<form data-key="spi" hidden>')
$header=@(
 ('#define ENDPOINT_FIRMWARE_VERSION "{0}"' -f $version)
 ('#define ENDPOINT_BUILD_ID "{0}"' -f $buildId)
 ('static const unsigned char web_page[]={'+([Text.Encoding]::UTF8.GetBytes($html) -join ',')+'};')
 'static const unsigned web_page_len=sizeof web_page;'
)
[IO.File]::WriteAllLines((Join-Path $build 'web_page.h'),$header)
Write-Output "Endpoint Pi 3B+ $version build $buildId"

$sourcePlatform=Join-Path $shared 'platform'
$sourceCommon=Join-Path $shared 'src'
$flags=@('-mcpu=cortex-a53','-ffreestanding','-fno-stack-protector','-fno-pie','-O2',
    '-mgeneral-regs-only','-mstrict-align','-Wall','-Wextra','-Werror','-Wno-misleading-indentation',
    '-Wno-unused-variable','-Wno-unused-function','-DENDPOINT_PI3_NATIVE','-DTCP_MODE=0',
    '-DIP_LAST=77','-DAUDIO_PORT=4011','-DPREBUFFER_MS=8','-DSPI_CS=0','-DSPI_DIV=10',
    "-I$sourcePlatform","-I$sourceCommon","-I$build")
$objects=@()
foreach ($source in $cSources) {
    $file=Join-Path $shared $source
    if ($source -eq 'platform/http.c') {
        Copy-Item -LiteralPath $file -Destination (Join-Path $build 'http.c')
        $file=Join-Path $build 'http.c'
    }
    $object='endpoint-'+[IO.Path]::GetFileNameWithoutExtension($source)+'.o'
    & aarch64-none-elf-gcc @flags -c $file -o (Join-Path $build $object)
    if ($LASTEXITCODE) {throw "Endpoint compile failed in $source"}
    $objects+=$object
}
Copy-Item -LiteralPath (Join-Path $root 'main.cpp'),(Join-Path $root 'lan.cpp') -Destination $build
@"
CIRCLEHOME = circle
OBJS = main.o lan.o $($objects -join ' ')
LIBS = circle/lib/net/libnet.a circle/lib/sched/libsched.a circle/lib/usb/libusb.a circle/lib/input/libinput.a circle/lib/fs/libfs.a circle/lib/libcircle.a
include circle/Rules.mk
-include `$(DEPS)
"@ | Set-Content -Encoding ascii (Join-Path $build 'Makefile')
Push-Location $build
try {
    & mingw32-make -j8 AARCH=64 RASPPI=3 SHELL=cmd.exe
    if ($LASTEXITCODE) {throw 'Pi 3B+ kernel link failed'}
    $fat = Join-Path $build 'boot'
    New-Item -ItemType Directory -Force $fat | Out-Null
    foreach($file in 'bootcode.bin','start.elf','fixup.dat','bcm2710-rpi-3-b-plus.dtb','config.txt'){
        Copy-Item -LiteralPath (Join-Path $BootSource $file) -Destination $fat
    }
    Copy-Item -LiteralPath 'kernel8.img' -Destination $fat
    $image=Join-Path $build "endpoint-pi3bplus-$version.img"
    & node (Join-Path $shared 'make-image.js') $fat $image
    if ($LASTEXITCODE) {throw 'Pi 3B+ disk image creation failed'}
    Get-FileHash -LiteralPath $image
} finally { Pop-Location }
