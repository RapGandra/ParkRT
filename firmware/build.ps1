param(
    [ValidateSet("freertos", "superloop", "ufop", "blinky", "all")]
    [string]$Target = "all",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$Root    = Split-Path -Parent $MyInvocation.MyCommand.Path
$Bin     = Join-Path $Root "toolchain\bin"
$Gcc     = Join-Path $Bin "i686-elf-gcc.exe"
$Size    = Join-Path $Bin "i686-elf-size.exe"
$ReadElf = Join-Path $Bin "i686-elf-readelf.exe"

if (-not (Test-Path $Gcc)) {
    throw "Compilador nao encontrado em $Gcc"
}

$BuildDir  = Join-Path $Root "build"
$DemoDir   = Join-Path $Root "galileo_demo"
$KernelDir = Join-Path $Root "FreeRTOS_Source"
$ParkDir   = Join-Path $Root "parkrt"
$PortDir   = Join-Path $KernelDir "portable\GCC\IA32_flat"
$MemDir    = Join-Path $KernelDir "portable\MemMang"

if ($Clean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}
New-Item -ItemType Directory -Force $BuildDir | Out-Null

$Includes = @(
    "-I$DemoDir",
    "-I$DemoDir\Support_Files",
    "-I$ParkDir",
    "-I$KernelDir\include",
    "-I$PortDir"
)

$CFlags = @(
    "-O1", "-g3", "-Wall", "-Wextra",
    "-march=pentium",
    "-Wno-ignored-qualifiers",
    "-mno-ms-bitfields",
    "-ffunction-sections",
    "-fdata-sections",
    "-ffreestanding",
    "-fmessage-length=0"
) + $Includes

$AsFlags = @(
    "-Wa,--gdwarf2",
    "-Wa,-march=pentium"
) + $Includes

function Build-Elf([string]$Name, [string[]]$CSources, [string[]]$AsmSources, [string]$OutName, [string[]]$ExtraFlags = @()) {
    $ObjDir = Join-Path $BuildDir "obj_$Name"
    New-Item -ItemType Directory -Force $ObjDir | Out-Null
    $Objects = @()

    Write-Host "`n==================== BUILD: $Name ($OutName) ====================" -ForegroundColor Cyan
    foreach ($src in $CSources) {
        $base = [IO.Path]::GetFileNameWithoutExtension($src)
        $obj  = Join-Path $ObjDir "$base.o"
        $Objects += $obj
        & $Gcc @CFlags @ExtraFlags -c $src -o $obj
        if ($LASTEXITCODE -ne 0) { throw "Falha ao compilar $src" }
    }
    foreach ($src in $AsmSources) {
        $base = [IO.Path]::GetFileNameWithoutExtension($src)
        $obj  = Join-Path $ObjDir "$base.o"
        $Objects += $obj
        & $Gcc @AsFlags -c $src -o $obj
        if ($LASTEXITCODE -ne 0) { throw "Falha ao montar $src" }
    }

    $OutElf = Join-Path $BuildDir $OutName
    $OutMap = Join-Path $BuildDir ([IO.Path]::ChangeExtension($OutName, ".map"))
    $LinkerScript = Join-Path $DemoDir "elf_ia32_efi.lds"

    & $Gcc -nostdlib `
        -Xlinker -T -Xlinker $LinkerScript `
        -Xlinker "-Map=$OutMap" `
        -Xlinker --gc-sections `
        @Objects -lgcc -o $OutElf
    if ($LASTEXITCODE -ne 0) { throw "Falha no linker ($Name)" }

    Write-Host "OK: $OutElf" -ForegroundColor Green
    & $Size $OutElf
    & $ReadElf -h $OutElf | Select-String -Pattern "Class:|Machine:|Entry point"
}

$KernelSources = @(
    "$KernelDir\list.c",
    "$KernelDir\queue.c",
    "$KernelDir\tasks.c",
    "$KernelDir\timers.c",
    "$KernelDir\event_groups.c",
    "$KernelDir\stream_buffer.c",
    "$PortDir\port.c",
    "$MemDir\heap_4.c"
)

$BspSources = @(
    "$DemoDir\Support_Files\GPIO_I2C.c",
    "$DemoDir\Support_Files\HPET.c",
    "$DemoDir\Support_Files\freestanding_functions.c",
    "$DemoDir\Support_Files\galileo-support.c",
    "$DemoDir\Support_Files\printf-stdarg.c"
)

$ParkShared = @(
    "$ParkDir\galileo_pins.c",
    "$ParkDir\galileo_eth.c",
    "$ParkDir\lcd_softi2c.c",
    "$ParkDir\parkrt_common.c"
)

$TargetsToRun = if ($Target -eq "all") { @("freertos", "superloop") } else { @($Target) }

foreach ($t in $TargetsToRun) {
    if ($t -eq "freertos") {
        Build-Elf "freertos" ($KernelSources + $BspSources + $ParkShared + @("$ParkDir\main_freertos.c")) `
                             @("$PortDir\portASM.S", "$DemoDir\Support_Files\startup.S") `
                             "ParkRT_FreeRTOS.elf"
        Copy-Item (Join-Path $BuildDir "ParkRT_FreeRTOS.elf") (Join-Path $BuildDir "RTOSDemo.elf") -Force
    } elseif ($t -eq "superloop") {
        # Superloop usa a mesma BSP/drivers (galileo-support precisa de port/FreeRTOS apenas para g_printf se usado;
        # como main_superloop usa vGalileoPuts direto, nao linka tarefas do FreeRTOS -> --gc-sections remove tudo nao usado!)
        Build-Elf "superloop" ($BspSources + $ParkShared + @("$ParkDir\main_superloop.c")) `
                              @("$DemoDir\Support_Files\startup.S") `
                              "ParkRT_Superloop.elf"
    } elseif ($t -eq "ufop") {
        Build-Elf "ufop" ($KernelSources + $BspSources + $ParkShared + @("$ParkDir\main_freertos.c")) `
                         @("$PortDir\portASM.S", "$DemoDir\Support_Files\startup.S") `
                         "ParkRT_FreeRTOS_UFOP.elf" `
                         @("-DPARKRT_DEFAULT_MODO_REAL=1")
    } elseif ($t -eq "blinky") {
        Build-Elf "blinky" ($KernelSources + $BspSources + @("$DemoDir\main.c", "$DemoDir\Blinky_Demo\main_blinky.c")) `
                           @("$PortDir\portASM.S", "$DemoDir\Support_Files\startup.S") `
                           "RTOSDemo_Blinky.elf"
    }
}
