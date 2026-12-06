#!/usr/bin/env python3
"""Run A3 public or staff tests with readable CSV mismatch reports."""

from __future__ import annotations

import argparse
import csv
import difflib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Run the A3 virtual-memory tests")
    parser.add_argument("--student-dir", type=Path, default=ROOT)
    parser.add_argument("--tests", type=Path, default=ROOT / "tests" / "public")
    parser.add_argument("--case", action="append", dest="cases", help="run one named case (repeatable)")
    parser.add_argument("--list-cases", action="store_true")
    parser.add_argument("--no-compile", action="store_true")
    parser.add_argument("--unified-diff", action="store_true", help="also show the traditional line diff")
    return parser.parse_args()


def load_cases(test_dir: Path) -> list[dict]:
    manifest = test_dir / "manifest.json"
    try:
        value = json.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise SystemExit(f"Could not read {manifest}: {error}") from error
    if not isinstance(value, list):
        raise SystemExit(f"{manifest} must contain a JSON list")
    return value


def csv_mismatch(expected: Path, actual: Path) -> str:
    try:
        with expected.open(newline="", encoding="utf-8") as file:
            wanted = list(csv.reader(file))
        with actual.open(newline="", encoding="utf-8") as file:
            got = list(csv.reader(file))
    except (OSError, csv.Error) as error:
        return f"Could not compare CSV files: {error}"
    if not wanted:
        return "The expected CSV is empty."
    header = wanted[0]
    if not got:
        return "Your file is empty."
    if got[0] != header:
        return f"Header mismatch\n  expected: {','.join(header)}\n  actual:   {','.join(got[0])}"
    common = min(len(wanted), len(got))
    for row_number in range(1, common):
        if wanted[row_number] != got[row_number]:
            expected_row = wanted[row_number]
            actual_row = got[row_number]
            differences = []
            for index in range(max(len(expected_row), len(actual_row))):
                field = header[index] if index < len(header) else f"column_{index + 1}"
                left = expected_row[index] if index < len(expected_row) else "<missing>"
                right = actual_row[index] if index < len(actual_row) else "<missing>"
                if left != right:
                    differences.append(f"  {field}: expected {left!r}, got {right!r}")
            return "First differing data row: " + str(row_number) + "\n" + "\n".join(differences)
    if len(wanted) != len(got):
        return f"Row-count mismatch: expected {len(wanted) - 1} data rows, got {len(got) - 1}."
    return "Files differ, but no cell-level difference was found."


def traditional_diff(expected: Path, actual: Path) -> str:
    wanted = expected.read_text(encoding="utf-8").splitlines(keepends=True)
    got = actual.read_text(encoding="utf-8").splitlines(keepends=True)
    return "".join(difflib.unified_diff(wanted, got, fromfile="expected", tofile="your output"))


def run_case(case: dict, student_dir: Path, test_dir: Path,
             unified: bool) -> tuple[bool, str]:
    executable = student_dir / case.get("executable", "vm_simulator")
    output_option = case.get("output_option", "-o")
    args = [str(item).replace("{TEST_DIR}", str(test_dir)) for item in case.get("args", [])]
    with tempfile.TemporaryDirectory(prefix="sysc4001_a3_") as temporary:
        output_dir = Path(temporary) / "output"
        command = [str(executable), *args, output_option, str(output_dir)]
        try:
            completed = subprocess.run(
                command, cwd=student_dir, text=True, capture_output=True,
                timeout=case.get("timeout", 5), start_new_session=True,
            )
        except subprocess.TimeoutExpired as error:
            try:
                os.killpg(error.pid, signal.SIGKILL)
            except (AttributeError, ProcessLookupError):
                pass
            return False, f"Timed out after {case.get('timeout', 5)} seconds. Check for an infinite loop."
        if completed.returncode != 0:
            detail = f"Program returned {completed.returncode}."
            if completed.stdout.strip(): detail += "\nstdout:\n" + completed.stdout.rstrip()
            if completed.stderr.strip(): detail += "\nstderr:\n" + completed.stderr.rstrip()
            return False, detail

        for filename in case.get("output_files", ["events.csv", "summary.csv"]):
            actual = output_dir / filename
            expected = test_dir / "expected" / case["name"] / filename
            if not actual.exists():
                return False, f"Missing output file: {filename}"
            if actual.read_bytes() != expected.read_bytes():
                detail = f"{filename} does not match.\n{csv_mismatch(expected, actual)}"
                if unified:
                    detail += "\n\nUnified diff (- expected, + your output):\n" + traditional_diff(expected, actual)
                return False, detail
    return True, ""


def main() -> int:
    options = parse_args()
    student_dir = options.student_dir.resolve()
    test_dir = options.tests.resolve()
    cases = load_cases(test_dir)
    if options.cases:
        requested = set(options.cases)
        known = {case["name"] for case in cases}
        missing = sorted(requested - known)
        if missing:
            raise SystemExit("Unknown case(s): " + ", ".join(missing))
        cases = [case for case in cases if case["name"] in requested]
    if options.list_cases:
        for case in cases:
            print(f"{case['name']}: {case.get('hint', '')}")
        return 0
    if not options.no_compile:
        completed = subprocess.run(["make", "clean"], cwd=student_dir)
        if completed.returncode == 0:
            completed = subprocess.run(["make"], cwd=student_dir)
        if completed.returncode != 0:
            print("[BUILD FAIL] Fix compiler errors before running the tests.")
            return 1
        print("[BUILD PASS]")
    passed = 0
    for case in cases:
        ok, detail = run_case(case, student_dir, test_dir, options.unified_diff)
        if ok:
            print(f"[PASS] {case['name']}")
            passed += 1
        else:
            print(f"[FAIL] {case['name']}")
            print(detail)
            hint = case.get("hint")
            if hint: print("Hint: " + hint)
            print()
    print(f"Result: {passed}/{len(cases)} test cases passed")
    return 0 if passed == len(cases) else 1


if __name__ == "__main__":
    raise SystemExit(main())

