"""Check dashboard SD logs after power-off tests or drives.

Usage: python tools/check-logs.py LOGS_DIR

For each SSSSS-PP.CSV file: the '#' and 'H' header lines, that every D line
has the header's column count, that times only increase, and how the file
ends (a complete last line, or a partial one cut by a power loss, and
whether the car-off marker E, written just before the car-off sync, made
it to the card). Prints a
line per file and a summary; reads only, never changes the files.
"""

import sys
from pathlib import Path


def check(path):
    data = path.read_bytes()
    problems = []
    if not data:
        return "empty (created, nothing synced)", ["empty"]
    text = data.decode("utf-8", errors="replace")
    complete_end = text.endswith("\n")
    lines = text.split("\n")
    if complete_end:
        lines = lines[:-1]
    else:
        partial = lines.pop()  # cut by a power loss; readers skip it
    if not lines or not lines[0].startswith("# xa50-dash log"):
        problems.append("missing '#' header")
    header = next((l for l in lines if l.startswith("H,")), None)
    if header is None:
        problems.append("missing H header")
        columns = None
    else:
        columns = header.count(",") + 1
    d_lines = 0
    s_lines = 0
    ended = False
    last_ms = -1
    first_ms = None
    for number, line in enumerate(lines, 1):
        if line.startswith("D,"):
            d_lines += 1
            if columns is not None and line.count(",") + 1 != columns:
                problems.append(f"line {number}: {line.count(',') + 1} columns, expected {columns}")
            try:
                ms = int(line.split(",")[1])
            except ValueError:
                problems.append(f"line {number}: bad time")
                continue
            if ms < last_ms:
                problems.append(f"line {number}: time goes back ({last_ms} -> {ms})")
            if first_ms is None:
                first_ms = ms
            last_ms = ms
        elif line.startswith("S,"):
            s_lines += 1
        elif line.startswith("E,"):
            ended = True
        elif line.startswith(("#", "H,")):
            continue
        elif "\x00" in line:
            problems.append(f"line {number}: zero bytes (unsynced space after a power loss)")
        else:
            problems.append(f"line {number}: unknown line {line[:30]!r}")
    span = f"{(last_ms - first_ms) / 1000:.1f} s" if first_ms is not None else "no data"
    end = "complete last line" if complete_end else f"partial last line ({len(partial)} bytes)"
    end += "; car-off marker" if ended else "; no car-off marker (cut before the sync, or older firmware)"
    return f"{d_lines} D, {s_lines} S lines, {span}; {end}", problems


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__.strip().splitlines()[2])
    folder = Path(sys.argv[1])
    files = sorted(p for p in folder.iterdir() if p.suffix.upper() == ".CSV")
    if not files:
        sys.exit(f"no .CSV files in {folder}")
    bad = 0
    for path in files:
        summary, problems = check(path)
        print(f"{path.name}: {summary}")
        for problem in problems[:5]:
            print(f"    {problem}")
        if len(problems) > 5:
            print(f"    ... {len(problems) - 5} more")
        bad += bool(problems)
    print(f"\n{len(files)} files, {bad} with problems")


if __name__ == "__main__":
    main()
