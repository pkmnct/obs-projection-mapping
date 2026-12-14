# Authenticode-signs files with the PFX in WINDOWS_SIGN_PFX_BASE64 (password
# in WINDOWS_SIGN_PFX_PASSWORD). Used by CI only when those secrets exist.
param([Parameter(Mandatory)][string[]]$Files)
$ErrorActionPreference = 'Stop'
$pfx = Join-Path $env:RUNNER_TEMP 'sign.pfx'
[IO.File]::WriteAllBytes($pfx, [Convert]::FromBase64String($env:WINDOWS_SIGN_PFX_BASE64))
try {
  $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" | Sort-Object FullName -Descending | Select-Object -First 1
  if (-not $signtool) { throw 'signtool.exe not found' }
  foreach ($file in $Files) {
    & $signtool.FullName sign /fd SHA256 /f $pfx /p $env:WINDOWS_SIGN_PFX_PASSWORD /tr http://timestamp.digicert.com /td SHA256 $file
    if ($LASTEXITCODE -ne 0) { throw "signtool failed for $file" }
  }
} finally {
  Remove-Item $pfx -Force -ErrorAction SilentlyContinue
}
