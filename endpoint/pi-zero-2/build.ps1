$ErrorActionPreference="Stop"
Set-Location $PSScriptRoot
$gcc=".\tools\bin\aarch64-none-elf-gcc.exe"
& $gcc -mcpu=cortex-a53 -ffreestanding -fno-stack-protector -fno-pie -nostdlib -O2 -mgeneral-regs-only -mstrict-align -Wall -Wextra -Werror -Wno-misleading-indentation -Isrc -T platform/link.ld platform/start.S platform/diagnostic.c src/pcm.c src/w5500.c -o build/diagnostic.elf
if($LASTEXITCODE){throw "compile failed"}
& .\tools\bin\aarch64-none-elf-objcopy.exe -O binary build/diagnostic.elf build/diagnostic/kernel8.img
if($LASTEXITCODE){throw "objcopy failed"}
