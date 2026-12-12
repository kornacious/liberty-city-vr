#!/usr/bin/env python3
"""Compile and execute standalone Android-independent Java tests under tools/tests/."""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = [
    (
        "MusicPlaylistStoreTest",
        "MusicPlaylistStoreTest",
        ["overlay/android/app/src/main/java/com/libertyvr/quest/MusicPlaylistStore.java"],
        "tools/tests/java/MusicPlaylistStoreTest.java",
        False,
    ),
    (
        "TestBenchmarkAssets",
        "com.libertyvr.quest.TestBenchmarkAssets",
        ["overlay/android/app/src/main/java/com/libertyvr/quest/BenchmarkAssets.java"],
        "tools/tests/java/TestBenchmarkAssets.java",
        True,
    ),
    (
        "TestPerfCaptureFiles",
        "com.libertyvr.quest.TestPerfCaptureFiles",
        ["overlay/android/app/src/main/java/com/libertyvr/quest/PerfCaptureFiles.java"],
        "tools/tests/java/TestPerfCaptureFiles.java",
        True,
    ),
    (
        "VariantFilesChecks",
        "com.libertyvr.quest.VariantFilesChecks",
        ["overlay/android/app/src/main/java/com/libertyvr/quest/VariantFiles.java"],
        "tools/tests/java/VariantFilesChecks.java",
        True,
    ),
]


def find_jdk_tool(name: str) -> str:
    ext = ".exe" if os.name == "nt" else ""
    java_home = os.environ.get("JAVA_HOME", "").strip()
    if java_home:
        candidate = Path(java_home) / "bin" / f"{name}{ext}"
        if candidate.is_file():
            return str(candidate)
    found = shutil.which(name)
    if found:
        return found
    raise SystemExit(f"ERROR: Could not locate {name}. Set JAVA_HOME or install JDK 17+.")


def main() -> int:
    repo_root = Path(__file__).resolve().parents[2]
    javac = find_jdk_tool("javac")
    java = find_jdk_tool("java")

    with tempfile.TemporaryDirectory(prefix="lcvr-java-tests-") as tmp:
        tmp_path = Path(tmp)
        for label, main_class, prod_files, test_file, takes_temp_dir in TESTS:
            classes_dir = tmp_path / f"classes-{label}"
            classes_dir.mkdir(parents=True, exist_ok=True)
            sources = [str(repo_root / p) for p in prod_files] + [str(repo_root / test_file)]
            compile_cmd = [javac, "-encoding", "UTF-8", "-d", str(classes_dir), *sources]
            res = subprocess.run(compile_cmd, capture_output=True, text=True)
            if res.returncode != 0:
                sys.stderr.write(f"FAIL compile {label}:\n{res.stdout}{res.stderr}\n")
                return 1

            run_cmd = [java, "-cp", str(classes_dir), main_class]
            if takes_temp_dir:
                work_dir = tmp_path / f"work-{label}"
                work_dir.mkdir(parents=True, exist_ok=True)
                run_cmd.append(str(work_dir))

            res = subprocess.run(run_cmd, capture_output=True, text=True)
            if res.returncode != 0:
                sys.stderr.write(f"FAIL run {label}:\n{res.stdout}{res.stderr}\n")
                return 1
            print(f"PASS {label}")

    print(f"All {len(TESTS)} Java test suites passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
