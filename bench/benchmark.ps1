<#
.SYNOPSIS
  Local loopback HTTP latency benchmark for DeskRelay using persistent HttpClient keep-alive.
  Never prints or stores the auth token.
#>
param(
    [int]$Iterations = 100,
    [switch]$IncludeImage,
    [switch]$MarkdownOnly,
    [double]$CoreBinarySizeKB = 0
)

$ErrorActionPreference = 'Stop'

if ($Iterations -lt 5) {
    $Iterations = 5
}

$cfgPath = Join-Path $env:LOCALAPPDATA 'DeskRelay\config.json'
if (-not (Test-Path $cfgPath)) {
    throw "DeskRelay config.json not found at $cfgPath. Start DeskRelay once first."
}

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$cfg = ([System.IO.File]::ReadAllText($cfgPath, $utf8NoBom).TrimStart([char]0xFEFF)) | ConvertFrom-Json
$port = [int]$cfg.port
$token = [string]$cfg.token
$baseUrl = "http://127.0.0.1:$port"

Add-Type -AssemblyName System.Net.Http

function Get-Percentile([double[]]$Sorted, [double]$Pct) {
    if ($Sorted.Count -eq 0) { return 0.0 }
    $rank = ($Pct / 100.0) * ($Sorted.Count - 1)
    $lo = [Math]::Floor($rank)
    $hi = [Math]::Ceiling($rank)
    if ($lo -eq $hi) { return $Sorted[$lo] }
    $frac = $rank - $lo
    return $Sorted[$lo] + ($Sorted[$hi] - $Sorted[$lo]) * $frac
}

function Format-Row([string]$Label, [string]$Payload, [double[]]$Samples) {
    $sorted = $Samples | Sort-Object
    $min = [Math]::Round($sorted[0], 2)
    $p50 = [Math]::Round((Get-Percentile $sorted 50), 2)
    $p95 = [Math]::Round((Get-Percentile $sorted 95), 2)
    $p99 = [Math]::Round((Get-Percentile $sorted 99), 2)
    return "| $Label | $Payload | $min | $p50 | $p95 | $p99 |"
}

# Save user clipboard text so we can restore it after benchmarking
$savedClip = $null
try { $savedClip = Get-Clipboard -Raw -ErrorAction SilentlyContinue } catch {}

# Build 1 KB UTF-8 payload with ASCII + Unicode/emoji
$seed = "DeskRelay Benchmark 🚀✨ — Café naïve résumé 日本語 1234567890! "
$sb = New-Object System.Text.StringBuilder
while ($utf8NoBom.GetByteCount($sb.ToString()) -lt 1024) {
    $null = $sb.Append($seed)
}
$payloadText = $sb.ToString()
$payloadBytes = $utf8NoBom.GetBytes($payloadText)
if ($payloadBytes.Length -gt 1024) {
    $len = $payloadText.Length
    while ($utf8NoBom.GetByteCount($payloadText.Substring(0, $len)) -gt 1024) {
        $len--
    }
    $payloadText = $payloadText.Substring(0, $len)
    $payloadBytes = $utf8NoBom.GetBytes($payloadText)
}

$handler = New-Object System.Net.Http.HttpClientHandler
$client = New-Object System.Net.Http.HttpClient($handler)
$client.Timeout = [TimeSpan]::FromSeconds(10)
$client.DefaultRequestHeaders.Add('X-Auth-Token', $token)

try {
    # Quick connectivity check + 5-request warmup
    $null = $client.GetStringAsync("$baseUrl/health").GetAwaiter().GetResult()
    for ($w = 0; $w -lt 5; $w++) {
        $null = $client.GetAsync("$baseUrl/health").GetAwaiter().GetResult()
        $wc = New-Object System.Net.Http.ByteArrayContent(,$payloadBytes)
        $wc.Headers.ContentType = [System.Net.Http.Headers.MediaTypeHeaderValue]::Parse('text/plain; charset=utf-8')
        $null = $client.PostAsync("$baseUrl/push", $wc).GetAwaiter().GetResult()
        $wc.Dispose()
        $null = $client.GetAsync("$baseUrl/pull").GetAwaiter().GetResult()
    }

    $sw = [System.Diagnostics.Stopwatch]::new()

    # 1. GET /health
    $healthSamples = New-Object 'System.Collections.Generic.List[double]'
    for ($i = 0; $i -lt $Iterations; $i++) {
        $sw.Restart()
        $resp = $client.GetAsync("$baseUrl/health").GetAwaiter().GetResult()
        $null = $resp.Content.ReadAsByteArrayAsync().GetAwaiter().GetResult()
        $sw.Stop()
        if (-not $resp.IsSuccessStatusCode) { throw "GET /health returned $([int]$resp.StatusCode)" }
        $resp.Dispose()
        $healthSamples.Add($sw.Elapsed.TotalMilliseconds)
    }

    # 2. POST /push (1 KB UTF-8)
    $pushSamples = New-Object 'System.Collections.Generic.List[double]'
    for ($i = 0; $i -lt $Iterations; $i++) {
        $content = New-Object System.Net.Http.ByteArrayContent(,$payloadBytes)
        $content.Headers.ContentType = [System.Net.Http.Headers.MediaTypeHeaderValue]::Parse('text/plain; charset=utf-8')
        $sw.Restart()
        $resp = $client.PostAsync("$baseUrl/push", $content).GetAwaiter().GetResult()
        $null = $resp.Content.ReadAsByteArrayAsync().GetAwaiter().GetResult()
        $sw.Stop()
        $content.Dispose()
        if (-not $resp.IsSuccessStatusCode) { throw "POST /push returned $([int]$resp.StatusCode)" }
        $resp.Dispose()
        $pushSamples.Add($sw.Elapsed.TotalMilliseconds)
    }

    # 3. GET /pull (1 KB UTF-8)
    $pullSamples = New-Object 'System.Collections.Generic.List[double]'
    for ($i = 0; $i -lt $Iterations; $i++) {
        $sw.Restart()
        $resp = $client.GetAsync("$baseUrl/pull").GetAwaiter().GetResult()
        $null = $resp.Content.ReadAsByteArrayAsync().GetAwaiter().GetResult()
        $sw.Stop()
        if (-not $resp.IsSuccessStatusCode) { throw "GET /pull returned $([int]$resp.StatusCode)" }
        $resp.Dispose()
        $pullSamples.Add($sw.Elapsed.TotalMilliseconds)
    }

    # 4. Optional POST /push_image (~500 KB PNG)
    $imageRow = $null
    if ($IncludeImage) {
        Add-Type -AssemblyName System.Drawing
        $bmp = New-Object System.Drawing.Bitmap(450, 450)
        $rng = New-Object System.Random(42)
        for ($y = 0; $y -lt 450; $y++) {
            for ($x = 0; $x -lt 450; $x++) {
                $bmp.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($rng.Next(256), $rng.Next(256), $rng.Next(256)))
            }
        }
        $ms = New-Object System.IO.MemoryStream
        $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $pngBytes = $ms.ToArray()
        $ms.Dispose()
        $bmp.Dispose()
        $pngKB = [Math]::Round($pngBytes.Length / 1024.0, 0)

        $probe = New-Object System.Net.Http.ByteArrayContent(,$pngBytes)
        $probe.Headers.ContentType = [System.Net.Http.Headers.MediaTypeHeaderValue]::Parse('image/png')
        $probeResp = $client.PostAsync("$baseUrl/push_image", $probe).GetAwaiter().GetResult()
        $probeStatus = [int]$probeResp.StatusCode
        $probe.Dispose()
        $probeResp.Dispose()

        if ($probeStatus -eq 402) {
            $imageRow = "| ``POST /push_image`` | ~$pngKB KB PNG | Skipped (Free Tier / 402) | — | — | — |"
        } elseif ($probeStatus -ge 200 -and $probeStatus -le 299) {
            $imgIters = [Math]::Min($Iterations, 30)
            $imgSamples = New-Object 'System.Collections.Generic.List[double]'
            for ($i = 0; $i -lt $imgIters; $i++) {
                $ic = New-Object System.Net.Http.ByteArrayContent(,$pngBytes)
                $ic.Headers.ContentType = [System.Net.Http.Headers.MediaTypeHeaderValue]::Parse('image/png')
                $sw.Restart()
                $ir = $client.PostAsync("$baseUrl/push_image", $ic).GetAwaiter().GetResult()
                $null = $ir.Content.ReadAsByteArrayAsync().GetAwaiter().GetResult()
                $sw.Stop()
                $ic.Dispose()
                $ir.Dispose()
                $imgSamples.Add($sw.Elapsed.TotalMilliseconds)
            }
            $imageRow = Format-Row "``POST /push_image`` ($imgIters iters)" "$pngKB KB PNG" $imgSamples.ToArray()
        } else {
            $imageRow = "| ``POST /push_image`` | ~$pngKB KB PNG | Error (HTTP $probeStatus) | — | — | — |"
        }
    }

    # Binary size info
    $binPath = Join-Path (Split-Path -Parent $PSScriptRoot) 'server.exe'
    $sizeNote = ''
    if ($CoreBinarySizeKB -gt 0) {
        $sizeNote = "Stripped Core binary: **$CoreBinarySizeKB KB** (``-DDESKRELAY_CORE_ONLY -O2 -s``)"
    } elseif (Test-Path $binPath) {
        $binKB = [Math]::Round((Get-Item $binPath).Length / 1024.0, 1)
        $sizeNote = "Server binary: **$binKB KB**"
    }

    $lines = New-Object 'System.Collections.Generic.List[string]'
    if (-not $MarkdownOnly) {
        $lines.Add('')
        $lines.Add("### DeskRelay Loopback Benchmark ($Iterations iterations, keep-alive)")
        $lines.Add('')
    }
    $lines.Add('| Endpoint | Payload | Min (ms) | p50 (ms) | p95 (ms) | p99 (ms) |')
    $lines.Add('|---|---|---:|---:|---:|---:|')
    $lines.Add((Format-Row '`GET /health`' '13 B' $healthSamples.ToArray()))
    $lines.Add((Format-Row '`POST /push`' "$($payloadBytes.Length) B UTF-8" $pushSamples.ToArray()))
    $lines.Add((Format-Row '`GET /pull`' "$($payloadBytes.Length) B UTF-8" $pullSamples.ToArray()))
    if ($imageRow) {
        $lines.Add($imageRow)
    }
    if ($sizeNote) {
        $lines.Add('')
        $lines.Add("_Measured over localhost HTTP keep-alive ($Iterations iterations after 5-request warmup). ${sizeNote}._")
    }
    if (-not $MarkdownOnly) {
        $lines.Add('')
    }
    Write-Output ($lines -join "`n")
} finally {
    $client.Dispose()
    $handler.Dispose()
    if ($null -ne $savedClip) {
        try { Set-Clipboard -Value $savedClip -ErrorAction SilentlyContinue } catch {}
    }
}
