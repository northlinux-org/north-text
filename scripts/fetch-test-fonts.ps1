$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot '../tests/fonts'
$corpus = Join-Path $root 'corpus'
New-Item -ItemType Directory -Force $corpus | Out-Null
foreach ($line in Get-Content -LiteralPath (Join-Path $root 'MANIFEST.sha256')) {
    if ($line -notmatch '^([0-9a-f]{64})  ([A-Za-z0-9-]+\.[A-Za-z0-9]+)  (https://\S+)$') {
        throw "Invalid font manifest entry: $line"
    }
    $hash = $Matches[1]
    $name = $Matches[2]
    $uri = $Matches[3]
    $file = Join-Path $corpus $name
    if ((Test-Path -LiteralPath $file) -and
        (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -eq $hash) {
        continue
    }
    $temporary = "$file.$PID.tmp"
    try {
        Invoke-WebRequest -UseBasicParsing -Uri $uri -OutFile $temporary
        if ((Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash -ne $hash) {
            throw "SHA-256 mismatch for $name"
        }
        Move-Item -LiteralPath $temporary -Destination $file -Force
    } finally {
        if (Test-Path -LiteralPath $temporary) {
            Remove-Item -LiteralPath $temporary
        }
    }
}
