#!/bin/sh
# cgwrap.sh BIN ARGS...: runs BIN in the cgroup $MF_CG (created by measure.sh); --version stays outside it.
bin=$1; shift
case " $* " in *" --version "*) exec "$bin" "$@";; esac
[ -n "${MF_CG:-}" ] && echo $$ | sudo tee "$MF_CG/cgroup.procs" >/dev/null
exec "$bin" "$@"
