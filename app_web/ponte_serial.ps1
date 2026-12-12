param(
    [string]$Port = "",
    [int]$Baud = 115200,
    [int]$HttpPort = 8080,
    [int]$UdpRxPort = 5005,
    [int]$UdpTxPort = 5006
)

$ErrorActionPreference = "Continue"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $Root
$HtmlPath = Join-Path $Root "index.html"
$ExpDir = Join-Path $ProjectRoot "experimentos"
New-Item -ItemType Directory -Force $ExpDir | Out-Null

# Descobre o IP local na rede Wi-Fi / LAN para abrir no celular
$LocalIPs = @()
try {
    $LocalIPs = @([System.Net.Dns]::GetHostAddresses([System.Net.Dns]::GetHostName()) |
        Where-Object { $_.AddressFamily -eq 'InterNetwork' -and -not $_.ToString().StartsWith('127.') -and -not $_.ToString().StartsWith('169.254.') } |
        ForEach-Object { $_.ToString() })
} catch {}

# Descobre porta COM opcional (nao exige se for usar Ethernet!)
if ([string]::IsNullOrWhiteSpace($Port)) {
    $ports = @([System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object)
    if ($ports.Count -ge 1) {
        $Port = $ports[0]
    }
}

Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host "  ParkRT - Ponte Ethernet UDP / Serial + Servidor Web (App)   " -ForegroundColor Cyan
Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host "Ethernet UDP : escutando porta $UdpRxPort (envia comandos na $UdpTxPort)" -ForegroundColor Green
if ($Port) {
    Write-Host "Serial (opc.): $Port ($Baud baud)" -ForegroundColor DarkGray
} else {
    Write-Host "Serial (opc.): nenhuma porta COM (usando Ethernet UDP!)" -ForegroundColor DarkGray
}
Write-Host ""
Write-Host "Abra no PC      : http://localhost:$HttpPort" -ForegroundColor Green
foreach ($ip in $LocalIPs) {
    Write-Host "Abra no CELULAR : http://${ip}:$HttpPort" -ForegroundColor Green
}
Write-Host ""
Write-Host "Atalhos de teclado (enviados para a Galileo via Ethernet/Serial):" -ForegroundColor Yellow
Write-Host "  [e] Iniciar/parar medicao E1-E2   [r] Baixar relatorio + CSV"
Write-Host "  [m] Modo Maquete / Real (UFOP)    [a] Ligar/desligar JSON"
Write-Host "  [+] / [-] Ajustar limiar          [l] Mostrar resumo no LCD"
Write-Host "  Ctrl+C para encerrar."
Write-Host "==============================================================" -ForegroundColor Cyan

# Abre servidor HTTP (sem exigir admin)
$listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Any, $HttpPort)
$listener.Start()

# Abre socket UDP na porta 5005 para receber telemetria da Galileo via cabo Ethernet
$udpClient = $null
try {
    $udpClient = New-Object System.Net.Sockets.UdpClient
    $udpClient.Client.SetSocketOption([System.Net.Sockets.SocketOptionLevel]::Socket, [System.Net.Sockets.SocketOptionName]::ReuseAddress, $true)
    $udpClient.Client.Bind((New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, $UdpRxPort)))
    $udpClient.EnableBroadcast = $true
} catch {
    Write-Host "[UDP] Aviso: nao foi possivel abrir porta UDP $UdpRxPort ($($_.Exception.Message))" -ForegroundColor Red
}

$serial = $null
$serialError = "Aguardando Ethernet (porta $UdpRxPort) ou Serial..."
$serialBuffer = ""
$lastStateJson = "null"
$events = New-Object System.Collections.Generic.List[string]
$lastRetry = [DateTime]::MinValue
$lastUdpRx = [DateTime]::MinValue
$lastGalileoIp = ""
$activeReportFile = $null
$inReport = $false

function Try-OpenSerial {
    if ([string]::IsNullOrWhiteSpace($Port)) { return }
    if ($script:serial -and $script:serial.IsOpen) { return }
    if (([DateTime]::Now - $script:lastRetry).TotalSeconds -lt 3) { return }
    $script:lastRetry = [DateTime]::Now
    try {
        $sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, None, 8, One
        $sp.ReadTimeout = 50
        $sp.DtrEnable = $true
        $sp.Open()
        $script:serial = $sp
        Write-Host "[Serial] Conectado em $Port ($Baud baud)!" -ForegroundColor Green
    } catch {
        # Silencioso quando usando Ethernet
    }
}

function Send-CommandToGalileo([string]$cmdChar) {
    if ([string]::IsNullOrEmpty($cmdChar)) { return }
    $b = [Text.Encoding]::ASCII.GetBytes($cmdChar.Substring(0, 1))
    $sentCount = 0

    # Envia broadcast UDP na porta 5006 por TODAS as interfaces IPv4 ativas (Ethernet direto + Wi-Fi)
    try {
        $nics = [System.Net.NetworkInformation.NetworkInterface]::GetAllNetworkInterfaces() |
            Where-Object { $_.OperationalStatus -eq 'Up' -and $_.NetworkInterfaceType -ne 'Loopback' }
        foreach ($nic in $nics) {
            $props = $nic.GetIPProperties()
            foreach ($ua in $props.UnicastAddresses) {
                if ($ua.Address.AddressFamily -eq [System.Net.Sockets.AddressFamily]::InterNetwork) {
                    $sender = $null
                    try {
                        $sender = New-Object System.Net.Sockets.UdpClient (New-Object System.Net.IPEndPoint($ua.Address, 0))
                        $sender.EnableBroadcast = $true
                        $ep = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Broadcast, $UdpTxPort)
                        [void]$sender.Send($b, $b.Length, $ep)
                        $sentCount++
                    } catch {} finally {
                        if ($sender) { $sender.Close() }
                    }
                }
            }
        }
    } catch {}

    # Tambem envia pela serial caso esteja conectada
    if ($script:serial -and $script:serial.IsOpen) {
        try {
            $script:serial.Write($b, 0, $b.Length)
            $sentCount++
        } catch {}
    }

    Write-Host "[CMD] Enviado '$($cmdChar.Substring(0,1))' para a Galileo ($sentCount interfaces)." -ForegroundColor Magenta
}

function Process-Line([string]$line, [string]$source) {
    $line = $line.Trim()
    if ([string]::IsNullOrEmpty($line)) { return }

    if ($line.StartsWith("{") -and $line.EndsWith("}")) {
        try {
            $null = ConvertFrom-Json $line
            $script:lastStateJson = $line
            Write-Host "[$source JSON] $line" -ForegroundColor DarkCyan
        } catch {
            Write-Host "[$source JSON-INV] $line" -ForegroundColor Red
        }
        return
    }

    if ($line.Contains("ENTRADA:")) {
        $script:events.Insert(0, $line)
        if ($script:events.Count -gt 20) { $script:events.RemoveAt($script:events.Count - 1) }
        Write-Host "[$source EVENTO] $line" -ForegroundColor Yellow
        return
    }

    if ($line.Contains("RELATORIO PARKRT")) {
        $ts = Get-Date -Format "yyyyMMdd_HHmmss"
        $script:activeReportFile = Join-Path $ExpDir "relatorio_${ts}.txt"
        $script:inReport = $true
        Write-Host "`n[COLETA] Salvando relatorio em: $($script:activeReportFile)" -ForegroundColor Green
    }

    if ($script:inReport -and $script:activeReportFile) {
        Add-Content -Path $script:activeReportFile -Value $line -Encoding UTF8
        Write-Host "  $line" -ForegroundColor White
        if ($line.StartsWith("--------------------------------------") -or $line.StartsWith("E5 Pico pilha")) {
            $script:inReport = $false
            Write-Host "[COLETA] Relatorio salvo com sucesso!`n" -ForegroundColor Green
        }
    } else {
        Write-Host "[$source] $line" -ForegroundColor Gray
    }
}

function Send-HttpResponse($stream, [string]$status, [string]$contentType, [byte[]]$body) {
    $hdr = "HTTP/1.1 $status`r`nContent-Type: $contentType`r`nContent-Length: $($body.Length)`r`nCache-Control: no-store`r`nAccess-Control-Allow-Origin: *`r`nConnection: close`r`n`r`n"
    $hdrBytes = [Text.Encoding]::ASCII.GetBytes($hdr)
    $stream.Write($hdrBytes, 0, $hdrBytes.Length)
    $stream.Write($body, 0, $body.Length)
    $stream.Flush()
}

function Escape-JsonStr([string]$s) {
    return $s.Replace('\', '\\').Replace('"', '\"').Replace("`r", '').Replace("`n", '')
}

try {
    while ($true) {
        Try-OpenSerial

        # 0) Comandos digitados no teclado do terminal
        try {
            while ([Console]::KeyAvailable) {
                $key = [Console]::ReadKey($true)
                if ($key.KeyChar -and ([int]$key.KeyChar -ge 32) -and ([int]$key.KeyChar -le 126)) {
                    Send-CommandToGalileo ([string]$key.KeyChar)
                }
            }
        } catch {}

        # 1) Leitura nao bloqueante dos pacotes UDP (cabo Ethernet)
        if ($udpClient) {
            try {
                while ($udpClient.Available -gt 0) {
                    $remoteEp = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
                    $data = $udpClient.Receive([ref]$remoteEp)
                    $lastUdpRx = [DateTime]::Now
                    $lastGalileoIp = $remoteEp.Address.ToString()
                    $text = [Text.Encoding]::ASCII.GetString($data)
                    foreach ($ln in ($text -split "`r?`n")) {
                        Process-Line $ln "ETH"
                    }
                }
            } catch {}
        }

        # 2) Leitura nao bloqueante da porta serial (se houver)
        if ($serial -and $serial.IsOpen) {
            try {
                $chunk = $serial.ReadExisting()
                if ($chunk) {
                    $serialBuffer += $chunk
                    while ($serialBuffer.Contains("`n")) {
                        $idx = $serialBuffer.IndexOf("`n")
                        $line = $serialBuffer.Substring(0, $idx)
                        $serialBuffer = $serialBuffer.Substring($idx + 1)
                        Process-Line $line "SER"
                    }
                }
            } catch {
                try { $serial.Close() } catch {}
                $serial = $null
            }
        }

        # 3) Atende requisicoes HTTP do navegador / celulares
        while ($listener.Pending()) {
            $client = $listener.AcceptTcpClient()
            try {
                $client.ReceiveTimeout = 500
                $stream = $client.GetStream()
                $buf = New-Object byte[] 2048
                $n = $stream.Read($buf, 0, $buf.Length)
                $req = [Text.Encoding]::ASCII.GetString($buf, 0, $n)
                $firstLine = ($req -split "`r?`n")[0]
                $path = "/"
                if ($firstLine -match '^[A-Z]+\s+([^\s]+)') { $path = $Matches[1] }

                if ($path -eq "/" -or $path -eq "/index.html") {
                    $bytes = [IO.File]::ReadAllBytes($HtmlPath)
                    Send-HttpResponse $stream "200 OK" "text/html; charset=utf-8" $bytes
                } elseif ($path.StartsWith("/api/status")) {
                    $ethOk = (([DateTime]::Now - $lastUdpRx).TotalSeconds -lt 5)
                    $serOk = ($serial -ne $null -and $serial.IsOpen)
                    $isConn = ($ethOk -or $serOk)
                    $connLabel = if ($ethOk) { "Ethernet UDP :$UdpRxPort" } elseif ($serOk) { "Serial $Port" } else { "" }
                    $errMsg = if ($isConn) { "" } else { $serialError }
                    $evArr = ($events | ForEach-Object { '"' + (Escape-JsonStr $_) + '"' }) -join ','
                    $errEsc = Escape-JsonStr $errMsg
                    $json = "{`"connected`":$($isConn.ToString().ToLower()),`"port`":`"$connLabel`",`"error`":`"$errEsc`",`"state`":$lastStateJson,`"events`":[$evArr]}"
                    Send-HttpResponse $stream "200 OK" "application/json; charset=utf-8" ([Text.Encoding]::UTF8.GetBytes($json))
                } elseif ($path -match '^/api/cmd\?c=(.+)$') {
                    $cDecoded = [System.Uri]::UnescapeDataString($Matches[1])
                    Send-CommandToGalileo $cDecoded
                    Send-HttpResponse $stream "200 OK" "application/json; charset=utf-8" ([Text.Encoding]::UTF8.GetBytes('{"ok":true}'))
                } else {
                    Send-HttpResponse $stream "404 Not Found" "text/plain" ([Text.Encoding]::ASCII.GetBytes("Not found"))
                }
            } catch {} finally {
                $client.Close()
            }
        }

        Start-Sleep -Milliseconds 15
    }
} finally {
    if ($udpClient) { $udpClient.Close() }
    if ($serial -and $serial.IsOpen) { $serial.Close() }
    $listener.Stop()
}
