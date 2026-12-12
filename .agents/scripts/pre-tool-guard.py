#!/usr/bin/env python3
"""Antigravity PreToolUse guardrail for Liberty City VR.

Enforces two high-precision, zero-token safety rules on run_command:
1. Blocks bare `adb devices` commands that would dump raw device serials into stdout.
2. Blocks recursive filesystem searches inside external LCVRBuild snapshot/build archives.

Protocol: reads camelCase protojson on stdin, writes camelCase protojson on stdout.
"""

import json
import re
import sys


RAW_ADB_DEVICES_RE = re.compile(
    r"(?i)(?:^|[;&|]\s*)(?:&?\s*['\"]?[^'\"\s;]*adb(?:\.exe)?['\"]?)\s+devices\b"
)

# Allow capturing `adb devices` into a local variable or piping to a filter/sanitization step.
ADB_CAPTURED_OR_FILTERED_RE = re.compile(
    r"(?i)(?:\$\w+\s*=\s*.*adb(?:\.exe)?['\"]?\s+devices\b|\badb(?:\.exe)?['\"]?\s+devices\b[^;&\n]*\|)"
)

SEARCH_TOOLS_RE = re.compile(
    r"(?i)\b(rg|fd|grep|find|Select-String|Get-ChildItem|gci|dir)\b"
)

WORKPLACE_ARCHIVE_RE = re.compile(
    r"(?i)LCVRBuild[\\/]+(auxiliary|windows-pcvr-builds|liberty-city-vr-build-|release-installers)\b"
)


def allow_or_ask(args: dict) -> str:
    # Preserve normal user approval / Always Allow cache for unsandboxed commands.
    decision = "ask" if args.get("BypassSandbox") else "allow"
    return json.dumps({"decision": decision})


def main() -> int:
    try:
        payload = json.load(sys.stdin)
    except Exception:
        print(json.dumps({"decision": "allow"}))
        return 0

    tool_call = payload.get("toolCall") or {}
    if tool_call.get("name") != "run_command":
        print(json.dumps({"decision": "allow"}))
        return 0

    args = tool_call.get("args") or {}
    cmd = args.get("CommandLine") or ""
    if not isinstance(cmd, str) or not cmd.strip():
        print(allow_or_ask(args))
        return 0

    # Guard 1: Prevent raw `adb devices` output from leaking personal serials into chat/context.
    if RAW_ADB_DEVICES_RE.search(cmd) and not ADB_CAPTURED_OR_FILTERED_RE.search(cmd):
        print(
            json.dumps(
                {
                    "decision": "deny",
                    "reason": (
                        "Blocked bare 'adb devices' to protect personal device serials (AGENTS.md). "
                        "Capture output into a local variable and sanitize/filter it before emitting stdout, "
                        "or use CLI.bat / LibertyCli which sanitizes ADB output automatically."
                    ),
                }
            )
        )
        return 0

    # Guard 2: Prevent slow/noisy searches inside LCVRBuild generated build/snapshot archives.
    if SEARCH_TOOLS_RE.search(cmd) and WORKPLACE_ARCHIVE_RE.search(cmd):
        print(
            json.dumps(
                {
                    "decision": "deny",
                    "reason": (
                        "Blocked search inside LCVRBuild generated build/snapshot archives "
                        "(slow and returns stale copies). Search the canonical repository "
                        "(patches/, overlay/, librw/, tools/) or use 'CLI.bat dev clean-workplace' to manage builds."
                    ),
                }
            )
        )
        return 0

    print(allow_or_ask(args))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
