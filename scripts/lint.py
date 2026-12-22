#!/usr/bin/env python3
"""Lint the lines Artemis adds, without traversing vendored dependencies.

Text and C/C++ checks cover only new lines. Code that was already in the base
revision, or that a sync brought in unchanged from upstream Moonlight-Switch,
keeps its formatting: rewriting it would make every later sync conflict.
"""

from __future__ import annotations

import argparse
import ast
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CPP_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp"}
TEXT_SUFFIXES = CPP_SUFFIXES | {
    ".cmake",
    ".json",
    ".md",
    ".py",
    ".sh",
    ".xml",
    ".yaml",
    ".yml",
}
TEXT_NAMES = {"CMakeLists.txt", ".clang-format", ".clang-tidy", ".editorconfig"}
EXCLUDED_PREFIXES = ("build/", "dist/", "extern/", ".git/")

# Upstream Moonlight-Switch commit of the last sync. Update it with each sync.
UPSTREAM_REVISION = "5a53717d001ef2d42b1fc67911e59cb5956e6e7e"
UNCOMMITTED = "0" * 40


def git(*arguments: str) -> str:
    result = subprocess.run(
        ["git", *arguments],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True,
    )
    return result.stdout


def is_in_scope(relative: str) -> bool:
    normalized = relative.replace("\\", "/")
    return not any(
        normalized == prefix.rstrip("/") or normalized.startswith(prefix)
        for prefix in EXCLUDED_PREFIXES
    )


def null_separated_paths(output: str) -> set[str]:
    return {path for path in output.split("\0") if path and is_in_scope(path)}


def revision_exists(revision: str) -> bool:
    return (
        subprocess.run(
            ["git", "cat-file", "-e", f"{revision}^{{commit}}"],
            cwd=ROOT,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
        ).returncode
        == 0
    )


def comparison_base(arguments: argparse.Namespace) -> str | None:
    base = arguments.base
    if base and (set(base) == {"0"} or not revision_exists(base)):
        return f"{arguments.head}^"
    return base


def selected_paths(base: str | None, head: str) -> set[str]:
    if base:
        return null_separated_paths(
            git("diff", "--name-only", "--diff-filter=ACMR", "-z", base, head)
        )

    paths = null_separated_paths(git("diff", "--name-only", "--diff-filter=ACMR", "-z"))
    paths.update(
        null_separated_paths(git("diff", "--cached", "--name-only", "--diff-filter=ACMR", "-z"))
    )
    paths.update(null_separated_paths(git("ls-files", "--others", "--exclude-standard", "-z")))
    return paths


def new_commits(base: str | None, head: str) -> set[str]:
    """Commits whose lines are linted: not in the base and not from upstream."""
    if not base:
        return {UNCOMMITTED}
    excluded = [base]
    if revision_exists(UPSTREAM_REVISION):
        excluded.append(UPSTREAM_REVISION)
    return set(git("rev-list", head, "--not", *excluded).split())


def new_lines(path: Path, base: str | None, head: str, commits: set[str]) -> set[int]:
    relative = path.relative_to(ROOT).as_posix()
    if not base and not git("ls-files", "--", relative):
        return set(range(1, len(path.read_bytes().splitlines()) + 1))
    revision = [f"{base}..{head}"] if base else []
    blame = subprocess.run(
        ["git", "blame", "--porcelain", *revision, "--", relative],
        cwd=ROOT,
        check=True,
        capture_output=True,
    ).stdout
    lines = set()
    for line in blame.split(b"\n"):
        # Source lines start with a tab, so only headers can match.
        header = re.match(rb"([0-9a-f]{40}) \d+ (\d+)", line)
        if header and header[1].decode() in commits:
            lines.add(int(header[2]))
    return lines


def line_ranges(lines: set[int]) -> list[str]:
    ranges: list[list[int]] = []
    for line in sorted(lines):
        if ranges and line == ranges[-1][1] + 1:
            ranges[-1][1] = line
        else:
            ranges.append([line, line])
    return [f"--lines={first}:{last}" for first, last in ranges]


def check_text_files(paths: list[Path], added: dict[Path, set[int]]) -> list[str]:
    problems: list[str] = []
    for path in paths:
        relative = path.relative_to(ROOT).as_posix()
        try:
            contents = path.read_text(encoding="utf-8")
        except UnicodeDecodeError as error:
            problems.append(f"{relative}: not valid UTF-8 ({error})")
            continue

        # str.splitlines() also splits on characters that Git does not.
        lines = contents.split("\n")
        if lines[-1] and len(lines) in added[path]:
            problems.append(f"{relative}: missing final newline")
        for line_number, line in enumerate(lines, start=1):
            if line_number in added[path] and line.rstrip(" \t") != line:
                problems.append(f"{relative}:{line_number}: trailing whitespace")

        if path.suffix == ".py":
            try:
                ast.parse(contents, filename=relative)
            except SyntaxError as error:
                problems.append(f"{relative}:{error.lineno}: {error.msg}")
        elif path.suffix == ".json":
            try:
                json.loads(contents)
            except json.JSONDecodeError as error:
                problems.append(f"{relative}:{error.lineno}: invalid JSON: {error.msg}")
    return problems


def run_tool(command: list[str]) -> int:
    print("+", " ".join(command))
    return subprocess.run(command, cwd=ROOT, check=False).returncode


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", help="lint files changed after this Git revision")
    parser.add_argument(
        "--head", default="HEAD", help="revision paired with --base (default: HEAD)"
    )
    arguments = parser.parse_args()

    base = comparison_base(arguments)
    commits = new_commits(base, arguments.head)
    relative_paths = selected_paths(base, arguments.head)
    paths = sorted(
        (ROOT / relative for relative in relative_paths if (ROOT / relative).is_file()),
        key=lambda path: path.as_posix(),
    )
    text_paths = [path for path in paths if path.suffix in TEXT_SUFFIXES or path.name in TEXT_NAMES]
    cpp_paths = [path for path in paths if path.suffix in CPP_SUFFIXES]
    python_paths = [path for path in paths if path.suffix == ".py"]

    added = {
        path: new_lines(path, base, arguments.head, commits) for path in {*text_paths, *cpp_paths}
    }
    problems = check_text_files(text_paths, added)
    if problems:
        print("Repository hygiene failed:", file=sys.stderr)
        for problem in problems:
            print(f"  {problem}", file=sys.stderr)
        return 1

    if cpp_paths:
        formatter = shutil.which("clang-format")
        if not formatter:
            print("clang-format is required to lint C/C++ changes", file=sys.stderr)
            return 2
        results = [
            run_tool([formatter, "--dry-run", "--Werror", *line_ranges(added[path]), str(path)])
            for path in cpp_paths
            if added[path]
        ]
        if any(results):
            return 1

    if python_paths:
        ruff = shutil.which("ruff")
        if not ruff:
            print("Ruff is required to lint Python changes", file=sys.stderr)
            return 2
        if run_tool([ruff, "check", "--force-exclude", *map(str, python_paths)]) != 0:
            return 1
        if run_tool([ruff, "format", "--check", "--force-exclude", *map(str, python_paths)]) != 0:
            return 1

    print(
        f"Lint passed: {len(paths)} changed first-party files "
        f"({len(cpp_paths)} C/C++, {len(python_paths)} Python)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
