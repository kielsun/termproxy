# Source this file from Fish.
set -g __termproxy_root (cd (dirname (status filename))/..; and pwd -P)

function proxy --description 'Select a proxy for this terminal session'
    set -l bin "$__termproxy_root/build/termproxy"
    if set -q TERMPROXY_BIN[1]; and test -n "$TERMPROXY_BIN"
        set bin "$TERMPROXY_BIN"
    else if not test -x "$bin"
        set bin (command -s termproxy)
    end
    if not test -x "$bin"
        printf '%s\n' 'Build termproxy first or set TERMPROXY_BIN to its executable path.' >&2
        return 1
    end
    switch "$argv[1]"
        case list help --help
            "$bin" $argv
            return $status
    end
    set -l rows ("$bin" env $argv)
    set -l result $status
    if test "$result" -eq 2
        return 0
    else if test "$result" -ne 0
        return "$result"
    end

    set -l names http_proxy https_proxy all_proxy no_proxy
    if test (count $rows) -ne (count $names)
        printf '%s\n' 'Invalid response from termproxy.' >&2
        return 1
    end
    for i in (seq (count $names))
        if not string match -q -- "$names[$i]=*" "$rows[$i]"
            printf '%s\n' 'Invalid response from termproxy.' >&2
            return 1
        end
    end
    set -l active 0
    for i in (seq (count $names))
        set -l name "$names[$i]"
        set -l upper (string upper -- "$name")
        set -l value (string replace -- "$name=" '' "$rows[$i]")
        if test -n "$value"
            set -gx "$name" "$value"
            set -gx "$upper" "$value"
            if test "$i" -lt 4
                set active 1
            end
        else
            set -eg "$name"
            set -eg "$upper"
        end
    end
    if test "$active" -eq 1
        printf '%s\n' 'Terminal proxy applied.'
    else
        printf '%s\n' 'Terminal proxy disabled.'
    end
    return 0
end
