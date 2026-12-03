# Source this file from Bash or Zsh.
if [ -n "${ZSH_VERSION-}" ]; then
    __termproxy_script="${(%):-%x}"
else
    __termproxy_script="${BASH_SOURCE[0]}"
fi
__termproxy_root="$(cd -- "$(dirname -- "$__termproxy_script")/.." && pwd -P)"
unset __termproxy_script

function proxy {
    local tp_bin="${TERMPROXY_BIN:-$__termproxy_root/build/termproxy}"
    local tp_output tp_status tp_http tp_https tp_all tp_no tp_extra
    if [ ! -x "$tp_bin" ] && [ -z "${TERMPROXY_BIN-}" ]; then
        tp_bin="$(command -v termproxy)" || tp_bin=
    fi
    if [ ! -x "$tp_bin" ]; then
        printf '%s\n' 'Build termproxy first or set TERMPROXY_BIN to its executable path.' >&2
        return 1
    fi
    case "${1-}" in
        list|help|--help) "$tp_bin" "$@"; return $? ;;
    esac
    tp_output="$("$tp_bin" env "$@")" && tp_status=0 || tp_status=$?
    case "$tp_status" in
        0) ;;
        2) return 0 ;;
        *) return "$tp_status" ;;
    esac
    if ! {
        IFS= read -r tp_http && IFS= read -r tp_https &&
        IFS= read -r tp_all && IFS= read -r tp_no &&
        ! IFS= read -r tp_extra
    } <<EOF_RECORDS
$tp_output
EOF_RECORDS
    then
        printf '%s\n' 'Invalid response from termproxy.' >&2
        return 1
    fi
    if [ "${tp_http%%=*}" != http_proxy ] || [ "${tp_https%%=*}" != https_proxy ] ||
       [ "${tp_all%%=*}" != all_proxy ] || [ "${tp_no%%=*}" != no_proxy ] ||
       [ "$tp_http" = http_proxy ] || [ "$tp_https" = https_proxy ] ||
       [ "$tp_all" = all_proxy ] || [ "$tp_no" = no_proxy ]; then
        printf '%s\n' 'Invalid response from termproxy.' >&2
        return 1
    fi

    # Pass each value as one literal argument. The executable's output is data.
    if [ -n "${tp_http#*=}" ]; then
        export http_proxy="${tp_http#*=}" HTTP_PROXY="${tp_http#*=}"
    else
        unset http_proxy HTTP_PROXY
    fi
    if [ -n "${tp_https#*=}" ]; then
        export https_proxy="${tp_https#*=}" HTTPS_PROXY="${tp_https#*=}"
    else
        unset https_proxy HTTPS_PROXY
    fi
    if [ -n "${tp_all#*=}" ]; then
        export all_proxy="${tp_all#*=}" ALL_PROXY="${tp_all#*=}"
    else
        unset all_proxy ALL_PROXY
    fi
    if [ -n "${tp_no#*=}" ]; then
        export no_proxy="${tp_no#*=}" NO_PROXY="${tp_no#*=}"
    else
        unset no_proxy NO_PROXY
    fi
    if [ -n "${http_proxy-}${https_proxy-}${all_proxy-}" ]; then
        printf '%s\n' 'Terminal proxy applied.'
    else
        printf '%s\n' 'Terminal proxy disabled.'
    fi
}
