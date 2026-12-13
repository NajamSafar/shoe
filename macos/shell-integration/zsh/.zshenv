# foot's shell integration for zsh: marks the prompts and the commands'
# output (OSC 133), and reports the working directory (OSC 7).
#
# foot starts zsh with ZDOTDIR set to this file's directory
# (macos/shell-integration.c), so that zsh reads this file instead of
# the user's .zshenv. That one is read from here, with ZDOTDIR as it
# was; zsh then goes on with the user's other startup files.
# macos-shell-integration=no in foot.ini turns this off.

if [[ -o interactive && -t 1 ]]; then
    # Runs after the other precmd hooks: they may set the prompt
    _foot_precmd() {
        builtin local ret=$? percent=
        [[ -o prompt_percent ]] && percent=1
        builtin emulate -L zsh
        builtin setopt extended_glob

        if [[ ${precmd_functions[-1]} != _foot_precmd ]]; then
            precmd_functions=(${precmd_functions:#_foot_precmd} _foot_precmd)
        fi

        # The end of a command's output, with its exit status
        if [[ -n $_foot_executing ]]; then
            builtin print -n "\e]133;D;$ret\a"
            _foot_executing=
        fi

        # The working directory, as a file:// URL
        builtin local LC_ALL=C
        builtin printf '\e]7;file://%s%s\e\\' "$HOST" \
            "${PWD//(#m)([^@-Za-z&-;_~])/%${(l:2::0:)$(([##16]#MATCH))}}"

        # The start of the prompt: in the prompt itself, so that it's
        # there again when zsh redraws it
        if [[ -z $percent ]]; then
            builtin print -n '\e]133;A\a'
        elif [[ $PS1 != *$'\e]133;A\a'* ]]; then
            PS1=$'%{\e]133;A\a%}'$PS1
        fi
    }

    # The start of a command's output
    _foot_preexec() {
        builtin print -n '\e]133;C\a'
        builtin typeset -g _foot_executing=1
    }

    builtin typeset -g _foot_executing=
    precmd_functions+=(_foot_precmd)
    preexec_functions+=(_foot_preexec)

    # Program Resume (OSC 7577): run a restored command once after all
    # startup files and precmd hooks (direnv, mise, prompt themes) have run.
    if [[ -n ${SHOE_RESUME_FILE-} ]]; then
        _foot_resume_read() {
            builtin emulate -L zsh
            builtin local _rf=$1 _a
            _foot_resume_args=()
            [[ -r $_rf && -O $_rf ]] || return 1
            while IFS= builtin read -r -d '' _a; do
                _foot_resume_args+=("$_a")
            done < "$_rf"
            builtin command rm -f -- "$_rf"
            (( $#_foot_resume_args > 0 ))
        }

        _foot_resume_hist() {
            [[ $1 == ' \_foot_resume'$'\n' ]] && return 1
            return 0
        }

        # Runs without emulate -L so MONITOR (Ctrl+Z job control) stays enabled.
        _foot_resume() {
            builtin local _rf=${SHOE_RESUME_FILE-}
            builtin unset SHOE_RESUME_FILE
            zshaddhistory_functions=(${zshaddhistory_functions:#_foot_resume_hist})
            builtin local -a _foot_resume_args
            if _foot_resume_read "$_rf"; then
                builtin command -- "${_foot_resume_args[@]}"
            fi
        }

        _foot_resume_init() {
            builtin autoload -Uz add-zle-hook-widget
            add-zle-hook-widget -d line-init _foot_resume_init
            if [[ -n ${SHOE_RESUME_FILE-} ]]; then
                BUFFER=' \_foot_resume'
                builtin zle accept-line
            fi
        }

        _foot_resume_schedule() {
            precmd_functions=(${precmd_functions:#_foot_resume_schedule})
            [[ -n ${SHOE_RESUME_FILE-} ]] || return 0
            if [[ -o zle ]]; then
                builtin autoload -Uz add-zle-hook-widget
                add-zle-hook-widget line-init _foot_resume_init
            else
                builtin local _rf=$SHOE_RESUME_FILE
                builtin unset SHOE_RESUME_FILE
                builtin local -a _foot_resume_args
                if _foot_resume_read "$_rf"; then
                    builtin print -n '\e]133;C\a'
                    builtin command -- "${_foot_resume_args[@]}"
                    builtin local _rret=$?
                    builtin print -n "\e]133;D;$_rret\a"
                fi
            fi
        }

        zshaddhistory_functions+=(_foot_resume_hist)
        precmd_functions+=(_foot_resume_schedule)
    fi
fi

# The user's ZDOTDIR, and their .zshenv
if [[ -n ${SHOE_ZSH_ZDOTDIR+set} ]]; then
    builtin export ZDOTDIR=$SHOE_ZSH_ZDOTDIR
    builtin unset SHOE_ZSH_ZDOTDIR
else
    builtin unset ZDOTDIR
fi

[[ ! -r ${ZDOTDIR-$HOME}/.zshenv ]] || builtin source -- "${ZDOTDIR-$HOME}/.zshenv"
