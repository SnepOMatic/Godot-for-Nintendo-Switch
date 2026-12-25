# switch_gdb_sample.ps1 - run the GDB sampling profiler from Windows (no WSL).
#
# Same as scripts/switch_gdb_sample.py, which does the work; this only finds a
# Windows Python and passes the arguments through. Needs Python 3 for Windows
# (winget install Python.Python.3.12) and a Windows gdb.exe.
#
# Example (from the godot3-switch folder):
#   .\scripts\switch_gdb_sample.ps1 -Gdb ..\..\gdb.exe -Ip 192.168.0.29 `
#       -Elf bin\godot.switch.opt.64 -Count 150 -Period 0.5 -Trace
#
# Any other switch_gdb_sample.py option can go after -- , e.g.  -- --mode interrupt --pid 140

param(
    [string]$Gdb = "aarch64-none-elf-gdb.exe",
    [Parameter(Mandatory = $true)][string]$Ip,
    [Parameter(Mandatory = $true)][string]$Elf,
    [int]$Count = 150,
    [double]$Period = 0.5,
    [string]$Base = "",
    [switch]$Trace, # Print GDB's traffic (the .py --verbose). (-Verbose is reserved by PowerShell.)
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$Rest
)

$ErrorActionPreference = "Stop"
$script = Join-Path $PSScriptRoot "switch_gdb_sample.py"

# py (the Python launcher) or python, whichever is installed.
$python = $null
foreach ($candidate in @("py", "python", "python3")) {
    $cmd = Get-Command $candidate -ErrorAction SilentlyContinue
    # Skip the Microsoft Store placeholder and MSYS2/Cygwin Pythons (devkitPro
    # ships one): those are POSIX builds that mangle Windows paths.
    if ($cmd -and $cmd.Source -notmatch "WindowsApps|msys|cygwin") { $python = $cmd.Source; break }
}
if (-not $python) {
    Write-Error "Python 3 for Windows not found. Install it with:  winget install Python.Python.3.12"
}

# The py launcher follows the script's "#!/usr/bin/env python3" line and would
# pick devkitPro's MSYS2 python3 from PATH; "-3" makes it use a Windows Python.
$pre = @()
if ((Split-Path $python -Leaf) -ieq "py.exe") { $pre = @("-3") }

$argsList = $pre + @($script, "--gdb", $Gdb, "--ip", $Ip, "--elf", $Elf, "--count", $Count, "--period", $Period)
if ($Base) { $argsList += @("--base", $Base) }
if ($Trace) { $argsList += "--verbose" }
if ($Rest) { $argsList += ($Rest | Where-Object { $_ -ne "--" }) }

& $python @argsList
exit $LASTEXITCODE
