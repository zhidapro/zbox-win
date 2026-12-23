param([int] $HostProcessId, [ValidateSet('drafts', 'text-cleaner')] [string] $Example)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes

# Use UI Automation on the validation host's own child, without moving the
# pointer, sending keystrokes to the foreground application or using clipboard.
$deadline = [DateTime]::UtcNow.AddSeconds(15)
do {
    $container = Get-Process -Name zbox-web-container -ErrorAction SilentlyContinue |
        Where-Object { $_.Parent.Id -eq $HostProcessId -and $_.MainWindowHandle -ne 0 } |
        Select-Object -First 1
    if ($container) { break }
    Start-Sleep -Milliseconds 100
} while ([DateTime]::UtcNow -lt $deadline)
if (!$container) { throw "No Web window for host $HostProcessId" }
$root = [System.Windows.Automation.AutomationElement]::FromHandle($container.MainWindowHandle)

function Get-ExampleControl([string] $Id) {
    $condition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::AutomationIdProperty, $Id)
    do {
        $element = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $condition)
        if ($element -and $element.Current.IsEnabled) { return $element }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "Missing or disabled control $Id"
}

$pattern = [System.Windows.Automation.ValuePattern]::Pattern
if ($Example -eq 'drafts') {
    (Get-ExampleControl draft).GetCurrentPattern($pattern).SetValue('跨平台测试')
    (Get-ExampleControl save).GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
} else {
    (Get-ExampleControl input).GetCurrentPattern($pattern).SetValue("  A  " + [char]10 + [char]10 + [char]10 + "  B ")
    $result = (Get-ExampleControl result).GetCurrentPattern($pattern)
    do {
        $text = $result.Current.Value.Replace([string][char]13, '')
        if ($text -ceq ("A" + [char]10 + [char]10 + "B")) { return }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "Unexpected text cleaner result '$text'"
}
