$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot '../data/ucd/18.0.0'
$base = 'https://www.unicode.org/Public/18.0.0'
foreach ($line in Get-Content -LiteralPath (Join-Path $root 'MANIFEST.sha256')) {
    if ($line -notmatch '^([0-9a-f]{64})  ((ucd|emoji)/(?:[A-Za-z-]+/)*[A-Za-z-]+\.txt)$') {
        throw "Invalid Unicode manifest entry: $line"
    }
    $hash = $Matches[1]
    $relative = $Matches[2]
    $file = Join-Path $root $relative
    if ((Test-Path -LiteralPath $file) -and
        (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -eq $hash) {
        continue
    }
    New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
    $temporary = "$file.$PID.tmp"
    try {
        Invoke-WebRequest -UseBasicParsing -Uri "$base/$relative" -OutFile $temporary
        if ((Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash -ne $hash) {
            throw "SHA-256 mismatch for $relative"
        }
        Move-Item -LiteralPath $temporary -Destination $file -Force
    } finally {
        if (Test-Path -LiteralPath $temporary) {
            Remove-Item -LiteralPath $temporary
        }
    }
}
