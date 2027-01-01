# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.

"""The cluster harness's `Cluster` with one node per VM guest (tools/vm/cluster.sh run sets CLUSTER_VM_RUN).

Node i runs on guest i as `~/xapiand`, bound to its L2 address 10.87.0.i (HTTP 8880, cluster port 9880), its data
in ~/node. The host reaches each HTTP port through an SSH forward, so the checklist's requests are unchanged. Nodes 2
to N run the command node 1's `xapiand token create` prints, its token and `--seed`, except the multicast row: with 3
or more nodes, node N joins with the token and no `--seed`, its seeds the members' announcements on the guests' L2
(src/cluster/identity.cc join_cluster, docs/mechanisms/cluster-discovery.md). Faults signal the guest's process by
the pid it wrote.

gate_vm.py check --nodes N --bin LINUX_XAPIAND [checklist options]   section 1's checklist (checklist.py)
"""

from __future__ import annotations

import asyncio
import contextlib
import os
import re
import shlex
import signal
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [os.environ["FAULTLAB_PYTHON"], str(HERE), str(HERE / "vm")]

import checklist
import vm

import cluster

HTTP, PEER = 8880, 9880
DATA = f"/home/{vm.USER}/node"
SEED = re.compile(r"--seed (\S+)")


class GuestCluster(cluster.Cluster):
    def __init__(self, binary: Path, root: Path, count: int, node_args: str = "", join_args: str = "", log=None):
        super().__init__(binary, root, count, node_args, join_args, log)
        self.run = Path(os.environ["CLUSTER_VM_RUN"])
        self.forwards: list[subprocess.Popen[bytes]] = []
        self.seed = ""
        self.multicast = count if count >= 3 else 0  # the node that joins from multicast, no --seed (0: none)

    def ssh(self, index: int, command: str, stdin: bytes | None = None, timeout: float = 120) -> str:
        return vm.ssh(self.run, index, command, stdin, timeout)

    def arguments(self, node: cluster.Node) -> list[str]:
        fields = {"index": str(node.index), "name": node.name, "http": str(HTTP), "peer": str(PEER), "data": DATA}
        formation = f"--bind-address {vm.L2}.{node.index} --cluster-port {PEER}"
        if node.index not in (1, self.multicast) and self.seed:
            formation += f" --seed {self.seed}"
        template = " ".join((formation, self.node_args, self.join_args if node.index != 1 else ""))
        extra = [part.format_map(fields) for part in shlex.split(template)]
        return ["--port", str(HTTP), "--name", node.name, "-D", DATA, *extra]

    def make_token(self) -> str:
        uses = str(max(1, len(self.nodes) - 1))
        try:
            out = self.ssh(1, f"./xapiand token create --uses {uses} --ttl 1h -D {DATA}", timeout=60)
        except vm.HarnessError as error:
            with self.nodes[1].log.open("a") as log:
                log.write(f"\n=== token create: {error}\n")
            return ""
        m, seed = cluster.JOIN_COMMAND.search(out), SEED.search(out)
        self.seed = seed.group(1) if seed else ""
        if not (m and seed):
            with self.nodes[1].log.open("a") as log:
                log.write(f"\n=== token create printed no token and seed: {out}\n")
        return m.group(1) if m and seed else ""

    async def start(self) -> list[str]:
        binary = self.binary.read_bytes()
        for i, node in self.nodes.items():
            await asyncio.to_thread(self.ssh, i, f"cat > xapiand && chmod +x xapiand && rm -rf {DATA}", binary, 300)
            node.http = cluster.free_port()
            self.forwards.append(
                subprocess.Popen(  # noqa: ASYNC220 (a forward that lives as long as the run, never awaited)
                    [*vm.ssh_argv(self.run, i)[:-1], "-o", "ExitOnForwardFailure=yes", "-N", "-L", f"127.0.0.1:{node.http}:{vm.L2}.{i}:{HTTP}",
                     vm.ssh_argv(self.run, i)[-1]],
                    stdin=subprocess.DEVNULL,
                )
            )  # fmt: skip
        await asyncio.sleep(2)  # the forwards listen
        missing: list[str] = []
        for i, node in self.nodes.items():
            if i == 2:
                self.token = await asyncio.to_thread(self.make_token)
                if not self.token:
                    return missing + [n.name for n in list(self.nodes.values())[1:]]
            await self.launch(node)
            if i == 1 and not await self.ready(node):
                missing.append(node.name)
        for node in list(self.nodes.values())[1:]:
            if not await self.ready(node):
                missing.append(node.name)
        return missing

    async def launch(self, node: cluster.Node) -> None:
        self.account(node)
        node.root.mkdir(parents=True, exist_ok=True)
        node.launches += 1
        env = f"XAPIAND_TOKEN={shlex.quote(self.token)} " if node.index != 1 and self.token else ""
        argv = shlex.join(["./xapiand", *self.arguments(node)])
        with node.log.open("ab") as log:
            log.write(f"\n=== launch {node.launches} on guest {node.index}: {argv}\n".encode())
            node.process = await asyncio.create_subprocess_exec(
                *vm.ssh_argv(self.run, node.index),
                f"echo $$ > node.pid; exec env {env}{argv}",
                stdin=asyncio.subprocess.DEVNULL,
                stdout=log,
                stderr=log,
            )
        node.paused = False

    def signal_guest(self, node: cluster.Node, signum: int) -> None:
        with contextlib.suppress(vm.HarnessError, subprocess.TimeoutExpired):
            self.ssh(
                node.index, f"kill -{signal.Signals(signum).name[3:]} $(cat node.pid) 2>/dev/null; true", timeout=30
            )

    def pause(self, node: cluster.Node) -> None:
        if node.alive:
            self.signal_guest(node, signal.SIGSTOP)
            node.paused = True

    def resume(self, node: cluster.Node) -> None:
        if node.alive:
            self.signal_guest(node, signal.SIGCONT)
            node.paused = False

    async def _signal(self, node: cluster.Node, signum: int, grace: float = 0.0) -> None:
        process = node.process
        if process is None or process.returncode is not None:
            self.account(node)
            return
        node.ended = process
        if node.paused:
            await asyncio.to_thread(self.signal_guest, node, signal.SIGCONT)
        await asyncio.to_thread(self.signal_guest, node, signum)
        try:
            await asyncio.wait_for(process.wait(), grace or 30)
        except TimeoutError:
            await asyncio.to_thread(self.signal_guest, node, signal.SIGKILL)
            with contextlib.suppress(TimeoutError):
                await asyncio.wait_for(process.wait(), 30)
            if process.returncode is None:
                process.kill()
                await process.wait()
        node.paused = False
        node.exits.append(process.returncode if process.returncode is not None else -1)

    async def close(self) -> dict[str, int]:
        live = [node for node in self.nodes.values() if node.alive]
        await asyncio.gather(*(self.stop(node) for node in self.nodes.values()), return_exceptions=True)
        cluster.drop([node.http for node in self.nodes.values()])
        for forward in self.forwards:
            forward.terminate()
        return {node.name: node.exits[-1] for node in live if node.exits}

    def kill_now(self) -> None:
        for node in self.nodes.values():
            if node.alive:
                self.signal_guest(node, signal.SIGKILL)
        for forward in self.forwards:
            forward.kill()


def main(argv: list[str]) -> int:
    if not argv or argv[0] != "check":
        print(__doc__, file=sys.stderr)
        return 2
    checklist.Cluster = GuestCluster  # type: ignore[misc]
    out = Path(os.environ.get("CLUSTER_VM_OUT", "build/cluster-vm")) / "checklist"
    rest = argv[1:]
    return checklist.main([*rest, "--out", str(out)] if "--out" not in rest else rest)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
