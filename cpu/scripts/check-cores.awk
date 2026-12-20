# Exactly one healthy line per online CPU. No package-controlled requests.
$1 ~ /^cpu=/ {
    split($1,pair,"=")
    cpu=pair[2]
    if (cpu !~ /^[01][0-9]$/ || seen[cpu]++ || !/ pm_en=1 / || !/pkg_ctrl=0[)]/ || /valid=0/) bad=1
    if (/ type=P\(0x40\) / && /\(hi=6[34],/) {
        p++
        if (/\(hi=63,/) cap++
    } else if (/ type=E\(0x20\) / && /\(hi=38,/) e++
    else bad=1
}
/^real_ncpus=20 / && / hwp=1 / && /\(b0=50,/ {header++}
END { exit (bad || header!=1 || p!=12 || e!=8 || cap<1) }
