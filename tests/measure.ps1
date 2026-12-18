# Run under PowerShell 7 with only one instance of DualScreenAlerts.exe open.
param([ValidateSet('v1','v2')][string]$Label='v2',[string]$OutFile='metrics.csv',[switch]$WithToast)
$ErrorActionPreference='Stop'
$apps=@(Get-Process -Name DualScreenAlerts)
if($apps.Count -ne 1){throw 'Run exactly one DualScreenAlerts.exe instance'}
$app=$apps[0]
$size=(Get-Item -LiteralPath $app.Path).Length
$instance=$app.ProcessName
$counter=[System.Diagnostics.PerformanceCounter]::new('Process','Working Set - Private',$instance)
$pidCounter=[System.Diagnostics.PerformanceCounter]::new('Process','ID Process',$instance)
if($pidCounter.RawValue -ne $app.Id){throw 'Counter instance mismatch'}
$privateWs=$counter.RawValue
$results=@()
$signal=[System.Threading.EventWaitHandle]::OpenExisting('Local\DualScreenAlerts.Visible.Win11.'+$Label)
Start-Sleep -Seconds 5
foreach($stage in 'idle','toast','after'){
    if($stage -ne 'idle' -and !$WithToast){break}
    if($stage -eq 'toast'){
        & powershell.exe -NoProfile -NonInteractive -Command @'
# This is a local, silent Windows notification. No external input or network access.
$ErrorActionPreference='Stop'
[Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime] > $null
[Windows.Data.Xml.Dom.XmlDocument,Windows.Data.Xml.Dom,ContentType=WindowsRuntime] > $null
$id = '{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\WindowsPowerShell\v1.0\powershell.exe'
$doc=[Windows.Data.Xml.Dom.XmlDocument]::new()
$body="<toast><visual><binding template='ToastGeneric'><text>双屏提醒 · 性能测试</text><text>这是一条静音的本地测试通知，几秒后会自动收起。</text></binding></visual><audio silent='true'/></toast>"
$doc.LoadXml($body)
$toast=[Windows.UI.Notifications.ToastNotification]::new($doc)
$toast.Tag='MultiScreenTest'
$toast.ExpirationTime=[DateTimeOffset]::Now.AddSeconds(40)
$n=[Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier($id)
$n.Show($toast)

'@
        if($LASTEXITCODE -ne 0){throw 'Demo failed'}
        if(!$signal.WaitOne(3000)){throw 'No mirror detected. Check notifications, DND and extended monitors.'}
    }
    $duration=@{idle=30;toast=5;after=10}[$stage]
    if($stage -eq 'after'){Start-Sleep -Seconds 5}
    $app.Refresh()
    $cpu0=$app.TotalProcessorTime.TotalMilliseconds
    $watch=[Diagnostics.Stopwatch]::StartNew()
    for($i=1;$i -le $duration*4;$i++){
        Start-Sleep -Milliseconds ([math]::Max(1,$i*250-$watch.ElapsedMilliseconds))
        $app.Refresh()
        if($app.HasExited){throw 'Process exited'}
        $privateWs=$counter.RawValue
        $results += [pscustomobject]@{
            build=$Label; stage=$stage; ms=$watch.ElapsedMilliseconds; fileBytes=$size
            privateWS=$privateWs; totalWS=$app.WorkingSet64
            privateCommit=$app.PrivateMemorySize64; cpuMs=[math]::Round($app.TotalProcessorTime.TotalMilliseconds-$cpu0,3)
            handles=$app.HandleCount; mirrorVisible=$signal.WaitOne(0)
        }
    }
    $part=@($results|Where-Object stage -eq $stage)
    $n=@($part|Where-Object mirrorVisible).Count
    $stat=@{visibleSamples=$n;label=$Label; stage=$stage; samples=$part.Count; cpuMs=$part[-1].cpuMs; fileBytes=$size}
    foreach($field in 'privateWS','totalWS','privateCommit'){
        $values=@($part.$field|Sort-Object)
        $stat[$field+'MedianMiB']=[math]::Round(($values[$values.Count/2-1]+$values[$values.Count/2])/2/1MB,3)
        $stat[$field+'MaxMiB']=[math]::Round($values[-1]/1MB,3)
    }
    $stat|ConvertTo-Json -Compress
}
$results|Export-Csv -NoTypeInformation -Encoding UTF8 -Path $OutFile
$counter.Dispose()
$pidCounter.Dispose()
$signal.Dispose()
