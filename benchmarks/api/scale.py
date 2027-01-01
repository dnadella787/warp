"""Measure serial builds of installed Warp model consumers on Linux."""
import argparse
import csv
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import perf_counter

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("sizes", nargs="*", type=int, default=[10, 100, 1000])
parser.add_argument("--ops-limit", type=int)
args = parser.parse_args()
stage = Path("/build/no-db/stage")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(["operations", "units", "workflow", "edit", "wall_s", "generation_s",
                 "compiler_cpu_s", "max_rss_kib", "bytes", "result"])


def measure(command):
    start = perf_counter()
    with subprocess.Popen(command, stderr=subprocess.PIPE) as proc:
        errors = proc.stderr.read()
        _, status, usage = os.wait4(proc.pid, 0)
        proc.returncode = os.waitstatus_to_exitcode(status)
    if proc.returncode:
        sys.stderr.buffer.write(errors)
    return (perf_counter() - start, usage.ru_utime + usage.ru_stime,
            usage.ru_maxrss, proc.returncode)


def benchmark(count, units, workflow):
    generated = workflow == "generated"
    spec = "cpp_namespace: demo\nresources:\n  - name: items\n    endpoints:\n"
    header = ('#include "generated_api_types.hpp"\n' if generated else
              '#include <warp/api.hpp>\ninline constexpr unsigned char yaml[] = {\n'
              '#embed "api.yaml"\n};\nusing api = warp::api<yaml>;\n')
    header += "inline constexpr int offset = 1;\n"
    handlers = ""
    main = "#include <cstdio>\nint main() { long sum = 0;\n"
    for i in range(count):
        spec += f"""      - name: get{i}
        method: POST
        path: /items{i}
        request:
          type: int64
        response:
          type: int64
"""
        request = f"demo::items_get{i}_request" if generated else f'api::request<"get{i}">'
        response = f"demo::items_get{i}_response" if generated else f'api::response<"get{i}">'
        signature = f"{response} get{i}({request} r)"
        header += signature + ";\n"
        handlers += signature + " { return {r.body + offset"
        if i == 0:
            handlers += " + static_cast<long>(sizeof(r.body))"
        handlers += "}; }\n"
        main += f"sum += get{i}({{{i}}}).body;\n"
    main += 'std::printf("%ld", sum); }\n'
    expected = count * (count + 1) // 2 + 8
    include = '#include "api.hpp"\n'
    sources = ["handlers.cpp"]
    if units == 2:
        sources.append("main.cpp")
        Path("main.cpp").write_text(include + main)
    else:
        handlers += main
    Path("api.yaml").write_text(spec)
    Path("api.hpp").write_text(header)
    flags = ["g++", "-std=c++26", "-freflection", "-fmax-errors=1", "-O2", "-I", stage / "include"]
    if args.ops_limit:
        flags.append(f"-fconstexpr-ops-limit={args.ops_limit}")
    for edit in ("clean", "handler", "shared", "yaml"):
        if edit == "handler":
            expected += 1
            handlers = handlers.replace("r.body + offset", "r.body + offset + 1", 1)
        if edit in ("clean", "handler"):
            Path("handlers.cpp").write_text(include + handlers)
        if edit == "shared":
            expected += count
            Path("api.hpp").write_text(header.replace("offset = 1", "offset = 2"))
        if edit == "yaml":
            # The first handler observes the new member size on Linux (8 to 1 byte).
            expected -= 7
            Path("api.yaml").write_text(spec.replace("type: int64", "type: bool", 1))
        start = perf_counter()
        generation = cpu = peak = status = 0
        if generated and edit in ("clean", "yaml"):
            generation, _, peak, status = measure([stage / "bin/warp_codegen", "--spec", "api.yaml",
                                                   "--output-dir", "."])
        for source in sources[:1] if edit == "handler" else sources:
            if status:
                break
            _, elapsed, rss, status = measure([*flags, "-c", source])
            cpu += elapsed
            peak = max(peak, rss)
        if not status:
            _, _, rss, status = measure(["g++", *(Path(s).with_suffix(".o") for s in sources),
                                         "-lboost_json", "-o", "app"])
            peak = max(peak, rss)
        wall = perf_counter() - start
        writer.writerow([count, units, workflow, edit, round(wall, 3), round(generation, 3),
                         round(cpu, 3), peak, "" if status else Path("app").stat().st_size,
                         "failed" if status else "ok"])
        sys.stdout.flush()
        if status:
            return False
        if int(subprocess.check_output(["./app"])) != expected:
            raise RuntimeError("wrong response sum")
    return True


failed = False
for size in args.sizes:
    for tus in (1, 2):
        for mode in ("generated", "embedded"):
            with TemporaryDirectory() as directory:
                os.chdir(directory)
                if not benchmark(size, tus, mode):
                    failed = True
                os.chdir("/")
sys.exit(int(failed))
