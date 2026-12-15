"""Compare a lifted function to its source-address control-flow model.

The fixture gives every instruction boundary and lists successors wherever
execution differs from simple fallthrough. BIR can expand an instruction
into several statements and blocks sharing one location. Compare addresses
across those boundaries, then check dominance and loops on the expanded CFG.
"""

import re
import sys
from pathlib import Path


def expected_edges(source):
    addresses = []
    transfers = {}
    for line in source.splitlines():
        if match := re.match(r"^# ([0-9a-f]+) ->(.*)$", line):
            transfers[match[1]] = set(match[2].split())
        if match := re.search(r"# ([0-9a-f]+): ", line):
            addresses.append(match[1])
    if not addresses or addresses[-1] not in transfers:
        raise ValueError("the last instruction needs an explicit successor list")
    result = {pc: {next_pc} for pc, next_pc in zip(addresses, addresses[1:])}
    result.update(transfers)
    if set(result) != set(addresses):
        raise ValueError("unknown instruction in successor list")
    return result


def read_cfg(lines):
    edges, addresses, parents, loops = {}, {}, {}, {}
    for line in lines:
        if line.startswith("^bb"):
            header, targets = line.strip().split(" ->")
            block = header.split()[0]
            if block in edges or "unknown" in header or "unreachable" in header:
                raise ValueError(line)
            addresses[block] = []
            edges[block] = targets.split()
            if " idom " in header:
                parents[block] = header.split()[2]
            if " loop " in header:
                loops[block] = (header.split()[-3], int(header.split()[-1]))
        else:
            pc = line.split()[0].removeprefix("0x")
            addresses[block].append(pc)
    return edges, addresses, parents, loops


def check_edges(edges, addresses, expected):
    actual = {}
    for block, pcs in addresses.items():
        for pc in pcs:
            actual.setdefault(pc, set())
        for src, dst in zip(pcs, pcs[1:]):
            if src != dst:
                actual[src].add(dst)
        for succ in edges[block]:
            dst = addresses[succ][0]
            if pcs[-1] != dst:
                actual[pcs[-1]].add(dst)
    for pc in sorted(expected.keys() | actual.keys()):
        if actual.get(pc) != expected.get(pc):
            raise ValueError(f"{pc}: expected {expected.get(pc)}, got {actual.get(pc)}")


def check_dominance(edges, parents, loops):
    # Removing a dominator makes every node it dominates unreachable.
    entry = next(iter(edges))
    dom = {node: set() for node in edges}
    for removed in edges:
        work = [entry]
        seen = set()
        while work:
            node = work.pop()
            if node != removed and node not in seen:
                seen.add(node)
                work.extend(edges[node])
        for node in edges.keys() - seen:
            dom[node].add(removed)

    expected = {}
    for node in edges.keys() - {entry}:
        expected[node] = max(dom[node] - {node}, key=lambda x: len(dom[x]))
    if expected != parents:
        raise ValueError(f"expected immediate dominators {expected}, got {parents}")

    # For each backedge, walk predecessors from the latch up to its header.
    bodies = {}
    for latch, targets in edges.items():
        for header in dom[latch].intersection(targets):
            body = bodies.setdefault(header, {header})
            work = [latch]
            while work:
                node = work.pop()
                if node not in body:
                    body.add(node)
                    work.extend(pred for pred in edges if node in edges[pred])
    expected = {}
    for node in edges:
        enclosing = [header for header, body in bodies.items() if node in body]
        if enclosing:
            inner = max(enclosing, key=lambda x: len(dom[x]))
            expected[node] = (inner, len(enclosing))
    if expected != loops:
        raise ValueError(f"expected natural loops {expected}, got {loops}")


if __name__ == "__main__":
    edges, addresses, parents, loops = read_cfg(sys.stdin)
    check_edges(edges, addresses, expected_edges(Path(sys.argv[1]).read_text()))
    check_dominance(edges, parents, loops)
