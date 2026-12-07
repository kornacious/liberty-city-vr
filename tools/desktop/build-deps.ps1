param(
    [Parameter(Mandatory=$true)][string]$Cache,
    [Parameter(Mandatory=$true)][string]$Prefix,
    [Parameter(Mandatory=$true)][string]$Bash,
    [string]$LlvmMingw = $env:LLVM_MINGW_ROOT
)
$ErrorActionPreference='Stop'
if($LlvmMingw){
    if(!(Test-Path (Join-Path $LlvmMingw 'bin/x86_64-w64-mingw32-clang.exe'))){
        throw "llvm-mingw UCRT toolchain not found at $LlvmMingw."
    }
    $env:LLVM_MINGW_ROOT=$LlvmMingw
    $env:PATH=(Join-Path $LlvmMingw 'bin')+';'+$env:PATH
} elseif(!(Get-Command 'x86_64-w64-mingw32-clang.exe' -ErrorAction SilentlyContinue)){
    throw 'Pass -LlvmMingw <path> (or set LLVM_MINGW_ROOT) with a portable llvm-mingw UCRT toolchain.'
}
$script=Join-Path $PSScriptRoot 'build-deps.sh'
& $Bash $script $Cache $Prefix windows
if($LASTEXITCODE){throw "Desktop dependency build failed ($LASTEXITCODE)."}
