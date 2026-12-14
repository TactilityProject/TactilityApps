# Runs automatron.py from the folder of this script, on Windows.
# PowerShell passes the arguments to Python as they are, without parsing them again.
$script = Join-Path $PSScriptRoot "automatron.py"
if (Get-Command py -ErrorAction SilentlyContinue) {
    & py -3 $script @args
} elseif (Get-Command python -ErrorAction SilentlyContinue) {
    & python $script @args
} else {
    Write-Error "Python 3 is not installed: neither py nor python was found"
    exit 1
}
exit $LASTEXITCODE
