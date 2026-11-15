"""Generate the dashboard's signal profile from the published XA50 list.

Usage: python tools/gen-profile.py XA50_REPO_DIR [SELECTION_CSV] [OUTPUT_HPP]

Reads profile/selection.csv (which signals the dash uses, their read group,
and freshness deadline), looks each one up in the list's signals.csv by
request ID, address, read, and bits, takes each module's session steps from
signals/<module>.md, and writes a C++ header for src/dash. The header records
the list's commit; the list must be committed and clean.
"""

import ast
import csv
import re
import subprocess
import sys
from pathlib import Path

SCHEMA_VERSION = 1
ROOT = Path(__file__).resolve().parent.parent


def fail(message):
    sys.exit(f"gen-profile: {message}")


def git(repo, *args):
    return subprocess.run(["git", "-C", str(repo), *args], check=True,
                          capture_output=True, text=True).stdout.strip()


def evaluate(expression, raw):
    """Evaluates a formula with only numbers, raw, and + - * /."""
    def walk(node):
        if isinstance(node, ast.Expression):
            return walk(node.body)
        if isinstance(node, ast.Constant) and isinstance(node.value, (int, float)):
            return float(node.value)
        if isinstance(node, ast.Name) and node.id == "raw":
            return float(raw)
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
            return -walk(node.operand)
        if isinstance(node, ast.BinOp):
            left, right = walk(node.left), walk(node.right)
            if isinstance(node.op, ast.Add):
                return left + right
            if isinstance(node.op, ast.Sub):
                return left - right
            if isinstance(node.op, ast.Mult):
                return left * right
            if isinstance(node.op, ast.Div):
                return left / right
        raise ValueError(f"unsupported formula: {expression}")
    return walk(ast.parse(expression, mode="eval"))


def linear(formula):
    """Returns (scale, offset) for a linear formula in raw."""
    offset = round(evaluate(formula, 0), 9)
    scale = float(f"{(evaluate(formula, 1000000) - evaluate(formula, 0)) / 1000000:.12g}")
    for raw in (2, 255, 65535):
        if abs(evaluate(formula, raw) - (scale * raw + offset)) > 1e-6 * max(1, abs(raw * scale)):
            fail(f"formula is not linear: {formula}")
    return scale, offset


def session_kind(md_text, module):
    line = next((l for l in md_text.splitlines() if l.startswith("Open the session with")), None)
    if line is None:
        fail(f"no session line for {module}")
    if "`10 03`" not in line:
        return "kTesterPresent"
    tail = line.split("`10 03`", 1)[1]
    return "kExtendedOptional" if "refusal is fine" in tail else "kExtended"


def slug(name):
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")


def camel(identifier):
    return "k" + "".join(part.capitalize() for part in identifier.split("_"))


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def c_float(value):
    text = repr(float(value))
    return text + "f" if ("." in text or "e" in text) else text + ".0f"


def main():
    if len(sys.argv) < 2:
        fail(__doc__.strip().splitlines()[2])
    repo = Path(sys.argv[1])
    selection_path = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "profile" / "selection.csv"
    output_path = Path(sys.argv[3]) if len(sys.argv) > 3 else ROOT / "src" / "dash" / "src" / "profile.generated.hpp"

    if git(repo, "status", "--porcelain", "--", "signals.csv", "signals"):
        fail("signals.csv or signals/ has uncommitted changes; commit them first")
    commit = git(repo, "rev-parse", "HEAD")

    with open(repo / "signals.csv", encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))
    index = {}
    for row in rows:
        key = (int(row["request_id"], 16), int(row["address"], 16) if row["address"] else None,
               row["read"].upper(), row["bits"])
        index[key] = row

    with open(selection_path, encoding="utf-8", newline="") as f:
        selection = list(csv.DictReader(f))

    modules = []   # (request_id, address)
    module_info = {}
    reads = []     # (module index, local, id, group)
    signals = []
    seen_ids = set()
    for item in selection:
        signal_id = item["id"]
        if not re.fullmatch(r"[a-z][a-z0-9_]*", signal_id) or signal_id in seen_ids:
            fail(f"bad or duplicate id: {signal_id}")
        seen_ids.add(signal_id)
        request_id = int(item["request_id"], 16)
        address = int(item["address"], 16) if item["address"] else None
        read = item["read"].upper()
        key = (request_id, address, read, item["bits"])
        row = index.get(key)
        if row is None:
            fail(f"{signal_id}: no row in signals.csv for {key}")
        if item["group"] not in ("fast", "slow"):
            fail(f"{signal_id}: group must be fast or slow")

        module_key = (request_id, address)
        if module_key not in module_info:
            md = repo / "signals" / f"{slug(row['ecu'])}.md"
            if not md.exists():
                fail(f"missing {md}")
            module_info[module_key] = (len(modules), row["ecu"], session_kind(md.read_text(encoding="utf-8"), row["ecu"]))
            modules.append(module_key)
        module_index = module_info[module_key][0]

        parts = read.split()
        local = parts[0] == "21"
        read_id = int("".join(parts[1:]), 16)
        read_key = (module_index, local, read_id)
        existing = next((i for i, r in enumerate(reads) if r[:3] == read_key), None)
        if existing is None:
            reads.append((module_index, local, read_id, item["group"]))
            existing = len(reads) - 1
        elif reads[existing][3] != item["group"]:
            fail(f"{signal_id}: signals of one read must share a group")

        first, last = (int(x) for x in row["bits"].split(".."))
        scale, offset = linear(row["formula"])
        signals.append(dict(id=signal_id, read=existing, first=first, last=last, scale=scale,
                            offset=offset, unit=row["unit"], values=row["values"],
                            verified=row["verified"] == "Y", stale_ms=int(item["stale_ms"]),
                            name=row["signal"], formula=row["formula"]))

    out = []
    out.append("// Generated by tools/gen-profile.py from toyota-telemetry-XA50")
    out.append(f"// {commit} and profile/selection.csv. Do not edit; regenerate.")
    out.append("#pragma once\n")
    out.append("#include <cstddef>\n#include <cstdint>\n")
    out.append('#include "profile_types.hpp"\n')
    out.append("namespace profile {\n")
    out.append(f"constexpr uint32_t kSchemaVersion = {SCHEMA_VERSION};")
    out.append(f"constexpr char kSourceCommit[] = {c_string(commit[:12])};\n")
    out.append("constexpr Module kModules[] = {")
    for (request_id, address), (_, ecu, session) in sorted(module_info.items(), key=lambda kv: kv[1][0]):
        ecu_expr = f"xa50_diag::gateway(0x{address:02X})" if address is not None else f"xa50_diag::ecu(0x{request_id:03X})"
        out.append(f"    {{{c_string(ecu)}, {ecu_expr}, xa50_diag::Session::{session}}},")
    out.append("};\n")
    out.append("constexpr Read kReads[] = {")
    for module_index, local, read_id, group in reads:
        group_name = "kFast" if group == "fast" else "kSlow"
        out.append(f"    {{{module_index}, {'true' if local else 'false'}, 0x{read_id:0{2 if local else 4}X}, Group::{group_name}}},")
    out.append("};\n")
    out.append("enum SignalId : uint8_t {")
    for s in signals:
        out.append(f"  {camel(s['id'])},")
    out.append("  kSignalCount,")
    out.append("};\n")
    out.append("constexpr Signal kSignals[] = {")
    for s in signals:
        out.append(f"    // {s['name']}: {s['formula']}{' (verified)' if s['verified'] else ' (not verified)'}")
        out.append(f"    {{{c_string(s['id'])}, {s['read']}, {s['first']}, {s['last']}, "
                   f"{c_float(s['scale'])}, {c_float(s['offset'])}, {c_string(s['unit'])}, "
                   f"{c_string(s['values'])}, {'true' if s['verified'] else 'false'}, {s['stale_ms']}}},")
    out.append("};\n")
    out.append("constexpr size_t kModuleCount = sizeof(kModules) / sizeof(kModules[0]);")
    out.append("constexpr size_t kReadCount = sizeof(kReads) / sizeof(kReads[0]);")
    out.append("static_assert(sizeof(kSignals) / sizeof(kSignals[0]) == kSignalCount);\n")
    out.append("}  // namespace profile")

    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {output_path} ({len(modules)} modules, {len(reads)} reads, "
          f"{len(signals)} signals; list {commit[:12]})")


if __name__ == "__main__":
    main()
