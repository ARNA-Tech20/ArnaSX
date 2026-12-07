$ErrorActionPreference = 'Stop'
try { Wait-Process -Id %1 -Timeout 60 -ErrorAction SilentlyContinue } catch {}
Start-Sleep -Milliseconds 500
$zip = %2; $dest = %3; $tmp = Join-Path (Split-Path -Parent $zip) 'arnasx2-update'
try {
  if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
  Expand-Archive -LiteralPath $zip -DestinationPath $tmp -Force
  $src = Join-Path $tmp 'ArnaSX2'; if (-not (Test-Path $src)) { $src = $tmp }
  Copy-Item -Path (Join-Path $src '*') -Destination $dest -Recurse -Force
} catch {
  Add-Type -AssemblyName PresentationFramework
  [System.Windows.MessageBox]::Show("ArnaSX2 update failed: $($_.Exception.Message)", 'ArnaSX2') | Out-Null
}
Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item $zip -Force -ErrorAction SilentlyContinue
Start-Process -FilePath %4
