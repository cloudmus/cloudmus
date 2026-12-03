# Sourced by the build scripts, from the repository's root: loads .env.local
# (or the file named by CLOUDMUS_ENV_FILE) if there is one. Lines are
# KEY=VALUE, with # comments; the file is read, never executed. A variable
# already set in the environment wins over the file, and an empty value in
# the file sets nothing — so a blank line for a secret you don't have is the
# same as leaving it out. `~/` and $HOME at the start of a value are expanded.
# Only the names of what was loaded are printed.
cloudmus_load_env() {
    local file=${CLOUDMUS_ENV_FILE:-$PWD/.env.local}
    [ -f "$file" ] || return 0
    local line key value loaded=()
    while IFS= read -r line || [ -n "$line" ]; do
        line=${line%$'\r'}
        case $line in '' | '#'* | ' '*'#'*) continue ;; esac
        [[ $line == *=* ]] || continue
        key=${line%%=*}
        value=${line#*=}
        key=${key#export }
        [[ $key =~ ^[A-Za-z_][A-Za-z0-9_]*$ ]] || continue
        # A value may be quoted; there is no other processing.
        if [[ $value == \"*\" || $value == \'*\' ]]; then value=${value:1:${#value}-2}; fi
        value=${value/#\~\//$HOME/}
        value=${value/#\$HOME/$HOME}
        [ -n "$value" ] || continue
        [ -z "${!key:-}" ] || continue
        export "$key=$value"
        loaded+=("$key")
    done < "$file"
    if [ ${#loaded[@]} -gt 0 ]; then
        echo "Loaded from ${file#$PWD/}: ${loaded[*]}" >&2
    fi
}
cloudmus_load_env
