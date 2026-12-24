# Claudy aliases for PowerShell. This is your copy: edit it freely, then open a new tab.
# PowerShell's own aliases cannot take fixed arguments, so these are small functions.
# The gl shortcut that cmd has is called glog here, because gl already means Get-Location.

function cc { if ($MyInvocation.ExpectingInput) { $input | claude @args } else { claude @args } }
function ccc { if ($MyInvocation.ExpectingInput) { $input | claude --continue @args } else { claude --continue @args } }
function ccr { claude --resume @args }

function gs { git status @args }
function gd { git diff @args }
function glog { git log --oneline --graph --decorate @args }

function ll { Get-ChildItem -Force @args }
function e. { explorer.exe . }
function .. { Set-Location .. }
function ... { Set-Location ../.. }
