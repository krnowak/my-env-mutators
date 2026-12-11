#!/bin/bash

kgit_msg2() {
    echo "kgit: ${*}" >&2
}

kgit_msg2_lines() {
    printf 'kgit: %s\n' "${@}" >&2
}

kgit_call() {
    kgit_msg2 "Invoking ${*@Q}"
    "${@}"
}

kgit_req_params_eq() {
    local num=${1}; shift

    [[ ${#} -eq "${num}" ]]
}

kgit_req_params_ge() {
    local num=${1}; shift

    [[ ${#} -ge "${num}" ]]
}

kgit_req_params_le() {
    local num=${1}; shift

    [[ ${#} -le "${num}" ]]
}

kgit_proc_sub_begin() {
    local -n state_map=${1}; shift
    # rest are commands to execute
    local fd pid

    exec {fd}< <("${@}")
    pid=$!
    state_map['fd']=${fd}
    state_map['pid']=${pid}
}

kgit_proc_sub_end() {
    local -n state_map=${1}; shift
    local fd pid
    fd=${state_map['fd']}
    pid=${state_map['pid']}

    exec {fd}<&-
    wait "${pid}"
}

kgit_proc_sub_to_array() {
    local mapfile_args=( '-t' )
    while [[ ${#} -gt 0 ]]; do
        case ${1} in
            -z) mapfile_args+=( -d '' ); shift;;
            -*) kgit_msg2 "unknown flag ${1@Q} passed to kgit_proc_sub_to_array"; return 1;;
            --) shift; break;;
            *) break;;
        esac
    done
    local array_name=${1}; shift
    # rest are commands to execute

    local -A kpsta_state_map=()
    kgit_proc_sub_begin kpsta_state_map "${@}"
    local fd=${kpsta_state_map['fd']}
    mapfile "${mapfile_args[@]}" "${array_name}" <&"${fd}"
    kgit_proc_sub_end kpsta_state_map
}

kgit_cmd_fetch() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 '    forwards args to "git fetch -pPtf"'
        return 0
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes no arguments"
        return 1
    }
    local -a kcf_remotes
    kgit_proc_sub_to_array kcf_remotes "${kgit_exec[@]}" remote || return 1
    local remote origin_idx=0
    for remote in "${kcf_remotes[@]}"; do
        if [[ ${remote} = 'origin' ]]; then
            break
        fi
        origin_idx=$((origin_idx + 1))
    done
    if [[ ${origin_idx} -lt ${#kcf_remotes[@]} ]]; then
        "${kgit_exec[@]}" fetch -pPtf origin || return 1
        unset "kcf_remotes[${origin_idx}]"
    fi
    for remote in "${kcf_remotes[@]}"; do
        "${kgit_exec[@]}" fetch -ptf "${remote}" || return 1
    done
}

kgit_cmd_wt() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 '    lists available worktrees'
        return 0
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes no arguments"
        return 1
    }
    "${kgit_exec[@]}" worktree list || return 1
}

kgit_find_dir_with_dot_git() {
    local -n out_dir_ref=${1}; shift
    local -n out_subdir_ref=${1}; shift

    if [[ -e ./.git ]]; then
        out_dir_ref=.
        sub_dir_ref=.
        return 0
    fi
    local path=..
    local subpath=${PWD##*/}
    local pwd_without_subpath

    while [[ ! ${path} -ef / ]]; do
        if [[ -e ${path}/.git ]]; then
            out_dir_ref=${path}
            out_subdir_ref=${subpath}
            return 0
        fi
        path+=/..
        pwd_without_subpath=${PWD%/"${subpath}"}
        subpath=${pwd_without_subpath##*/}/${subpath}
    done
    kgit_msg2 "we are not in a git repo, aren't we?" >&2
    return 1
}

kgit_find_kgit_submodules() {
    local -n out_path_ref=${1}; shift

    local dir=${PWD} path up_dir
    local keep_going=x
    while true; do
        path=${dir}/.kgit-submodules
        if [[ -e ${path} ]]; then
            break
        fi
        up_dir=${dir%/*}
        if [[ ${#up_dir} = "${#dir}" ]]; then
            path=''
            break
        fi
        dir=${up_dir}
    done

    out_path_ref=${path}
    return 0
}

kgit_trim_whitespace() {
    local -n in_out_ref=${1}; shift

    local str
    while true; do
        str=${in_out_ref}
        str=${str#[[:space:]]}
        str=${str%[[:space:]]}
        if [[ ${str} = "${in_out_ref}" ]]; then
            break
        fi
        in_out_ref=${str}
    done
}

kgit_submodule_update() {
    local do_full='' do_init=''
    while [[ ${#} -gt 0 ]]; do
        case ${1} in
            -f)
                do_full=x
                shift
                ;;
            -i)
                do_init=x
                shift
                ;;
            *)
                kgit_msg2 'DEVEL ERROR: Unknown flag ${1} passed to kgit_submodule_update'
                return 1
                ;;
        esac
    done

    local ksu_submodule_path

    kgit_find_kgit_submodules ksu_submodule_path
    local -A kgit_submodules_map=()
    local ignore1 ignore2
    local ksu_path ksu_reference_path line ksu_trimmed

    local -a git_args=() submodule_args=()

    if [[ -n ${ksu_submodule_path} ]]; then
        while read -r line; do
            case ${line} in
                'submodule-path:'*)
                    ksu_path=${line#'submodule-path:'}
                    kgit_trim_whitespace ksu_path
                    ;;
                'reference-path:'*)
                    ksu_reference_path=${line#'reference-path:'}
                    kgit_trim_whitespace ksu_reference_path
                    ;;
                '')
                    if [[ -n ${ksu_path} && -n ${ksu_reference_path} ]]; then
                        kgit_submodules_map["${ksu_path}"]=${ksu_reference_path}
                    fi
                    ksu_path=''
                    ksu_reference_path=''
                    ;;
                *)
                    ksu_trimmed=${line}
                    kgit_trim_whitespace ksu_trimmed
                    if [[ ${ksu_trimmed} != '#'* ]]; then
                        kgit_msg2 "Invalid line ${line@Q} in ${ksu_submodule_path}"
                        return 1
                    fi
                    ;;
            esac
        done < <(cat "${ksu_submodule_path}"; echo)

        local allow_file_proto=''
        while read -r ignore1 ksu_path ignore2; do
            ksu_reference_path=${kgit_submodules_map["${ksu_path}"]:-}
            if [[ -n ${ksu_reference_path} ]]; then
                git_args+=( -c "submodule.${ksu_path}.url=${ksu_reference_path}" )
                allow_file_proto=x
            fi
        done < <("${kgit_exec[@]}" submodule status)
        if [[ -n ${allow_file_proto} ]]; then
            git_args+=( -c protocol.file.allow=always )
            submodule_args+=( --no-recommend-shallow )
        fi
    else
        if [[ -z ${do_full} ]]; then
            submodule_args+=( --depth 1 )
        fi
    fi
    if [[ -n ${do_init} ]]; then
        submodule_args+=( --init )
    fi
    "${kgit_exec[@]}" "${git_args[@]}" submodule update "${submodule_args[@]}" || return 1
}

kgit_verify_remote() {
    local remote=${1}; shift

    local -a kvr_remotes
    kgit_proc_sub_to_array kvr_remotes "${kgit_exec[@]}" remote || return 1
    local known_remote found=''
    for known_remote in "${kvr_remotes[@]}"; do
        if [[ ${known_remote} = "${remote}" ]]; then
            found=x
            break
        fi
    done
    if [[ -z ${found} ]]; then
        kgit_msg2 "remote ${remote@Q} is not known"
        return 1
    fi
    return 0
}

kgit_cmd_wt_add() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd} [<flags>] [--] <name>"
        kgit_msg2 '    creates a branch krnowak/<name>, creates a worktree at location neighbouring the current worktree with passed name and cds to it, updates submodules'
        kgit_msg2 '    flags:'
        kgit_msg2 '    -f                 do a full submodule update (instead of --depth 1)'
        kgit_msg2 '    -u <remote>        upstream name used for tracking (defaults to origin)'
        kgit_msg2 '    -s                 track upstream branch with the same name'
        kgit_msg2 '    -o <other_name>    track upstream branch <other_name>'
        kgit_msg2 '    -l <local_name>    base on <local_name> branch instead of current branch'
        return 0
    fi
    local top_dir sub_dir
    kgit_find_dir_with_dot_git top_dir sub_dir || return 1
    local u=origin full=''
    local ub track_same track_other use_local
    while [[ ${#} -gt 0 ]]; do
        case ${1} in
            -f)
                full=x
                shift
                ;;
            -u)
                u=${2}
                kgit_verify_remote "${u}" || return 1
                shift 2
                ;;
            -s)
                if [[ -n ${track_other:-} || -n ${use_local:-} ]]; then
                    kgit_msg2 '-s, -o and -l are mutually exclusive'
                    return 1
                fi
                track_same=x
                shift
                ;;
            -o)
                if [[ -n ${track_same:-} || -n ${use_local:-} ]]; then
                    kgit_msg2 '-s, -o and -l are mutually exclusive'
                    return 1
                fi
                track_other=x
                ub=${2}
                shift 2
                ;;
            -l)
                if [[ -n ${track_same:-} || -n ${track_other:-} ]]; then
                    kgit_msg2 '-s, -o and -l are mutually exclusive'
                    return 1
                fi
                use_local=x
                ub=${2}
                shift 2
                ;;
            --)
                shift
                break
                ;;
            -*)
                kgit_msg2 "unknown flag ${1@Q}"
                return 1
                ;;
            *)
                break
                ;;
        esac
    done
    local -a submodule_args=( -i )
    if [[ -z ${full} ]]; then
        submodule_args+=( -f )
    fi
    kgit_req_params_ge 1 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes at least one argument, a base name"
        return 1
    }
    local name=${1}; shift
    local new_dir=${top_dir}/../${name}
    if [[ -n ${track_same} ]]; then
        ub=krnowak/${name}
    fi
    local -a args=(
        worktree add -b "krnowak/${name}" "${new_dir}"
    )
    if [[ -n ${track_same:-} || -n ${track_other:-} ]]; then
        args+=("${u}/${ub}")
    fi
    if [[ -n ${use_local} ]]; then
        args+=("${ub}")
    fi
    "${kgit_exec[@]}" "${args[@]}" || return 1
    if [[ -d ${new_dir}/${sub_dir} ]]; then
        kgit_call cd "${new_dir}/${sub_dir}" || return 1
    else
        kgit_call cd "${new_dir}" || return 1
    fi
    kgit_submodule_update "${submodule_args[@]}" || return 1
}

kgit_cmd_wt_remove() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd} <name> [<name2> [<name3> [...]]]"
        kgit_msg2 '    deletes worktrees at ../<name> and deletes a branch krnowak/<name> for all passed names'
        return 0
    fi
    kgit_req_params_ge 1 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes at least one argument, a base name of a worktree"
        return 1
    }
    local top_dir sub_dir_unused
    kgit_find_dir_with_dot_git top_dir sub_dir_unused || return 1
    local uid
    uid=$(kgit_call id -u)
    local name
    local -a foreign_files failures
    failures=()
    for name; do
        # In theory, the files not owned by us could be still removed if
        # they are group-writable and we are a part of this group, or if
        # they are world-writable. These are niche cases anyway.
        mapfile -t foreign_files < <(kgit_call find "${top_dir}/../${name}" ! -uid "${uid}" -printf '%p (owned by %u, uid: %U)\n')
        if [[ ${#foreign_files[@]} -gt 0 ]]; then
            kgit_msg2_lines \
                "Worktree ${name} has files/directories not owned by us:" \
                "${foreign_files[@]/#/    }" \
                '' \
                'Remove them or change their ownership, "git worktree remove" handles this badly.'
            failures+=( "${name} (foreign files)" )
            continue
        fi
        if ! "${kgit_exec[@]}" worktree remove --force "${top_dir}/../${name}"; then
            failures+=( "${name} (failed to remove worktree)" )
            continue
        fi
        if ! "${kgit_exec[@]}" branch -D "krnowak/${name}"; then
            failures+=( "${name} (failed to remove branch)" )
            continue
        fi
    done
    if [[ ${#failures[@]} -gt 0 ]]; then
        kgit_msg2_lines \
            '' \
            '' \
            'Failed to remove the following worktrees:' \
            "${failures[@]/#/    }"
        return 1
    fi
    return 0
}

kgit_cmd_amend_head() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 '    amends the commit without editing'
        return 0
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes no arguments"
        return 1
    }
    "${kgit_exec[@]}" commit --amend --no-edit || return 1
}

kgit_cmd_merge() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd} <flags>"
        kgit_msg2 '    merges changes from upstream branch to current branch'
        kgit_msg2 '    flags:'
        kgit_msg2 '    -f     do a full submodule update (instead of --depth 1)'
        return 0
    fi
    local full=''
    while [[ ${#} -gt 0 ]]; do
        case ${1} in
            -f)
                full=x
                shift 1
                ;;
            --)
                shift
                break
                ;;
            -*)
                kgit_msg2 "unknown flag ${1@Q}"
                return 1
                ;;
            *)
                break
                ;;
        esac
    done
    local -a submodule_args=()
    if [[ -z ${full} ]]; then
        submodule_args+=( -f )
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes no arguments"
        return 1
    }
    local branch remote
    branch=$("${kgit_exec[@]}" branch --show-current) || return 1
    remote=$("${kgit_exec[@]}" config "branch.${branch}.remote") || {
        kgit_msg2 "Branch ${branch} is not a tracking branch"
        return 1
    }
    "${kgit_exec[@]}" merge --ff-only "${remote}/${branch}" || return 1
    kgit_submodule_update "${submodule_args[@]}" || return 1
}

kgit_cmd_checkout() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd} <flags> <branch>"
        kgit_msg2 '    checks out <branch> and updates submodules'
        kgit_msg2 '    flags:'
        kgit_msg2 '    -f     do a full submodule update (instead of --depth 1)'
        return 0
    fi
    local full=''
    while [[ ${#} -gt 0 ]]; do
        case ${1} in
            -f)
                full=x
                shift 1
                ;;
            --)
                shift
                break
                ;;
            -*)
                kgit_msg2 "unknown flag ${1@Q}"
                return 1
                ;;
            *)
                break
                ;;
        esac
    done
    local -a submodule_args=()
    if [[ -z ${full} ]]; then
        submodule_args+=( -f )
    fi
    kgit_req_params_eq 1 "${0}" || {
        kgit_msg2 "'${kgit_cmd}' takes one argument, a branch name"
        return 1
    }
    local branch=${1}; shift
    "${kgit_exec[@]}" checkout "${branch}" || return 1
    "${kgit_exec[@]}" submodule update "${submodule_args[@]}" || return 1
}

kgit_cmd_fpush() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd} [args…]"
        kgit_msg2 '    does a force-with-lease push, forwards args to git push'
        return 0
    fi
    "${kgit_exec[@]}" push --force-with-lease "${@}" || return 1
}

kgit_get_default_branch() {
    local remote=${1}; shift
    local -n default_branch_ref=${1}; shift
    local -n ambiguous_branches_ref=${1}; shift

    local fields=() ambiguous_branches=()
    local default_branch HEAD_sha

    while read -r -a fields; do
        if [[ ${#fields[@]} -ge 3 && ${fields[0]} = 'ref:' && ${fields[2]} = 'HEAD' ]]; then
            default_branch=${fields[1]#refs/heads/}
            break
        fi
        if [[ ${#fields[@]} -ge 2 && ${fields[1]} = 'HEAD' ]]; then
            HEAD_sha=${fields[0]}
        fi
    done < <("${kgit_exec[@]}" ls-remote --symref "${remote}" HEAD)
    local branch
    if [[ -z ${default_branch} ]]; then
        while read -r -a fields; do
            if [[ ${#fields[@]} -ge 2 && ${fields[0]} = "${HEAD_sha}" ]]; then
                branch=${fields[1]#refs/heads/}
                if [[ -z ${default_branch} && ${#ambiguous_branches[@]} -eq 0 ]]; then
                    default_branch=${branch}
                else
                    if [[ -n ${default_branch} ]]; then
                        ambiguous_branches+=( "${default_branch}" )
                        default_branch=''
                    fi
                    ambiguous_branches+=( "${branch}" )
                fi
            fi
        done < <("${kgit_exec[@]}" ls-remote --branches "${remote}")
    fi

    default_branch_ref=${default_branch}
    ambiguous_branches_ref=( "${ambiguous_branches[@]}" )
}

kgit_cmd_clone() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd} <url>"
        kgit_msg2 '    clones a repo to <basename of <url> >/<default branch> and cds to it'
        kgit_msg2 '    also applies local config from overrides in .kgit-overrides if found all the way to /'
        kgit_msg2 '    the overrides file contains key=value pairs that are forwarded to git config --local'
        kgit_msg2 '    flags:'
        kgit_msg2 '    -d <directory>    directory name to use instead of basename of <url>'
        kgit_msg2 '    -b <name>         use this as a default branch name'
        return 0
    fi
    local dir='' forced_branch=''
    while [[ ${#} -gt 0 ]]; do
        case ${1} in
            -b)
                forced_branch=${2}
                shift 2
                ;;
            -d)
                dir=${2}
                shift 2
                ;;
            --)
                shift
                break
                ;;
            -*)
                kgit_msg2 "unknown flag ${1@Q}"
                return 1
                ;;
            *)
                break
                ;;
        esac
    done
    kgit_req_params_eq 1 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' needs one argument, a repository URL"
        return 1
    }
    local repo=${1}; shift
    if [[ -z ${forced_branch} ]]; then
        local kcc_default_branch kcc_ambiguous_branches=()
        kgit_get_default_branch "${repo}" kcc_default_branch kcc_ambiguous_branches
        local default_branch=${kcc_default_branch} ambiguous_branches=( "${kcc_ambiguous_branches[@]}" )
        unset 'kcc_default_branch' 'kcc_ambiguous_branches'
        if [[ -z ${default_branch} ]]; then
            if [[ ${#ambiguous_branches[@]} -gt 0 ]]; then
                kgit_msg2 "could not find unambiguous default branch in repo"
                kgit_msg2 "the following branches share the commit hash of HEAD: ${ambiguous_branches[@]@Q}"
                kgit_msg2 "use -b flag to select one"
            else
                kgit_msg2 "could not find a default branch in repo"
                kgit_msg2 "there seem to be no heads in repo?"
                kgit_msg2 "use -b flag to tell the default branch name"
            fi
            return 1
        fi
    else
        default_branch=${forced_branch}
    fi
    kgit_msg2 "Default branch is ${default_branch}"
    if [[ -z ${dir} ]]; then
        local disable_extglob
        dir=${repo}
        disable_extglob=''
        shopt -q extglob || { disable_extglob='x'; shopt -s extglob; }
        dir=${dir%%+(/)}
        [[ -z ${disable_extglob} ]] || shopt -u extglob
        unset disable_extglob
        dir=${dir##*/}
        dir=${dir%.git}
    fi
    dir="${dir}/${default_branch}"
    "${kgit_exec[@]}" clone "${repo}" "${dir}" || return 1
    kgit_call cd "${dir}" || return 1
    local overrides_path
    overrides_path=${PWD}/.kgit-overrides
    while true; do
        if [[ -e ${overrides_path} || ${overrides_path} = '/.kgit-overrides' ]]; then
            break
        fi
        overrides_path=${overrides_path%/*}
        overrides_path=${overrides_path%/*}/.kgit-overrides
    done
    if [[ -f ${overrides_path} ]]; then
        local pair key value
        while read -r pair; do
            key=${pair%%=*}
            value=${pair#*=}
            "${kgit_exec[@]}" config set --local "${key}" "${value}"
        done <${overrides_path}
    fi
}

kgit_cmd_fresh() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 '    nukes the changes'
        return 0
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes no arguments"
        return 1
    }
    "${kgit_exec[@]}" reset --hard HEAD || return 1
    "${kgit_exec[@]}" clean -ffdx || return 1
}

kgit_cmd_st() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 '    prints the status'
        return 0
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes no arguments"
        return 1
    }
    "${kgit_exec[@]}" status || return 1
}

kgit_cmd_rtu() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 '    resets the branch to upstream branch'
        return 0
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes no arguments"
        return 1
    }
    local cb u ub
    cb=$("${kgit_exec[@]}" rev-parse --abbrev-ref HEAD)
    u=$("${kgit_exec[@]}" config --get "branch.${cb}.remote")
    ub=$("${kgit_exec[@]}" config --get "branch.${cb}.merge")
    if [[ ${ub} != refs/heads/* ]]; then
        kgit_msg2 "invalid value for merge key, expected it to begin with refs/heads/"
        return 1
    fi
    "${kgit_exec[@]}" reset --hard "${u}/${ub#refs/heads/}"
}

kgit_cmd_done() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 "    stages all changed and untracked files, commits them with message 'work' and pushes the branch"
        return 0
    fi
    kgit_req_params_eq 0 "${@}" || {
        kgit_msg2 "${kgit_cmd@Q} takes no arguments"
        return 1
    }
    if [[ -z $("${kgit_exec[@]}" status --porcelain=v2 --untracked-files=all) ]]; then
        kgit_msg2 "nothing to do"
    fi
    "${kgit_exec[@]}" add --all
    "${kgit_exec[@]}" commit -m work
    "${kgit_exec[@]}" push
}

kgit_cmd_retag_and_push() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 "    recreates the tag on top of current branch and pushes it to a remote"
        return 0
    fi
    kgit_req_params_eq 2 "${@}" || {
        kgit_msg2 "${kgit_cmd@Q} takes two arguments: a remote name and a tag"
        return 1
    }
    local remote=${1}; shift
    local tag=${1}; shift

    if ! "${kgit_exec[@]}" show-ref --tags --quiet "${tag}"; then
        kgit_msg2 "tag ${tag@Q} does not exist"
    fi
    kgit_verify_remote "${remote}" || return 1

    "${kgit_exec[@]}" tag -d "${tag}" || return 1
    "${kgit_exec[@]}" tag "${tag}" || return 1
    "${kgit_exec[@]}" push --force "${remote}" "${tag}" || return 1
}

kgit_get_default_local_branch() {
    local remote=${1}; shift
    local -n branch_ref=${1}; shift
    # using git name-rev --name-only refs/remotes/${remote}/HEAD
    # doesn't work, with multiple remotes it may return garbage

    local -a kgdlb_worktree_lines
    kgit_proc_sub_to_array -z kgdlb_worktree_lines "${kgit_exec[@]}" worktree list --porcelain -z || return 1
    local main_worktree=${kgdlb_worktree_lines[0]#'worktree '}
    unset 'kgdlb_worktree_lines'
    local ref_prefix="refs/remotes/${remote}/" ignore ref
    read -r ignore ref <"${main_worktree}/.git/${ref_prefix}/HEAD"
    branch_ref=${ref#"${ref_prefix}"}
}

kgit_cmd_agit_push() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd}"
        kgit_msg2 "    pushes HEAD to the repository using AGit protocol"
        kgit_msg2 "    flags:"
        kgit_msg2 "    -f           add -o force-push=true option"
        kgit_msg2 "    -t <name>    use this as a target branch"
        return 0
    fi
    local force='' target_branch=''
    while [[ ${#} -gt 0 ]]; do
        case ${1} in
            -f)
                force=x
                shift
                ;;
            -t)
                target_branch=${2}
                shift 2
                ;;
            --)
                shift
                break
                ;;
            -*)
                kgit_msg2 "unknown flag ${1@Q}"
                return 1
                ;;
            *)
                break
                ;;
        esac
    done
    kgit_req_params_eq 1 "${@}" || {
        kgit_msg2 "${kgit_cmd@Q} takes one argument: a remote name"
        return 1
    }
    local remote=${1}; shift

    kgit_verify_remote "${remote}" || return 1

    local args=() branch

    if [[ -n ${force} ]]; then
        args+=( -o force-push=true )
    fi

    if [[ -z ${target_branch} ]]; then
        local kcap_target_branch
        kgit_get_default_local_branch "${remote}" kcap_target_branch || return 1
        target_branch=${kcap_target_branch}
        unset 'kcap_target_branch'
    fi
    if [[ -z ${target_branch} ]]; then
        local kcap_default_branch kcap_ambiguous_branches=()
        kgit_get_default_branch "${remote}" kcap_default_branch kcap_ambiguous_branches
        if [[ -n ${kcap_default_branch} ]]; then
            target_branch=${kcap_default_branch}
        fi
        unset 'kcap_default_branch' 'kcap_ambiguous_branches'
    fi
    if [[ -z ${target_branch} ]]; then
        kgit_msg2 "could not figure out default target branch for remote ${remote}"
        kgit_msg2 "use -t flag to specify"
        return 1
    fi

    branch=$("${kgit_exec[@]}" branch --show-current) || return 1
    args+=(
        "${remote}"
        "HEAD:refs/for/${target_branch}/${branch}"
    )

    echo "${kgit_exec[@]}" push "${args[@]}" || return 1
}

kgit_list_cmds() {
    kgit_msg2 "Available commands:"
    declare -F | cut -d' ' -f3 | grep '^kgit_cmd_' | sed -e 's/kgit_cmd_//' -e 's/_/-/g' | sort || return 1
}

kgit_cmd_help() {
    if [[ -n ${KGIT_HELP:-} ]]; then
        kgit_msg2 "kgit ${kgit_cmd} [command]"
        kgit_msg2 '    prints available commands or a command help'
        return 0
    fi
    kgit_req_params_le 1 "${@}" || {
        kgit_msg2 "'${kgit_cmd}' takes at most 1 argument, a command name"
        return 1
    }
    if [[ ${#} -gt 0 ]]; then
        local kgit_cmd=${1}
        shift
        local func="kgit_cmd_${kgit_cmd//-/_}"

        if [[ $(type -t "${func}") = 'function' ]]; then
            KGIT_HELP=x "${func}"
        else
            kgit_msg2 "No such command: '${kgit_cmd}'"
            kgit_list_cmds || return 1
        fi
    else
        kgit_list_cmds || return 1
    fi
}

kgit_main() {
    local -a kgit_extra_opts=()
    if [[ ${#} -gt 0 ]] && [[ ${1} = '-C' ]]; then
        kgit_extra_opts+=( '-C' "$(realpath "${2}")" )
        shift 2
    fi

    if [[ ${#} -eq 0 ]]; then
        kgit_msg2 'No command given'
        return 1
    fi

    local kgit_exec kgit_cmd func
    kgit_exec=('kgit_call' 'git' "${kgit_extra_opts[@]}")
    kgit_cmd=${1}; shift
    func="kgit_cmd_${kgit_cmd//-/_}"

    if [[ $(type -t "${func}") = 'function' ]]; then
        "${func}" "${@}" || return 1
    else
        kgit_msg2 "Unknown command '${kgit_cmd}'" || return 1
    fi
    return 0
}

mapfile -t kgit_funcs < <(declare -F | cut -d' ' -f3 | grep '^kgit_')
if kgit_main "${@}"; then
    unset -f "${kgit_funcs[@]}"
    unset -v "${!kgit_@}"
    return 0
else
    unset -f "${kgit_funcs[@]}"
    unset -v "${!kgit_@}"
    return 1
fi
