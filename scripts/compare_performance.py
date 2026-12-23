#!/usr/bin/env python3
"""Compare the kernel time of two hedgestream binaries.

Runs both programs alternately, so that slow drifts of the machine affect both
alike, and checks that they write the same partition; the exit code is 1 if not.
Reports the ratios of the minimum and of the median kernel times (new / old;
below 1 means the new binary is faster). To see the noise of the machine, pass
the same binary twice.

usage: compare_performance.py [-r repetitions] [-c cpu] <old> <new> <file.hgr>... -- <k> [options]
"""

import argparse
import math
import pathlib
import re
import statistics
import subprocess
import sys
import tempfile


def kernel_ms(binary, arguments, cpu, partition):
    command = ["taskset", "-c", str(cpu), binary, *arguments, "-o", partition]
    output = subprocess.run(command, capture_output=True, text=True, check=True).stdout
    # Pass lines end in "<time>ms <time per pin>ns <memory>KB".
    return sum(float(ms) for ms in re.findall(r"([\d.]+)ms\s+[\d.]+ns", output))


def main():
    arguments = sys.argv[1:]
    if "--" not in arguments:
        sys.exit(__doc__)
    split = arguments.index("--")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-r", "--repetitions", type=int, default=5)
    parser.add_argument("-c", "--cpu", type=int, default=0, help="core to run on (default: 0)")
    parser.add_argument("old")
    parser.add_argument("new")
    parser.add_argument("instances", nargs="+")
    options = parser.parse_args(arguments[:split])
    configuration = arguments[split + 1:]

    binaries = (options.old, options.new)
    ratios = []
    all_same = True
    with tempfile.TemporaryDirectory() as directory:
        for instance in options.instances:
            times = ([], [])
            partitions = [None, None]
            for repetition in range(options.repetitions):
                # Alternate which program runs first.
                for index in ((0, 1) if repetition % 2 == 0 else (1, 0)):
                    path = f"{directory}/{index}"
                    times[index].append(kernel_ms(binaries[index], [instance, *configuration],
                                                  options.cpu, path))
                    partitions[index] = pathlib.Path(path).read_bytes()
            old, new = map(min, times)
            old_median, new_median = map(statistics.median, times)
            same = partitions[0] == partitions[1]
            all_same = all_same and same
            ratios.append(new / old)
            print(f"{pathlib.Path(instance).name:40} {' '.join(configuration):24} "
                  f"{old:10.1f} ms {new:10.1f} ms  median ratio {new_median / old_median:.3f}"
                  f"  ratio {new / old:.3f}{'' if same else '  PARTITIONS DIFFER'}", flush=True)
    print(f"geometric mean ratio {math.exp(sum(map(math.log, ratios)) / len(ratios)):.3f}")
    sys.exit(0 if all_same else 1)


if __name__ == "__main__":
    main()
