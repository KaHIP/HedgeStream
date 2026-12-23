#!/usr/bin/env python3
"""End-to-end test of the hedgestream program.

Runs the program with every option on small generated instances. Checks that the
partitions are valid and balanced, that the reported quality is correct, that
--stream does not change the partition, and that wrong input is an error.

With a second binary, for example of the previous version, also checks that both
programs write the same partitions.

usage: cli_test.py <binary> [<other binary>]
"""

import concurrent.futures
import math
import os
import pathlib
import random
import re
import subprocess
import sys
import tempfile

PARTITION_OPTIONS = [
    [], ["--cut"], ["--cut-binary"], ["--cut-blend"], ["--conn"],
    ["-p", "1"], ["-p", "3", "--cut"], ["-e", "0"], ["-e", "0.1"],
    ["-t", "1"], ["-t", "3"], ["-t", "9"],
    ["--no-buffer"], ["--no-credit"], ["--no-cap"], ["--no-largenet"],
    ["--reset-sketches"], ["--no-skip-internal"], ["--buffer-cap=50"], ["--buffer-cap=1000"],
    ["--theta=0.3"], ["--theta=1.0"], ["--cand-cap=0"], ["--cand-cap=1"], ["--cand-cap=12"],
    ["--sweep-rounds=0"], ["--sweep-rounds=2"], ["--flush-order=sorted"],
    ["--flush-order=incremental"], ["--no-largenet", "--cand-cap=0", "--no-cap", "--cut"],
]
BLOCK_COUNTS = [2, 8, 64, 255, 256, 3000, 65535, 65536]


def write_instances(directory):
    rng = random.Random(1)

    def net(n, size, spread):
        center = rng.randrange(n)
        return sorted({(center + rng.randrange(spread)) % n + 1 for _ in range(size)})

    def write(name, n, nets, fmt="", tail=()):
        with open(directory / name, "w", encoding="ascii") as f:
            f.write(f"% generated\n{sum(line[:1] not in ('', '%') for line in nets)} {n}{fmt}\n")
            f.writelines(line + "\n" for line in nets)
            f.writelines(line + "\n" for line in tail)

    def join(pins):
        return " ".join(map(str, pins))

    small = [net(1500, rng.randint(1, 7), 60) for _ in range(3000)]
    write("small.hgr", 1500, [join(p) for p in small])
    # Large nets, comments, empty lines and vertices without nets.
    hubs = [net(3000, rng.choice([2, 3, 5, 9, 40]), 200) for _ in range(3000)]
    hubs += [net(3000, size, 3000) for size in (150, 400, 1100, 2500)]
    rng.shuffle(hubs)
    write("hubs.hgr", 3300, ["%c", ""] + [join(p) for p in hubs])
    # Net and vertex weights.
    write("weighted.hgr", 1500, [f"{rng.randint(1, 9)} {join(p)}" for p in small], " 11",
          [str(rng.randint(1, 5)) for _ in range(1500)])


def read_nets(path):
    """Number of vertices and list of nets, computed independently of the program."""
    lines = [line.split() for line in path.read_text("ascii").split("\n")
             if line and not line.startswith("%")]
    num_nets, num_vertices = int(lines[0][0]), int(lines[0][1])
    first_pin = 1 if lines[0][2:] in (["1"], ["11"]) else 0
    nets = [[int(pin) - 1 for pin in line[first_pin:]] for line in lines[1:num_nets + 1]]
    return num_vertices, [net for net in nets if len(net) >= 2]


def partition(binary, instance, arguments, output):
    """Report and partition file of a successful run."""
    result = subprocess.run([binary, instance, *arguments, "-o", output], capture_output=True,
                            text=True, check=True)
    return result.stdout, output.read_text("ascii")


def errors_of(report, blocks, num_vertices, nets, num_blocks, epsilon):
    """Violated properties of one partition."""
    if len(blocks) != num_vertices or not all(0 <= block < num_blocks for block in blocks):
        return ["invalid partition"]
    sizes = [0] * num_blocks
    for block in blocks:
        sizes[block] += 1
    errors = []
    if max(sizes) > math.ceil((1 + epsilon) * math.ceil(num_vertices / num_blocks)):
        errors.append("imbalanced")
    spans = [len({blocks[v] for v in net}) for net in nets]
    expected = (sum(spans) - len(spans), sum(span > 1 for span in spans))
    last_pass = re.findall(r"^ +\d+ +(\d+) +(\d+) .*KB$", report, re.MULTILINE)[-1]
    if tuple(map(int, last_pass)) != expected:
        errors.append(f"reported quality {last_pass} instead of {expected}")
    return errors


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    binary, *others = (str(pathlib.Path(path).resolve()) for path in sys.argv[1:])
    failures = []

    with tempfile.TemporaryDirectory() as temporary:
        root = pathlib.Path(temporary)
        write_instances(root)
        instances = {path: read_nets(path) for path in sorted(root.glob("*.hgr"))}

        def check(job):
            index, (instance, k, options) = job
            arguments = [str(k), *options]
            report, text = partition(binary, instance, arguments, root / f"{index}.part")
            epsilon = float(options[1]) if options[:1] == ["-e"] else 0.03
            errors = errors_of(report, list(map(int, text.split())), *instances[instance], k,
                               epsilon)
            if partition(binary, instance, [*arguments, "--stream"], root / f"{index}.s")[1] != text:
                errors.append("--stream changes the partition")
            for other in others:
                if partition(other, instance, arguments, root / f"{index}.o")[1] != text:
                    errors.append("the binaries write different partitions")
            return [f"{instance.name} {' '.join(arguments)}: {error}" for error in errors]

        jobs = []
        for instance in instances:
            for i, options in enumerate(PARTITION_OPTIONS):
                blocks = BLOCK_COUNTS if not options or options == ["--cut"] else \
                    [BLOCK_COUNTS[i % 4], BLOCK_COUNTS[4 + i % 4]]
                jobs += [(instance, k, options) for k in blocks]
        with concurrent.futures.ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
            for errors in pool.map(check, enumerate(jobs)):
                failures += errors

        # Preloaded input may come from a pipe.
        small, piped = root / "small.hgr", root / "piped.part"
        subprocess.run([binary, "/dev/stdin", "4", "-o", piped], input=small.read_bytes(),
                       stdout=subprocess.DEVNULL, check=True)
        if piped.read_text("ascii") != partition(binary, small, ["4"], root / "file.part")[1]:
            failures.append("reading from a pipe changes the partition")

        (root / "broken.hgr").write_text("1 4\n1 5\n", "ascii")
        for arguments in ([], [small], [small, "1"], [small, "x"], [small, "4", "-p"],
                          [small, "4", "-p", "0"], [small, "4", "-e", "-1"],
                          [root / "missing.hgr", "4"], [root / "broken.hgr", "4"],
                          [small, "4", "-o", root]):
            if subprocess.run([binary, *arguments], capture_output=True, check=False).returncode != 1:
                failures.append(f"no error: {' '.join(map(str, arguments))}")

    print("\n".join(failures + [f"{len(jobs)} configurations, {len(failures)} failures"]))
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
