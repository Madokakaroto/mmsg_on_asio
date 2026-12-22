#!/usr/bin/env python3
"""FX06-R6 shared evidence tool (Windows/Linux).

Subcommands:
  capture  run one command once and bind its argv/cwd/rc/raw output
  build    build INDEX.jsonl/INDEX.txt from captured runs (full evidence)
  verify   read-only re-verification of an existing index against raw runs

Only the Python 3 standard library is used. No imports from the project.
"""
import argparse
import dataclasses
import datetime
import hashlib
import json
import ntpath
import os
import posixpath
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from typing import Callable, Optional

SCHEMA = 2
PLATFORMS = ("win", "linux")
CONFIGS = ("Debug", "Release")
RECORD_TYPES = ("actual-run", "selfcheck", "status")
CATEGORIES = ("missing", "duplicate", "unexpected", "misplaced",
              "wrong_value", "bad_source")


class EvidenceError(Exception):
    def __init__(self, stage, key, source, line, expected, actual, reason,
                 category=None):
        self.stage = stage
        self.key = key
        self.source = source
        self.line = line
        self.expected = expected
        self.actual = actual
        self.reason = reason
        if category is None:
            category = _category_of(reason)
        self.category = category
        super().__init__(str(self))

    def __str__(self):
        return ("stage=%s key=%s source=%s line=%s expected=%s actual=%s "
                "reason=%s category=%s" % (self.stage, self.key, self.source,
                                           self.line, self.expected,
                                           self.actual, self.reason,
                                           self.category))


def _category_of(reason):
    r = (reason or "").lower()
    if "missing" in r:
        return "missing"
    if "duplicate" in r:
        return "duplicate"
    if "unexpected" in r:
        return "unexpected"
    if "misplaced" in r or "mismatch" in r or "out of order" in r or "wrong " in r and ("process" in r or "program" in r or "config" in r or "arg" in r or "filter" in r or "selection" in r):
        return "misplaced"
    if "sha" in r or "unreadable" in r or "missing field" in r or \
            "untrusted" in r or "bad_source" in r:
        return "bad_source"
    return "wrong_value"


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def read_lines(path, encoding="utf-8"):
    """Strictly decode and return physical lines (1-based by index+1).

    Empty lines are kept; CRLF counts as one line end; a literal ';' or
    backslash is preserved.
    """
    data = read_bytes(path)
    try:
        text = data.decode(encoding)
    except UnicodeDecodeError as e:
        raise EvidenceError("read_lines", "", path, "", "valid " + encoding,
                            str(e), "strict decode failed", "bad_source")
    lines = text.split("\n")
    out = []
    for ln in lines:
        if ln.endswith("\r"):
            ln = ln[:-1]
        out.append(ln)
    return out


def utc_now():
    return datetime.datetime.now(datetime.timezone.utc).strftime(
        "%Y-%m-%dT%H:%M:%SZ")


def manifest_sha(path):
    if not os.path.exists(path):
        raise EvidenceError("manifest", "", path, "", "existing file", "missing",
                            "manifest not found", "bad_source")
    return sha256_file(path)


def allowed_tool_shas(tools_path):
    """Capture tool manifests accepted for this evidence set: the current
    --tools manifest itself plus (if present) the frozen capture manifest
    recorded in sibling `tool-capture-sha256.txt` (one sha per line)."""
    shas = {sha256_file(tools_path)}
    sib = os.path.join(os.path.dirname(os.path.abspath(tools_path)),
                       "tool-capture-sha256.txt")
    if os.path.exists(sib):
        for line in read_lines(sib, "utf-8"):
            tok = line.strip().split()
            if tok:
                shas.add(tok[0])
    return shas


def tool_identity(tools_path):
    """Return (readback_sha, capture_sha) for the frozen tool directory.

    `tools_path` is the current readback manifest (--tools). If the sibling
    files `tool-capture-sha256.txt` (one sha line) and
    `tool-sha256.capture.txt` (preserved capture-time manifest content) are
    present, the capture manifest content must hash to the recorded sha;
    otherwise the readback sha is used for both (same-version)."""
    readback = manifest_sha(tools_path)
    d = os.path.dirname(os.path.abspath(tools_path))
    cap_sha_file = os.path.join(d, "tool-capture-sha256.txt")
    cap_manifest = os.path.join(d, "tool-sha256.capture.txt")
    if not os.path.exists(cap_sha_file) and not os.path.exists(cap_manifest):
        return readback, readback
    if not os.path.exists(cap_sha_file) or not os.path.exists(cap_manifest):
        raise EvidenceError("tool_identity", "tool-capture-sha256.txt",
                            d, "", "both capture sha and capture manifest",
                            "one missing", "capture manifest pair incomplete",
                            "bad_source")
    lines = [l.strip() for l in read_lines(cap_sha_file, "utf-8")
             if l.strip()]
    if len(lines) != 1 or len(lines[0]) != 64:
        raise EvidenceError("tool_identity", "tool-capture-sha256.txt",
                            cap_sha_file, 1, "one sha256 line", str(lines),
                            "bad capture sha file", "bad_source")
    actual_cap = sha256_file(cap_manifest)
    if lines[0] != actual_cap:
        raise EvidenceError("tool_identity", "tool-capture-sha256.txt",
                            cap_sha_file, 1, actual_cap, lines[0],
                            "capture manifest sha mismatch", "bad_source")
    return readback, actual_cap


# ---------------------------------------------------------------------------
# Run capture / load / validation (FE01)
# ---------------------------------------------------------------------------

@dataclass
class Run:
    candidate_sha: str
    platform: str
    config: str
    run_id: str
    cwd: str
    argv: list
    rc: int
    log_file: str
    encoding: str
    log_sha: str
    tool_sha: str
    root: str

    @property
    def cfg_dir(self):
        return os.path.join(self.root, self.config)

    @property
    def log_path(self):
        return os.path.join(self.cfg_dir, self.log_file)

    @property
    def cmd_path(self):
        return os.path.join(self.cfg_dir, self.run_id + ".cmd.json")


REQUIRED_META = ("schema", "candidate_sha256", "tool_sha256", "platform",
                 "config", "run_id", "cwd", "argv", "rc", "status",
                 "log_file", "log_sha256", "encoding")


def write_json(path, obj):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        json.dump(obj, f, ensure_ascii=False, indent=1, sort_keys=True)
        f.write("\n")
    os.replace(tmp, path)


def _archive_stages(args, argv, cfg_dir):
    """After a CTest run that may have produced compile_fail_jobs, archive
    the raw stage logs under <cfg>/<run>.stages/<kind>/... immediately."""
    if not argv or os.path.basename(argv[0]).lower() not in (
            "ctest", "ctest.exe"):
        return
    build_dir = None
    for i, a in enumerate(argv):
        if a == "--test-dir" and i + 1 < len(argv):
            build_dir = argv[i + 1]
    if not build_dir:
        return
    jobs = os.path.join(build_dir, "tests", "compile_fail_jobs")
    if not os.path.isdir(jobs):
        return
    dest_root = os.path.join(cfg_dir, args.run + ".stages")
    sums = []
    for kind in sorted(os.listdir(jobs)):
        kdir = os.path.join(jobs, kind)
        if not os.path.isdir(kdir):
            continue
        for dirpath, _dirs, files in os.walk(kdir):
            for fn in sorted(files):
                if not fn.endswith(".log"):
                    continue
                src = os.path.join(dirpath, fn)
                rel = os.path.relpath(src, jobs)
                dst = os.path.join(dest_root, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copyfile(src, dst)
                sums.append("%s  %s" % (sha256_file(dst),
                                        rel.replace(os.sep, "/")))
    if sums:
        os.makedirs(dest_root, exist_ok=True)
        with open(os.path.join(dest_root, "SHA256SUMS"), "w",
                  encoding="utf-8", newline="\n") as f:
            f.write("\n".join(sorted(sums)) + "\n")


def capture_run(args, argv):
    if not argv:
        raise EvidenceError("capture", args.run, "", "", "non-empty argv",
                            "[]", "empty argv", "misplaced")
    if any(a == "--output-log" or a.startswith("--output-log=") for a in argv):
        raise EvidenceError("capture", args.run, "", "", "no --output-log",
                            "present", "capture owns the raw output file",
                            "misplaced")
    cfg_dir = os.path.join(args.root, args.config)
    os.makedirs(cfg_dir, exist_ok=True)
    cmd_json = os.path.join(cfg_dir, args.run + ".cmd.json")
    log_name = args.run + ".log"
    log_path = os.path.join(cfg_dir, log_name)
    if os.path.exists(cmd_json) or os.path.exists(log_path):
        raise EvidenceError("capture", args.run, cmd_json, "",
                            "new run id", "target exists",
                            "duplicate run id or existing target", "duplicate")
    candidate_sha = manifest_sha(args.candidate)
    tool_sha = manifest_sha(args.tools)
    meta = {
        "schema": SCHEMA,
        "candidate_sha256": candidate_sha,
        "tool_sha256": tool_sha,
        "platform": args.platform,
        "config": args.config,
        "run_id": args.run,
        "cwd": os.getcwd(),
        "argv": list(argv),
        "rc": None,
        "status": "started",
        "log_file": log_name,
        "log_sha256": "",
        "encoding": "utf-8",
        "started_utc": utc_now(),
        "finished_utc": "",
    }
    write_json(cmd_json, meta)
    try:
        with open(log_path, "wb") as out:
            proc = subprocess.run(argv, shell=False, stdout=out,
                                  stderr=subprocess.STDOUT)
    except Exception as e:  # launch failure: record it, never fake rc
        meta["status"] = "start_failed"
        meta["error"] = repr(e)
        meta["finished_utc"] = utc_now()
        write_json(cmd_json, meta)
        raise EvidenceError("capture", args.run, cmd_json, "", "process run",
                            "launch failed: %r" % (e,), "start_failed",
                            "bad_source")
    meta["rc"] = proc.returncode
    meta["status"] = "completed"
    meta["log_sha256"] = sha256_file(log_path)
    meta["finished_utc"] = utc_now()
    write_json(cmd_json, meta)
    _archive_stages(args, argv, cfg_dir)
    return proc.returncode


def load_run(root, config, run_id, encoding=None):
    """Load one run: <cfg>/<id>.cmd.json paired with <cfg>/<id>.log.

    Validates required metadata, completion status, id/config/log pairing and
    the raw log SHA-256. Any failure raises EvidenceError with bad_source."""
    cfg_dir = os.path.join(root, config)
    cmd_json = os.path.join(cfg_dir, run_id + ".cmd.json")
    if not os.path.exists(cmd_json):
        raise EvidenceError("load_run", run_id, cmd_json, "",
                            "existing cmd.json", "missing",
                            "command record missing", "bad_source")
    try:
        meta = json.loads(read_bytes(cmd_json).decode("utf-8"))
    except Exception as e:
        raise EvidenceError("load_run", run_id, cmd_json, "", "valid json",
                            str(e), "cmd.json unreadable", "bad_source")
    if not isinstance(meta, dict):
        raise EvidenceError("load_run", run_id, cmd_json, "", "object",
                            type(meta).__name__, "cmd.json not an object",
                            "bad_source")
    for k in REQUIRED_META:
        if k not in meta:
            raise EvidenceError("load_run", run_id, cmd_json, "",
                                "field %s" % k, "missing",
                                "required metadata missing", "bad_source")
    if meta["schema"] != SCHEMA:
        raise EvidenceError("load_run", run_id, cmd_json, "", SCHEMA,
                            meta["schema"], "schema mismatch", "bad_source")
    if meta["config"] != config or meta["run_id"] != run_id:
        raise EvidenceError("load_run", run_id, cmd_json, "",
                            "%s/%s" % (config, run_id),
                            "%s/%s" % (meta["config"], meta["run_id"]),
                            "config/run id mismatch", "misplaced")
    if meta["status"] != "completed":
        raise EvidenceError("load_run", run_id, cmd_json, "", "completed",
                            meta["status"], "run not completed", "bad_source")
    if not isinstance(meta["rc"], int) or isinstance(meta["rc"], bool):
        raise EvidenceError("load_run", run_id, cmd_json, "", "integer rc",
                            repr(meta["rc"]), "rc missing", "bad_source")
    if not isinstance(meta["argv"], list) or not meta["argv"]:
        raise EvidenceError("load_run", run_id, cmd_json, "", "argv list",
                            repr(meta["argv"]), "argv missing", "bad_source")
    if not isinstance(meta["cwd"], str) or not meta["cwd"]:
        raise EvidenceError("load_run", run_id, cmd_json, "", "cwd",
                            repr(meta["cwd"]), "cwd missing", "bad_source")
    if not isinstance(meta["platform"], str) or meta["platform"] not in PLATFORMS:
        raise EvidenceError("load_run", run_id, cmd_json, "", "win/linux",
                            repr(meta["platform"]), "platform invalid",
                            "bad_source")
    # cmd.json and log must be paired in the same config directory with the
    # same run id: <cfg>/<id>.log.
    if meta["log_file"] != run_id + ".log":
        raise EvidenceError("load_run", run_id, cmd_json, "",
                            run_id + ".log", meta["log_file"],
                            "log_file not paired with run id", "bad_source")
    log_path = os.path.join(cfg_dir, meta["log_file"])
    if not os.path.isfile(log_path):
        raise EvidenceError("load_run", run_id, log_path, "", "existing log",
                            "missing", "raw log missing", "bad_source")
    if sha256_file(log_path) != meta["log_sha256"]:
        raise EvidenceError("load_run", run_id, log_path, "", meta["log_sha256"],
                            sha256_file(log_path), "log sha mismatch",
                            "bad_source")
    enc = encoding or meta["encoding"] or "utf-8"
    return Run(candidate_sha=meta["candidate_sha256"],
               platform=meta["platform"], config=meta["config"],
               run_id=meta["run_id"], cwd=meta["cwd"], argv=meta["argv"],
               rc=meta["rc"], log_file=meta["log_file"], encoding=enc,
               log_sha=meta["log_sha256"], tool_sha=meta["tool_sha256"],
               root=root)


def validate_run(run, kind, candidate_sha, capture_sha, platform):
    """Common outer-run checks. Every formal outer command (configure, build,
    listing, CTest, consumer, probe) must have integer rc == 0. Sub-build
    non-zero rcs are checked only by FE02 stage readers. The cmd.json
    tool_sha256 must be the capture-time manifest sha (never the readback
    manifest)."""
    key = "%s/%s" % (run.config, run.run_id)
    errs = []
    if run.candidate_sha != candidate_sha:
        errs.append(EvidenceError("validate_run", key, run.log_path, "",
                                  candidate_sha, run.candidate_sha,
                                  "candidate sha mismatch", "bad_source"))
    if run.tool_sha != capture_sha:
        errs.append(EvidenceError("validate_run", key, run.cmd_path, "",
                                  capture_sha, run.tool_sha,
                                  "cmd.json tool sha is not the capture tool sha",
                                  "bad_source"))
    if run.platform != platform:
        errs.append(EvidenceError("validate_run", key, run.cmd_path, "",
                                  platform, run.platform, "platform mismatch",
                                  "misplaced"))
    if run.rc != 0:
        errs.append(EvidenceError("validate_run", key, run.cmd_path, "",
                                  0, run.rc, "outer command rc nonzero",
                                  "wrong_value"))
    return errs


# ---------------------------------------------------------------------------
# Listing / block parsing (FE01)
# ---------------------------------------------------------------------------

@dataclass
class Block:
    run: Run
    num: int
    name: str
    start_line: int
    end_line: int
    command: str
    command_line: int
    status: str
    content: list  # list of (physical_lineno, text)


def parse_listing(run):
    lines = read_lines(run.log_path, run.encoding)
    items = []
    total = None
    seen_nums = set()
    seen_names = set()
    for ln, l in enumerate(lines, 1):
        m = re.match(r"^\s*Test\s+#(\d+):\s+(\S.*?)\s*$", l)
        if m:
            num = int(m.group(1))
            name = m.group(2)
            if num in seen_nums or name in seen_names:
                raise EvidenceError("parse_listing", run.run_id, run.log_path, ln,
                                    "unique num/name", "%d %s" % (num, name),
                                    "duplicate listing entry", "duplicate")
            seen_nums.add(num)
            seen_names.add(name)
            items.append((num, name))
            continue
        m2 = re.match(r"^Total Tests:\s*(\d+)\s*$", l)
        if m2:
            total = int(m2.group(1))
    if not items:
        raise EvidenceError("parse_listing", run.run_id, run.log_path, "",
                            "non-empty listing", "empty", "empty listing",
                            "missing")
    if total is None:
        raise EvidenceError("parse_listing", run.run_id, run.log_path, "",
                            "Total Tests line", "missing", "missing total",
                            "missing")
    if total != len(items):
        raise EvidenceError("parse_listing", run.run_id, run.log_path, "",
                            total, len(items), "total mismatch",
                            "wrong_value")
    return items


def split_command(cmd):
    """Quote-aware split preserving Windows backslashes and spaces inside
    double/single quotes."""
    tokens = []
    cur = []
    q = None
    for ch in cmd:
        if q is not None:
            if ch == q:
                q = None
            else:
                cur.append(ch)
        elif ch in "\"'":
            q = ch
        elif ch.isspace():
            if cur:
                tokens.append("".join(cur))
                cur = []
        else:
            cur.append(ch)
    if cur:
        tokens.append("".join(cur))
    if q is not None:
        raise EvidenceError("split_command", "", "", "", "balanced quotes",
                            cmd, "unbalanced quote", "bad_source")
    return tokens


def norm_path(p, platform, cwd=None):
    if p is None:
        return ""
    p = str(p)
    if platform == "win":
        p2 = p.replace("/", "\\")
        if cwd and not (len(p2) >= 2 and p2[1] == ":") and not p2.startswith("\\\\"):
            p2 = cwd.replace("/", "\\").rstrip("\\/") + "\\" + p2
        return ntpath.normpath(p2).lower()
    p2 = p.replace("\\", "/")
    if cwd and not p2.startswith("/"):
        p2 = posixpath.join(cwd, p2)
    return posixpath.normpath(p2)


def _opt_value(argv, flag):
    for i, a in enumerate(argv):
        if a == flag and i + 1 < len(argv):
            return argv[i + 1]
    for a in argv:
        if a.startswith(flag + "="):
            return a[len(flag) + 1:]
    return None


def _cmake_defines(argv):
    out = {}
    for a in argv:
        if a.startswith("-D") and "=" in a:
            k, v = a[2:].split("=", 1)
            out[k] = v
    return out


def _is_ctest(argv):
    return bool(argv) and os.path.basename(argv[0]).lower() in (
        "ctest", "ctest.exe")


def _is_cmake(argv):
    return bool(argv) and os.path.basename(argv[0]).lower() in (
        "cmake", "cmake.exe")


def _ctest_filter(argv):
    return _opt_value(argv, "-R")


def _ctest_test_dir(argv):
    return _opt_value(argv, "--test-dir")


def _ctest_config(argv):
    return _opt_value(argv, "-C")


def _ctest_listing_flag(argv):
    return "-N" in argv


def _ctest_has_j1(argv):
    for i, a in enumerate(argv):
        if a == "-j" and i + 1 < len(argv):
            return argv[i + 1] == "1"
    return False


def _expected_release_regex(platform, run_id):
    b02 = "iocp" if platform == "win" else "epoll"
    if run_id in ("release", "release-listing"):
        return r"^mmsg[.](T03|Q05)$"
    if run_id in ("release-fx01", "release-fx01-listing"):
        return (r"^mmsg[.](G14|G14[.]reject_header_only_src|"
                r"X04[.]reject_missing_src|X04[.]reject_duplicate_src|"
                r"B02[.]compile_fail_disable_" + b02 + r")$")
    if run_id in ("release-fixed", "release-fixed-listing"):
        return r"^mmsg[.](D08|D10|C07)$"
    return None


def _release_subset_names(platform, run_id):
    b02 = "mmsg.B02.compile_fail_disable_" + (
        "iocp" if platform == "win" else "epoll")
    if run_id in ("release", "release-listing"):
        return ["mmsg.T03", "mmsg.Q05"]
    if run_id in ("release-fx01", "release-fx01-listing"):
        return ["mmsg.G14", b02, "mmsg.G14.reject_header_only_src",
                "mmsg.X04.reject_missing_src", "mmsg.X04.reject_duplicate_src"]
    if run_id in ("release-fixed", "release-fixed-listing"):
        return ["mmsg.D08", "mmsg.D10", "mmsg.C07"]
    return []


def validate_selection(run, kind, platform, config, build_root, listing=None):
    """Validate CTest/command arguments for one run.

    build_root is the normalized absolute build directory derived from the
    matching configure run. listing is the parsed (num, name) list for
    listing runs. Raises EvidenceError(misplaced) on any mismatch."""
    key = "%s/%s" % (config, run.run_id)
    argv = list(run.argv)
    if kind == "command":
        if run.run_id == "configure":
            if not _is_cmake(argv):
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "cmake configure", argv[0] if argv else "",
                                    "wrong program", "misplaced")
            b = _opt_value(argv, "-B")
            if b is None or norm_path(b, platform, run.cwd) != build_root:
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "configure -B " + build_root, str(b),
                                    "configure build dir mismatch", "misplaced")
            if _opt_value(argv, "-G") is None:
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "-G", "missing", "configure generator missing",
                                    "misplaced")
            defs = _cmake_defines(argv)
            if defs.get("BUILD_TESTING") != "ON":
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "BUILD_TESTING=ON",
                                    defs.get("BUILD_TESTING"), "config mismatch",
                                    "misplaced")
            return
        if run.run_id == "build":
            if not _is_cmake(argv) or "--build" not in argv:
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "cmake --build", str(argv),
                                    "wrong build command", "misplaced")
            bi = argv.index("--build")
            b = argv[bi + 1] if bi + 1 < len(argv) else None
            if b is None or norm_path(b, platform, run.cwd) != build_root:
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "build dir " + build_root, str(b),
                                    "build dir mismatch", "misplaced")
            if platform == "win":
                c = _opt_value(argv, "--config")
                if c != config:
                    raise EvidenceError("validate_selection", key, run.cmd_path,
                                        "", config, str(c),
                                        "build config mismatch", "misplaced")
            if "--verbose" not in argv:
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "--verbose", "missing",
                                    "first build must be verbose", "misplaced")
            return
        if run.run_id in ("probe-compile", "probe-run"):
            joined = " ".join(argv)
            if "probe" not in joined:
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "probe command", joined[:120],
                                    "probe argv mismatch", "misplaced")
            return
        if run.run_id in ("elf-header-only", "elf-separate"):
            if not any(os.path.basename(a) == "readelf" for a in argv):
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    "readelf", " ".join(argv)[:160],
                                    "elf command mismatch", "misplaced")
            want = "consumer_header_only" if run.run_id == "elf-header-only" \
                else "consumer_separate"
            if not any(a.replace("\\", "/").endswith("/" + want) for a in argv):
                raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                    want, " ".join(argv),
                                    "elf artifact path mismatch", "misplaced")
            return
        raise EvidenceError("validate_selection", key, run.cmd_path, "",
                            "known command run", run.run_id,
                            "unexpected command run id", "unexpected")
    if kind == "consumer":
        if not _is_cmake(argv):
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "cmake -P", argv[0] if argv else "",
                                "wrong consumer program", "misplaced")
        if "-P" not in argv:
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "-P script", "missing", "consumer -P missing",
                                "misplaced")
        pi = argv.index("-P")
        if pi + 1 >= len(argv) or not argv[pi + 1].replace(
                "\\", "/").endswith("tests/consumer/verify_matrix.cmake"):
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "tests/consumer/verify_matrix.cmake",
                                argv[pi + 1] if pi + 1 < len(argv) else "",
                                "consumer script mismatch", "misplaced")
        defs = _cmake_defines(argv[:pi])
        if defs.get("CONFIG") != config:
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "-DCONFIG=%s before -P" % config,
                                str(argv[:pi]), "consumer -DCONFIG mismatch",
                                "misplaced")
        if not defs.get("GENERATOR"):
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "-DGENERATOR", str(argv[:pi]),
                                "consumer -DGENERATOR missing", "misplaced")
        if not defs.get("BASE_DIR"):
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "-DBASE_DIR", str(argv[:pi]),
                                "consumer -DBASE_DIR missing", "misplaced")
        if platform == "win" and defs.get("GENERATOR_PLATFORM") != "x64":
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "-DGENERATOR_PLATFORM=x64",
                                defs.get("GENERATOR_PLATFORM"),
                                "consumer platform mismatch", "misplaced")
        return
    # CTest runs
    if not _is_ctest(argv):
        raise EvidenceError("validate_selection", key, run.cmd_path, "",
                            "ctest", argv[0] if argv else "",
                            "wrong ctest program", "misplaced")
    td = _ctest_test_dir(argv)
    if td is None or norm_path(td, platform, run.cwd) != build_root:
        raise EvidenceError("validate_selection", key, run.cmd_path, "",
                            "ctest --test-dir " + build_root, str(td),
                            "ctest build dir mismatch", "misplaced")
    c = _ctest_config(argv)
    if c != config:
        raise EvidenceError("validate_selection", key, run.cmd_path, "",
                            config, str(c), "ctest -C config mismatch",
                            "misplaced")
    if kind == "ctest-list":
        if not _ctest_listing_flag(argv):
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "-N", "missing", "listing -N missing",
                                "misplaced")
        flt = _ctest_filter(argv)
        if config == "Debug":
            if flt is not None:
                raise EvidenceError("validate_selection", key, run.cmd_path,
                                    "", "no -R filter", flt,
                                    "Debug listing must be unfiltered",
                                    "misplaced")
            want = _test_list(platform)
        else:
            want = _release_subset_names(platform, run.run_id)
            exp = _expected_release_regex(platform, run.run_id)
            if flt != exp:
                raise EvidenceError("validate_selection", key, run.cmd_path,
                                    "", exp, str(flt),
                                    "release listing filter mismatch",
                                    "misplaced")
        if listing is not None:
            got = [n for _, n in listing]
            if sorted(got) != sorted(want) or len(got) != len(want):
                raise EvidenceError("validate_selection", key, run.log_path, "",
                                    want, got,
                                    "listing names mismatch", "misplaced")
        return
    # verbose CTest runs (full / pressure / release)
    if not _ctest_has_j1(argv):
        raise EvidenceError("validate_selection", key, run.cmd_path, "",
                            "-j 1", str(argv), "serial -j 1 required",
                            "misplaced")
    if "-V" not in argv or "--no-tests=error" not in argv:
        raise EvidenceError("validate_selection", key, run.cmd_path, "",
                            "-V --no-tests=error", str(argv),
                            "verbose no-tests flags missing", "misplaced")
    flt = _ctest_filter(argv)
    if kind == "ctest-full":
        if config != "Debug" or flt is not None:
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "Debug full without -R", str(flt),
                                "full run filter mismatch", "misplaced")
        return
    if kind == "ctest-pressure":
        if config != "Debug":
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "Debug", config,
                                "pressure run config mismatch", "misplaced")
        exp = r"^mmsg[.]Q06$" if "Q06" in run.run_id else r"^mmsg[.]Q08$"
        if flt != exp:
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                exp, str(flt),
                                "pressure filter mismatch", "misplaced")
        return
    if kind == "ctest-release":
        if config != "Release":
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                "Release", config,
                                "release run config mismatch", "misplaced")
        exp = _expected_release_regex(platform, run.run_id)
        if flt != exp:
            raise EvidenceError("validate_selection", key, run.cmd_path, "",
                                str(exp), str(flt),
                                "release filter mismatch", "misplaced")
        return
    raise EvidenceError("validate_selection", key, run.cmd_path, "",
                        "known run kind", kind, "unexpected run kind",
                        "unexpected")


def parse_blocks(run):
    lines = read_lines(run.log_path, run.encoding)
    blocks = []
    seen_nums = set()
    seen_names = set()
    i = 0
    n = len(lines)
    while i < n:
        m = re.match(r"^\s*Start\s+(\d+):\s+(\S.*?)\s*$", lines[i])
        if not m:
            i += 1
            continue
        num = int(m.group(1))
        name = m.group(2)
        start_line = i + 1
        if num in seen_nums or name in seen_names:
            raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                start_line, "unique block", "%d %s" % (num, name),
                                "duplicate block num/name", "duplicate")
        seen_nums.add(num)
        seen_names.add(name)
        i += 1
        command = None
        command_line = None
        content = []
        end_line = None
        status = None
        while i < n:
            l = lines[i]
            if re.match(r"^\s*Start\s+\d+:", l):
                raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                    i + 1, "block end for %s" % name,
                                    "new Start before end",
                                    "unclosed/overlap block", "misplaced")
            em = re.match(r"^\s*\d+/\d+ Test\s+#(\d+):\s+(\S+)\s+\.+\s+(\S+)", l)
            if em:
                if int(em.group(1)) != num or em.group(2) != name:
                    raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                        i + 1, "%d %s" % (num, name),
                                        "%s %s" % (em.group(1), em.group(2)),
                                        "mismatched block end", "misplaced")
                end_line = i + 1
                status = em.group(3)
                break
            if l.strip() == "":
                i += 1
                continue
            pm = re.match(r"^(\d+): (.*)$", l)
            if not pm:
                raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                    i + 1, "prefix %d: " % num, l[:80],
                                    "wrong prefix in block", "misplaced")
            if int(pm.group(1)) != num:
                raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                    i + 1, "prefix %d: " % num,
                                    "prefix %s:" % pm.group(1),
                                    "wrong prefix in block", "misplaced")
            text = pm.group(2)
            if text.startswith("Test command:"):
                command = text[len("Test command:"):].strip()
                command_line = i + 1
            elif (text.startswith("Working Directory:") or
                  text.startswith("Test timeout computed to be:")):
                pass
            else:
                content.append((i + 1, text))
            i += 1
        if end_line is None:
            raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                start_line, "block end for %s" % name, "EOF",
                                "unclosed block", "missing")
        if status != "Passed":
            raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                end_line, "Passed", status, "block not passed",
                                "wrong_value")
        if command is None:
            raise EvidenceError("parse_blocks", run.run_id, run.log_path,
                                start_line, "Test command line", "missing",
                                "missing command", "missing")
        blocks.append(Block(run=run, num=num, name=name, start_line=start_line,
                            end_line=end_line, command=command,
                            command_line=command_line, status=status,
                            content=content))
        i += 1
    if not blocks:
        raise EvidenceError("parse_blocks", run.run_id, run.log_path, "",
                            "non-empty blocks", "empty", "no blocks found",
                            "missing")
    return blocks


def blocks_by_name(run):
    out = {}
    for b in parse_blocks(run):
        out[b.name] = b
    return out


def _expected_target(name, platform):
    """Map a registered CTest name to (exe basename, [args])."""
    if name == "mmsg.descriptors.asio_loopback":
        return ("mmsg_descriptor_smoke", [])
    if name == "mmsg.G14":
        return ("mmsg_separate_smoke", [])
    if name == "mmsg.G13.versioned":
        return ("mmsg_algorithms_versioned", ["G13"])
    short = name[len("mmsg."):] if name.startswith("mmsg.") else name
    if short.startswith("B0"):
        return ("mmsg_socket_bridge", [short])
    if short.startswith("D"):
        return ("mmsg_batch_layout", [short])
    if short.startswith("S"):
        return ("mmsg_sync_ops", [short])
    if short.startswith("V"):
        return ("mmsg_socket_view", [short])
    if short.startswith("A"):
        return ("mmsg_op_lifetime", [short])
    if short.startswith("U"):
        return ("mmsg_async_view", [short])
    if short.startswith("J"):
        return ("mmsg_udp_loopback", [short])
    if short.startswith("C"):
        if short in ("C09",):
            return ("mmsg_allocation_probe", [short])
        return ("mmsg_connected", [short])
    if short.startswith("FM0") and short != "FM05":
        return ("mmsg_allocation_probe", [short])
    if short.startswith("T"):
        return ("mmsg_tokens", [short])
    if short.startswith("G"):
        return ("mmsg_algorithms", [short])
    if short.startswith("Q") or short == "FM05":
        return ("mmsg_composed_loopback", [short])
    if short.startswith("W"):
        return ("mmsg_winsock_batch", [short])
    if short.startswith("I"):
        return ("mmsg_iocp_ops", [short])
    if short.startswith("P"):
        return ("mmsg_posix_batch", [short])
    if short.startswith("R"):
        return ("mmsg_reactive_ops", [short])
    raise EvidenceError("_expected_target", name, "", "", "known test", name,
                        "unmapped test name", "unexpected")


def validate_block_command(block, platform, config, build_root):
    """Validate one block's Test command against tests/CMakeLists.txt
    registration, the build root and the configuration."""
    name = block.name
    run_cwd = block.run.cwd if block.run is not None else None
    blk_src = block.run.log_path if block.run is not None else ""
    tokens = split_command(block.command)
    if not tokens:
        raise EvidenceError("validate_block_command", name, blk_src,
                            block.command_line, "command", "",
                            "empty command", "misplaced")
    exe = tokens[0]
    exe_base = os.path.basename(exe.replace("\\", "/")).lower()
    # Script-based tests: G14 negative, X04, B02 compile-fail
    if name in ("mmsg.G14.reject_header_only_src",
                "mmsg.X04.reject_missing_src",
                "mmsg.X04.reject_duplicate_src") or \
            name.startswith("mmsg.B02.compile_fail_disable_"):
        if exe_base not in ("cmake", "cmake.exe"):
            raise EvidenceError("validate_block_command", name,
                                blk_src, block.command_line,
                                "cmake script", block.command,
                                "wrong program", "misplaced")
        if "-P" not in tokens:
            raise EvidenceError("validate_block_command", name,
                                blk_src, block.command_line,
                                "-P script", block.command,
                                "missing -P script", "misplaced")
        pi = tokens.index("-P")
        script = tokens[pi + 1] if pi + 1 < len(tokens) else ""
        script_n = norm_path(script, platform, run_cwd)
        defs = _cmake_defines(tokens[:pi])
        if name.startswith("mmsg.B02.compile_fail_disable_"):
            want_def = "ASIO_DISABLE_IOCP" if name.endswith("_iocp") \
                else "ASIO_DISABLE_EPOLL"
            exp_script = norm_path(
                build_root.replace("\\", "/") + "/tests/" + name + "/run.cmake"
                if platform == "linux" else
                build_root + "\\tests\\" + name + "\\run.cmake",
                platform, run_cwd)
            if script_n != exp_script:
                raise EvidenceError("validate_block_command", name,
                                    blk_src, block.command_line,
                                    exp_script, script_n,
                                    "script path mismatch", "misplaced")
            if defs.get("MMSG_FAIL_DEFINE") != want_def or \
                    defs.get("FAIL_DEFINE") != want_def:
                raise EvidenceError("validate_block_command", name,
                                    blk_src, block.command_line,
                                    want_def, str(defs),
                                    "compile-fail define mismatch",
                                    "misplaced")
            return
        kind = {"mmsg.G14.reject_header_only_src": "header_only_src",
                "mmsg.X04.reject_missing_src": "missing_src",
                "mmsg.X04.reject_duplicate_src": "duplicate_src"}[name]
        if platform == "win":
            exp_script = norm_path(
                build_root + "\\tests\\compile_fail_jobs\\run_" + kind + ".cmake",
                platform, run_cwd)
            exp_build = norm_path(
                build_root + "\\tests\\compile_fail_jobs\\" + kind + "\\build",
                platform, run_cwd)
        else:
            exp_script = norm_path(
                build_root + "/tests/compile_fail_jobs/run_" + kind + ".cmake",
                platform, run_cwd)
            exp_build = norm_path(
                build_root + "/tests/compile_fail_jobs/" + kind + "/build",
                platform, run_cwd)
        if script_n != exp_script:
            raise EvidenceError("validate_block_command", name,
                                blk_src, block.command_line,
                                exp_script, script_n,
                                "script path mismatch", "misplaced")
        if defs.get("MMSG_FAIL_KIND") != kind:
            raise EvidenceError("validate_block_command", name,
                                blk_src, block.command_line, kind,
                                defs.get("MMSG_FAIL_KIND"),
                                "MMSG_FAIL_KIND mismatch", "misplaced")
        if "BUILD_DIR" not in defs or \
                norm_path(defs["BUILD_DIR"], platform, run_cwd) != exp_build:
            raise EvidenceError("validate_block_command", name,
                                blk_src, block.command_line,
                                exp_build, defs.get("BUILD_DIR"),
                                "BUILD_DIR mismatch", "misplaced")
        if defs.get("CONFIG") != config:
            raise EvidenceError("validate_block_command", name,
                                blk_src, block.command_line,
                                config, defs.get("CONFIG"),
                                "CONFIG mismatch", "misplaced")
        return
    # Regular executable test
    want_exe, want_args = _expected_target(name, platform)
    if platform == "win":
        exp_exe = norm_path(
            build_root + "\\tests\\" + config + "\\" + want_exe + ".exe",
            platform, run_cwd)
    else:
        exp_exe = norm_path(build_root + "/tests/" + want_exe, platform,
                            run_cwd)
    got_exe = norm_path(exe, platform, run_cwd)
    if got_exe != exp_exe:
        raise EvidenceError("validate_block_command", name,
                            blk_src, block.command_line, exp_exe,
                            got_exe, "program mismatch", "misplaced")
    if tokens[1:] != want_args:
        raise EvidenceError("validate_block_command", name,
                            blk_src, block.command_line,
                            str(want_args), str(tokens[1:]),
                            "test argument mismatch", "misplaced")



X04_SAMPLES = [
    ('missing', 'm_app_param', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl app::send(class asio::io_context &)" (?send@app@@YAXAEAVio_context@asio@@@Z) referenced in function "int __cdecl app::run(void)" (?run@app@@YAHXZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('duplicate', 'm_app_param', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl app::send(class asio::io_context &)" (?send@app@@YAXAEAVio_context@asio@@@Z) referenced in function "int __cdecl app::run(void)" (?run@app@@YAHXZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('missing', 'm_app_return', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "class asio::error_category const & __cdecl app::category(void)" (?category@app@@YAAEBVerror_category@std@@XZ) referenced in function "int __cdecl app::run(void)" (?run@app@@YAHXZ)'),
    ('duplicate', 'm_app_return', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "class asio::error_category const & __cdecl app::category(void)" (?category@app@@YAAEBVerror_category@std@@XZ) referenced in function "int __cdecl app::run(void)" (?run@app@@YAHXZ)'),
    ('missing', 'm_wsacleanup', '', '', '', 'main.obj : error LNK2019: unresolved external symbol __imp_WSACleanup referenced in function "void __cdecl asio::detail::cleanup(void)" (?cleanup@detail@asio@@YAXXZ)'),
    ('duplicate', 'm_wsacleanup', '', '', '', 'main.obj : error LNK2019: unresolved external symbol __imp_WSACleanup referenced in function "void __cdecl asio::detail::cleanup(void)" (?cleanup@detail@asio@@YAXXZ)'),
    ('missing', 'm_wsacleanup_localized', '', '', '', 'main.obj : error LNK2019: 无法解析的外部符号 __imp_WSACleanup，函数 "void __cdecl asio::detail::cleanup(void)" (?cleanup@detail@asio@@YAXXZ) 中引用了该符号'),
    ('duplicate', 'm_wsacleanup_localized', '', '', '', 'main.obj : error LNK2019: 无法解析的外部符号 __imp_WSACleanup，函数 "void __cdecl asio::detail::cleanup(void)" (?cleanup@detail@asio@@YAXXZ) 中引用了该符号'),
    ('missing', 'm_path_only', '', '', '', 'E:\\work\\mmsg\\build\\foo.obj : error LNK2019: unresolved external symbol __imp_foo referenced in function "void __cdecl asio::detail::cleanup(void)" (?cleanup@detail@asio@@YAXXZ)'),
    ('duplicate', 'm_path_only', '', '', '', 'E:\\work\\mmsg\\build\\foo.obj : error LNK2019: unresolved external symbol __imp_foo referenced in function "void __cdecl asio::detail::cleanup(void)" (?cleanup@detail@asio@@YAXXZ)'),
    ('missing', 'm_summary', '', '', '', 'LINK : fatal error LNK1120: 1 unresolved externals'),
    ('duplicate', 'm_summary', '', '', '', 'LINK : fatal error LNK1120: 1 unresolved externals'),
    ('missing', 'm_syntax', '', '', '', "main.cpp(10): error C2143: syntax error: missing ';' before '}'"),
    ('duplicate', 'm_syntax', '', '', '', "main.cpp(10): error C2143: syntax error: missing ';' before '}'"),
    ('missing', 'm_non_asio_dup', '', '', '', 'a.obj : error LNK2005: "int __cdecl foo(void)" (?foo@@YAHXZ) already defined in b.obj'),
    ('duplicate', 'm_non_asio_dup', '', '', '', 'a.obj : error LNK2005: "int __cdecl foo(void)" (?foo@@YAHXZ) already defined in b.obj'),
    ('missing', 'm_app_dup', '', '', '', 'a.obj : error LNK2005: "void __cdecl app::send(class asio::io_context &)" (?send@app@@YAXAEAVio_context@asio@@@Z) already defined in b.obj'),
    ('duplicate', 'm_app_dup', '', '', '', 'a.obj : error LNK2005: "void __cdecl app::send(class asio::io_context &)" (?send@app@@YAXAEAVio_context@asio@@@Z) already defined in b.obj'),
    ('missing', 'g_app_param', '', '', '', "main.cpp:(.text+0x10): undefined reference to `app::send(asio::io_context&)'"),
    ('duplicate', 'g_app_param', '', '', '', "main.cpp:(.text+0x10): undefined reference to `app::send(asio::io_context&)'"),
    ('missing', 'g_app_return', '', '', '', "main.cpp:(.text+0x10): undefined reference to `app::category()'"),
    ('duplicate', 'g_app_return', '', '', '', "main.cpp:(.text+0x10): undefined reference to `app::category()'"),
    ('missing', 'g_wsacleanup', '', '', '', "main.cpp:(.text+0x10): undefined reference to `__imp_WSACleanup'"),
    ('duplicate', 'g_wsacleanup', '', '', '', "main.cpp:(.text+0x10): undefined reference to `__imp_WSACleanup'"),
    ('missing', 'g_path_only', '', '', '', "/home/mmsg/build/foo.o: in function `bar': foo.cpp:(.text+0x1): undefined reference to `baz'"),
    ('duplicate', 'g_path_only', '', '', '', "/home/mmsg/build/foo.o: in function `bar': foo.cpp:(.text+0x1): undefined reference to `baz'"),
    ('missing', 'g_summary', '', '', '', 'collect2: error: ld returned 1 exit status'),
    ('duplicate', 'g_summary', '', '', '', 'collect2: error: ld returned 1 exit status'),
    ('missing', 'g_syntax', '', '', '', "main.cpp:10:5: error: expected ';' before '}' token"),
    ('duplicate', 'g_syntax', '', '', '', "main.cpp:10:5: error: expected ';' before '}' token"),
    ('missing', 'g_non_asio_dup', '', '', '', "b.o:(.bss+0x0): multiple definition of `foo'"),
    ('duplicate', 'g_non_asio_dup', '', '', '', "b.o:(.bss+0x0): multiple definition of `foo'"),
    ('missing', 'g_app_dup', '', '', '', "b.o:(.text+0x10): multiple definition of `app::send(asio::io_context&)'"),
    ('duplicate', 'g_app_dup', '', '', '', "b.o:(.text+0x10): multiple definition of `app::send(asio::io_context&)'"),
    ('missing', 'swap-msvc-dup', '', '', '', 'duplicate_src.obj : error LNK2005: "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('duplicate', 'swap-msvc-missing', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('missing', 'swap-gnu-dup', '', '', '', "duplicate_src.o:(.text+0x20): multiple definition of `asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'"),
    ('duplicate', 'swap-gnu-missing', '', '', '', "main.cpp:(.text+0x10): undefined reference to `asio::error::get_netdb_category()'"),
    ('missing', 'real-msvc-missing', 'asio::system_category', 'class std::error_category const & __cdecl asio::system_category(void)', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('duplicate', 'real-msvc-dup', 'asio::ip::operator==', 'bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)', 'duplicate_src.obj : error LNK2005: "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]', 'duplicate_src.obj : error LNK2005: "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('missing', 'real-gnu-missing', 'asio::error::get_netdb_category', 'asio::error::get_netdb_category()', "main.cpp:(.text+0x10): undefined reference to `asio::error::get_netdb_category()'", "main.cpp:(.text+0x10): undefined reference to `asio::error::get_netdb_category()'"),
    ('duplicate', 'real-gnu-dup', 'asio::any_completion_executor::any_completion_executor', 'asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)', "duplicate_src.o:(.text+0x20): multiple definition of `asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'", "duplicate_src.o:(.text+0x20): multiple definition of `asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'"),
    ('missing', 'mixed-msvc', 'asio::system_category', 'class std::error_category const & __cdecl asio::system_category(void)', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "void __cdecl asio::error::get_system_category(void)"', 'a.obj : error LNK2019: unresolved external symbol "void __cdecl app::send(class asio::io_context &)" (?send@app@@YAXAEAVio_context@asio@@@Z) referenced in function "int __cdecl app::run(void)"\nmain.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "void __cdecl asio::error::get_system_category(void)"'),
    ('missing', 'mixed-gnu', 'asio::error::get_netdb_category', 'asio::error::get_netdb_category()', "main.cpp:(.text+0x20): undefined reference to `asio::error::get_netdb_category()'", "main.cpp:(.text+0x10): undefined reference to `app::send(asio::io_context&)'\nmain.cpp:(.text+0x20): undefined reference to `asio::error::get_netdb_category()'"),
    ('missing', 'g-template-missing', '', '', '', "main.cpp:(.text+0x10): undefined reference to `void app::send<int, asio::io_context>()'"),
    ('duplicate', 'g-template-dup', '', '', '', "b.o:(.text+0x10): multiple definition of `void app::send<int, asio::io_context>()'"),
    ('missing', 'm-template-missing', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl app::send<int, class asio::io_context>(void)" (?send@?$send@app@@YAXH@Z) referenced in function "int __cdecl app::run(void)" (?run@app@@YAHXZ)'),
    ('duplicate', 'm-template-dup', '', '', '', 'a.obj : error LNK2005: "void __cdecl app::send<int, class asio::io_context>(void)" (?send@?$send@app@@YAXH@Z) already defined in b.obj'),
    ('missing', 'lld-return-missing', '', '', '', 'ld.lld: error: undefined symbol: asio::io_context& app::context()'),
    ('duplicate', 'lld-return-dup', '', '', '', 'ld.lld: error: duplicate symbol: asio::io_context& app::context()'),
    ('missing', 'mixed-g-template-missing', 'asio::error::get_netdb_category', 'asio::error::get_netdb_category()', "main.cpp:(.text+0x10): undefined reference to `asio::error::get_netdb_category()'", "main.cpp:(.text+0x10): undefined reference to `void app::send<int, asio::io_context>()'\nmain.cpp:(.text+0x10): undefined reference to `asio::error::get_netdb_category()'"),
    ('duplicate', 'mixed-g-template-dup', 'asio::any_completion_executor::any_completion_executor', 'asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)', "duplicate_src.o:(.text+0x20): multiple definition of `asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'", "b.o:(.text+0x10): multiple definition of `void app::send<int, asio::io_context>()'\nduplicate_src.o:(.text+0x20): multiple definition of `asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'"),
    ('missing', 'mixed-m-template-missing', 'asio::system_category', 'class std::error_category const & __cdecl asio::system_category(void)', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl app::send<int, class asio::io_context>(void)" (?send@?$send@app@@YAXH@Z) referenced in function "int __cdecl app::run(void)" (?run@app@@YAHXZ)\nmain.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('duplicate', 'mixed-m-template-dup', 'asio::ip::operator==', 'bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)', 'duplicate_src.obj : error LNK2005: "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]', 'a.obj : error LNK2005: "void __cdecl app::send<int, class asio::io_context>(void)" (?send@?$send@app@@YAXH@Z) already defined in b.obj\nduplicate_src.obj : error LNK2005: "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('missing', 'mixed-lld-return-missing', 'asio::error::get_netdb_category', 'asio::error::get_netdb_category()', 'ld.lld: error: undefined symbol: asio::error::get_netdb_category()', 'ld.lld: error: undefined symbol: asio::io_context& app::context()\nld.lld: error: undefined symbol: asio::error::get_netdb_category()'),
    ('duplicate', 'mixed-lld-return-dup', 'asio::any_completion_executor::any_completion_executor', 'asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)', 'ld.lld: error: duplicate symbol: asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)', 'ld.lld: error: duplicate symbol: asio::io_context& app::context()\nld.lld: error: duplicate symbol: asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'),
    ('missing', 'lld-real-missing', 'asio::error::get_netdb_category', 'asio::error::get_netdb_category()', 'ld.lld: error: undefined symbol: asio::error::get_netdb_category()', 'ld.lld: error: undefined symbol: asio::error::get_netdb_category()'),
    ('duplicate', 'lld-real-dup', 'asio::any_completion_executor::any_completion_executor', 'asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)', 'ld.lld: error: duplicate symbol: asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)', 'ld.lld: error: duplicate symbol: asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'),
    ('missing', 'g_name_before', '', '', '', "main.cpp:(.text+0x10): undefined reference to `my_asio::send()'"),
    ('duplicate', 'g_name_before', '', '', '', "main.cpp:(.text+0x10): undefined reference to `my_asio::send()'"),
    ('missing', 'g_name_after', '', '', '', "main.cpp:(.text+0x10): undefined reference to `asio_extra::send()'"),
    ('duplicate', 'g_name_after', '', '', '', "main.cpp:(.text+0x10): undefined reference to `asio_extra::send()'"),
    ('missing', 'm_name_before', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl my_asio::send(void)" (?send@my_asio@@YAXXZ) referenced in function "int __cdecl app::run(void)"'),
    ('duplicate', 'm_name_before', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl my_asio::send(void)" (?send@my_asio@@YAXXZ) referenced in function "int __cdecl app::run(void)"'),
    ('missing', 'm_name_after', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl asio_extra::send(void)" (?send@asio_extra@@YAXXZ) referenced in function "int __cdecl app::run(void)"'),
    ('duplicate', 'm_name_after', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "void __cdecl asio_extra::send(void)" (?send@asio_extra@@YAXXZ) referenced in function "int __cdecl app::run(void)"'),
    ('missing', 'lld_param_only', '', '', '', 'ld.lld: error: undefined symbol: void app::send(asio::io_context&)'),
    ('duplicate', 'lld_param_only', '', '', '', 'ld.lld: error: undefined symbol: void app::send(asio::io_context&)'),
    ('missing', 'g_referrer_asio', '', '', '', "/home/mmsg/build/foo.o: in function `app::send(asio::io_context&)': foo.cpp:(.text+0x1): undefined reference to `baz'"),
    ('duplicate', 'g_referrer_asio', '', '', '', "/home/mmsg/build/foo.o: in function `app::send(asio::io_context&)': foo.cpp:(.text+0x1): undefined reference to `baz'"),
    ('missing', 'path-2019-on-2005', '', '', '', 'duplicate_src.obj : error LNK2005: "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)" (?win_tss_ptr_create@detail@asio@@YAKXZ) already defined in src.obj [E:\\LNK2019\\x.vcxproj]'),
    ('duplicate', 'path-2005-on-2019', '', '', '', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\LNK2005\\x.vcxproj]'),
    ('missing', 'path-2019-on-2099', '', '', '', 'main.obj : error LNK2099: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "int __cdecl app::run(void)" [E:\\LNK2019\\x.vcxproj]'),
    ('missing', 'path-only-no-code', '', '', '', "LNK2019.obj : error C2143: syntax error: missing ';' before '}'"),
    ('missing', 'zh-system-referrer', '', '', '', 'main.obj : error LNK2019: 无法解析的外部符号 __imp_WSACleanup，函数 "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) 中引用了该符号'),
    ('missing', 'zh-2019', 'asio::system_category', 'class std::error_category const & __cdecl asio::system_category(void)', 'main.obj : error LNK2019: 无法解析的外部符号 "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) 中引用了该符号', 'main.obj : error LNK2019: 无法解析的外部符号 "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) 中引用了该符号'),
    ('missing', 'zh-2001', 'asio::system_category', 'class std::error_category const & __cdecl asio::system_category(void)', 'mmsg_instantiations.obj : error LNK2001: 无法解析的外部符号 "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ)', 'mmsg_instantiations.obj : error LNK2001: 无法解析的外部符号 "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ)'),
    ('duplicate', 'zh-2005', 'asio::detail::win_tss_ptr_create', 'unsigned long __cdecl asio::detail::win_tss_ptr_create(void)', 'duplicate_src.obj : error LNK2005: "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)" (?win_tss_ptr_create@detail@asio@@YAKXZ) 已经在 src.obj 中定义', 'duplicate_src.obj : error LNK2005: "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)" (?win_tss_ptr_create@detail@asio@@YAKXZ) 已经在 src.obj 中定义'),
    ('missing', 'mixed-wrong-code', 'asio::system_category', 'class std::error_category const & __cdecl asio::system_category(void)', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]', 'duplicate_src.obj : error LNK2005: "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)" (?win_tss_ptr_create@detail@asio@@YAKXZ) already defined in src.obj [E:\\LNK2019\\x.vcxproj]\nmain.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
    ('duplicate', 'mixed-wrong-code', 'asio::ip::operator==', 'bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)', 'duplicate_src.obj : error LNK2005: "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]', 'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function "class std::error_category const & __cdecl asio::error::get_system_category(void)" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\LNK2005\\x.vcxproj]\nduplicate_src.obj : error LNK2005: "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\Code\\mmsg_on_asio\\build\\x.vcxproj]'),
]

WIN_TESTS = [
    'mmsg.descriptors.asio_loopback',
    'mmsg.B01',
    'mmsg.B02',
    'mmsg.B03',
    'mmsg.B04',
    'mmsg.D01',
    'mmsg.D02',
    'mmsg.D03',
    'mmsg.D04',
    'mmsg.D05',
    'mmsg.D06',
    'mmsg.D07',
    'mmsg.D08',
    'mmsg.D09',
    'mmsg.D10',
    'mmsg.S01',
    'mmsg.S02',
    'mmsg.S03',
    'mmsg.V01',
    'mmsg.V02',
    'mmsg.V03',
    'mmsg.V04',
    'mmsg.V05',
    'mmsg.V06',
    'mmsg.V07',
    'mmsg.A01',
    'mmsg.A02',
    'mmsg.A03',
    'mmsg.A04',
    'mmsg.U01',
    'mmsg.U02',
    'mmsg.U03',
    'mmsg.U04',
    'mmsg.J01',
    'mmsg.J02',
    'mmsg.J03',
    'mmsg.J04',
    'mmsg.J05',
    'mmsg.J06',
    'mmsg.J07',
    'mmsg.J08',
    'mmsg.J09',
    'mmsg.C01',
    'mmsg.C02',
    'mmsg.C03',
    'mmsg.C04',
    'mmsg.C05',
    'mmsg.C06',
    'mmsg.C07',
    'mmsg.C08',
    'mmsg.C09',
    'mmsg.FM01',
    'mmsg.FM02',
    'mmsg.FM03',
    'mmsg.T01',
    'mmsg.T02',
    'mmsg.T03',
    'mmsg.T04',
    'mmsg.T05',
    'mmsg.T06',
    'mmsg.T07',
    'mmsg.T08',
    'mmsg.T09',
    'mmsg.T10',
    'mmsg.T11',
    'mmsg.G01',
    'mmsg.G02',
    'mmsg.G03',
    'mmsg.G04',
    'mmsg.G05',
    'mmsg.G06',
    'mmsg.G07',
    'mmsg.G08',
    'mmsg.G09',
    'mmsg.G10',
    'mmsg.G11',
    'mmsg.G12',
    'mmsg.G13',
    'mmsg.G13.versioned',
    'mmsg.FM05',
    'mmsg.G14',
    'mmsg.Q01',
    'mmsg.Q02',
    'mmsg.Q03',
    'mmsg.Q04',
    'mmsg.Q05',
    'mmsg.Q06',
    'mmsg.Q07',
    'mmsg.Q08',
    'mmsg.W01',
    'mmsg.W02',
    'mmsg.W03',
    'mmsg.W04',
    'mmsg.I01',
    'mmsg.I02',
    'mmsg.I03',
    'mmsg.I04',
    'mmsg.I05',
    'mmsg.I06',
    'mmsg.I07',
    'mmsg.I08',
    'mmsg.I09',
    'mmsg.B02.compile_fail_disable_iocp',
    'mmsg.G14.reject_header_only_src',
    'mmsg.X04.reject_missing_src',
    'mmsg.X04.reject_duplicate_src',
]
LINUX_TESTS = [
    'mmsg.descriptors.asio_loopback',
    'mmsg.B01',
    'mmsg.B02',
    'mmsg.B03',
    'mmsg.B04',
    'mmsg.D01',
    'mmsg.D02',
    'mmsg.D03',
    'mmsg.D04',
    'mmsg.D05',
    'mmsg.D06',
    'mmsg.D07',
    'mmsg.D08',
    'mmsg.D09',
    'mmsg.D10',
    'mmsg.S01',
    'mmsg.S02',
    'mmsg.S03',
    'mmsg.V01',
    'mmsg.V02',
    'mmsg.V03',
    'mmsg.V04',
    'mmsg.V05',
    'mmsg.V06',
    'mmsg.V07',
    'mmsg.A01',
    'mmsg.A02',
    'mmsg.A03',
    'mmsg.A04',
    'mmsg.U01',
    'mmsg.U02',
    'mmsg.U03',
    'mmsg.U04',
    'mmsg.J01',
    'mmsg.J02',
    'mmsg.J03',
    'mmsg.J04',
    'mmsg.J05',
    'mmsg.J06',
    'mmsg.J07',
    'mmsg.J08',
    'mmsg.J09',
    'mmsg.C01',
    'mmsg.C02',
    'mmsg.C03',
    'mmsg.C04',
    'mmsg.C05',
    'mmsg.C06',
    'mmsg.C07',
    'mmsg.C08',
    'mmsg.C09',
    'mmsg.FM01',
    'mmsg.FM02',
    'mmsg.FM03',
    'mmsg.T01',
    'mmsg.T02',
    'mmsg.T03',
    'mmsg.T04',
    'mmsg.T05',
    'mmsg.T06',
    'mmsg.T07',
    'mmsg.T08',
    'mmsg.T09',
    'mmsg.T10',
    'mmsg.T11',
    'mmsg.G01',
    'mmsg.G02',
    'mmsg.G03',
    'mmsg.G04',
    'mmsg.G05',
    'mmsg.G06',
    'mmsg.G07',
    'mmsg.G08',
    'mmsg.G09',
    'mmsg.G10',
    'mmsg.G11',
    'mmsg.G12',
    'mmsg.G13',
    'mmsg.G13.versioned',
    'mmsg.FM05',
    'mmsg.G14',
    'mmsg.Q01',
    'mmsg.Q02',
    'mmsg.Q03',
    'mmsg.Q04',
    'mmsg.Q05',
    'mmsg.Q06',
    'mmsg.Q07',
    'mmsg.Q08',
    'mmsg.P01',
    'mmsg.P02',
    'mmsg.P03',
    'mmsg.P04',
    'mmsg.R01',
    'mmsg.R02',
    'mmsg.R03',
    'mmsg.R04',
    'mmsg.R05',
    'mmsg.R06',
    'mmsg.R07',
    'mmsg.R08',
    'mmsg.B02.compile_fail_disable_epoll',
    'mmsg.G14.reject_header_only_src',
    'mmsg.X04.reject_missing_src',
    'mmsg.X04.reject_duplicate_src',
]


# ---------------------------------------------------------------------------
# Key / Observation / Rule
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class Key:
    candidate_sha: str
    platform: str
    config: str
    run_id: str
    test: str
    subcase: str
    record_type: str


@dataclass
class Observation:
    key: Key
    source_file: str
    line_start: int
    line_end: int
    actual: str
    command_record: str
    rc: int
    expected: str
    verdict: str = "PASS"
    block_num: int = 0
    stage_file: str = ""
    stage_rc: Optional[int] = None
    stage_command: str = ""


def read_scalar(text, name, required=True):
    """Read an integer field `name=NNN` with full key/number boundaries.

    Unlike substring checks, `n=1500` never matches `expected_n=1500`; a
    missing key raises, a duplicated key raises, a non-integer raises."""
    pat = re.compile(r"(?<![A-Za-z0-9_])" + re.escape(name) + r"=(-?[0-9]+)(?![0-9A-Za-z_])")
    vals = pat.findall(text)
    if not vals:
        if not required:
            return None
        raise EvidenceError("read_scalar", name, "", "", name + "=<int>",
                            "missing", "field missing", "wrong_value")
    if len(vals) > 1:
        raise EvidenceError("read_scalar", name, "", "", "single " + name,
                            str(vals), "field duplicated", "duplicate")
    return int(vals[0])


def read_field_text(text, name):
    """Read `name=VALUE` where VALUE may be a parenthesised/bracketed token."""
    pat = re.compile(r"(?<![A-Za-z0-9_])" + re.escape(name) +
                     r"=((?:\([^)]*\))|(?:\[[^\]]*\])|[^\s,;]+)")
    vals = pat.findall(text)
    if not vals:
        raise EvidenceError("read_field_text", name, "", "", name + "=<value>",
                            "missing", "field missing", "wrong_value")
    if len(vals) > 1:
        raise EvidenceError("read_field_text", name, "", "", "single " + name,
                            str(vals), "field duplicated", "duplicate")
    return vals[0]


def _fields(text):
    """Extract key=value tokens (first occurrence) outside expected=(...) and
    expected_* prefixes."""
    out = {}
    t = re.sub(r"\bexpected\([^)]*\)", " ", text)
    t = re.sub(r"\bexpected_expected_[A-Za-z0-9_]+", " ", t)
    for m in re.finditer(r"(?<![A-Za-z0-9_])([A-Za-z_][A-Za-z0-9_]*)=([^\s,;)]+)", t):
        k, v = m.group(1), m.group(2)
        if k.startswith("expected"):
            continue
        if k not in out:
            out[k] = v
    return out


def _req(fields, **want):
    for k, v in want.items():
        if fields.get(k) != str(v):
            return False
    return True


# ---------------------------------------------------------------------------
# FE02: X04 per-process samples and real link stages
# ---------------------------------------------------------------------------

def _x04_table():
    """Independent expected sample table (kind, id, expected_entity,
    expected_symbol, expected_line, input). Never derived from the log."""
    return list(X04_SAMPLES)


def _x04_block_lines(block):
    recs = []
    cur = None
    for lineno, text in block.content:
        if text.startswith("-- FX01 selfcheck ["):
            if cur is not None:
                raise EvidenceError("read_x04_samples", block.name,
                                    block.run.log_path, cur[0],
                                    "record closed by result=", "truncated",
                                    "truncated sample before next sample",
                                    "wrong_value")
            cur = [lineno, lineno, [text]]
            if "result=" in text:
                recs.append((cur[0], cur[1], "\n".join(cur[2])))
                cur = None
            continue
        if cur is not None:
            cur[1] = lineno
            cur[2].append(text)
            if "result=match" in text or "result=MISMATCH" in text:
                recs.append((cur[0], cur[1], "\n".join(cur[2])))
                cur = None
            continue
        if "FX01 selfcheck summary:" in text:
            continue
    if cur is not None:
        raise EvidenceError("read_x04_samples", block.name, block.run.log_path,
                            cur[0], "record closed by result=", "truncated",
                            "unclosed sample at block end", "wrong_value")
    return recs


def _parse_x04_fields(text):
    m = re.match(r"^-- FX01 selfcheck \[([a-z]+):([^\]]+)\] (.*)$", text, re.S)
    if not m:
        raise EvidenceError("read_x04_samples", "", "", "", "header",
                            text[:60], "bad sample header", "bad_source")
    kind, sid, rest = m.group(1), m.group(2), m.group(3)
    fields = ["expected_entity", "expected_symbol", "expected_line",
              "actual_symbol", "entity", "line", "input", "result"]
    out = {"kind": kind, "id": sid}
    pos = 0
    for idx, f in enumerate(fields):
        key = f + "="
        p = rest.find(key, pos)
        if p == -1:
            raise EvidenceError("read_x04_samples", f"{kind}:{sid}", "",
                                "", key + "field", "missing")
        pos = p + len(key)
        if f == "result":
            out[f] = rest[pos:].strip()
            break
        nxt = None
        for nf in fields[idx + 1:]:
            q = rest.find("' " + nf + "=", pos)
            if q != -1 and (nxt is None or q < nxt):
                nxt = q
        if nxt is None:
            raise EvidenceError("read_x04_samples", f"{kind}:{sid}", "",
                                "", "closing quote", "missing",
                                "unterminated field")
        val = rest[pos:nxt]
        if not val.startswith("'"):
            raise EvidenceError("read_x04_samples", f"{kind}:{sid}", "",
                                "", "opening quote", val[:20],
                                "field not quoted")
        out[f] = val[1:]
        pos = nxt + 1
    return out


def x04_rules(config, test):
    """Independent rule list for one X04 CTest process: 80 selfcheck sample
    keys + 1 summary selfcheck key (the summary line is located by
    read_x04_samples and exposed as key `<test>/selfcheck.summary`)."""
    if test not in ("mmsg.X04.reject_missing_src", "mmsg.X04.reject_duplicate_src"):
        raise EvidenceError("x04_rules", test, "", "", "X04 test", test,
                            "not an X04 test", "unexpected")
    rules = []
    for kind, sid, ee, es, el, inp in _x04_table():
        rules.append((f"{kind}:{sid}", "selfcheck",
                      re.compile(r"^-- FX01 selfcheck \[" + re.escape(kind) +
                                 ":" + re.escape(sid) + r"\] "),
                      (kind, sid, ee, es, el, inp)))
    rules.append(("selfcheck.summary", "selfcheck",
                  re.compile(r"^-- FX01 selfcheck summary:"), None))
    return rules


def read_x04_samples(block):
    """Validate every sample in the block against the independent table.

    Returns (samples, summary) where samples is a list of
    (lineno_start, lineno_end, parsed_dict) and summary is
    (lineno, text)."""
    recs = _x04_block_lines(block)
    seen = {}
    out = []
    for a, b, text in recs:
        d = _parse_x04_fields(text)
        key = d["kind"] + ":" + d["id"]
        if key in seen:
            raise EvidenceError("read_x04_samples", key, block.run.log_path, a,
                                "unique sample", "duplicate", "duplicate sample",
                                "duplicate")
        seen[key] = (a, b)
        out.append((a, b, d))
    table = {f"{k}:{s}": (k, s, ee, es, el, inp)
             for k, s, ee, es, el, inp in _x04_table()}
    for key, (a, b) in seen.items():
        if key not in table:
            raise EvidenceError("read_x04_samples", key, block.run.log_path, a,
                                "known sample", key, "unexpected sample",
                                "unexpected")
    for key, (k, s, ee, es, el, inp) in table.items():
        if key not in seen:
            raise EvidenceError("read_x04_samples", key, block.run.log_path,
                                f"{block.start_line}-{block.end_line}",
                                "sample present", "missing", "missing sample",
                                "missing")
        a, b = seen[key]
        d = _parse_x04_fields("\n".join(t for _, t in block.content
                                        if a <= _ <= b))
        if d["result"] != "match":
            raise EvidenceError("read_x04_samples", key, block.run.log_path, a,
                                "result=match", d["result"], "result mismatch",
                                "wrong_value")
        if d["input"] != inp:
            raise EvidenceError("read_x04_samples", key, block.run.log_path, a,
                                inp, d["input"], "input mismatch",
                                "wrong_value")
        if d["expected_entity"] != ee or d["expected_symbol"] != es or \
                d["expected_line"] != el:
            raise EvidenceError("read_x04_samples", key, block.run.log_path, a,
                                "%s|%s|%s" % (ee, es, el),
                                "%s|%s|%s" % (d["expected_entity"],
                                              d["expected_symbol"],
                                              d["expected_line"]),
                                "expected fields mismatch", "wrong_value")
        if ee == "":
            if d["actual_symbol"] != "" or d["entity"] != "" or d["line"] != "":
                raise EvidenceError("read_x04_samples", key, block.run.log_path, a,
                                    "empty outputs", d["actual_symbol"][:60],
                                    "reject sample produced output",
                                    "wrong_value")
        else:
            if d["actual_symbol"] != es or d["entity"] != ee or d["line"] != el:
                raise EvidenceError("read_x04_samples", key, block.run.log_path, a,
                                    es[:80], d["actual_symbol"][:80],
                                    "actual fields mismatch", "wrong_value")
    want = f"-- FX01 selfcheck summary: {len(table)}/{len(table)} matched"
    sums = [(ln, t) for ln, t in block.content
            if t.startswith("-- FX01 selfcheck summary:")]
    if len(sums) != 1:
        raise EvidenceError("read_x04_samples", block.name, block.run.log_path,
                            block.start_line, "single summary", str(len(sums)),
                            "summary count mismatch", "missing")
    if sums[0][1].strip() != want:
        raise EvidenceError("read_x04_samples", block.name, block.run.log_path,
                            sums[0][0], want, sums[0][1], "summary mismatch",
                            "wrong_value")
    return out, (sums[0][0], sums[0][1])


def _stage_dir(run, kind):
    dir_kind = {"missing": "missing_src", "duplicate": "duplicate_src"}.get(kind, kind)
    return os.path.join(run.root, run.config, run.run_id + ".stages", dir_kind)


def verify_stage_manifest(run, kind):
    """Verify every file under this kind listed in <run>.stages/SHA256SUMS
    against its raw bytes; listed files must exist exactly once."""
    dir_kind = {"missing": "missing_src", "duplicate": "duplicate_src"}.get(
        kind, kind)
    root_stages = os.path.join(run.root, run.config, run.run_id + ".stages")
    sums_path = os.path.join(root_stages, "SHA256SUMS")
    if not os.path.exists(sums_path):
        raise EvidenceError("verify_stage_manifest", kind, sums_path, "",
                            "existing SHA256SUMS", "missing",
                            "stage manifest missing", "bad_source")
    listed = {}
    for i, line in enumerate(read_lines(sums_path, "utf-8"), 1):
        if not line.strip():
            continue
        parts = line.strip().split(None, 1)
        if len(parts) != 2 or len(parts[0]) != 64:
            raise EvidenceError("verify_stage_manifest", kind, sums_path, i,
                                "sha256  relpath", line[:80],
                                "malformed manifest line", "bad_source")
        sha, rel = parts[0], parts[1].strip()
        if not rel.startswith(dir_kind + "/"):
            continue
        sub = rel[len(dir_kind) + 1:]
        if not sub.startswith("build/"):
            raise EvidenceError("verify_stage_manifest", kind, sums_path, i,
                                dir_kind + "/build/...", rel,
                                "unexpected stage relpath", "unexpected")
        if sub in listed:
            raise EvidenceError("verify_stage_manifest", kind, sums_path, i,
                                "unique " + sub, "duplicate",
                                "duplicate stage", "duplicate")
        p = os.path.join(root_stages, rel)
        if not os.path.exists(p):
            raise EvidenceError("verify_stage_manifest", kind, p, "",
                                "existing file", "missing",
                                "listed stage file missing", "bad_source")
        if sha256_file(p) != sha:
            raise EvidenceError("verify_stage_manifest", kind, p, "", sha,
                                sha256_file(p), "stage sha mismatch",
                                "bad_source")
        listed[sub] = sha
    return listed


def _stage_expected_target(dir_kind, name):
    """Map a stage log name to the real CMake target it must build."""
    if dir_kind == "header_only_src":
        if name == "build.log":
            return "header_only_src"
        return None
    if dir_kind == "missing_src":
        return {"user_objs.log": "user_objs",
                "missing_src.log": "missing_src",
                "with_src.log": "with_src"}.get(name)
    if dir_kind == "duplicate_src":
        return {"user_objs.log": "user_objs",
                "impl_obj.log": "impl_obj",
                "impl_dup_obj.log": "impl_dup_obj",
                "duplicate_src.log": "duplicate_src"}.get(name)
    return None


def _outer_configure_info(run):
    """Read the parent configuration run (configure.cmd.json/.log) of the same
    config to align sub-build generator/compiler/options with the outer tree.
    Returns a dict with generator, platform, build_type, compiler, instance."""
    cfg_json = os.path.join(run.root, run.config, "configure.cmd.json")
    cfg_log = os.path.join(run.root, run.config, "configure.log")
    info = {"generator": None, "platform": None, "build_type": None,
            "compiler": None, "instance": None, "cwd": None}
    if os.path.exists(cfg_json):
        try:
            meta = json.loads(read_bytes(cfg_json).decode("utf-8"))
        except Exception:
            meta = None
        if isinstance(meta, dict) and isinstance(meta.get("argv"), list):
            argv = meta["argv"]
            info["generator"] = _opt_value(argv, "-G")
            info["platform"] = _opt_value(argv, "-A") or ""
            info["build_type"] = _opt_value(argv, "-DCMAKE_BUILD_TYPE")
            info["cwd"] = meta.get("cwd")
    if os.path.exists(cfg_log):
        try:
            for l in read_lines(cfg_log, run.encoding):
                m = re.search(r"Check for working CXX compiler:\s*(.+?)\s+- skipped",
                              l)
                if m:
                    info["compiler"] = m.group(1).strip()
                    break
        except EvidenceError:
            pass
    comp = info["compiler"]
    if comp:
        m = re.match(r"^(.*?)/VC/Tools/MSVC/", comp, re.I)
        if m:
            info["instance"] = m.group(1)
    return info


def _parse_stage_configure(cmd):
    """Parse the expanded `cmake -S .. -B .. -D.. -G <gen> [-A ..] [-T ..]
    [-DCMAKE_GENERATOR_INSTANCE=..] [-DCMAKE_BUILD_TYPE=..]
    [-DCMAKE_CXX_COMPILER=..]` text (generator/instance/compiler values may
    contain spaces: split on option boundaries, never on plain spaces)."""
    m = re.match(r"^(\S+)\s+-S\s+(.*?)\s+-B\s+(.*?)(?=\s+-\S)", cmd)
    if not m:
        return None
    out = {"program": m.group(1), "source": m.group(2), "build": m.group(3),
           "defines": {}}
    rest = cmd[m.end():]
    # -D defines before -G
    gpos = rest.find(" -G ")
    if gpos == -1:
        return None
    pre = rest[:gpos]
    post = rest[gpos + 4:]
    for dm in re.finditer(r"-D([A-Za-z0-9_]+)=(.+?)(?=\s+-D[A-Za-z0-9_]+=|\s*$)",
                          pre):
        out["defines"][dm.group(1)] = dm.group(2)
    # post: generator [ -A platform ] [ -T toolset ] [ -D...=value ] ...
    opts = re.split(r"\s+(?=-[ADTG]\b|-[ADTG]\s|-D[A-Za-z0-9_]+=)", post)
    opts = [o for o in opts if o.strip()]
    if not opts:
        return None
    out["generator"] = opts[0].strip()
    for o in opts[1:]:
        o = o.strip()
        if o.startswith("-A "):
            out["platform"] = o[3:].strip()
        elif o.startswith("-T "):
            out["toolset"] = o[3:].strip()
        elif o.startswith("-D") and "=" in o:
            k, v = o[2:].split("=", 1)
            out["defines"][k] = v
    return out


def read_stage(run, kind, name):
    """Read one archived compile_fail stage log and verify COMMAND/EXIT_CODE
    against the verified stage manifest, the parent run's Test command and the
    parent configuration (generator/platform/instance/compiler/config)."""
    base = _stage_dir(run, kind)
    rel = "build/" + name
    path = os.path.join(base, rel)
    listed = verify_stage_manifest(run, kind)
    if rel not in listed:
        raise EvidenceError("read_stage", f"{kind}/{name}", path, "",
                            rel + " in SHA256SUMS", "missing",
                            "stage file not in manifest", "missing")
    lines = read_lines(path, "utf-8")
    cmd = None
    rc = None
    out_start = None
    for i, l in enumerate(lines, 1):
        if l.startswith("COMMAND:"):
            cmd = l[len("COMMAND:"):].strip()
        elif l.startswith("EXIT_CODE:"):
            try:
                rc = int(l[len("EXIT_CODE:"):].strip())
            except ValueError:
                raise EvidenceError("read_stage", f"{kind}/{name}", path, i,
                                    "integer EXIT_CODE", l, "bad stage rc",
                                    "wrong_value")
        elif l.startswith("--- OUTPUT ---"):
            out_start = i
            break
    if cmd is None or rc is None or out_start is None:
        raise EvidenceError("read_stage", f"{kind}/{name}", path, "",
                            "COMMAND/EXIT_CODE/OUTPUT", "incomplete",
                            "incomplete stage log", "bad_source")
    dir_kind = {"missing": "missing_src",
                "duplicate": "duplicate_src"}.get(kind, kind)
    # Parent Test command must be a CTest run naming the outer build root.
    if not (run.argv and _is_ctest(run.argv)):
        raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                            "parent ctest Test command", " ".join(run.argv),
                            "stage parent is not a ctest run", "misplaced")
    td = _ctest_test_dir(run.argv)
    if not td:
        raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                            "--test-dir", " ".join(run.argv),
                            "stage parent --test-dir missing", "misplaced")
    parent_build = norm_path(td, run.platform, run.cwd)
    sep = "\\" if run.platform == "win" else "/"
    child_build = norm_path(
        parent_build + sep + "tests" + sep + "compile_fail_jobs" + sep +
        dir_kind + sep + "build", run.platform, run.cwd)
    outer = _outer_configure_info(run)
    if name == "with_src_ctest.log":
        tokens = split_command(cmd)
        if not _is_ctest(tokens):
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "ctest", cmd[:120],
                                "stage ctest program mismatch", "misplaced")
        got_td = _opt_value(tokens, "--test-dir")
        if got_td is None or \
                norm_path(got_td, run.platform, run.cwd) != child_build:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "ctest --test-dir " + child_build, cmd,
                                "stage ctest dir mismatch", "misplaced")
        if _opt_value(tokens, "-C") != run.config:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                run.config, str(_opt_value(tokens, "-C")),
                                "stage ctest config mismatch", "misplaced")
        if _opt_value(tokens, "-R") != "^with_src$":
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "^with_src$", str(_opt_value(tokens, "-R")),
                                "stage ctest filter mismatch", "misplaced")
        if "-V" not in tokens:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "-V", cmd[:120],
                                "stage ctest verbose flag missing", "misplaced")
    elif name == "configure.log":
        parsed = _parse_stage_configure(cmd) if _is_cmake(
            [cmd.split()[0]] if cmd.split() else []) else None
        if parsed is None:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "cmake -S .. -B .. -G ..", cmd[:160],
                                "stage configure command unparsable",
                                "misplaced")
        exp_src = norm_path("tests/compile_fail", run.platform, run.cwd)
        got_src = norm_path(parsed["source"], run.platform, run.cwd)
        if got_src != exp_src:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "-S " + exp_src, "-S " + got_src,
                                "stage configure source dir mismatch",
                                "misplaced")
        got_build = norm_path(parsed["build"], run.platform, run.cwd)
        if got_build != child_build:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "-B " + child_build, "-B " + got_build,
                                "stage configure build dir mismatch",
                                "misplaced")
        defs = parsed["defines"]
        if defs.get("MMSG_FAIL_KIND") != dir_kind:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "MMSG_FAIL_KIND=" + dir_kind,
                                str(defs.get("MMSG_FAIL_KIND")),
                                "stage configure fail kind mismatch",
                                "misplaced")
        for dk, relp in (("MMSG_INCLUDE_DIR", "include"),
                         ("ASIO_INCLUDE_DIR", "third_party/asio/include"),
                         ("CONSUMER_DIR", "tests/consumer"),
                         ("TESTS_DIR", "tests")):
            if dk not in defs:
                raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                    dk, "missing",
                                    "stage configure define missing",
                                    "misplaced")
            exp_d = norm_path(relp, run.platform, run.cwd)
            got_d = norm_path(defs[dk], run.platform, run.cwd)
            if got_d != exp_d:
                raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                    dk + "=" + exp_d, dk + "=" + got_d,
                                    "stage configure define mismatch",
                                    "misplaced")
        gen = parsed.get("generator", "")
        if outer["generator"] and gen != outer["generator"]:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "generator " + outer["generator"], gen,
                                "stage configure generator mismatch",
                                "misplaced")
        if gen.startswith("Visual Studio"):
            plat = parsed.get("platform", "")
            if outer["platform"] and plat != outer["platform"]:
                raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                    "platform " + outer["platform"], plat,
                                    "stage configure platform mismatch",
                                    "misplaced")
            inst = defs.get("CMAKE_GENERATOR_INSTANCE")
            if outer["instance"] and inst is not None:
                a = norm_path(inst, run.platform)
                b = norm_path(outer["instance"], run.platform)
                if a != b:
                    raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                        "generator instance " + outer["instance"],
                                        str(inst),
                                        "stage configure instance mismatch",
                                        "misplaced")
        else:
            bt = defs.get("CMAKE_BUILD_TYPE")
            if bt != run.config or (outer["build_type"] and
                                    bt != outer["build_type"]):
                raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                    "CMAKE_BUILD_TYPE=" + run.config, str(bt),
                                    "stage configure build type mismatch",
                                    "misplaced")
            comp = defs.get("CMAKE_CXX_COMPILER")
            if outer["compiler"] and comp is not None:
                a = norm_path(comp, run.platform)
                b = norm_path(outer["compiler"], run.platform)
                if a != b:
                    raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                        "CXX compiler " + outer["compiler"],
                                        str(comp),
                                        "stage configure compiler mismatch",
                                        "misplaced")
    else:
        exp_target = _stage_expected_target(dir_kind, name)
        if exp_target is None:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "known stage log", name,
                                "unexpected stage log name", "unexpected")
        tokens = split_command(cmd)
        if not _is_cmake(tokens) or "--build" not in tokens:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "cmake --build", cmd[:120],
                                "stage build program mismatch", "misplaced")
        bi = tokens.index("--build")
        b = tokens[bi + 1] if bi + 1 < len(tokens) else None
        if b is None or norm_path(b, run.platform, run.cwd) != child_build:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                "--build " + child_build, str(b),
                                "stage command build dir mismatch", "misplaced")
        cfg = _opt_value(tokens, "--config")
        if cfg != run.config:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                run.config, str(cfg),
                                "stage --config mismatch", "misplaced")
        tgt = _opt_value(tokens, "--target")
        if tgt != exp_target:
            raise EvidenceError("read_stage", f"{kind}/{name}", path, 1,
                                exp_target, str(tgt),
                                "stage --target mismatch", "misplaced")
    output = "\n".join(lines[out_start:])
    return {"command": cmd, "rc": rc, "output": output, "path": path,
            "line": out_start}


def _x04_link_expected(kind, platform):
    """Accepted (diag marker, full field, entity) tuples for one X04 kind.

    Verified against real R5/R6 link logs: MSVC missing names system_category
    (LNK2019/LNK2001), duplicate names win_tss_ptr_create (Debug) or
    ip::address::address (Release), both LNK2005; GNU missing names
    get_netdb_category() or top_of_thread_call_stack(), duplicate names
    any_completion_executor() or config_service::shutdown()."""
    if platform == "win":
        if kind == "missing":
            return [
                ("LNK2019", "class std::error_category const & __cdecl "
                 "asio::system_category(void)", "asio::system_category"),
                ("LNK2001", "class std::error_category const & __cdecl "
                 "asio::system_category(void)", "asio::system_category"),
            ]
        return [
            ("LNK2005", "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)",
             "asio::detail::win_tss_ptr_create"),
            ("LNK2005", "public: __cdecl asio::ip::address::address(class asio::ip::address &&)",
             "asio::ip::address::address"),
        ]
    if kind == "missing":
        return [
            ("undefined reference to", "asio::error::get_netdb_category()",
             "asio::error::get_netdb_category"),
            ("undefined reference to",
             "asio::detail::thread_context::top_of_thread_call_stack()",
             "asio::detail::thread_context::top_of_thread_call_stack"),
        ]
    return [
        ("multiple definition of",
         "asio::any_completion_executor::any_completion_executor()",
         "asio::any_completion_executor::any_completion_executor"),
        ("multiple definition of", "asio::config_service::shutdown()",
         "asio::config_service::shutdown"),
    ]


def _x04_diag_head(line, platform, kind):
    """Extract (code, field) from a raw linker diagnostic at its head
    position only. Returns (None, None) when the line is not a diagnostic of
    this kind; referrers, paths and summary lines never match."""
    if platform == "win":
        m = re.match(r"^(?:[0-9]+>[ \t]*)?(.*?)[ \t]+:[ \t]*(?:fatal[ \t]+)?"
                     r"(?:error|错误)[ \t]+(LNK[0-9]{4}):[ \t]*(.*)$",
                     line)
        if not m:
            return None, None
        code, rest = m.group(2), m.group(3)
        if kind == "missing":
            if code not in ("LNK2019", "LNK2001"):
                return None, None
            mm = re.match(r"^(?:unresolved external symbol|"
                          r"无法解析的外部符号)"
                          r"[ \t]+\"([^\"]+)\"", rest)
            if not mm:
                return None, None
            return code, mm.group(1)
        if code != "LNK2005":
            return None, None
        mm = re.match(r"^\"([^\"]+)\"(?:[ \t]+\([^)]*\))?[ \t]+"
                      r"(?:already defined in|已经在)", rest)
        if not mm:
            return None, None
        return code, mm.group(1)
    if kind == "missing":
        m = re.search(r"undefined reference to [`'\"]([^`'\"]+)[`'\"]", line)
        if not m:
            return None, None
        return "undefined reference to", m.group(1)
    m = re.search(r"multiple definition of [`'\"]([^`'\"]+)[`'\"]", line)
    if not m:
        return None, None
    return "multiple definition of", m.group(1)


def x04_link_detail(block, kind):
    """Validate the real link verdict lines in this X04 block against the raw
    failing link stage's output at the diagnostic head position.

    Returns a dict with outer verdict/matched/result lines and the exact
    physical stage line (file, line number, command, rc)."""
    run = block.run
    tag = "missing_src" if kind == "missing" else "duplicate_src"
    options = _x04_link_expected(kind, run.platform)
    accepted = {}
    for marker, field, _entity in options:
        accepted.setdefault(field, set()).add(marker)
    stage_name = tag + ".log"
    st = read_stage(run, kind, stage_name)
    if st["rc"] == 0:
        raise EvidenceError("read_x04_link", kind, st["path"], st["line"],
                            "nonzero", st["rc"], "link stage rc must be nonzero",
                            "wrong_value")
    want_verdict = f"FX01 X04 {tag}: verdict="
    want_line = f"FX01 X04 {tag} matched line:"
    want_result = f"FX01 X04 {tag}: "
    vh = [(ln, t) for ln, t in block.content if t.startswith("-- " + want_verdict)]
    lh = [(ln, t) for ln, t in block.content if t.startswith("-- " + want_line)]
    if len(vh) != 1 or len(lh) != 1:
        raise EvidenceError("read_x04_link", kind, run.log_path,
                            block.start_line, "one verdict + one matched line",
                            "verdict=%d line=%d" % (len(vh), len(lh)),
                            "link line count mismatch", "missing")
    vln, vtext = vh[0]
    lln, ltext = lh[0]
    vm = re.search(r"verdict=(.*?) symbol='(.*)'\s*$", vtext)
    if not vm or vm.group(1) != vm.group(2):
        raise EvidenceError("read_x04_link", kind, run.log_path, vln,
                            "verdict == symbol", vtext[:140],
                            "verdict/symbol mismatch", "wrong_value")
    verdict_symbol = vm.group(1)
    matched = ltext[len("-- " + want_line):].strip()
    # The outer matched line must equal one complete raw diagnostic line of
    # the failing stage output (no substring, no truncation).
    out_lines = st["output"].split("\n")
    base_lineno = st["line"] + 1  # first output line is "--- OUTPUT ---" + 1
    exact = []
    for idx, sl in enumerate(out_lines):
        code, field = _x04_diag_head(sl, run.platform, kind)
        if code is None:
            continue
        if field not in accepted:
            continue
        if sl == matched:
            exact.append((idx, code, field, sl))
    if not exact:
        # Distinguish a diagnostic that exists but differs from the outer line
        # (wrong obj/referrer/truncated) from a missing diagnostic entirely.
        any_diag = [(idx, sl) for idx, sl in enumerate(out_lines)
                    if _x04_diag_head(sl, run.platform, kind)[1] in accepted]
        raise EvidenceError("read_x04_link", kind, run.log_path, lln,
                            any_diag[0][1][:140] if any_diag else " | ".join(accepted),
                            matched[:140],
                            "matched line not equal to raw stage line",
                            "misplaced")
    if len(exact) < 1:
        raise EvidenceError("read_x04_link", kind, run.log_path, lln,
                            "raw stage diagnostic line", "0 lines",
                            "raw stage diagnostic missing", "missing")
    # The first exact raw diagnostic line is the physical source of the
    # outer matched line (GNU ld may print identical lines for two objects).
    idx, code, field, raw = exact[0]
    if verdict_symbol != field:
        raise EvidenceError("read_x04_link", kind, run.log_path, lln,
                            field, verdict_symbol,
                            "verdict symbol not the diagnosed field",
                            "wrong_value")
    if code not in accepted[field]:
        raise EvidenceError("read_x04_link", kind, st["path"],
                            base_lineno + idx, "|".join(sorted(accepted[field])),
                            code, "stage diagnostic code mismatch",
                            "wrong_value")
    # Result line must report the same symbol and consumer ok / duplicate text.
    rh = [(ln, t) for ln, t in block.content
          if t.startswith("-- " + want_result) and
          ("rejected with symbol" in t or "two implementation TUs rejected" in t)]
    if len(rh) != 1:
        raise EvidenceError("read_x04_link", kind, run.log_path,
                            block.start_line, "one result line", str(len(rh)),
                            "result line count mismatch", "missing")
    rln, rtext = rh[0]
    if verdict_symbol not in rtext:
        raise EvidenceError("read_x04_link", kind, run.log_path, rln,
                            verdict_symbol, rtext[:140],
                            "result symbol mismatch", "wrong_value")
    if kind == "missing" and "with_src passed (consumer ok)" not in rtext:
        raise EvidenceError("read_x04_link", kind, run.log_path, rln,
                            "with_src passed (consumer ok)", rtext[:140],
                            "missing consumer ok", "wrong_value")
    return {"verdict_line": vln, "matched_line": lln,
            "verdict_symbol": verdict_symbol, "diag_code": code,
            "stage_file": _relpath(st["path"], run.root),
            "stage_line": base_lineno + idx,
            "stage_command": st["command"], "stage_rc": st["rc"]}


def read_x04_link(block, kind):
    """Check the real link verdict lines in this X04 block against the raw
    failing link stage's output; returns (verdict_line, matched_line)."""
    d = x04_link_detail(block, kind)
    return d["verdict_line"], d["matched_line"]


def _stage_output_line(st, want_regex):
    """Find the single physical line of a stage output matching want_regex;
    returns (relpath, lineno, text) using the stage log's own line numbers."""
    out_start = st["line"]
    lines = st["output"].split("\n")
    hits = []
    for idx, l in enumerate(lines):
        if re.search(want_regex, l):
            hits.append((idx, l))
    if len(hits) != 1:
        return None, len(hits), hits[0][1] if hits else ""
    idx, l = hits[0]
    return (idx, l)


def x04_stage_checks(run, kind):
    """Verify all stage files for one X04 kind; returns list of
    (name, stage_dict)."""
    if kind == "missing":
        checks = [("configure.log", 0, None), ("user_objs.log", 0, None),
                  ("missing_src.log", "nonzero", None),
                  ("with_src.log", 0, None),
                  ("with_src_ctest.log", 0, "consumer ok")]
    else:
        checks = [("configure.log", 0, None), ("user_objs.log", 0, None),
                  ("impl_obj.log", 0, None), ("impl_dup_obj.log", 0, None),
                  ("duplicate_src.log", "nonzero", None)]
    out = []
    for name, expect, needle in checks:
        st = read_stage(run, kind, name)
        if expect == "nonzero":
            ok = st["rc"] != 0
        else:
            ok = st["rc"] == expect
        if needle is not None:
            # The positive control runs with_src through the sub-project
            # CTest; its output must contain exactly one 'consumer ok' line.
            if name == "with_src_ctest.log":
                hit = _stage_output_line(st, r"^1: consumer ok$")
                ok = ok and hit[0] is not None
                if ok:
                    st["consumer_ok_line"] = st["line"] + 1 + hit[0]
                    st["consumer_ok_text"] = hit[1]
            else:
                ok = ok and (needle in st["output"])
        if name == "configure.log":
            ok = ok and ("Configuring done" in st["output"] and
                         "Generating done" in st["output"])
        if not ok:
            raise EvidenceError("x04_stage_checks", f"{kind}/{name}",
                                st["path"], st["line"], expect, st["rc"],
                                "stage rc/result mismatch", "wrong_value")
        out.append((name, st))
    return out


def g14_stage_check(run):
    """G14.reject_header_only_src: configure.log rc=0, build.log rc!=0 and
    the exact diagnostic text are required."""
    st_cfg = read_stage(run, "header_only_src", "configure.log")
    st_bld = read_stage(run, "header_only_src", "build.log")
    if st_cfg["rc"] != 0:
        raise EvidenceError("g14_stage_check", "header_only_src/configure.log",
                            st_cfg["path"], st_cfg["line"], 0, st_cfg["rc"],
                            "configure rc mismatch", "wrong_value")
    if st_bld["rc"] == 0:
        raise EvidenceError("g14_stage_check", "header_only_src/build.log",
                            st_bld["path"], st_bld["line"], "nonzero",
                            st_bld["rc"], "build must fail", "wrong_value")
    diag = ("mmsg/impl/src.hpp must not be included when ASIO_HEADER_ONLY "
            "is defined")
    if diag not in st_bld["output"]:
        raise EvidenceError("g14_stage_check", "header_only_src/build.log",
                            st_bld["path"], st_bld["line"], diag, "missing",
                            "g14 diagnostic missing", "wrong_value")
    return st_cfg, st_bld


# ---------------------------------------------------------------------------
# FE03: G13 matrix and Q06/Q08 pressure
# ---------------------------------------------------------------------------

G13_DIRS = ("send_to", "send", "recv_from", "recv")
G13_FORMS = ("(0,cond)", "(cond)", "(0,callback)", "(0,cond,deferred)")
G13_SELFCHECK_SAMPLES = (
    ("first-packet-error", 1, "reject"),
    ("second-packet-short", 2, "reject"),
    ("both-normal", 1, "accept"),
    ("both-normal", 2, "accept"),
)


def _wb_code(platform):
    return "10035" if platform == "win" else "11"


def _fault_code(platform):
    return "10022" if platform == "win" else "22"


def _abort_code(platform):
    return "995" if platform == "win" else "125"


def g13_rules(test, platform="win"):
    """16 completion + 16 presend (actual-run) + 6 selfcheck rules."""
    if test not in ("mmsg.G13", "mmsg.G13.versioned"):
        raise EvidenceError("g13_rules", test, "", "", "G13 test", test,
                            "bad test", "unexpected")
    rules = []
    for d in G13_DIRS:
        for f in G13_FORMS:
            cond = f != "(0,callback)"
            if d in ("send_to", "send"):
                exp = ("calls=1 ec=ok n=1 head_bytes=2 tail_bytes=999 tail_flags=0 "
                       "peer=(first=(ok,2,a1) second=(asio.system:%s,0,)) ok=1" %
                       _wb_code(platform)) if cond else (
                    "calls=1 ec=ok n=2 head_bytes=2 tail_bytes=2 tail_flags=0 "
                    "peer=(first=(ok,2,a1) second=(ok,2,b2)) ok=1")
            else:
                exp = ("calls=1 ec=ok n=1 head_bytes=2 tail_bytes=777 tail_flags=55 "
                       "second=(ok,2,b2) ok=1") if cond else (
                    "calls=1 ec=ok n=2 head_bytes=2 tail_bytes=2 tail_flags=0 "
                    "second=NOT-RUN ok=1")
            rules.append((f"{d}.{f}.final", "actual-run",
                          re.compile(r"G13 \[" + re.escape(d) + " " +
                                     re.escape(f) + r"\] calls="),
                          exp, "g13_final", cond))
    for d in ("recv_from", "recv"):
        for f in G13_FORMS:
            for pkt, payload in ((1, "a1"), (2, "b2")):
                exp = ("presend packet=%d payload=%s expected_bytes=2 "
                       "actual_bytes=2 ec=ok ok=1" % (pkt, payload))
                rules.append((f"{d}.{f}.presend.p{pkt}", "actual-run",
                              re.compile(r"G13 \[" + re.escape(d) + " " +
                                         re.escape(f) +
                                         r"\] presend packet=%d " % pkt),
                              exp, "g13_presend", (pkt, payload)))
    for sample, pkt, verdict in G13_SELFCHECK_SAMPLES:
        rules.append((f"selfcheck.{sample}.p{pkt}", "selfcheck",
                      re.compile(r"G13 \[presend-selfcheck\] sample=" +
                                 re.escape(sample) + r" packet=%d " % pkt),
                      f"sample={sample} packet={pkt} expected={verdict} actual={verdict}",
                      "g13_selfcheck", (sample, pkt, verdict)))
    rules.append(("selfcheck.presend-summary", "selfcheck",
                  re.compile(r"G13 \[presend-selfcheck\] summary:"),
                  "4/4 matched", "g13_summary", None))
    rules.append(("selfcheck.second-read", "selfcheck",
                  re.compile(r"G13 \[second-selfcheck\] "),
                  "unconditional-unread=accept conditional-unread=reject",
                  "g13_second", None))
    return rules


def _g13_validate(text, kind, arg, platform):
    if kind == "g13_final":
        cond = arg
        m = re.match(r"G13 \[([a-z_]+) \(([^)]+)\)\] calls=1 ec=ok n=(\d+) "
                     r"head_bytes=2 tail_bytes=(\d+) tail_flags=(\d+)", text)
        if not m:
            return False
        d, form, n, tail, flags = (m.group(i) for i in range(1, 6))
        if d in ("send_to", "send"):
            if cond:
                return (n == "1" and tail == "999" and flags == "0" and
                        "peer=(first=(ok,2,a1) second=(asio.system:%s,0,)) ok=1" %
                        _wb_code(platform) in text)
            return (n == "2" and tail == "2" and flags == "0" and
                    "peer=(first=(ok,2,a1) second=(ok,2,b2)) ok=1" in text)
        if cond:
            return (n == "1" and tail == "777" and flags == "55" and
                    "second=(ok,2,b2) ok=1" in text)
        return (n == "2" and tail == "2" and flags == "0" and
                "second=NOT-RUN ok=1" in text)
    if kind == "g13_presend":
        pkt, payload = arg
        return ("presend packet=%d payload=%s expected_bytes=2 actual_bytes=2 "
                "ec=ok ok=1" % (pkt, payload)) in text
    if kind == "g13_selfcheck":
        sample, pkt, verdict = arg
        return ("sample=%s packet=%d expected=%s actual=%s " %
                (sample, pkt, verdict, verdict)) in text and \
            "result=match" in text and "presend-selfcheck" in text
    if kind == "g13_summary":
        return "4/4 matched" in text
    if kind == "g13_second":
        return ("unconditional-unread=accept conditional-unread=reject "
                "invalid-argument=reject wrong-second=reject bad-source=reject "
                "valid=accept") in text
    return True


def read_g13(block, platform):
    """Validate a G13 block: 16 completions, 16 presends in order, 4 sample
    selfchecks + summary + second-read control."""
    rules = g13_rules(block.name, platform)
    content = block.content
    pos = {}
    counts = {}
    for idx, (lineno, text) in enumerate(content):
        for sub, rtype, rx, exp, kind, arg in rules:
            if rx.search(text) and _g13_validate(text, kind, arg, platform):
                counts[sub] = counts.get(sub, 0) + 1
                if sub not in pos:
                    pos[sub] = (lineno, idx)
    dups = [s for s, c in counts.items() if c > 1]
    if dups:
        raise EvidenceError("read_g13", block.name, block.run.log_path,
                            block.start_line, "single match",
                            "duplicate: " + ",".join(dups[:6]),
                            "duplicate g13 rule", "duplicate")
    missing = [s for s, *_ in rules if s not in pos]
    if missing:
        raise EvidenceError("read_g13", block.name, block.run.log_path,
                            block.start_line, "all G13 rules",
                            "missing: " + ",".join(missing[:6]),
                            "missing g13 rule", "missing")
    for d in ("recv_from", "recv"):
        for f in G13_FORMS:
            p1 = pos[f"{d}.{f}.presend.p1"][1]
            p2 = pos[f"{d}.{f}.presend.p2"][1]
            fin = pos[f"{d}.{f}.final"][1]
            if not (p1 < p2 < fin):
                raise EvidenceError("read_g13", f"{d}.{f}", block.run.log_path,
                                    content[p1][0], "p1<p2<final",
                                    "%d,%d,%d" % (p1, p2, fin),
                                    "presend order violation", "misplaced")
    return pos


def pressure_rules(test, run_id, platform="win"):
    if test == "mmsg.Q06":
        return [
            ("drain.ready", "actual-run", re.compile(r"Q06 \[drain\] ready"),
             "ready", "q06_ready", None),
            ("drain.initiated", "actual-run",
             re.compile(r"Q06 \[drain\] initiated calls_after_initiate=0"),
             "initiated calls_after_initiate=0", "q06_initiated", None),
            ("drain.after-join", "actual-run",
             re.compile(r"Q06 \[drain\] after join:"),
             "received=1500 complete=1 timed_out=0 errors=0 stopped=0 "
             "exception=0 ready=1 joined=1 exited=1 missing=0", "q06_join",
             None),
            ("recv", "actual-run",
             re.compile(r"Q06 \[recv\] calls_after_initiate="),
             "calls_after_initiate=0 calls=1 ec=ok n=1500", "q06_recv", None),
            ("recv.totals", "actual-run",
             re.compile(r"Q06 \[recv\] trace_totals="),
             "trace_totals 0..1500", "q06_recv_totals", None),
            ("recv.slots", "actual-run",
             re.compile(r"Q06 \[recv\] slots_checked="),
             "slots_checked=1500 first_bad_packet=-1", "q06_slots", None),
            ("send", "actual-run",
             re.compile(r"Q06 \[send\] calls_after_initiate="),
             "calls_after_initiate=0 endpoint=1500 decoded_checked=1500 ok=1 "
             "bad_index=-1 rounds>=94", "q06_send", None),
            ("send.trace", "actual-run", re.compile(r"Q06 \[send\] trace=\["),
             "trace 0..1500 steps 1..16 rounds>=94", "q06_trace", None),
            ("selfcheck.duplicate-at-7", "selfcheck",
             re.compile(r"Q06 \[recv-selfcheck\] sample=duplicate-at-7 "),
             "expected=7 actual=7", "q06_sc_dup", None),
            ("selfcheck.swap-3-4", "selfcheck",
             re.compile(r"Q06 \[recv-selfcheck\] sample=swap-3-4 "),
             "expected=3 actual=3", "q06_sc_swap", None),
            ("selfcheck.trace.single", "selfcheck",
             re.compile(r"Q06 \[recv-selfcheck\] sample=trace\(\[0\]\) "),
             "sample=trace([0]) accepted=0", "q06_sc_trace",
             "trace([0])"),
            ("selfcheck.trace.duplicate", "selfcheck",
             re.compile(r"Q06 \[recv-selfcheck\] sample=trace\(\[0\]\) "),
             "sample=trace([0,0,total]) accepted=0", "q06_sc_trace",
             "trace([0,0,total])"),
            ("selfcheck.trace.short", "selfcheck",
             re.compile(r"Q06 \[recv-selfcheck\] sample=trace\(\[0\]\) "),
             "sample=trace([0,100]) accepted=0", "q06_sc_trace",
             "trace([0,100])"),
            ("selfcheck.legal-16-step", "selfcheck",
             re.compile(r"Q06 \[send-selfcheck\] sample=legal-16-step "),
             "rounds=94 max_step=16 ok=1", "q06_sc_legal", None),
            ("selfcheck.step-17", "selfcheck",
             re.compile(r"Q06 \[send-selfcheck\] sample=step-17 "),
             "ok=0 reason='step exceeds window' bad_index=1", "q06_sc_step17",
             None),
            ("selfcheck.dup-step-0", "selfcheck",
             re.compile(r"Q06 \[send-selfcheck\] sample=dup-step-0 "),
             "ok=0 reason='non-increasing step' bad_index=1", "q06_sc_dupstep",
             None),
            ("selfcheck.bad-end", "selfcheck",
             re.compile(r"Q06 \[send-selfcheck\] sample=bad-end "),
             "ok=0 reason='wrong endpoint'", "q06_sc_badend", None),
            ("selfcheck.calls-after-initiate-1", "selfcheck",
             re.compile(r"Q06 \[send-selfcheck\] sample=calls-after-initiate-1 "),
             "ok=0 reason='callback ran at initiation'", "q06_sc_calls",
             None),
            ("selfcheck.swap-10-11", "selfcheck",
             re.compile(r"Q06 \[send-selfcheck\] sample=swap-10-11 "),
             "expected=10 actual=10", "q06_sc_swap2", None),
        ]
    if test == "mmsg.Q08":
        return [
            ("probe-before-reset", "selfcheck",
             re.compile(r"Q08 \[probe-before-reset\] "),
             "ran=1 execute_calls=1 inline_calls=1 max_depth=1 depth=0",
             "q08_probe", None),
            ("drain.ready", "actual-run", re.compile(r"Q08 \[drain\] ready"),
             "ready", "q08_ready", None),
            ("drain.dispatched", "actual-run",
             re.compile(r"Q08 \[drain\] dispatched"),
             "dispatched", "q08_dispatched", None),
            ("drain.after-join", "actual-run",
             re.compile(r"Q08 \[drain\] after join:"),
             "received=2048 complete=1 timed_out=0 errors=0 stopped=0 "
             "exception=0 ready=1 joined=1 exited=1 missing=0", "q08_join",
             None),
            ("operation", "actual-run", re.compile(r"Q08 \[operation\] "),
             "execute_calls>0 inline_calls>0 max_depth=1..8 depth=0 "
             "cond_first=0 cond_last=2047 first_bad_step=-1 calls=1 ec=ok "
             "n=2048", "q08_op", None),
            ("selfcheck.zero-execute", "selfcheck",
             re.compile(r"Q08 \[selfcheck\] sample=zero-execute "),
             "accepted=0 expected=0", "q08_sc_zero", None),
            ("selfcheck.depth-9", "selfcheck",
             re.compile(r"Q08 \[selfcheck\] sample=depth-9 "),
             "accepted=0 expected=0", "q08_sc_depth9", None),
            ("selfcheck.good", "selfcheck",
             re.compile(r"Q08 \[selfcheck\] sample=good "),
             "accepted=1 expected=1", "q08_sc_good", None),
        ]
    raise EvidenceError("pressure_rules", test, "", "", "Q06/Q08", test,
                        "bad test", "unexpected")


def _check_q06_trace_points(points):
    if len(points) < 2 or points[0] != 0 or points[-1] != 1500:
        return False, 0, 0
    steps = [b - a for a, b in zip(points, points[1:])]
    if any(s < 1 or s > 16 for s in steps):
        return False, len(steps), max(steps) if steps else 0
    return True, len(steps), max(steps)


def check_send_trace(stats_text, trace_text):
    """Cross-check Q06 send stats with its trace line in the same run."""
    try:
        rounds = read_scalar(stats_text, "rounds")
        entries = read_scalar(stats_text, "trace_entries")
        max_step = read_scalar(stats_text, "max_step")
        endpoint = read_scalar(stats_text, "endpoint")
    except EvidenceError:
        return False
    m = re.search(r"trace=\[([0-9,]+)\]", trace_text)
    if not m:
        return False
    points = [int(x) for x in m.group(1).split(",") if x]
    ok, nrounds, nstep = _check_q06_trace_points(points)
    if not ok:
        return False
    return (rounds == nrounds and entries == len(points) and
            max_step == nstep and endpoint == 1500 and nrounds >= 94)


def strip_expected_parens(text):
    """Remove `expected=(...)` parenthetical groups so scalar readers only see
    the actual-side fields on selfcheck lines."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        if text.startswith("expected=(", i):
            depth = 0
            j = i + len("expected=")
            while j < n:
                if text[j] == "(":
                    depth += 1
                elif text[j] == ")":
                    depth -= 1
                    if depth == 0:
                        j += 1
                        break
                j += 1
            i = j
            out.append(" ")
            continue
        out.append(text[i])
        i += 1
    return "".join(out)


Q06_TRACE_SAMPLES = ("trace([0])", "trace([0,0,total])", "trace([0,100])")


def _q06_trace_fragments(text):
    """Split the Q06 recv-selfcheck trace line into its `sample=...` fragments
    (the trailing expected= group is excluded)."""
    parts = re.split(r"(?=\bsample=)", text)
    out = []
    for p in parts:
        p = p.strip()
        if p.startswith("sample="):
            m = re.search(r"\s+expected=", p)
            if m:
                p = p[:m.start()].strip()
            out.append(p)
    return out


def _q06_trace_fragment(text, sample):
    """Return the single-sample fragment `sample=<sample> ...` up to the
    next ` sample=` or ` expected=` marker (the trailing expected= is
    excluded)."""
    marker = "sample=" + sample + " "
    i = text.find(marker)
    if i == -1:
        return None
    start = i + len(marker)
    m = re.search(r" (?:sample=|expected=)", text[start:])
    end = start + m.start() if m else len(text)
    return text[i:end].strip()


def _q06_validate(text, kind, arg=None):
    text = strip_expected_parens(text)
    try:
        if kind in ("q06_ready", "q06_initiated"):
            return True
        if kind == "q06_join":
            want = {"received": 1500, "complete": 1, "timed_out": 0,
                    "errors": 0, "stopped": 0, "exception": 0, "ready": 1,
                    "joined": 1, "exited": 1, "missing": 0}
            return all(read_scalar(text, k) == v for k, v in want.items())
        if kind == "q06_recv":
            return (read_scalar(text, "calls_after_initiate") == 0 and
                    read_scalar(text, "calls") == 1 and
                    read_scalar(text, "n") == 1500 and
                    read_scalar(text, "expected_n") == 1500 and
                    read_scalar(text, "windows_posted") == 94 and
                    read_scalar(text, "endpoint_from_final_n") == 1 and
                    read_scalar(text, "send_error") == 0 and
                    read_scalar(text, "overshoot") == 0 and
                    read_scalar(text, "first_overshoot_index") == -1 and
                    "ec=ok" in text)
        if kind == "q06_recv_totals":
            m = re.search(r"trace_totals=([0-9,]+)", text)
            if not m:
                return False
            vals = [int(x) for x in m.group(1).split(",") if x]
            return len(vals) >= 2 and vals[0] == 0 and vals[-1] == 1500 and \
                all(b > a for a, b in zip(vals, vals[1:]))
        if kind == "q06_slots":
            want = {"slots_checked": 1500, "len_checked": 1500,
                    "flags_checked": 1500, "source_checked": 1500,
                    "first_len_bad": -1, "first_flags_bad": -1,
                    "first_source_bad": -1, "first_bad_packet": -1}
            return all(read_scalar(text, k) == v for k, v in want.items())
        if kind == "q06_send":
            return (read_scalar(text, "calls_after_initiate") == 0 and
                    read_scalar(text, "endpoint") == 1500 and
                    read_scalar(text, "endpoint_from_final_n") == 1 and
                    read_scalar(text, "decoded_checked") == 1500 and
                    read_scalar(text, "first_bad_packet") == -1 and
                    read_scalar(text, "first_len_bad") == -1 and
                    read_scalar(text, "first_source_bad") == -1 and
                    read_scalar(text, "ok") == 1 and
                    read_scalar(text, "bad_index") == -1 and
                    read_scalar(text, "rounds") >= 94 and
                    "reason='ok'" in text)
        if kind == "q06_trace":
            m = re.search(r"trace=\[([0-9,]+)\]", text)
            if not m:
                return False
            points = [int(x) for x in m.group(1).split(",") if x]
            ok, _, _ = _check_q06_trace_points(points)
            return ok
        if kind == "q06_sc_dup":
            return (read_scalar(text, "expected") == 7 and
                    read_scalar(text, "actual") == 7)
        if kind == "q06_sc_swap":
            return (read_scalar(text, "expected") == 3 and
                    read_scalar(text, "actual") == 3)
        if kind == "q06_sc_trace":
            frag = _q06_trace_fragment(text, arg)
            if frag is None:
                return False
            return read_scalar(frag, "accepted") == 0
        if kind == "q06_sc_legal":
            return (read_scalar(text, "points") == 95 and
                    read_scalar(text, "rounds") == 94 and
                    read_scalar(text, "max_step") == 16 and
                    read_scalar(text, "ok") == 1 and "reason='ok'" in text)
        if kind == "q06_sc_step17":
            return (read_scalar(text, "ok") == 0 and
                    "reason='step exceeds window'" in text and
                    read_scalar(text, "bad_index") == 1)
        if kind == "q06_sc_dupstep":
            return (read_scalar(text, "ok") == 0 and
                    "reason='non-increasing step'" in text and
                    read_scalar(text, "bad_index") == 1)
        if kind == "q06_sc_badend":
            return (read_scalar(text, "ok") == 0 and
                    "reason='wrong endpoint'" in text)
        if kind == "q06_sc_calls":
            return (read_scalar(text, "ok") == 0 and
                    "reason='callback ran at initiation'" in text)
        if kind == "q06_sc_swap2":
            return (read_scalar(text, "expected") == 10 and
                    read_scalar(text, "actual") == 10)
        return True
    except EvidenceError:
        return False


def _q08_validate(text, kind):
    text = strip_expected_parens(text)
    try:
        if kind in ("q08_ready", "q08_dispatched"):
            return True
        if kind == "q08_probe":
            return (read_scalar(text, "ran") == 1 and
                    read_scalar(text, "execute_calls") == 1 and
                    read_scalar(text, "inline_calls") == 1 and
                    read_scalar(text, "max_depth") == 1 and
                    read_scalar(text, "depth") == 0)
        if kind == "q08_join":
            want = {"received": 2048, "complete": 1, "timed_out": 0,
                    "errors": 0, "stopped": 0, "exception": 0, "ready": 1,
                    "joined": 1, "exited": 1, "missing": 0}
            return all(read_scalar(text, k) == v for k, v in want.items())
        if kind == "q08_op":
            ec = read_scalar(text, "execute_calls")
            ic = read_scalar(text, "inline_calls")
            md = read_scalar(text, "max_depth")
            dp = read_scalar(text, "depth")
            if not (ec > 0 and ic > 0 and 1 <= md <= 8 and dp == 0):
                return False
            return (read_scalar(text, "probe_ok") == 1 and
                    read_scalar(text, "cond_trace_size") == 2048 and
                    read_scalar(text, "cond_first") == 0 and
                    read_scalar(text, "cond_last") == 2047 and
                    read_scalar(text, "first_bad_step") == -1 and
                    read_scalar(text, "calls") == 1 and
                    read_scalar(text, "n") == 2048 and
                    read_scalar(text, "expected_n") == 2048 and
                    read_scalar(text, "drained_received") == 2048 and
                    read_scalar(text, "drained_complete") == 1 and
                    "ec=ok" in text)
        if kind == "q08_sc_zero":
            return (read_scalar(text, "execute_calls") == 0 and
                    read_scalar(text, "inline_calls") == 0 and
                    read_scalar(text, "max_depth") == 0 and
                    read_scalar(text, "depth") == 0 and
                    read_scalar(text, "accepted") == 0 and
                    read_scalar(text, "expected") == 0)
        if kind == "q08_sc_depth9":
            return (read_scalar(text, "max_depth") == 9 and
                    read_scalar(text, "accepted") == 0 and
                    read_scalar(text, "expected") == 0)
        if kind == "q08_sc_good":
            return (read_scalar(text, "max_depth") == 1 and
                    read_scalar(text, "accepted") == 1 and
                    read_scalar(text, "expected") == 1)
        return True
    except EvidenceError:
        return False


Q02_KINDS = ("total", "partial", "terminal")


def check_q02_sequences(block):
    """Cross-line relation for Q02: the final line's first_seq equals the
    same kind's pre-emit first_seq and second_seq equals its new_seq."""
    content = block.content
    for kind in Q02_KINDS:
        pre = [t for _l, t in content
               if re.search(r"Q02 \[" + kind + r"\] pre-emit check:", t)]
        fin = [t for _l, t in content
               if re.search(r"Q02 \[" + kind + r"\] first_seq=[0-9]+ "
                            r"second_seq=[0-9]+", t)]
        if len(pre) != 1 or len(fin) != 1:
            raise EvidenceError("check_q02_sequences", f"Q02/{kind}",
                                block.run.log_path, block.start_line,
                                "one pre-emit + one final",
                                "pre=%d final=%d" % (len(pre), len(fin)),
                                "q02 line count mismatch", "missing")
        p_first = read_scalar(pre[0], "first_seq")
        p_floor = read_scalar(pre[0], "floor")
        p_new = read_scalar(pre[0], "new_seq")
        f_first = read_scalar(fin[0], "first_seq")
        f_second = read_scalar(fin[0], "second_seq")
        if not (p_first < p_floor <= p_new):
            raise EvidenceError("check_q02_sequences", f"Q02/{kind}",
                                block.run.log_path, block.start_line,
                                "first_seq<floor<=new_seq",
                                "%d<%d<=%d" % (p_first, p_floor, p_new),
                                "q02 pre-emit sequence relation violated",
                                "wrong_value")
        if f_first != p_first or f_second != p_new:
            raise EvidenceError("check_q02_sequences", f"Q02/{kind}",
                                block.run.log_path, block.start_line,
                                "final first_seq=%d second_seq=%d" % (
                                    p_first, p_new),
                                "final first_seq=%d second_seq=%d" % (
                                    f_first, f_second),
                                "q02 final sequence relation violated",
                                "wrong_value")
    return True


def read_pressure(block, platform):
    rules = pressure_rules(block.name, block.run.run_id, platform)
    content = block.content
    found = {}
    for sub, rtype, rx, exp, kind, arg in rules:
        hits = [(ln, t) for ln, t in content if rx.search(t)]
        if not hits:
            raise EvidenceError("read_pressure", f"{block.run.run_id}/{sub}",
                                block.run.log_path, block.start_line, exp,
                                "missing", "pressure line missing", "missing")
        if len(hits) > 1:
            raise EvidenceError("read_pressure", f"{block.run.run_id}/{sub}",
                                block.run.log_path, hits[1][0], "single line",
                                "duplicate", "pressure line duplicated",
                                "duplicate")
        ln, text = hits[0]
        if kind.startswith("q06"):
            ok = _q06_validate(text, kind, arg)
        else:
            ok = _q08_validate(text, kind)
        if not ok:
            raise EvidenceError("read_pressure", f"{block.run.run_id}/{sub}",
                                block.run.log_path, ln, exp, text[:160],
                                "pressure value mismatch", "wrong_value")
        if kind == "q06_sc_trace":
            stripped = strip_expected_parens(text)
            frags = _q06_trace_fragments(stripped)
            heads = [f.split()[0] for f in frags]
            want_heads = ["sample=" + x for x in Q06_TRACE_SAMPLES]
            if heads != want_heads:
                sub_key = sub
                for want in want_heads:
                    if want not in heads:
                        sid = want[len("sample="):]
                        sub_key = next(
                            (r[0] for r in rules
                             if r[4] == "q06_sc_trace" and r[5] == sid),
                            sub)
                        break
                raise EvidenceError(
                    "read_pressure", f"{block.run.run_id}/{sub_key}",
                    block.run.log_path, ln,
                    "exactly one each of " + ", ".join(Q06_TRACE_SAMPLES),
                    " | ".join(heads),
                    "trace sample set/duplicate mismatch",
                    "duplicate" if len(heads) != len(set(heads)) else "missing")
            actual = _q06_trace_fragment(stripped, arg)
        else:
            actual = text.strip()
        found[sub] = (ln, actual)
    if block.name == "mmsg.Q06":
        send_text = next(t for l, t in content if l == found["send"][0])
        trace_text = next(t for l, t in content if l == found["send.trace"][0])
        if not check_send_trace(send_text, trace_text):
            raise EvidenceError("read_pressure", f"{block.run.run_id}/send.trace",
                                block.run.log_path, found["send.trace"][0],
                                "stats/trace cross-check", trace_text[:120],
                                "send stats and trace disagree", "wrong_value")
        order = (["recv", "recv.totals", "recv.slots", "drain.ready",
                  "drain.initiated", "drain.after-join", "send", "send.trace"])
    else:
        order = ["probe-before-reset", "drain.ready", "drain.dispatched",
                 "drain.after-join", "operation"]
    prev = -1
    for k in order:
        if found[k][0] <= prev:
            raise EvidenceError("read_pressure", f"{block.run.run_id}/{k}",
                                block.run.log_path, found[k][0], "ordered",
                                "out of order", "pressure order violation",
                                "misplaced")
        prev = found[k][0]
    return found



# ---------------------------------------------------------------------------
# FE04: shared/platform rules, consumer, probe/ELF
# ---------------------------------------------------------------------------

def _kw_expected(platform):
    return {"would_block": "10035" if platform == "win" else "11",
            "invalid_argument": "10022" if platform == "win" else "22",
            "operation_aborted": "995" if platform == "win" else "125"}


def _split_expected(text):
    """Split a line at the first ' expected=' marker; only formal D10 recv
    lines use this to separate actual values from expectations."""
    if " expected=" not in text:
        return text, ""
    a, b = text.split(" expected=", 1)
    return a, " expected=" + b


def _d10_selfcheck_check(acc, name):
    def chk(t):
        if f"sample={name} " not in t or "result=match" not in t:
            return False
        m = re.search(r"expected=\(reason=(\S+) verdict=(\w+)\) "
                      r"actual=\(reason=(\S+) verdict=(\w+)\)", t)
        if m:
            return m.group(1) == m.group(3) and m.group(2) == m.group(4) == acc
        m2 = re.search(r"expected=(\w+) actual=(\w+) ", t)
        return bool(m2) and m2.group(1) == m2.group(2) == acc
    return chk


def _d10_recv_check(single):
    def chk(t):
        actual, _exp = _split_expected(t)
        if "layout=(limit=1 offset=0 segments=1)" not in actual:
            return False
        bs = re.findall(r"(?<![A-Za-z0-9_])buffers_size=(\d+)(?![0-9A-Za-z_])",
                        actual)
        if bs != ["1"]:
            return False
        if single:
            if read_scalar(actual, "addr_ok") != 1:
                return False
            return read_scalar(actual, "len") == 4
        return read_scalar(actual, "len") == 0
    return chk


def common_rules(platform, config, run_id):
    """Rules shared by both platforms for full-verbose / release / release-fixed."""
    wb = _kw_expected(platform)["would_block"]
    ab = _kw_expected(platform)["operation_aborted"]
    fa = _kw_expected(platform)["invalid_argument"]
    rules = []

    def add(test, subcase, rtype, pattern, expected, check):
        rules.append({"test": test, "subcase": subcase,
                      "record_type": rtype, "pattern": pattern,
                      "expected": expected, "check": check})

    # D08
    add("mmsg.D08", "proxy", "actual-run", r"D08 \[proxy\]",
        "segments=2 capacity=5 ec=ok",
        lambda t: _req(_fields(t), segments="2", capacity="5", ec="ok"))
    add("mmsg.D08", "96-seg.#65", "actual-run", r"D08 \[96-seg\] #65=",
        "addr_ok=1 len=2", lambda t: _req(_fields(t), addr_ok="1", len="2"))
    # D10 (17 selfchecks + formal)
    for s, acc in [("fewer-slots-layout", "reject"), ("fewer-slots-limit", "reject"),
                   ("offset-out-of-bounds", "reject"), ("remaining-insufficient", "reject"),
                   ("segment-out-of-range", "reject"), ("legal-63-3", "accept"),
                   ("single-slot-legal", "accept"), ("single-slot-missing-layout", "reject"),
                   ("single-slot-offset-1", "reject"), ("single-slot-segments-0", "reject"),
                   ("single-slot-buffers-0", "reject"), ("single-slot-segment-1", "reject"),
                   ("recv-preflight-legal", "accept"),
                   ("recv-preflight-prepare-error", "reject"),
                   ("recv-preflight-wrong-limit", "reject"),
                   ("recv-preflight-buffers-0", "reject"),
                   ("recv-preflight-buffers-2", "reject")]:
        add("mmsg.D10", f"selfcheck.{s}", "selfcheck",
            r"D10 \[selfcheck\] sample=" + re.escape(s) + " ",
            f"expected={acc} actual={acc} result=match",
            _d10_selfcheck_check(acc, s))
    add("mmsg.D10", "selfcheck.summary", "selfcheck",
        r"D10 \[selfcheck\] summary:", "17/17 matched",
        lambda t: "17/17 matched" in t)
    add("mmsg.D10", "96-seg", "actual-run", r"D10 \[96-seg\] segments=96",
        "checked=96 first_bad=-1 #65=addr_ok=1 len=2",
        lambda t: _req(_fields(t), segments="96", checked="96", first_bad="-1",
                       addr_ok="1", len="2"))
    add("mmsg.D10", "recv-single", "actual-run", r"D10 \[recv-single\]",
        "layout=(1,0,1) buffers_size=1 addr_ok=1 len=4",
        _d10_recv_check(True))
    add("mmsg.D10", "recv-empty", "actual-run", r"D10 \[recv-empty\]",
        "layout=(1,0,1) buffers_size=1 len=0", _d10_recv_check(False))
    add("mmsg.D10", "proxy-send", "actual-run", r"D10 \[proxy-send\]",
        "segments=2 seg0=(addr_ok=1 len=2) seg1=(addr_ok=1 len=3)",
        lambda t: "segments=2" in t and "seg0=(addr_ok=1 len=2)" in t and
        "seg1=(addr_ok=1 len=3)" in t)
    add("mmsg.D10", "proxy-recv", "actual-run", r"D10 \[proxy-recv\]",
        "segments=2 seg0=(addr_ok=1 len=2) seg1=(addr_ok=1 len=3)",
        lambda t: "segments=2" in t and "seg0=(addr_ok=1 len=2)" in t and
        "seg1=(addr_ok=1 len=3)" in t)
    # C07
    add("mmsg.C07", "selfcheck", "selfcheck", r"C07 \[selfcheck\]",
        "0->0 31->31 none->-1", lambda t: "0->0 31->31 none->-1" in t)
    add("mmsg.C07", "32x3", "actual-run", r"C07 \[32x3\]",
        "tx_bad=-1 rx_bad=-1",
        lambda t: _req(_fields(t), tx_bad="-1", rx_bad="-1",
                       tx_checked="32", rx_checked="32",
                       segments_per_slot="3", bytes_per_slot="6"))
    add("mmsg.C07", "proxy", "actual-run", r"C07 \[proxy\]",
        "content=ABCDE ec=ok",
        lambda t: _req(_fields(t), content="ABCDE", ec="ok", sent="1",
                       received="1", send_bytes="5", recv_bytes="5"))
    # S03 selfcheck samples (same sample names distinguished by suffix)
    s03_sc = [
        ("zero-records.single-attempt",
         r"S03 \[selfcheck\] sample=zero-records single_attempt_ok\(would_block,0\) ",
         "reject"),
        ("zero-records.wait-branch",
         r"S03 \[selfcheck\] sample=zero-records wait_branch_ok ", "reject"),
        ("single.ok1", r"S03 \[selfcheck\] sample=single \(ok,1\) ", "accept"),
        ("single.would-block",
         r"S03 \[selfcheck\] sample=single \(would_block,0\) ", "accept"),
        ("wait-branch.ok1",
         r"S03 \[selfcheck\] sample=wait-branch \(would_block,0\)->\(ok,1\) ",
         "accept"),
        ("first-success-then-block",
         r"S03 \[selfcheck\] sample=first-success-then-block ", "reject"),
        ("first.would-block1",
         r"S03 \[selfcheck\] sample=first \(would_block,1\) expected=", "reject"),
        ("first.would-block1.wait-branch",
         r"S03 \[selfcheck\] sample=first \(would_block,1\) wait_branch ", "reject"),
        ("nine-records.overflow-flag",
         r"S03 \[selfcheck\] sample=nine-records overflow flag ", "accept"),
        ("nine-records.wait-branch",
         r"S03 \[selfcheck\] sample=nine-records wait_branch_ok ", "reject"),
        ("nine-records.single-attempt",
         r"S03 \[selfcheck\] sample=nine-records single_attempt_ok ", "reject"),
        ("nine-records.bound-safe",
         r"S03 \[selfcheck\] sample=nine-records bound-safe ec_at\(8\) ", "accept"),
    ]
    for sub, pat, acc in s03_sc:
        add("mmsg.S03", f"selfcheck.{sub}", "selfcheck", pat,
            f"expected={acc} actual={acc}",
            (lambda a: (lambda t: f"expected={a} actual={a}" in t))(acc))
    add("mmsg.S03", "selfcheck-nine", "selfcheck", r"S03 \[selfcheck-nine\] attempts=",
        "attempts=9 stored=8 overflow=1 truncated=1 first_try=blocked",
        lambda t: _req(_fields(t), attempts="9", stored="8", overflow="1",
                       truncated="1", first_try="blocked"))
    add("mmsg.S03", "selfcheck-nine.attempts", "selfcheck",
        r"S03 \[selfcheck-nine\]   trace truncated:",
        "trace truncated: attempts=9 stored=8",
        lambda t: "trace truncated: attempts=9 stored=8" in t)
    add("mmsg.S03", "selfcheck-nine.attempt0", "selfcheck",
        r"S03 \[selfcheck-nine\]   attempt\[0\]=",
        f"attempt[0]=(asio.system:{wb},0)",
        lambda t: f"attempt[0]=(asio.system:{wb},0)" in t)
    add("mmsg.S03", "nonblocking-empty.driver", "actual-run",
        r"S03 \[nonblocking-empty\] attempts=",
        "attempts=1 stored=1 overflow=0 truncated=0 first_try=blocked",
        lambda t: _req(_fields(t), attempts="1", stored="1", overflow="0",
                       truncated="0", first_try="blocked"))
    add("mmsg.S03", "nonblocking-empty.attempt0", "actual-run",
        r"S03 \[nonblocking-empty\]   attempt\[0\]=",
        f"attempt[0]=(asio.system:{wb},0)",
        lambda t: f"attempt[0]=(asio.system:{wb},0)" in t)
    add("mmsg.S03", "nonblocking-empty.result", "actual-run",
        r"S03 \[nonblocking-empty\] n=", f"n=0 ec=asio.system:{wb}",
        lambda t: _req(_fields(t), n="0", ec="asio.system:" + wb))
    add("mmsg.S03", "pre-queued.driver", "actual-run", r"S03 \[pre-queued\] attempts=",
        "attempts=1 stored=1 overflow=0 truncated=0 first_try=invalid",
        lambda t: _req(_fields(t), attempts="1", stored="1", overflow="0",
                       truncated="0", first_try="invalid"))
    add("mmsg.S03", "pre-queued.attempt0", "actual-run",
        r"S03 \[pre-queued\]   attempt\[0\]=", "attempt[0]=(ok,1)",
        lambda t: "attempt[0]=(ok,1)" in t)
    add("mmsg.S03", "pre-queued.result", "actual-run", r"S03 \[pre-queued\] n=",
        "n=1 ec=ok", lambda t: _req(_fields(t), n="1", ec="ok"))
    add("mmsg.S03", "wait-branch.driver", "actual-run",
        r"S03 \[wait-branch\] attempts=",
        "attempts=2 stored=2 overflow=0 truncated=0 first_try=blocked",
        lambda t: _req(_fields(t), attempts="2", stored="2", overflow="0",
                       truncated="0", first_try="blocked"))
    add("mmsg.S03", "wait-branch.attempt0", "actual-run",
        r"S03 \[wait-branch\]   attempt\[0\]=", f"attempt[0]=(asio.system:{wb},0)",
        lambda t: f"attempt[0]=(asio.system:{wb},0)" in t)
    add("mmsg.S03", "wait-branch.attempt1", "actual-run",
        r"S03 \[wait-branch\]   attempt\[1\]=", "attempt[1]=(ok,1)",
        lambda t: "attempt[1]=(ok,1)" in t)
    add("mmsg.S03", "wait-branch.result", "actual-run", r"S03 \[wait-branch\] n=",
        "n=1 ec=ok marker=1 invalid_first=0",
        lambda t: _req(_fields(t), n="1", ec="ok", marker="1",
                       invalid_first="0", feeder_sent="1",
                       feeder_timeout="0") and
        (lambda m: bool(m) and m.group(1) == m.group(2))(re.search(
            r"source_port=(\d+) expected_sender_port=(\d+)", t)))
    # A02
    add("mmsg.A02", "work-order", "actual-run", r"A02 \[work-order\]",
        "op_alive_at_destroy=0 destroyed_count=1",
        lambda t: _req(_fields(t), poll_before_destroy="0",
                       stopped_before_destroy="0", empty_poll="0",
                       empty_stopped="1", op_alive_at_destroy="0",
                       destroyed_count="1", stopped_after_destroy="1"))
    # J07
    add("mmsg.J07", "ready-negative", "actual-run",
        r"J07 \[ready-negative\] target_seq", "calls=0 dtor_count=1",
        lambda t: _req(_fields(t), calls="0", dtor_count="1",
                       freed_after_scope="1", alive="0"))
    add("mmsg.J07", "ready-positive", "actual-run",
        r"J07 \[ready-positive\] target_seq", "calls=1 freed_at_call=1",
        lambda t: _req(_fields(t), calls="1", freed_at_call="1",
                       dtor_count="1", alive="0"))
    if platform == "win":
        # Slot-0 destruction / early-exit observations exist only on the IOCP
        # build (Windows); Linux J07/J08 blocks do not print them.
        add("mmsg.J07", "slot0-destroy.after-query", "actual-run",
            r"slot0 \[slot0-destroy:after-query\]", "calls=0 bytes=4 verdict=1",
            lambda t: _req(_fields(t), calls="0", bytes="4", verdict="1") and
            "wait_result=WAIT_OBJECT_0" in t)
        add("mmsg.J07", "slot0-destroy.after-scope", "actual-run",
            r"J07 \[slot0-destroy\] after scope:",
            "calls 0->0 head=(88,9,9) tail=(99,10,10)",
            lambda t: "calls 0->0" in t and "head=(88,9,9)" in t and
            "tail=(99,10,10)" in t and _req(_fields(t), head_ok="1",
                                            tail_ok="1", dtor_count="1",
                                            freed_after_scope="1"))
        # J08
        add("mmsg.J08", "early-exit", "actual-run",
            r"J08 \[early-exit\] after inner exit:",
            "calls=0 slot0=(100,60,30) slot1=(101,61,31)",
            lambda t: "calls=0" in t and
            "slot0=(bytes=100 flags=60 src=30)" in t and
            "slot1=(bytes=101 flags=61 src=31)" in t)
    add("mmsg.J08", "initiate-selfcheck", "selfcheck",
        r"J08 \[initiate-selfcheck\]", "calls=1 accepted=0 calls=0 accepted=1",
        lambda t: "calls=1 accepted=0" in t and "calls=0 accepted=1" in t)
    add("mmsg.J08", "normal", "actual-run", r"J08 \[normal\] calls_after_start=",
        "first=(ok,1) bytes=2 content=nb tails_checked=31",
        lambda t: _req(_fields(t), calls_after_start="0", calls="1",
                       bytes="2", content="nb", tails_checked="31") and
        "first=(ok,1)" in t)
    # T05
    add("mmsg.T05", "selfcheck.good", "selfcheck",
        r"T05 \[selfcheck\] sample=good ", "accept",
        lambda t: "expected=accept actual=accept result=match" in t)
    add("mmsg.T05", "selfcheck.completions-0", "selfcheck",
        r"T05 \[selfcheck\] sample=completions=0 ", "reject",
        lambda t: "expected=reject actual=reject result=match" in t)
    add("mmsg.T05", "selfcheck.recv-ec", "selfcheck",
        r"T05 \[selfcheck\] sample=recv_ec=invalid_argument ", "reject",
        lambda t: "expected=reject actual=reject result=match" in t)
    add("mmsg.T05", "selfcheck.sent-2", "selfcheck",
        r"T05 \[selfcheck\] sample=sent=2 ", "reject",
        lambda t: "expected=reject actual=reject result=match" in t)
    add("mmsg.T05", "selfcheck.written-2", "selfcheck",
        r"T05 \[selfcheck\] sample=written=2 ", "reject",
        lambda t: "expected=reject actual=reject result=match" in t)
    add("mmsg.T05", "selfcheck.source-ok", "selfcheck",
        r"T05 \[selfcheck\] sample=source_ok=false ", "reject",
        lambda t: "expected=reject actual=reject result=match" in t)
    add("mmsg.T05", "awaitable", "actual-run", r"T05 \[awaitable\]",
        "ok=1 completions=1 sent=1 received=1 written=1 content=1 source_ok=1 open=1/1",
        lambda t: _req(_fields(t), ok="1", completions="1", sent="1",
                       received="1", written="1", content="1",
                       source_ok="1") and "open=1/1" in t)
    add("mmsg.T05", "tuple", "actual-run", r"T05 \[tuple\]",
        "ok=1 completions=1 sent=1 received=1 send_ec=ok recv_ec=ok written=1 content=2 source_ok=1",
        lambda t: _req(_fields(t), ok="1", completions="1", sent="1",
                       received="1", send_ec="ok", recv_ec="ok",
                       written="1", content="2", source_ok="1"))
    add("mmsg.T05", "deferred", "actual-run", r"T05 \[deferred\]",
        "calls_before_run=0/0 send_calls=1 recv_calls=1 send=(ok,1) recv=(ok,1) written=1 content=3 source_ok=1",
        lambda t: "calls_before_run=0/0" in t and
        _req(_fields(t), send_calls="1", recv_calls="1", written="1",
             content="3", source_ok="1") and
        "send=(ok,1)" in t and "recv=(ok,1)" in t)
    # T06
    for s, exp in [("good", "accept"), ("bad_n=1", "reject"),
                   ("bad_ec=ok", "reject"), ("ok_n=2", "reject"),
                   ("completions=0", "reject"),
                   ("reached_end=false", "reject")]:
        sub = "selfcheck." + s.replace("=", "-")
        add("mmsg.T06", sub, "selfcheck",
            r"T06 \[selfcheck\] sample=" + re.escape(s) + " ",
            f"expected={exp} actual={exp} result=match",
            (lambda a: (lambda t: f"expected={a} actual={a} result=match" in t))(exp))
    add("mmsg.T06", "tuple", "actual-run", r"T06 \[tuple\]",
        f"bad=(asio.system:{fa},0)",
        lambda t: _req(_fields(t), ok="1", completions="1",
                       reached_end="1") and
        f"bad=(asio.system:{fa},0)" in t and "send=(ok,1)" in t and
        "recv=(ok,1)" in t)
    add("mmsg.T06", "redirect", "actual-run", r"T06 \[redirect\]",
        f"bad=(asio.system:{fa},0)",
        lambda t: _req(_fields(t), ok="1", completions="1",
                       reached_end="1") and
        f"bad=(asio.system:{fa},0)" in t and "success=(ok,1)" in t)
    # T08
    add("mmsg.T08", "timer-win", "actual-run", r"T08 \[timer-win\]",
        "variant=1 timer=(entered=1 finished=1 succeeded=1 ec=ok) rx=(bytes=777 flags=5 port=4444)",
        lambda t: _req(_fields(t), ok="1", completions="1", variant="1") and
        "timer=(entered=1 finished=1 succeeded=1 ec=ok)" in t and
        "rx=(bytes=777 flags=5 port=4444)" in t)
    add("mmsg.T08", "read-win", "actual-run", r"T08 \[read-win\]",
        f"variant=0 read=(ok,1) timer=(entered=1 finished=1 succeeded=0 ec=asio.system:{ab}) written=2 content=wi source_ok=1",
        lambda t: _req(_fields(t), ok="1", completions="1", variant="0",
                       written="2", flags="0", content="wi",
                       source_ok="1") and "read=(ok,1)" in t and
        f"timer=(entered=1 finished=1 succeeded=0 ec=asio.system:{ab})" in t)
    # T09
    add("mmsg.T09", "cleanup-selfcheck", "selfcheck",
        r"T09 \[cleanup-selfcheck\]",
        "first_failure=selfcheck-first a=(1/1) b=(1/1) result=match",
        lambda t: _req(_fields(t), first_failure="selfcheck-first") and
        "a=(calls=1 attempted=1 count=1 ec=ok)" in t and
        f"b=(calls=1 attempted=1 count=1 ec=asio.system:{ab})" in t and
        "result=match" in t)
    add("mmsg.T09", "&&", "actual-run", r"T09 \[&&\] ok=1",
        "cancel=(a=NOT-RUN b=NOT-RUN) cancel_count=(a=0 b=0)",
        lambda t: _req(_fields(t), ok="1", completions="1", r_n="1",
                       w_n="1", written="2", content="ec", source_ok="1",
                       peer_error="0", watchdog_fired="0",
                       first_failure="none") and
        "cancel=(a=NOT-RUN b=NOT-RUN)" in t and
        "cancel_count=(a=0 b=0)" in t and
        "peer_recv=(calls=1 ok 2)" in t and
        "peer_send=(calls=1 ok 2)" in t)
    # T10
    for mode in ("empty-batch", "nonzero-flags", "pre-queued",
                 "suspended-then-completed"):
        for m in ("default", "explicit"):
            in_io = "1" if (m == "default" or
                            mode == "suspended-then-completed") else "0"
            in_other = "0" if in_io == "1" else "1"
            n_exp = "0" if mode in ("empty-batch", "nonzero-flags") else "1"
            ec_exp = f"asio.system:{fa}" if mode == "nonzero-flags" else "ok"
            add("mmsg.T10", f"{mode} mode={m}", "actual-run",
                r"T10 \[" + re.escape(mode) + r" mode=" + m + r"\]",
                f"calls_after_initiate=0 calls=1 ec={ec_exp} n={n_exp} "
                f"in_io={in_io} in_other={in_other} ok=1",
                (lambda a, b, n, e: (lambda t: _req(
                    _fields(t), calls_after_initiate="0", calls="1", ec=e,
                    n=n, in_initiate_stack="0", in_io=a, in_other=b,
                    ok="1")))(in_io, in_other, n_exp, ec_exp))
    # T11
    add("mmsg.T11", "success", "actual-run", r"T11 \[success\] target_seq",
        "freed_at_callback=1 on_strand=1",
        lambda t: _req(_fields(t), freed_at_callback="1", freed_after_scope="1",
                       dtor_count="1", calls="1", on_strand="1", ec="ok",
                       n="1", alive="0"))
    add("mmsg.T11", "cancel", "actual-run", r"T11 \[cancel\] target_seq",
        f"ec=asio.system:{ab} n=0",
        lambda t: _req(_fields(t), freed_at_callback="1", dtor_count="1",
                       calls="1", on_strand="1", n="0", alive="0") and
        f"ec=asio.system:{ab}" in t)
    add("mmsg.T11", "destroy.main", "actual-run", r"T11 \[destroy\] target_seq",
        "alive_at_scope_exit=1 freed_after_scope=1 dtor_count=1 calls=0",
        lambda t: _req(_fields(t), target_seq="1", alive_at_scope_exit="1",
                       freed_after_scope="1", dtor_count="1", calls="0",
                       ec="ok", n="0", alive="0"))
    add("mmsg.T11", "destroy.before", "actual-run", r"T11 \[destroy\] before",
        "bytes=777 flags=55 source=2130706433:9999",
        lambda t: _req(_fields(t), bytes="777", flags="55",
                       source="2130706433:9999"))
    add("mmsg.T11", "destroy.after", "actual-run", r"T11 \[destroy\] after",
        "bytes=777 flags=55 source=2130706433:9999",
        lambda t: _req(_fields(t), bytes="777", flags="55",
                       source="2130706433:9999"))
    # G02
    add("mmsg.G02", "full", "actual-run", r"G02 \[full\]",
        "total_after_p1=1024 total_after_p2=1500 remaining=0",
        lambda t: _req(_fields(t), total_after_p1="1024",
                       total_after_p2="1500", remaining="0") and
        "p1=(size=1024 offset=0)" in t and "p2=(size=476 offset=1024)" in t)
    add("mmsg.G02", "partial", "actual-run", r"G02 \[partial\]",
        "total_after_q1=3 same_array=1 offset=3",
        lambda t: _req(_fields(t), total_after_q1="3", same_array="1",
                       q1_size="1024") and "offset=3" in t)
    # G08
    for cfg in ("0", "1"):
        got = "0" if cfg == "0" else "1"
        add("mmsg.G08", f"adl.configured-{cfg}", "actual-run",
            r"G08 \[adl configured=" + cfg + r"\]",
            f"got={got} queries=1 is_first_round=1",
            (lambda g: (lambda t: _req(_fields(t), got=g, queries="1",
                                       is_first_round="1")))(got))
        add("mmsg.G08", f"api.initiation.configured-{cfg}", "actual-run",
            r"G08 \[api configured=" + cfg + r"\] at-initiation:",
            "queries=1 calls=0",
            lambda t: _req(_fields(t), queries="1", calls="0",
                           first_total="0"))
        add("mmsg.G08", f"api.done.configured-{cfg}", "actual-run",
            r"G08 \[api configured=" + cfg + r"\] totals_at_query=",
            "n=2 ec=ok",
            lambda t: _req(_fields(t), n="2", calls="1", ec="ok",
                           queries="1") and "totals_at_query=[0]" in t and
            "condition_totals=[0,1]" in t)
    add("mmsg.G08", "fl03.executor", "actual-run", r"G08 \[FL03:executor\]",
        "get(op)==A:1 get(op,B)==A:1 A==B:0",
        lambda t: "get(op)==A:1 get(op,B)==A:1 A==B:0" in t)
    add("mmsg.G08", "fl03.allocator", "actual-run", r"G08 \[FL03:allocator\]",
        "match=1 match_A=1",
        lambda t: "match=1" in t and "match_A=1" in t)
    add("mmsg.G08", "fl03.immediate", "actual-run", r"G08 \[FL03:immediate\]",
        "get(op)==io:1 get(op,other)==io:1 selected==other:0",
        lambda t: "get(op)==io:1 get(op,other)==io:1 selected==other:0" in t)
    add("mmsg.G08", "fl03.delta", "actual-run", r"G08 \[FL03:delta\]",
        "A alloc/free=2/2 B alloc/free=0/0",
        lambda t: "A alloc/free=2/2 B alloc/free=0/0" in t)
    add("mmsg.G08", "fl03.direct-b", "actual-run", r"G08 \[FL03:direct-B\]",
        "A=0/0 B=1/1", lambda t: "after allocate: A=0/0 B=1/1" in t)
    for kind in ("total", "partial", "terminal"):
        add("mmsg.G08", f"fl03.cancel.{kind}.identity", "actual-run",
            r"G08 \[FL03:cancel:" + kind + r"\] connected=",
            "connected=1 child==parent=0 expected=(1,0)",
            lambda t: _req(_fields(t), connected="1") and
            "child==parent=0" in t)
    add("mmsg.G08", "fl03.cancel.total", "actual-run",
        r"G08 \[FL03:cancel:total\] emitted=",
        "emitted=total received=0 type=none",
        lambda t: "emitted=total received=0 type=none" in t)
    add("mmsg.G08", "fl03.cancel.partial", "actual-run",
        r"G08 \[FL03:cancel:partial\] emitted=",
        "emitted=partial received=1 type_ok=1",
        lambda t: "emitted=partial received=1 type_ok=1" in t)
    add("mmsg.G08", "fl03.cancel.terminal", "actual-run",
        r"G08 \[FL03:cancel:terminal\] emitted=",
        "emitted=terminal received=1 type_ok=1",
        lambda t: "emitted=terminal received=1 type_ok=1" in t)
    add("mmsg.G08", "fl03.cancel.raw", "actual-run",
        r"G08 \[FL03:cancel:raw\]", "emitted=total received=1",
        lambda t: "emitted=total received=1" in t)
    # Q02 selfcheck samples (11 fixed IDs, each with ok/expected/result)
    for s, okv in [("first-missing", "0"), ("first-unfreed", "0"),
                   ("only-released-first", "0"), ("only-scheduler-after", "0"),
                   ("second-released", "0"), ("active-before-floor", "0"),
                   ("two-active", "0"),
                   ("good-first-released-new-active", "1"),
                   ("good-interleaved-scheduler", "1"),
                   ("good-same-address-new-seq", "1"),
                   ("first-not-before-floor", "0")]:
        add("mmsg.Q02", f"selfcheck.{s}", "selfcheck",
            r"Q02 \[selfcheck\] sample=" + re.escape(s) + " ",
            f"ok={okv} expected={okv} result=match",
            (lambda o: (lambda t: read_scalar(t, "ok") == int(o) and
                        read_scalar(t, "expected") == int(o) and
                        "result=match" in t))(okv))
    add("mmsg.Q02", "selfcheck.summary", "selfcheck",
        r"Q02 \[selfcheck\] summary:", "11/11 matched",
        lambda t: "11/11 matched" in t)
    for kind, ec, n in (("total", "ok", "2"), ("partial", f"asio.system:{ab}", "1"),
                        ("terminal", f"asio.system:{ab}", "1")):
        bs = "1" if kind == "total" else "0"
        add("mmsg.Q02", f"{kind}.pre-emit", "actual-run",
            r"Q02 \[" + kind + r"\] pre-emit check:",
            "calls=0 first_seq<floor<=new_seq first_present=1 first_freed=1 "
            "active_targets=1 new_count=1 first_committed=1 b_not_sent=1 gate=1",
            lambda t: _req(_fields(t), calls="0", first_present="1",
                           first_freed="1", active_targets="1",
                           new_count="1", first_committed="1",
                           b_not_sent="1", gate="1") and
            read_scalar(t, "first_seq") < read_scalar(t, "floor") <=
            read_scalar(t, "new_seq"))
        add("mmsg.Q02", f"{kind}.final", "actual-run",
            r"Q02 \[" + kind + r"\] first_seq=[0-9]+ second_seq=[0-9]+",
            f"calls=1 ec={ec} n={n} emit_count=1 b_sent_count={bs} "
            "first_seq<second_seq first_freed=1 alive=0",
            (lambda e, nn, b: (lambda t: _req(
                _fields(t), calls="1", n=nn, emit_count="1",
                b_sent_count=b, first_freed="1", alive="0") and
                f"ec={e}" in t and
                read_scalar(t, "first_seq") < read_scalar(t, "second_seq")))(
                ec, n, bs))
    # Q05
    add("mmsg.Q05", "deferred", "actual-run", r"Q05 \[deferred\]",
        "n=2 totals=[0,1]",
        lambda t: _req(_fields(t), calls="1", ec="ok", n="2",
                       first_committed="1") and "totals=[0,1]" in t and
        "errors=[ok,ok]" in t)
    add("mmsg.Q05", "awaitable", "actual-run", r"Q05 \[awaitable\]",
        "n=2 completions=1", lambda t: _req(_fields(t), n="2",
                                            completions="1") and
        "totals=[0,1]" in t)
    add("mmsg.Q05", "strand", "actual-run", r"Q05 \[strand\]",
        "location=[1,1]", lambda t: _req(_fields(t), calls="1",
                                         on_strand="1", ec="ok", n="2") and
        "location=[1,1]" in t)
    for s, acc in [("trace_ok([0])", "reject"), ("trace_ok([0,0])", "reject"),
                   ("trace_ok([1,0])", "reject"),
                   ("trace_ok([0,1] with error)", "reject"),
                   ("trace_ok([0,1]) good", "accept"),
                   ("strand_trace_ok([])", "reject"),
                   ("strand_trace_ok([1])", "reject"),
                   ("strand_trace_ok([1,0])", "reject"),
                   ("strand_trace_ok([0,1])", "reject"),
                   ("strand_trace_ok([1,1])", "accept")]:
        sub = "selfcheck." + s.replace("[", "_").replace("]", "_").replace(
            "(", "_").replace(")", "_").replace(",", "_").replace(" ", "_")
        add("mmsg.Q05", sub, "selfcheck",
            r"Q05 \[selfcheck\] sample=" + re.escape(s) + " ",
            f"expected={acc} actual={acc} result=match",
            (lambda a: (lambda t: f"expected={a} actual={a} result=match" in t))(acc))
    # FM01
    add("mmsg.FM01", "snapshot-selfcheck", "selfcheck",
        r"FM01 \[snapshot-selfcheck\]",
        "8/8 single-field changes rejected; identical accepted",
        lambda t: "8/8 single-field changes rejected; identical accepted" in t)
    add("mmsg.FM01", "baseline", "actual-run", r"FM01 \[baseline\]",
        "plain=1/8 array=0/0 aligned=0/0 aarray=0/0",
        lambda t: "plain=1/8 array=0/0 aligned=0/0 aarray=0/0" in t)
    add("mmsg.FM01", "unarmed", "actual-run", r"FM01 \[unarmed\] ",
        "plain=1/8 aarray=0/0",
        lambda t: "baseline plain=1/8 aarray=0/0" in t)
    add("mmsg.FM01", "unarmed-after", "actual-run", r"FM01 \[unarmed-after\]",
        "plain=1/8 array=0/0 aligned=0/0 aarray=0/0",
        lambda t: "plain=1/8 array=0/0 aligned=0/0 aarray=0/0" in t)
    for name, b in (("plain", "64"), ("array", "96"), ("aligned", "128"),
                    ("aligned-array", "256")):
        add("mmsg.FM01", f"calibration.{name}", "actual-run",
            r"FM01 \[calibration:" + re.escape(name) + r"\]",
            f"calls=1 bytes={b} (matched)",
            (lambda bb: (lambda t: _req(_fields(t), calls="1", bytes=bb) and
                         "(matched)" in t))(b))
    add("mmsg.FM01", "exception-disarm", "actual-run",
        r"FM01 \[exception-disarm\]", "before=0 after=0 expected equal",
        lambda t: "before=0 after=0 expected equal" in t)
    # FM03
    add("mmsg.FM03", "first32", "actual-run", r"FM03 \[first32\]",
        "n=32 zero_extra=1",
        lambda t: _req(_fields(t), calls="1", ec="ok", n="32", data_ok="1",
                       arena_balanced="1", zero_extra="1"))
    add("mmsg.FM03", "m33", "actual-run", r"FM03 \[m33\]",
        "n=33 zero_extra=0",
        lambda t: _req(_fields(t), calls="1", ec="ok", n="33", data_ok="1",
                       arena_balanced="1", zero_extra="0"))
    add("mmsg.FM03", "second32", "actual-run", r"FM03 \[second32\]",
        "n=32 zero_extra=1",
        lambda t: _req(_fields(t), calls="1", ec="ok", n="32", data_ok="1",
                       arena_balanced="1", zero_extra="1"))
    # FM05: only pre-queued is the formal 8-packet collection (actual-run);
    # the five controlled-exit variants are selfcheck controls.
    for s, want, rtype in [
        ("pre-queued", {"received": "8", "complete": "1", "timed_out": "0",
                        "errors": "0", "started": "1", "ready": "1",
                        "joined": "1", "exited": "1", "exception": "0"},
         "actual-run"),
        ("timeout-sample", {"received": "1", "missing": "4", "complete": "0",
                            "timed_out": "1", "errors": "0", "started": "1",
                            "ready": "1", "joined": "1", "exited": "1",
                            "exception": "0"}, "selfcheck"),
        ("exception-sample", {"caught": "1", "stopped": "1", "joined": "1",
                              "exited": "1", "received": "0"}, "selfcheck"),
        ("pre-ready-exception", {"ready": "0", "exception": "1", "joined": "1",
                                 "exited": "1", "stopped": "0",
                                 "complete": "0", "received": "0"}, "selfcheck"),
        ("ready-timeout", {"ready": "0", "exception": "0", "joined": "1",
                           "exited": "1", "stopped": "1", "complete": "0",
                           "received": "0"}, "selfcheck"),
        ("early-return", {"ready": "1", "initiated": "0", "stopped": "1",
                          "joined": "1", "exited": "1", "complete": "0",
                          "received": "0"}, "selfcheck"),
    ]:
        add("mmsg.FM05", s, rtype, r"FM05 \[" + re.escape(s) + r"\]",
            str(want), (lambda w: (lambda t: _req(_fields(t), **w)))(want))
    # Negatives (full-verbose)
    add("mmsg.G14.reject_header_only_src", "G14", "actual-run",
        r"FX01 G14\.reject_header_only_src: matched diagnostic",
        "matched diagnostic saved",
        lambda t: "matched diagnostic saved" in t)
    return rules


def platform_rules(platform, config, run_id):
    """Platform-specific rules for full-verbose runs."""
    rules = []
    if platform == "win":
        rules += [
            {"test": "mmsg.I06", "subcase": "selfcheck.one-post",
             "record_type": "selfcheck",
             "pattern": r"I06 \[selfcheck\] sample=one-post ",
             "expected": "calls=1 polled=2 drained=1 verdict=accept",
             "check": lambda t: _req(_fields(t), calls="1", polled="2",
                                     drained="1", timed_out="0",
                                     cap_exceeded="0") and
             "actual=accept" in t and "result=match" in t},
            {"test": "mmsg.I06", "subcase": "selfcheck.two-posts",
             "record_type": "selfcheck",
             "pattern": r"I06 \[selfcheck\] sample=two-posts ",
             "expected": "calls=2 polled=3 drained=1 verdict=reject",
             "check": lambda t: _req(_fields(t), calls="2", polled="3",
                                     drained="1", timed_out="0",
                                     cap_exceeded="0") and
             "actual=reject" in t and "result=match" in t},
            {"test": "mmsg.I06", "subcase": "selfcheck.zero-posts",
             "record_type": "selfcheck",
             "pattern": r"I06 \[selfcheck\] sample=zero-posts ",
             "expected": "calls=0 polled=1 drained=1 verdict=reject",
             "check": lambda t: _req(_fields(t), calls="0", polled="1",
                                     drained="1", timed_out="0",
                                     cap_exceeded="0") and
             "actual=reject" in t and "result=match" in t},
            {"test": "mmsg.I06", "subcase": "selfcheck.initial-1-plus-post",
             "record_type": "selfcheck",
             "pattern": r"I06 \[selfcheck\] sample=initial-1-plus-post ",
             "expected": "calls=2 polled=2 drained=1 verdict=reject",
             "check": lambda t: _req(_fields(t), calls="2", polled="2",
                                     drained="1", timed_out="0",
                                     cap_exceeded="0") and
             "actual=reject" in t and "result=match" in t},
            {"test": "mmsg.I06", "subcase": "selfcheck.work-guard-cap2",
             "record_type": "selfcheck",
             "pattern": r"I06 \[selfcheck\] sample=work-guard-cap2 ",
             "expected": "polled=2 drained=0 cap_exceeded=1 calls=1 verdict=reject",
             "check": lambda t: _req(_fields(t), polled="2", drained="0",
                                     timed_out="0", cap_exceeded="1",
                                     calls="1") and
             "actual=reject" in t and "result=match" in t},
            {"test": "mmsg.I06", "subcase": "selfcheck.summary",
             "record_type": "selfcheck",
             "pattern": r"I06 \[selfcheck\] summary:", "expected": "5/5 matched",
             "check": lambda t: "5/5 matched" in t},
            {"test": "mmsg.I06", "subcase": "connected.handover",
             "record_type": "actual-run",
             "pattern": r"I06 \[connected\] handover:",
             "expected": "distinct=1 calls=0 slot_has_handler=1",
             "check": lambda t: _req(_fields(t), distinct="1", calls="0",
                                     slot_has_handler="1")},
            {"test": "mmsg.I06", "subcase": "connected.after-proxy",
             "record_type": "actual-run",
             "pattern": r"I06 \[connected\] after proxy complete:",
             "expected": "polled=1 drained=1 timed_out=0 cap_exceeded=0 calls=1 ec=10009 n=0 frees_at_call=1 drain_ok=1",
             "check": lambda t: _req(_fields(t), polled="1", drained="1",
                                     timed_out="0", cap_exceeded="0",
                                     calls="1", n="0", frees_at_call="1",
                                     drain_ok="1") and
             "ec=asio.system:10009" in t},
        ]
        # J09 selfcheck samples (within J09 block only)
        for s, acc in [("ok-4bytes", "accept"), ("timeout", "reject"),
                       ("wait-failed", "reject"),
                       ("query-failed-996", "reject"),
                       ("wrong-len-3", "reject")]:
            rules.append({
                "test": "mmsg.J09", "subcase": f"slot0-selfcheck.{s}",
                "record_type": "selfcheck",
                "pattern": r"J09 \[slot0-selfcheck\] sample=" + re.escape(s) + " ",
                "expected": f"expected={acc} actual={acc} result=match",
                "check": (lambda a: (lambda t: f"expected={a} actual={a} result=match" in t))(acc)})
        rules.append({
            "test": "mmsg.J09", "subcase": "slot0-selfcheck.summary",
            "record_type": "selfcheck",
            "pattern": r"J09 \[slot0-selfcheck\] summary:", "expected": "5/5 matched",
            "check": lambda t: "5/5 matched" in t})
        rules += [
            {"test": "mmsg.J09", "subcase": "slot0-dispatch.after-query",
             "record_type": "actual-run",
             "pattern": r"slot0 \[slot0-dispatch:after-query\]",
             "expected": "calls=0 bytes=4 verdict=1",
             "check": lambda t: _req(_fields(t), calls="0", bytes="4",
                                     verdict="1") and
             "wait_result=WAIT_OBJECT_0" in t},
            {"test": "mmsg.J09", "subcase": "slot0-dispatch.final",
             "record_type": "actual-run",
             "pattern": r"J09 \[slot0-dispatch\] final",
             "expected": "calls=1 ec=ok n=1 head_bytes=4 head_ok=1 tail_ok=1",
             "check": lambda t: _req(_fields(t), calls="1", ec="ok", n="1",
                                     head_bytes="4", head_ok="1",
                                     tail_ok="1")},
            {"test": "mmsg.J09", "subcase": "slot0-reopen.after-query",
             "record_type": "actual-run",
             "pattern": r"slot0 \[slot0-reopen:after-query\]",
             "expected": "calls=0 bytes=3 verdict=1",
             "check": lambda t: _req(_fields(t), calls="0", bytes="3",
                                     verdict="1") and
             "wait_result=WAIT_OBJECT_0" in t},
            {"test": "mmsg.J09", "subcase": "slot0-reopen.snapshot",
             "record_type": "actual-run",
             "pattern": r"J09 \[slot0-reopen\] snapshot:",
             "expected": "reopen_ok=1 head content=old new content=new!?",
             "check": lambda t: _req(_fields(t), reopen_ok="1", calls="1",
                                     ec="ok", n="1") and
             "content=old" in t and "content=new!?" in t},
        ]
        # J08 block also prints the J09 selfcheck; record them per-process
        # under J08 keys so J08 and J09 never borrow each other's lines.
        for s, acc in [("ok-4bytes", "accept"), ("timeout", "reject"),
                       ("wait-failed", "reject"),
                       ("query-failed-996", "reject"),
                       ("wrong-len-3", "reject")]:
            rules.append({
                "test": "mmsg.J08", "subcase": f"slot0-selfcheck.{s}",
                "record_type": "selfcheck",
                "pattern": r"J09 \[slot0-selfcheck\] sample=" + re.escape(s) + " ",
                "expected": f"expected={acc} actual={acc} result=match",
                "check": (lambda a: (lambda t: f"expected={a} actual={a} result=match" in t))(acc)})
        rules.append({
            "test": "mmsg.J08", "subcase": "slot0-selfcheck.summary",
            "record_type": "selfcheck",
            "pattern": r"J09 \[slot0-selfcheck\] summary:",
            "expected": "5/5 matched",
            "check": lambda t: "5/5 matched" in t})
    else:
        rules += [
            {"test": "mmsg.R05", "subcase": "selfcheck.driver",
             "record_type": "selfcheck",
             "pattern": r"R05 \[driver-selfcheck\]",
             "expected": "tasks=2 first_calls=1 final_calls=2 polled=2 timed_out=0",
             "check": lambda t: _req(_fields(t), tasks="2", first_calls="1",
                                     final_calls="2", polled="2",
                                     timed_out="0")},
        ]
        for g, polled in (("default-noop", "1"), ("default-queued", "1"),
                          ("explicit-noop", "1"), ("explicit-queued", "1"),
                          ("default-pending", "2")):
            rules.append({
                "test": "mmsg.R05", "subcase": f"{g}.driver",
                "record_type": "actual-run",
                "pattern": r"R05 \[" + re.escape(g) + r"\] calls_after_start=0 ",
                "expected": f"calls_after_start=0 first_calls=1 final_calls=1 polled={polled} timed_out=0",
                "check": (lambda p: (lambda t: _req(
                    _fields(t), calls_after_start="0", first_calls="1",
                    final_calls="1", polled=p, timed_out="0")))(polled)})
        for g, ec, n, io_k in (
                ("default-noop", "asio.system:22", "0", "in_io"),
                ("default-queued", "ok", "1", "in_io"),
                ("explicit-noop", "asio.system:22", "0", "in_other"),
                ("explicit-queued", "ok", "1", "in_other"),
                ("default-pending", "ok", "1", "in_io")):
            rules.append({
                "test": "mmsg.R05", "subcase": f"{g}.result",
                "record_type": "actual-run",
                "pattern": r"R05 \[" + re.escape(g) + r"\] calls=1 ",
                "expected": f"calls=1 ec={ec} n={n} {io_k}=1 in_initiate=0",
                "check": (lambda e, nn, k: (lambda t: _req(
                    _fields(t), calls="1", n=nn, in_initiate="0", **{k: "1"}) and
                    f"ec={e}" in t))(ec, n, io_k)})
        rules += [
            {"test": "mmsg.R08", "subcase": "cancel", "record_type": "actual-run",
             "pattern": r"R08 \[cancel\] ",
             "expected": "calls=1 ec=asio.system:125 n=0",
             "check": lambda t: _req(_fields(t), calls="1",
                                     ec="asio.system:125", n="0")},
            {"test": "mmsg.R08", "subcase": "abandon", "record_type": "actual-run",
             "pattern": r"R08 \[abandon\] target_seq",
             "expected": "calls=0 dtor_count=1 bytes=777 flags=55 source_port=9999",
             "check": lambda t: _req(_fields(t), calls="0", dtor_count="1",
                                     alive="0", bytes="777", flags="55",
                                     source_port="9999") and
             "freed_after_scope=1" in t},
        ]
    return rules


CONSUMER_SELFCHECKS = [
    ("good-separate", True), ("good-header-only", True),
    ("good-consumer", True), ("good-standalone-eq1", True),
    ("bad-second-group-missing-macro", False), ("bad-cxx17", False),
    ("bad-impl-count-0", False), ("bad-impl-count-2", False),
    ("bad-listed-not-compiled", False),
    ("bad-separate-listed-not-compiled", False),
    ("bad-header-only-impl", False),
    ("bad-header-only-separate-eq0", False),
    ("bad-same-name-other-path", False), ("bad-missing-required-tu", False),
    ("bad-missing-standalone", False), ("bad-malformed-json", False),
]
CONSUMER_SEGMENTS = ("default-on", "default-off", "explicit-on", "explicit-off")
CONSUMER_TARGETS = ("consumer", "consumer_header_only", "consumer_separate")


CONSUMER_SELFCHECK_REASONS = {
    "good-separate": ("TRUE", ""),
    "good-header-only": ("TRUE", ""),
    "good-consumer": ("TRUE", ""),
    "good-standalone-eq1": ("TRUE", ""),
    "bad-second-group-missing-macro": (
        "FALSE", "group 1 missing ASIO_SEPARATE_COMPILATION for separate mode"),
    "bad-cxx17": ("FALSE", "group 1 lacks C++20 or higher"),
    "bad-impl-count-0": ("FALSE", "src.cpp exactly once in sources and "
                         "compiled groups; sources=0 compiled=0"),
    "bad-impl-count-2": ("FALSE", "src.cpp exactly once in sources and "
                         "compiled groups; sources=2 compiled=2"),
    "bad-listed-not-compiled": (
        "FALSE", "lists "),
    "bad-separate-listed-not-compiled": (
        "FALSE", "src.cpp exactly once in sources and compiled groups; "
        "sources=1 compiled=0"),
    "bad-header-only-impl": (
        "FALSE", "must not include "),
    "bad-header-only-separate-eq0": (
        "FALSE", "defines ASIO_SEPARATE_COMPILATION in header-only mode"),
    "bad-same-name-other-path": (
        "FALSE", "src.cpp exactly once in sources and compiled groups; "
        "sources=0 compiled=0"),
    "bad-missing-required-tu": ("FALSE", "missing required source"),
    "bad-missing-standalone": ("FALSE", "missing ASIO_STANDALONE"),
    "bad-malformed-json": ("FALSE", "invalid target JSON"),
}


def _consumer_defines_list(defines_text):
    """Split the defines='A;B=C' list into macro names (Asio defined()
    semantics: NAME=VALUE counts as defined)."""
    return [d.split("=", 1)[0].strip() for d in defines_text.split(";")
            if d.strip()]


def _consumer_validate_groups(t, seg, tgt):
    """Check every `FX02 validate <tgt> group N:` line: C++20+, ASIO_STANDALONE
    defined, ASIO_SEPARATE_COMPILATION defined only for consumer_separate."""
    m = re.search(r"FX02 validate " + re.escape(tgt) +
                  r" group (\d+): (.*?)defines='([^']*)', sources=(\d+)\s*$", t)
    if not m:
        return False
    flags, defs_txt, srcs = m.group(2), m.group(3), int(m.group(4))
    if "C++20+" not in flags or "ASIO_STANDALONE" not in flags:
        return False
    names = _consumer_defines_list(defs_txt)
    if "ASIO_STANDALONE" not in names:
        return False
    if tgt == "consumer_separate":
        if "ASIO_SEPARATE_COMPILATION" not in names:
            return False
        if srcs < 4:
            return False
    else:
        if "ASIO_SEPARATE_COMPILATION" in names:
            return False
        if srcs < 2:
            return False
    return True


def _consumer_validate_impl_tu(t, seg, tgt, cov):
    """Check `FX02 validate <tgt> impl_tu=<path> coverage=X/Y sources=U
    compiled=V`: coverage, sources and compiled must all equal the target's
    implementation TU counts (0/0 or 1/1)."""
    m = re.search(r"FX02 validate " + re.escape(tgt) +
                  r" impl_tu=(\S+) coverage=(\d+)/(\d+) sources=(\d+) "
                  r"compiled=(\d+)(?: covered='([^']*)')?\s*$", t)
    if not m:
        return False
    path, c1, c2, srcs, comp = m.group(1), m.group(2), m.group(3), \
        m.group(4), m.group(5)
    want = "1/1" if tgt == "consumer_separate" else "0/0"
    n = want[0]
    if f"{c1}/{c2}" != want or srcs != n or comp != n:
        return False
    if not path.replace("\\", "/").endswith("/tests/consumer/src.cpp"):
        return False
    return True


def _consumer_validate_artifact(t, seg, tgt, config, platform, build_dir):
    """Check the artifact line: same segment -B build dir, configuration and
    complete file name. Ninja has no config subdirectory; Visual Studio does."""
    m = re.search(r"FX02 \[" + re.escape(seg) + r"\] " + re.escape(tgt) +
                  r": config=(\w+) validated, artifact=(.+?)\s*$", t)
    if not m:
        return False
    cfg, art = m.group(1), m.group(2).replace("\\", "/")
    if cfg != config:
        return False
    base = build_dir.replace("\\", "/").rstrip("/")
    if platform == "win":
        want = base + "/" + config + "/" + tgt + ".exe"
        return art.lower() == want.lower()
    want = base + "/" + tgt
    return art == want


def consumer_rules(config):
    """Rules for the consumer matrix log of one configuration (formal
    segment + target rows; selfcheck IDs are validated by read_consumer)."""
    rules = []
    for seg in CONSUMER_SEGMENTS:
        on = seg.endswith("-on")
        rules.append({"test": "consumer", "subcase": f"{seg}.configure",
                      "pattern": r"FX02 \[" + re.escape(seg) + r"\] configure: ",
                      "expected": f"-B.../{seg} -DBUILD_TESTING={'ON' if on else 'OFF'}",
                      "check": (lambda s, o: (lambda t: (
                          ("-B;" in t or "-B " in t) and
                          f"/{s};" in t and
                          f"BUILD_TESTING={'ON' if o else 'OFF'}" in t)))(
                          seg, on)})
        rules.append({"test": "consumer", "subcase": f"{seg}.resolved",
                      "pattern": r"FX02 \[" + re.escape(seg) + r"\] resolved ",
                      "expected": f"config={config}",
                      "check": (lambda c: (lambda t: f" config={c}" in t and
                                           "MMSG_ASIO_INCLUDE_DIR=" in t))(config)})
        if on:
            rules.append({"test": "consumer", "subcase": f"{seg}.ctest",
                          "pattern": r"FX02 \[" + re.escape(seg) + r"\] ctest \(" + config + r"\): 3/3 passed",
                          "expected": "3/3 passed", "check": lambda t: True})
        else:
            rules.append({"test": "consumer", "subcase": f"{seg}.ctest",
                          "pattern": r"FX02 \[" + re.escape(seg) + r"\] ctest -N \(" + config + r"\): 0 tests \(OFF; not run\)",
                          "expected": "0 tests (OFF; not run)",
                          "check": lambda t: True})
        for tgt, cov in (("consumer", "0/0"), ("consumer_header_only", "0/0"),
                         ("consumer_separate", "1/1")):
            rules.append({"test": "consumer", "subcase": f"{seg}.{tgt}.groups",
                          "pattern": r"FX02 validate " + tgt + r" group \d+: C\+\+20\+, ASIO_STANDALONE, defines='[^']*'",
                          "expected": "C++20+, ASIO_STANDALONE" +
                          (", ASIO_SEPARATE_COMPILATION" if tgt == "consumer_separate" else ""),
                          "check": (lambda s, g: (lambda t: _consumer_validate_groups(t, s, g)))(seg, tgt)})
            rules.append({"test": "consumer", "subcase": f"{seg}.{tgt}.impl_tu",
                          "pattern": r"FX02 validate " + tgt + r" impl_tu=.*coverage=" + re.escape(cov) + r" sources=\d+ compiled=\d+",
                          "expected": f"coverage={cov} sources={cov[0]} compiled={cov[2]}",
                          "check": (lambda s, g, c: (lambda t: _consumer_validate_impl_tu(t, s, g, c)))(seg, tgt, cov)})
            rules.append({"test": "consumer", "subcase": f"{seg}.{tgt}.artifact",
                          "pattern": r"FX02 \[" + re.escape(seg) + r"\] " + tgt + r": config=" + config + r" validated, artifact=",
                          "expected": f"config={config} artifact=.../{seg}/{tgt}",
                          "check": (lambda c, s, g: (lambda t: _consumer_validate_artifact(
                              t, s, g, c, "win" if "\\" in t or ".exe" in t else "linux",
                              _consumer_find_base(t, s))))(
                              config, seg, tgt)})
    rules.append({"test": "consumer", "subcase": "selfcheck.summary",
                  "record_type": "selfcheck",
                  "pattern": r"FX02 selfcheck summary:", "expected": "16/16 matched",
                  "check": lambda t: "16/16 matched" in t})
    rules.append({"test": "consumer", "subcase": "matrix.pass",
                  "record_type": "status",
                  "pattern": r"FX02 PASS:", "expected": f"config={config}",
                  "check": (lambda cfg: (lambda t: f"(config={cfg})" in t))(config)})
    return rules


def _consumer_find_base(t, seg):
    """The artifact check needs the segment's -B build dir from the configure
    line; read_consumer resolves it per segment and passes it through the
    module-level hook below (never derived from the artifact itself)."""
    return _CONSUMER_BASE_DIRS.get(seg, "")


_CONSUMER_BASE_DIRS = {}


def _parse_consumer_selfchecks(lines):
    """Parse the 16 FX02 selfcheck entries (multi-line tolerant)."""
    out = {}
    i = 0
    n = len(lines)
    while i < n:
        l = lines[i]
        m = re.match(r"^-- FX02 selfcheck \[([^\]]+)\] (.*)$", l)
        if not m:
            i += 1
            continue
        sid = m.group(1)
        text = m.group(2)
        j = i + 1
        while j < n and not lines[j].startswith("-- FX02 ") and \
                not lines[j].startswith("cmd:") and lines[j].strip() != "":
            text += "\n" + lines[j]
            j += 1
        if sid in out:
            raise EvidenceError("read_consumer", f"selfcheck.{sid}", "", i + 1,
                                "unique selfcheck", "duplicate",
                                "duplicate consumer selfcheck", "duplicate")
        out[sid] = (i + 1, text)
        i = j
    return out


def read_consumer(run):
    """Validate the consumer matrix run; returns list of
    (subcase, record_type, lineno, text)."""
    lines = read_lines(run.log_path, run.encoding)
    argv = run.argv
    # Consumer argv: cmake -D... -P tests/consumer/verify_matrix.cmake; all
    # -D defines must precede -P and -DCONFIG must equal the run config.
    if not _is_cmake(argv):
        raise EvidenceError("read_consumer", run.run_id, run.cmd_path, "",
                            "cmake -P", str(argv), "wrong consumer program",
                            "misplaced")
    if "-P" not in argv:
        raise EvidenceError("read_consumer", run.run_id, run.cmd_path, "",
                            "-P script", str(argv), "consumer -P missing",
                            "misplaced")
    pi = argv.index("-P")
    if pi + 1 >= len(argv) or not argv[pi + 1].replace(
            "\\", "/").endswith("tests/consumer/verify_matrix.cmake"):
        raise EvidenceError("read_consumer", run.run_id, run.cmd_path, "",
                            "tests/consumer/verify_matrix.cmake",
                            str(argv[pi + 1:pi + 2]),
                            "consumer script mismatch", "misplaced")
    for a in argv[pi + 2:]:
        if a.startswith("-D"):
            raise EvidenceError("read_consumer", run.run_id, run.cmd_path, "",
                                "all -D before -P", str(argv),
                                "consumer define after -P", "misplaced")
    defs = _cmake_defines(argv[:pi])
    if defs.get("CONFIG") != run.config:
        raise EvidenceError("read_consumer", run.run_id, run.cmd_path, "",
                            f"-DCONFIG={run.config} before -P",
                            str(defs.get("CONFIG")),
                            "consumer -DCONFIG mismatch", "misplaced")
    if not defs.get("GENERATOR"):
        raise EvidenceError("read_consumer", run.run_id, run.cmd_path, "",
                            "-DGENERATOR", str(argv[:pi]),
                            "consumer -DGENERATOR missing", "misplaced")
    if not defs.get("BASE_DIR"):
        raise EvidenceError("read_consumer", run.run_id, run.cmd_path, "",
                            "-DBASE_DIR", str(argv[:pi]),
                            "consumer -DBASE_DIR missing", "misplaced")
    platform = run.platform
    obs = []
    # 1. selfcheck IDs (16): expected/actual verdict and specific reason
    sc = _parse_consumer_selfchecks(lines)
    for sid, good in CONSUMER_SELFCHECKS:
        if sid not in sc:
            raise EvidenceError("read_consumer", f"selfcheck.{sid}",
                                run.log_path, "", "selfcheck present", "missing",
                                "missing consumer selfcheck", "missing")
        ln, text = sc[sid]
        want_verdict, want_reason = CONSUMER_SELFCHECK_REASONS[sid]
        exp = f"expected={want_verdict} actual={want_verdict}"
        head = text.split("\n", 1)[0]
        if exp not in head:
            raise EvidenceError("read_consumer", f"selfcheck.{sid}",
                                run.log_path, ln, exp, head[:120],
                                "consumer selfcheck verdict mismatch",
                                "wrong_value")
        if want_reason == "":
            if "reason=''" not in text:
                raise EvidenceError("read_consumer", f"selfcheck.{sid}",
                                    run.log_path, ln, "reason=''", head[:120],
                                    "consumer selfcheck reason mismatch",
                                    "wrong_value")
        else:
            if want_reason not in text:
                raise EvidenceError("read_consumer", f"selfcheck.{sid}",
                                    run.log_path, ln, want_reason, text[:160],
                                    "consumer selfcheck reason mismatch",
                                    "wrong_value")
        obs.append((f"selfcheck.{sid}", "selfcheck", ln, head.strip()))
    for extra in sc:
        if extra not in [s for s, _ in CONSUMER_SELFCHECKS]:
            raise EvidenceError("read_consumer", f"selfcheck.{extra}",
                                run.log_path, sc[extra][0], "known selfcheck",
                                extra, "unexpected consumer selfcheck",
                                "unexpected")
    # 2. formal segments: four segment configure lines in fixed order
    seg_start = {}
    for i, l in enumerate(lines, 1):
        for seg in CONSUMER_SEGMENTS:
            if re.search(r"FX02 \[" + re.escape(seg) + r"\] configure:", l):
                if seg in seg_start:
                    raise EvidenceError("read_consumer", seg, run.log_path, i,
                                        "single configure line", "duplicate",
                                        "duplicate consumer segment",
                                        "duplicate")
                seg_start[seg] = i
    if len(seg_start) != 4:
        raise EvidenceError("read_consumer", run.run_id, run.log_path, "",
                            "4 segment configure lines", str(sorted(seg_start)),
                            "consumer segments missing", "missing")
    order = [seg for seg, _ in sorted(seg_start.items(), key=lambda x: x[1])]
    if order != list(CONSUMER_SEGMENTS):
        raise EvidenceError("read_consumer", run.run_id, run.log_path,
                            seg_start[order[0]], list(CONSUMER_SEGMENTS),
                            order, "consumer segment order mismatch",
                            "misplaced")
    ordered = sorted(seg_start.items(), key=lambda x: x[1])
    seg_ranges = {}
    seg_build = {}
    for idx, (seg, start) in enumerate(ordered):
        end = ordered[idx + 1][1] - 1 if idx + 1 < len(ordered) else len(lines)
        seg_ranges[seg] = (start, end)
        # -B build dir from this segment's configure line
        cl = lines[start - 1]
        m = re.search(r"FX02 \[" + re.escape(seg) + r"\] configure: (.*)$", cl)
        toks = m.group(1).split(";") if m else []
        bval = None
        for ti, tok in enumerate(toks):
            if tok == "-B" and ti + 1 < len(toks):
                bval = toks[ti + 1]
            elif tok.startswith("-B") and len(tok) > 2:
                bval = tok[2:]
        if not bval:
            raise EvidenceError("read_consumer", f"{seg}.configure",
                                run.log_path, start, "-B <dir>", cl[:140],
                                "consumer configure -B missing", "misplaced")
        seg_build[seg] = bval
    _CONSUMER_BASE_DIRS.clear()
    _CONSUMER_BASE_DIRS.update(seg_build)
    try:
        for r in consumer_rules(run.config):
            sub = r["subcase"]
            seg = sub.split(".")[0]
            if seg in seg_ranges:
                lo, hi = seg_ranges[seg]
                hits = [(i, l) for i, l in enumerate(lines, 1)
                        if lo <= i <= hi and re.search(r["pattern"], l)]
            else:
                hits = [(i, l) for i, l in enumerate(lines, 1)
                        if re.search(r["pattern"], l)]
            if not hits:
                raise EvidenceError("read_consumer", sub, run.log_path, "",
                                    r["expected"], "missing",
                                    "consumer rule missing", "missing")
            if "artifact" in sub and len(hits) != 1:
                raise EvidenceError("read_consumer", sub, run.log_path,
                                    hits[1][0] if len(hits) > 1 else hits[0][0],
                                    "single artifact line", "%d" % len(hits),
                                    "artifact count mismatch", "duplicate")
            for ln, l in hits:
                if "artifact" in sub:
                    ok = _consumer_validate_artifact(l, seg, sub.split(".")[1],
                                                     run.config, platform,
                                                     seg_build[seg])
                else:
                    ok = r["check"](l)
                if not ok:
                    raise EvidenceError("read_consumer", sub, run.log_path, ln,
                                        r["expected"], l[:140],
                                        "consumer rule value mismatch",
                                        "wrong_value")
            rtype = r.get("record_type", "actual-run")
            obs.append((sub, rtype, hits[0][0], hits[0][1].strip()))
    finally:
        _CONSUMER_BASE_DIRS.clear()
    return obs


# ---------------------------------------------------------------------------
# Probe / ELF rules (platform evidence)
# ---------------------------------------------------------------------------

def probe_rules(platform):
    if platform == "win":
        return [("_WIN32_WINNT", "0x0601"), ("_MSC_VER", "1944"),
                ("_MSVC_LANG", "202002"), ("ASIO_HAS_IOCP", "defined"),
                ("ASIO_MMSG_BACKEND_IOCP", "defined"),
                ("ASIO_HEADER_ONLY", "defined"),
                ("ASIO_DISABLE_IOCP", "undefined")]
    return [("ASIO_HAS_EPOLL", "1"),
            ("ASIO_HAS_IO_URING_AS_DEFAULT", "0"),
            ("ASIO_MMSG_BACKEND_REACTIVE", "1")]


def elf_rules():
    return [("class", "ELF64"), ("machine", "AArch64"),
            ("import.sendmmsg", "UND sendmmsg@GLIBC_2.17"),
            ("import.recvmmsg", "UND recvmmsg@GLIBC_2.17")]


def read_probe(run, platform):
    lines = read_lines(run.log_path, run.encoding)
    fields = {}
    for i, l in enumerate(lines, 1):
        m = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)=(.*)$", l.strip())
        if m:
            fields.setdefault(m.group(1), []).append((i, m.group(2).strip()))
    out = []
    for name, want in probe_rules(platform):
        if name not in fields:
            raise EvidenceError("read_probe", name, run.log_path, "",
                                want, "missing", "probe macro missing",
                                "missing")
        if len(fields[name]) != 1:
            raise EvidenceError("read_probe", name, run.log_path,
                                fields[name][1][0], "single", str(len(fields[name])),
                                "probe macro duplicated", "duplicate")
        ln, got = fields[name][0]
        if got != want:
            raise EvidenceError("read_probe", name, run.log_path, ln, want, got,
                                "probe macro mismatch", "wrong_value")
        out.append((name, ln, l))
    # return (name, lineno, text) with the full line
    res = []
    for name, ln, _ in out:
        res.append((name, ln, lines[ln - 1].strip()))
    return res


def read_elf(run):
    lines = read_lines(run.log_path, run.encoding)
    text = "\n".join(lines)
    out = []
    cls = [(i, l.strip()) for i, l in enumerate(lines, 1)
           if re.search(r"^\s*Class:\s+ELF64\s*$", l)]
    mach = [(i, l.strip()) for i, l in enumerate(lines, 1)
            if re.search(r"^\s*Machine:\s+AArch64\s*$", l)]
    if len(cls) != 1 or len(mach) != 1:
        raise EvidenceError("read_elf", run.run_id, run.log_path, "",
                            "one Class: ELF64 + one Machine: AArch64",
                            "class=%d machine=%d" % (len(cls), len(mach)),
                            "ELF header mismatch", "wrong_value")
    out.append(("class", cls[0][0], cls[0][1]))
    out.append(("machine", mach[0][0], mach[1 - 1][1] if False else mach[0][1]))
    # Only the dynamic symbol table (.dynsym) proves a libc dynamic import;
    # `readelf -Ws` also prints .symtab, where the same undefined symbol
    # appears again without the version index suffix.
    dyn_lines = []
    in_dyn = False
    for i, l in enumerate(lines, 1):
        if re.match(r"^\s*Symbol table '\.dynsym'", l):
            in_dyn = True
            continue
        if re.match(r"^\s*Symbol table '", l):
            in_dyn = False
            continue
        if in_dyn:
            dyn_lines.append((i, l.strip()))
    for sym, key in (("sendmmsg", "import.sendmmsg"), ("recvmmsg", "import.recvmmsg")):
        hits = [(i, l) for i, l in dyn_lines
                if re.search(r"\bUND\s+" + sym + r"@GLIBC_2\.17\b", l) and
                "GLOBAL" in l and "FUNC" in l and "DEFAULT" in l]
        if len(hits) != 1:
            raise EvidenceError("read_elf", key, run.log_path, "",
                                "one UND " + sym + "@GLIBC_2.17",
                                "%d matches" % len(hits),
                                "ELF dynamic import mismatch", "wrong_value")
        out.append((key, hits[0][0], hits[0][1]))
    return out



# ---------------------------------------------------------------------------
# FE05: required-key reconciliation, build_index, verify_index, CLI
# ---------------------------------------------------------------------------

def _run_list():
    """Fixed run list per platform (independent of any observed files)."""
    runs = [("Debug", "configure", "command"),
            ("Debug", "build", "command"),
            ("Debug", "listing", "ctest-list"),
            ("Debug", "full-verbose", "ctest-full")]
    for i in range(1, 21):
        runs.append(("Debug", "Q06-%02d" % i, "ctest-pressure"))
        runs.append(("Debug", "Q08-%02d" % i, "ctest-pressure"))
    runs.append(("Debug", "probe-compile", "command"))
    runs.append(("Debug", "probe-run", "command"))
    runs.append(("Release", "configure", "command"))
    runs.append(("Release", "build", "command"))
    runs.append(("Release", "release", "ctest-release"))
    runs.append(("Release", "release-listing", "ctest-list"))
    runs.append(("Release", "release-fx01", "ctest-release"))
    runs.append(("Release", "release-fx01-listing", "ctest-list"))
    runs.append(("Release", "release-fixed", "ctest-release"))
    runs.append(("Release", "release-fixed-listing", "ctest-list"))
    runs.append(("Release", "probe-compile", "command"))
    runs.append(("Release", "probe-run", "command"))
    runs.append(("Debug", "consumer", "consumer"))
    runs.append(("Release", "consumer", "consumer"))
    return runs


def _platform_run_list(platform):
    runs = _run_list()
    if platform == "linux":
        runs = [r for r in runs if r[1] not in (
            "release-fixed", "release-fixed-listing",
            "probe-compile", "probe-run") or r[0] != "Release"]
        runs += [("Debug", "elf-header-only", "command"),
                 ("Debug", "elf-separate", "command")]
    return runs


def _test_list(platform):
    return list(WIN_TESTS if platform == "win" else LINUX_TESTS)


def required_keys(platform):
    """Build the required key set from the fixed run list and rule sets.

    Duplicated rule definitions are rejected before insertion."""
    if platform not in PLATFORMS:
        raise EvidenceError("required_keys", platform, "", "", "win/linux",
                            platform, "bad platform", "unexpected")
    keys = set()
    csha = "<candidate>"

    def add(cfg, rid, test, sub, rtype):
        k = Key(csha, platform, cfg, rid, test, sub, rtype)
        if k in keys:
            raise EvidenceError("required_keys", _key_str(k), "", "",
                                "unique rule", "duplicate rule definition",
                                "duplicate rule", "duplicate")
        keys.add(k)

    # command-level status keys + probe / build checks
    for cfg, rid, kind in _platform_run_list(platform):
        if kind == "command":
            add(cfg, rid, "command", "run-status", "status")
    for cfg in (CONFIGS if platform == "win" else ("Debug",)):
        for name, _ in probe_rules(platform):
            add(cfg, "probe-run", "probe", name, "actual-run")
    for cfg in CONFIGS:
        add(cfg, "build", "build", "no-c4477", "actual-run")
    if platform == "linux":
        for rid in ("elf-header-only", "elf-separate"):
            for name, _ in elf_rules():
                add("Debug", rid, "elf", name, "actual-run")

    # Debug full-verbose rules
    for r in common_rules(platform, "Debug", "full-verbose"):
        add("Debug", "full-verbose", r["test"], r["subcase"],
            r.get("record_type", "actual-run"))
    for r in platform_rules(platform, "Debug", "full-verbose"):
        add("Debug", "full-verbose", r["test"], r["subcase"],
            r.get("record_type", "actual-run"))
    for t in ("mmsg.X04.reject_missing_src", "mmsg.X04.reject_duplicate_src"):
        for sub, rtype, rx, arg in x04_rules("Debug", t):
            add("Debug", "full-verbose", t, sub, rtype)
        add("Debug", "full-verbose", t, "link", "actual-run")
        for tu in (("tu0", "tu1") if "missing" in t else ("tu2",)):
            add("Debug", "full-verbose", t, tu, "actual-run")
    for t in ("mmsg.G13", "mmsg.G13.versioned"):
        for sub, rtype, rx, exp, kind, arg in g13_rules(t, platform):
            add("Debug", "full-verbose", t, sub, rtype)
    for t in ("mmsg.Q06", "mmsg.Q08"):
        for sub, rtype, rx, exp, kind, arg in pressure_rules(t, "full-verbose",
                                                               platform):
            add("Debug", "full-verbose", t, sub, rtype)
    # Pressure repeats
    for i in range(1, 21):
        for sub, rtype, rx, exp, kind, arg in pressure_rules(
                "mmsg.Q06", "Q06-%02d" % i, platform):
            add("Debug", "Q06-%02d" % i, "mmsg.Q06", sub, rtype)
        for sub, rtype, rx, exp, kind, arg in pressure_rules(
                "mmsg.Q08", "Q08-%02d" % i, platform):
            add("Debug", "Q08-%02d" % i, "mmsg.Q08", sub, rtype)
    # Listing / execution status keys
    for name in _test_list(platform):
        add("Debug", "listing", name, "listing", "status")
        add("Debug", "full-verbose", name, "exec-status", "status")
    rel_subsets = {
        "release": ["mmsg.T03", "mmsg.Q05"],
        "release-fx01": ["mmsg.G14",
                         "mmsg.B02.compile_fail_disable_" +
                         ("iocp" if platform == "win" else "epoll"),
                         "mmsg.G14.reject_header_only_src",
                         "mmsg.X04.reject_missing_src",
                         "mmsg.X04.reject_duplicate_src"],
        "release-fixed": ["mmsg.D08", "mmsg.D10", "mmsg.C07"],
    }
    for rid, names in rel_subsets.items():
        if platform == "linux" and rid == "release-fixed":
            continue
        for name in names:
            add("Release", rid + "-listing", name, "listing", "status")
            add("Release", rid, name, "exec-status", "status")
    # Release subset rules
    for r in common_rules(platform, "Release", "release"):
        if r["test"] == "mmsg.Q05":
            add("Release", "release", r["test"], r["subcase"],
                r["record_type"])
    for t in ("mmsg.X04.reject_missing_src", "mmsg.X04.reject_duplicate_src"):
        for sub, rtype, rx, arg in x04_rules("Release", t):
            add("Release", "release-fx01", t, sub, rtype)
        add("Release", "release-fx01", t, "link", "actual-run")
        for tu in (("tu0", "tu1") if "missing" in t else ("tu2",)):
            add("Release", "release-fx01", t, tu, "actual-run")
    if platform == "win":
        for r in common_rules(platform, "Release", "release-fixed"):
            if r["test"] in ("mmsg.D08", "mmsg.D10", "mmsg.C07"):
                add("Release", "release-fixed", r["test"], r["subcase"],
                    r["record_type"])
    # Consumer rules
    for cfg in CONFIGS:
        for r in consumer_rules(cfg):
            add(cfg, "consumer", r["test"], r["subcase"],
                r.get("record_type", "actual-run"))
        for sid, _good in CONSUMER_SELFCHECKS:
            add(cfg, "consumer", "consumer", f"selfcheck.{sid}", "selfcheck")
    return keys


def _key_str(k):
    return "|".join([k.candidate_sha, k.platform, k.config, k.run_id, k.test,
                     k.subcase, k.record_type])


def _relpath(path, root):
    return os.path.relpath(path, root).replace(os.sep, "/")


def _make_obs(run, key, source_file, line_start, line_end, actual, expected,
              block_num=0, stage_file="", stage_rc=None, verdict="PASS",
              stage_command=""):
    return Observation(key=key, source_file=source_file,
                       line_start=line_start, line_end=line_end,
                       actual=actual, command_record=_relpath(run.cmd_path,
                                                              run.root),
                       rc=run.rc, expected=expected, verdict=verdict,
                       block_num=block_num, stage_file=stage_file,
                       stage_rc=stage_rc, stage_command=stage_command)


def _obs_from_rule(run, block, r):
    rx = re.compile(r["pattern"])
    hits = [(ln, t) for ln, t in block.content if rx.search(t)]
    key = "%s/%s/%s/%s/%s" % (run.platform, run.config, run.run_id,
                               r["test"], r["subcase"])
    if not hits:
        raise EvidenceError("collect_observations", key, run.log_path,
                            "%d-%d" % (block.start_line, block.end_line),
                            r["expected"], "not found", "rule line missing",
                            "missing")
    # multi-line rules (groups) may match several lines; every line checked.
    if len(hits) > 1 and not r["subcase"].endswith((".groups",)):
        raise EvidenceError("collect_observations", key, run.log_path,
                            ",".join(str(h[0]) for h in hits), "single match",
                            "%d matches" % len(hits), "rule line duplicated",
                            "duplicate")
    for ln, t in hits:
        if not r["check"](t):
            raise EvidenceError("collect_observations", key, run.log_path, ln,
                                r["expected"], t[:200], "rule value mismatch",
                                "wrong_value")
    ln, t = hits[0]
    k = Key(run.candidate_sha, run.platform, run.config, run.run_id,
            r["test"], r["subcase"], r.get("record_type", "actual-run"))
    return k, _make_obs(run, k, _relpath(run.log_path, run.root), ln, ln,
                        t.strip(), r["expected"], block_num=block.num)


def collect_observations(root, platform, candidate_sha, capture_sha,
                         runs=None):
    """Parse every required run and produce (observations, errors).

    observations: list of (Key, Observation). errors: list of EvidenceError
    with classified categories. Never overwrites duplicates.
    `capture_sha` is the capture-time tool manifest sha (cmd.json provenance).
    `runs` defaults to the fixed platform run list; tests may pass a smaller
    fixed run set (never derived from the evidence being checked)."""
    obs = []
    errors = []
    listing_names = {}
    blocks_cache = {}
    if runs is None:
        runs = _platform_run_list(platform)
    loaded = {}
    for cfg, rid, kind in runs:
        try:
            run = load_run(root, cfg, rid)
        except EvidenceError as e:
            errors.append(e)
            continue
        verrs = validate_run(run, kind, candidate_sha, capture_sha, platform)
        if verrs:
            errors.extend(verrs)
        loaded[(cfg, rid, kind)] = run

    # Derive build roots from configure runs.
    build_roots = {}
    for cfg in CONFIGS:
        run = loaded.get((cfg, "configure", "command"))
        if run is None:
            continue
        b = _opt_value(run.argv, "-B")
        if b is None:
            errors.append(EvidenceError("validate_selection", f"{cfg}/configure",
                                        run.cmd_path, "", "-B", "missing",
                                        "configure -B missing", "misplaced"))
            continue
        build_roots[cfg] = norm_path(b, platform, run.cwd)

    # FE01-R7: every run kind goes through validate_selection once, on the
    # shared build/verify read path, with the build root of its configuration.
    # Listing runs pass their parsed (num, name) list so names are checked
    # against the selection.
    for cfg, rid, kind in runs:
        run = loaded.get((cfg, rid, kind))
        if run is None or cfg not in build_roots:
            continue
        try:
            if kind == "ctest-list":
                items = parse_listing(run)
                validate_selection(run, kind, platform, cfg,
                                   build_roots[cfg], listing=items)
                listing_names[(cfg, rid)] = items
            else:
                validate_selection(run, kind, platform, cfg, build_roots[cfg])
        except EvidenceError as e:
            errors.append(e)

    # command runs: status observation
    for cfg, rid, kind in runs:
        if kind != "command":
            continue
        run = loaded.get((cfg, rid, kind))
        if run is None:
            continue
        key = Key(candidate_sha, platform, cfg, rid, "command", "run-status",
                  "status")
        obs.append((key, _make_obs(run, key, _relpath(run.log_path, root), 0,
                                   0, "rc=0", "rc=0")))

    # build C4477 check
    for cfg in CONFIGS:
        run = loaded.get((cfg, "build", "command"))
        if run is None:
            continue
        try:
            lines = read_lines(run.log_path, run.encoding)
        except EvidenceError as e:
            errors.append(e)
            continue
        bad = [(i, l) for i, l in enumerate(lines, 1) if "C4477" in l]
        key = Key(candidate_sha, platform, cfg, "build", "build",
                  "no-c4477", "actual-run")
        if bad:
            errors.append(EvidenceError("collect_observations",
                                        f"{cfg}/build/no-c4477", run.log_path,
                                        bad[0][0], "0 C4477 diagnostics",
                                        "%d C4477" % len(bad),
                                        "C4477 present", "wrong_value"))
            continue
        obs.append((key, _make_obs(run, key, _relpath(run.log_path, root),
                                   len(lines), len(lines), "c4477=0",
                                   "c4477=0")))

    # probe runs
    for cfg in (CONFIGS if platform == "win" else ("Debug",)):
        run = loaded.get((cfg, "probe-run", "command"))
        if run is None:
            continue
        try:
            for name, ln, text in read_probe(run, platform):
                key = Key(candidate_sha, platform, cfg, "probe-run", "probe",
                          name, "actual-run")
                want = dict(probe_rules(platform))[name]
                obs.append((key, _make_obs(run, key,
                                           _relpath(run.log_path, root), ln,
                                           ln, text, want)))
        except EvidenceError as e:
            errors.append(e)
    # probe-compile status key exists via command runs above (probe-compile
    # is a "command" kind run).

    # ELF runs (linux)
    if platform == "linux":
        for rid in ("elf-header-only", "elf-separate"):
            run = loaded.get(("Debug", rid, "command"))
            if run is None:
                continue
            try:
                for name, ln, text in read_elf(run):
                    key = Key(candidate_sha, platform, "Debug", rid, "elf",
                              name, "actual-run")
                    want = dict(elf_rules())[name]
                    obs.append((key, _make_obs(run, key,
                                               _relpath(run.log_path, root),
                                               ln, ln, text, want)))
            except EvidenceError as e:
                errors.append(e)

    # listing observations (selection was validated in the unified loop above)
    for cfg, rid, kind in runs:
        if kind != "ctest-list":
            continue
        run = loaded.get((cfg, rid, kind))
        if run is None or (cfg, rid) not in listing_names:
            continue
        for num, name in listing_names[(cfg, rid)]:
            key = Key(candidate_sha, platform, cfg, rid, name, "listing",
                      "status")
            obs.append((key, _make_obs(run, key, _relpath(run.log_path, root),
                                       0, 0, name, "listed")))

    def block_map(run):
        key = (run.config, run.run_id)
        if key not in blocks_cache:
            try:
                blocks_cache[key] = blocks_by_name(run)
            except EvidenceError as e:
                errors.append(e)
                blocks_cache[key] = {}
        return blocks_cache[key]

    def check_blocks(run, bm, expect_names=None):
        """Validate every block command; check names/numbers vs listing if
        given. Selection was already validated once in the unified loop."""
        for name, blk in bm.items():
            try:
                validate_block_command(blk, platform, run.config,
                                       build_roots.get(run.config, ""))
            except EvidenceError as e:
                errors.append(e)
        if expect_names is not None:
            ln = [n for _, n in expect_names]
            bn = list(bm.keys())
            if sorted(ln) != sorted(bn) or len(ln) != len(bn):
                errors.append(EvidenceError(
                    "listing-vs-exec", f"{run.config}/{run.run_id}",
                    run.log_path, "", len(ln), len(bn),
                    "listing/execution name mismatch", "misplaced"))
            # numbers must match the listing one-to-one
            num_of = {n: num for num, n in expect_names}
            for name, blk in bm.items():
                if name in num_of and num_of[name] != blk.num:
                    errors.append(EvidenceError(
                        "listing-vs-exec", f"{run.config}/{run.run_id}/{name}",
                        run.log_path, blk.start_line,
                        "number %d" % num_of[name], blk.num,
                        "block number mismatch", "misplaced"))

    def add_exec_status(run, bm, cfg, rid):
        for name, blk in bm.items():
            key = Key(candidate_sha, platform, cfg, rid, name, "exec-status",
                      "status")
            obs.append((key, _make_obs(run, key, _relpath(run.log_path, root),
                                       blk.start_line, blk.end_line,
                                       f"{name} Passed", "Passed",
                                       block_num=blk.num)))

    def add_x04(run, bm, cfg, rid):
        for t in ("mmsg.X04.reject_missing_src", "mmsg.X04.reject_duplicate_src"):
            blk = bm.get(t)
            if blk is None:
                errors.append(EvidenceError("collect_observations",
                                            f"{cfg}/{rid}/{t}", run.log_path,
                                            "", "block", "missing",
                                            "X04 block missing", "missing"))
                continue
            kind = "missing" if "missing" in t else "duplicate"
            try:
                samples, summary = read_x04_samples(blk)
                for a, b, d in samples:
                    key = Key(candidate_sha, platform, cfg, rid, t,
                              f"{d['kind']}:{d['id']}", "selfcheck")
                    joined = "\n".join(x for l, x in blk.content
                                       if a <= l <= b)
                    want = next((inp for k, s, ee, es, el, inp in X04_SAMPLES
                                 if k == d["kind"] and s == d["id"]), "")
                    obs.append((key, _make_obs(
                        run, key, _relpath(run.log_path, root), a, b, joined,
                        want, block_num=blk.num)))
                sln, stext = summary
                skey = Key(candidate_sha, platform, cfg, rid, t,
                           "selfcheck.summary", "selfcheck")
                obs.append((skey, _make_obs(
                    run, skey, _relpath(run.log_path, root), sln, sln,
                    stext.strip(), "80/80 matched", block_num=blk.num)))
                detail = x04_link_detail(blk, kind)
                vln = detail["verdict_line"]
                lln = detail["matched_line"]
                lkey = Key(candidate_sha, platform, cfg, rid, t, "link",
                           "actual-run")
                ltext = next((x for l, x in blk.content if l == lln), "")
                link_tag = "missing_src" if kind == "missing" else "duplicate_src"
                obs.append((lkey, _make_obs(
                    run, lkey, _relpath(run.log_path, root), lln, lln,
                    ltext.strip(),
                    "%s verdict=%s (%s)" % (
                        "FX01 X04 " + link_tag, detail["verdict_symbol"],
                        detail["diag_code"]), block_num=blk.num)))
                stages = dict(x04_stage_checks(run, kind))
                # Independent TU records from the raw sub-stages (never the
                # outer rc=0): missing -> tu0 (missing_src.log hit line,
                # nonzero) + tu1 (with_src build 0, with_src_ctest consumer
                # ok line, 0); duplicate -> tu2 (duplicate_src.log hit line,
                # nonzero).
                tag = "missing_src" if kind == "missing" else "duplicate_src"
                if kind == "missing":
                    st = stages["missing_src.log"]
                    out_lines = st["output"].split("\n")
                    hit_idx = None
                    for idx, sl in enumerate(out_lines):
                        code, field = _x04_diag_head(sl, run.platform, kind)
                        if code is not None and field == detail["verdict_symbol"]:
                            hit_idx = idx
                            break
                    if hit_idx is None:
                        raise EvidenceError(
                            "collect_observations", f"{cfg}/{rid}/{t}/tu0",
                            st["path"], st["line"], "diagnostic line",
                            "missing", "tu0 diagnostic line missing",
                            "wrong_value")
                    st_abs = st["path"]
                    st_rel = _relpath(st_abs, root)
                    st_line = st["line"] + 1 + hit_idx
                    t0key = Key(candidate_sha, platform, cfg, rid, t, "tu0",
                                "actual-run")
                    obs.append((t0key, _make_obs(
                        run, t0key, st_rel, st_line, st_line,
                        out_lines[hit_idx].strip(),
                        "%s rc!=0 %s %s" % (tag, detail["diag_code"],
                                            detail["verdict_symbol"]),
                        block_num=blk.num, stage_file=st_rel,
                        stage_rc=st["rc"], stage_command=st["command"])))
                    wst = stages["with_src.log"]
                    cst = stages["with_src_ctest.log"]
                    cst_rel = _relpath(cst["path"], root)
                    cst_line = cst["consumer_ok_line"]
                    t1key = Key(candidate_sha, platform, cfg, rid, t, "tu1",
                                "actual-run")
                    obs.append((t1key, _make_obs(
                        run, t1key, cst_rel, cst_line, cst_line,
                        cst["consumer_ok_text"].strip(),
                        "with_src rc=0 and with_src_ctest rc=0 consumer ok",
                        block_num=blk.num, stage_file=cst_rel,
                        stage_rc=cst["rc"], stage_command=cst["command"])))
                else:
                    st = stages["duplicate_src.log"]
                    out_lines = st["output"].split("\n")
                    hit_idx = None
                    for idx, sl in enumerate(out_lines):
                        code, field = _x04_diag_head(sl, run.platform, kind)
                        if code is not None and field == detail["verdict_symbol"]:
                            hit_idx = idx
                            break
                    if hit_idx is None:
                        raise EvidenceError(
                            "collect_observations", f"{cfg}/{rid}/{t}/tu2",
                            st["path"], st["line"], "diagnostic line",
                            "missing", "tu2 diagnostic line missing",
                            "wrong_value")
                    st_rel = _relpath(st["path"], root)
                    st_line = st["line"] + 1 + hit_idx
                    t2key = Key(candidate_sha, platform, cfg, rid, t, "tu2",
                                "actual-run")
                    obs.append((t2key, _make_obs(
                        run, t2key, st_rel, st_line, st_line,
                        out_lines[hit_idx].strip(),
                        "%s rc!=0 %s %s" % (tag, detail["diag_code"],
                                            detail["verdict_symbol"]),
                        block_num=blk.num, stage_file=st_rel,
                        stage_rc=st["rc"], stage_command=st["command"])))
            except EvidenceError as e:
                e.key = f"{e.key}" if e.key else f"{cfg}/{rid}/{t}"
                errors.append(e)
        if "mmsg.G14.reject_header_only_src" in bm:
            try:
                g14_stage_check(run)
            except EvidenceError as e:
                errors.append(e)

    # full-verbose
    fv = loaded.get(("Debug", "full-verbose", "ctest-full"))
    if fv is not None:
        bm = block_map(fv)
        check_blocks(fv, bm, listing_names.get(("Debug", "listing")))
        add_exec_status(fv, bm, "Debug", "full-verbose")
        all_rules = common_rules(platform, "Debug", "full-verbose") + \
            platform_rules(platform, "Debug", "full-verbose")
        for r in all_rules:
            blk = bm.get(r["test"])
            if blk is None:
                errors.append(EvidenceError(
                    "collect_observations",
                    f"Debug/full-verbose/{r['test']}/{r['subcase']}",
                    fv.log_path, "", "block", "missing", "test block missing",
                    "missing"))
                continue
            try:
                k, o = _obs_from_rule(fv, blk, r)
                obs.append((k, o))
            except EvidenceError as e:
                errors.append(e)
        if "mmsg.Q02" in bm:
            try:
                check_q02_sequences(bm["mmsg.Q02"])
            except EvidenceError as e:
                errors.append(e)
        add_x04(fv, bm, "Debug", "full-verbose")
        for t in ("mmsg.G13", "mmsg.G13.versioned"):
            blk = bm.get(t)
            if blk is None:
                errors.append(EvidenceError("collect_observations",
                                            f"Debug/full-verbose/{t}",
                                            fv.log_path, "", "block",
                                            "missing", "G13 block missing",
                                            "missing"))
                continue
            try:
                pos = read_g13(blk, platform)
                for sub, (lineno, idx) in pos.items():
                    rtype, exp = next(
                        (rt, e) for s, rt, rx, e, kind, arg in
                        g13_rules(t, platform) if s == sub)
                    key = Key(candidate_sha, platform, "Debug",
                              "full-verbose", t, sub, rtype)
                    obs.append((key, _make_obs(
                        fv, key, _relpath(fv.log_path, root), lineno, lineno,
                        blk.content[idx][1].strip(), exp,
                        block_num=blk.num)))
            except EvidenceError as e:
                errors.append(e)
        for t in ("mmsg.Q06", "mmsg.Q08"):
            blk = bm.get(t)
            if blk is None:
                errors.append(EvidenceError("collect_observations",
                                            f"Debug/full-verbose/{t}",
                                            fv.log_path, "", "block",
                                            "missing", "pressure block missing",
                                            "missing"))
                continue
            try:
                found = read_pressure(blk, platform)
                for sub, (lineno, actual) in found.items():
                    rtype, exp = next(
                        (rt, e) for s, rt, rx, e, kind, arg in pressure_rules(
                            t, "full-verbose", platform) if s == sub)
                    key = Key(candidate_sha, platform, "Debug",
                              "full-verbose", t, sub, rtype)
                    obs.append((key, _make_obs(
                        fv, key, _relpath(fv.log_path, root), lineno, lineno,
                        actual, exp, block_num=blk.num)))
            except EvidenceError as e:
                errors.append(e)

    # Pressure repeats: each run executes exactly the one Q06/Q08 pair taken
    # from the Debug listing (number and full name), nothing else.
    dbg_listing = listing_names.get(("Debug", "listing")) or []
    for i in range(1, 21):
        for t, rid in (("mmsg.Q06", "Q06-%02d" % i),
                       ("mmsg.Q08", "Q08-%02d" % i)):
            run = loaded.get(("Debug", rid, "ctest-pressure"))
            if run is None:
                continue
            bm = block_map(run)
            blk = bm.get(t)
            if blk is None:
                errors.append(EvidenceError(
                    "collect_observations", f"Debug/{rid}/{t}", run.log_path,
                    "", "block", "missing", "pressure block missing",
                    "missing"))
                continue
            pair = [(num, name) for num, name in dbg_listing if name == t]
            if len(pair) != 1:
                errors.append(EvidenceError(
                    "listing-vs-exec", f"Debug/{rid}/{t}", run.log_path, "",
                    "one listing pair for " + t, "%d pairs" % len(pair),
                    "pressure listing pair missing or duplicated", "misplaced"))
                continue
            try:
                check_blocks(run, bm, pair)
                found = read_pressure(blk, platform)
                for sub, (lineno, actual) in found.items():
                    rtype, exp = next(
                        (rt, e) for s, rt, rx, e, kind, arg in pressure_rules(
                            t, rid, platform) if s == sub)
                    key = Key(candidate_sha, platform, "Debug", rid, t, sub,
                              rtype)
                    obs.append((key, _make_obs(
                        run, key, _relpath(run.log_path, root), lineno, lineno,
                        actual, exp, block_num=blk.num)))
            except EvidenceError as e:
                errors.append(e)

    # Release runs
    for rid, kind in (("release", "ctest-release"),
                      ("release-fx01", "ctest-release"),
                      ("release-fixed", "ctest-release")):
        if platform == "linux" and rid == "release-fixed":
            continue
        run = loaded.get(("Release", rid, kind))
        if run is None:
            continue
        bm = block_map(run)
        listing = listing_names.get(("Release", rid + "-listing"))
        try:
            check_blocks(run, bm, listing)
        except EvidenceError as e:
            errors.append(e)
        add_exec_status(run, bm, "Release", rid)
        if rid == "release":
            for r in common_rules(platform, "Release", "release"):
                if r["test"] != "mmsg.Q05":
                    continue
                blk = bm.get(r["test"])
                if blk is None:
                    errors.append(EvidenceError(
                        "collect_observations", f"Release/release/{r['test']}",
                        run.log_path, "", "block", "missing",
                        "Q05 block missing", "missing"))
                    continue
                try:
                    k, o = _obs_from_rule(run, blk, r)
                    obs.append((k, o))
                except EvidenceError as e:
                    errors.append(e)
        elif rid == "release-fx01":
            add_x04(run, bm, "Release", "release-fx01")
        else:
            for r in common_rules(platform, "Release", "release-fixed"):
                if r["test"] not in ("mmsg.D08", "mmsg.D10", "mmsg.C07"):
                    continue
                blk = bm.get(r["test"])
                if blk is None:
                    errors.append(EvidenceError(
                        "collect_observations",
                        f"Release/release-fixed/{r['test']}", run.log_path, "",
                        "block", "missing", "fixed block missing", "missing"))
                    continue
                try:
                    k, o = _obs_from_rule(run, blk, r)
                    obs.append((k, o))
                except EvidenceError as e:
                    errors.append(e)

    # Consumer runs
    for cfg in CONFIGS:
        run = loaded.get((cfg, "consumer", "consumer"))
        if run is None:
            continue
        try:
            crules = {r["subcase"]: r for r in consumer_rules(cfg)}
            for sub, rtype, ln, text in read_consumer(run):
                key = Key(candidate_sha, platform, cfg, "consumer",
                          "consumer", sub, rtype)
                exp = crules.get(sub, {}).get("expected", sub)
                obs.append((key, _make_obs(
                    run, key, _relpath(run.log_path, root), ln, ln, text,
                    exp)))
        except EvidenceError as e:
            errors.append(e)
    return obs, errors


def compare(required, observations, errors):
    """Compare required keys against observations using multi-valued buckets.

    Returns (stats, problems) where stats has required/found and the six
    error categories; problems is a list of (category, key_or_str, detail)."""
    by_key = {}
    for k, o in observations:
        by_key.setdefault(k, []).append(o)
    err_by_key = {}
    extra_errors = []
    for e in errors:
        k = None
        # collect_observations errors carry a string key; match to required
        # keys when the string encodes config/run/test/subcase.
        for rk in required:
            if e.key and (e.key == _key_str(rk) or
                          e.key == "%s/%s/%s/%s" % (rk.platform, rk.config,
                                                    rk.run_id, rk.test) or
                          e.key == "%s/%s/%s/%s/%s" % (rk.platform, rk.config,
                                                       rk.run_id, rk.test,
                                                       rk.subcase) or
                          e.key.endswith("/" + rk.test + "/" + rk.subcase)):
                k = rk
                break
        if k is not None:
            err_by_key.setdefault(k, []).append(e)
        else:
            extra_errors.append(e)
    stats = {"required": len(required), "found": 0, "missing": 0,
             "duplicate": 0, "unexpected": 0, "misplaced": 0,
             "wrong_value": 0, "bad_source": 0}
    problems = []
    for k in sorted(required, key=lambda x: (x.config, x.run_id, x.test,
                                             x.subcase)):
        cands = by_key.get(k, [])
        errs = err_by_key.get(k, [])
        if errs:
            cat = errs[0].category
            if cat == "missing" and not cands:
                stats["missing"] += 1
            else:
                stats[cat] = stats.get(cat, 0) + 1
            problems.append((cat, _key_str(k), str(errs[0])))
            continue
        if not cands:
            stats["missing"] += 1
            problems.append(("missing", _key_str(k), "required key not observed"))
            continue
        if len(cands) > 1:
            stats["duplicate"] += 1
            problems.append(("duplicate", _key_str(k),
                             "%d observations" % len(cands)))
            continue
        o = cands[0]
        if o is None:
            stats["missing"] += 1
            problems.append(("missing", _key_str(k), "none"))
            continue
        stats["found"] += 1
    for k in by_key:
        if k not in required:
            stats["unexpected"] += 1
            problems.append(("unexpected", _key_str(k), "not in required set"))
    for e in extra_errors:
        cat = e.category
        stats[cat] = stats.get(cat, 0) + 1
        problems.append((cat, e.key or e.stage, str(e)))
    return stats, problems


def _is_clean(stats):
    return (stats["required"] > 0 and stats["found"] == stats["required"] and
            all(stats[c] == 0 for c in CATEGORIES))


def _stats_line(stats):
    return ("STATS required=%d found=%d missing=%d duplicate=%d unexpected=%d "
            "misplaced=%d wrong_value=%d bad_source=%d" % (
                stats["required"], stats["found"], stats["missing"],
                stats["duplicate"], stats["unexpected"], stats["misplaced"],
                stats["wrong_value"], stats["bad_source"]))


def _record_dict(k, o, csha, tsha):
    return {
        "key": dataclasses.asdict(k),
        "candidate_sha256": csha,
        "tool_sha256": tsha,
        "record_type": k.record_type,
        "source_file": o.source_file,
        "line_start": o.line_start,
        "line_end": o.line_end,
        "actual": o.actual,
        "expected": o.expected,
        "verdict": o.verdict,
        "command_record": o.command_record,
        "rc": o.rc,
        "block_num": o.block_num,
        "stage_file": o.stage_file,
        "stage_rc": o.stage_rc,
        "stage_command": o.stage_command,
    }


def build_index(required, observations, errors, candidate_sha, tool_sha,
                index_dir, platform, write=True):
    """Build INDEX.jsonl/INDEX.txt only when the full evidence set is clean."""
    stats, problems = compare(required, observations, errors)
    if not _is_clean(stats):
        if write:
            os.makedirs(index_dir, exist_ok=True)
            for fn in ("INDEX.jsonl", "INDEX.txt"):
                p = os.path.join(index_dir, fn)
                if os.path.exists(p):
                    os.remove(p)
        return None, stats, problems
    by_key = {}
    for k, o in observations:
        if k in required and len(by_key.get(k, [])) == 0:
            by_key[k] = [o]
    lines = []
    txt_lines = ["candidate=%s tool=%s platform=%s" % (candidate_sha, tool_sha,
                                                       platform),
                 _stats_line(stats)]
    for k in sorted(required, key=lambda x: (x.config, x.run_id, x.test,
                                             x.subcase)):
        o = by_key[k][0]
        rec = _record_dict(k, o, candidate_sha, tool_sha)
        lines.append(json.dumps(rec, ensure_ascii=False))
        txt_lines.append("%s | %s | %s | %s | %s | %s:%d | %s | rc=%d | %s" % (
            k.config, k.run_id, k.test, k.subcase, k.record_type,
            o.source_file, o.line_start, o.command_record, o.rc,
            o.actual[:160].replace("\n", "\\n")))
    if write:
        os.makedirs(index_dir, exist_ok=True)
        with open(os.path.join(index_dir, "INDEX.jsonl"), "w",
                  encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        with open(os.path.join(index_dir, "INDEX.txt"), "w",
                  encoding="utf-8", newline="\n") as f:
            f.write("\n".join(txt_lines) + "\n")
    return list(by_key.values()), stats, problems


def _new_stats(required):
    return {"required": len(required), "found": 0, "missing": 0,
            "duplicate": 0, "unexpected": 0, "misplaced": 0,
            "wrong_value": 0, "bad_source": 0}


def verify_index(root, platform, candidate_sha, capture_sha, readback_sha,
                 index_dir, req=None, runs=None, collector=None):
    """Read-only re-verification: rebuild the required set from rules, re-read
    all raw evidence, re-parse each indexed line span, and compare every
    field of every INDEX.jsonl record. Never writes.

    `req`/`runs` default to the full platform rule set and run list; tests
    may pass a small fixed rule set and run list (never derived from the
    index being verified). Index-level problems are classified into the same
    six categories as the evidence errors and make the verification fail."""
    if req is None:
        req = required_keys(platform)
    req = set(Key(candidate_sha, k.platform, k.config, k.run_id, k.test,
                  k.subcase, k.record_type) for k in req)
    jl = os.path.join(index_dir, "INDEX.jsonl")
    if not os.path.exists(jl):
        return False, _new_stats(req), "index missing: " + jl
    index_recs = []
    try:
        for i, l in enumerate(read_lines(jl, "utf-8"), 1):
            if l.strip():
                try:
                    index_recs.append((i, json.loads(l)))
                except Exception as e:
                    return False, _new_stats(req), \
                        "bad index json line %d: %s" % (i, e)
    except EvidenceError as e:
        return False, _new_stats(req), str(e)
    if collector is not None:
        obs, errors = collector(root, platform, candidate_sha, capture_sha)
    else:
        obs, errors = collect_observations(root, platform, candidate_sha,
                                           capture_sha, runs=runs)
    stats, problems = compare(req, obs, errors)
    obs_by_key = {}
    for k, o in obs:
        obs_by_key.setdefault(k, []).append(o)
    bad = []  # (category, lineno, message)
    seen = set()
    # Track per-key index findings so counts are not double-reported.
    for i, rec in index_recs:
        if not isinstance(rec, dict):
            bad.append(("bad_source", i, "record is not an object"))
            continue
        kd = rec.get("key")
        if not isinstance(kd, dict):
            bad.append(("bad_source", i, "key missing"))
            continue
        try:
            k = Key(kd["candidate_sha"], kd["platform"], kd["config"],
                    kd["run_id"], kd["test"], kd["subcase"],
                    kd["record_type"])
        except Exception:
            bad.append(("bad_source", i, "key fields incomplete"))
            continue
        if k in seen:
            bad.append(("duplicate", i, "duplicate index key " + _key_str(k)))
            continue
        seen.add(k)
        if k not in req:
            bad.append(("unexpected", i, "unexpected index key " + _key_str(k)))
            continue
        if rec.get("candidate_sha256") != candidate_sha:
            bad.append(("bad_source", i,
                        "record candidate sha mismatch " + _key_str(k)))
            continue
        if rec.get("tool_sha256") != readback_sha:
            bad.append(("bad_source", i,
                        "record tool sha is not the readback tool sha " +
                        _key_str(k)))
            continue
        if rec.get("record_type") != k.record_type:
            bad.append(("wrong_value", i,
                        "record_type field mismatch " + _key_str(k)))
            continue
        if rec.get("verdict") != "PASS":
            bad.append(("wrong_value", i, "verdict not PASS " + _key_str(k)))
            continue
        cands = obs_by_key.get(k, [])
        if len(cands) != 1:
            cat = "duplicate" if len(cands) > 1 else "missing"
            bad.append((cat, i, "observation count %d for %s" % (
                len(cands), _key_str(k))))
            continue
        o = cands[0]
        want = _record_dict(k, o, candidate_sha, readback_sha)
        field_cat = {
            "expected": "wrong_value", "actual": "wrong_value",
            "verdict": "wrong_value", "rc": "wrong_value",
            "stage_rc": "wrong_value", "block_num": "wrong_value",
            "record_type": "wrong_value",
            "source_file": "misplaced", "command_record": "misplaced",
            "line_start": "misplaced", "line_end": "misplaced",
            "stage_file": "misplaced", "stage_command": "misplaced",
        }
        failed = False
        for field in ("source_file", "line_start", "line_end", "actual",
                      "expected", "command_record", "rc", "block_num",
                      "stage_file", "stage_rc", "stage_command"):
            if rec.get(field) != want[field]:
                bad.append((field_cat[field], i, "%s mismatch: index=%r actual=%r for %s" % (
                    field, rec.get(field), want[field], _key_str(k))))
                failed = True
                break
        if failed:
            continue
        # Re-open the raw file and re-parse the indexed span.
        raw = os.path.join(root, o.source_file)
        try:
            lines = read_lines(raw, "utf-8")
        except EvidenceError as e:
            bad.append(("bad_source", i, "bad_source: " + str(e)))
            continue
        if k.record_type in ("actual-run", "selfcheck") and \
                k.subcase == "no-c4477":
            # Synthetic whole-log assertion: rc=0 and no C4477 anywhere.
            if rec["rc"] != 0 or rec["actual"] != "c4477=0" or \
                    rec["line_end"] != len(lines) or \
                    any("C4477" in l for l in lines):
                bad.append(("wrong_value", i,
                            "no-c4477 raw mismatch " + _key_str(k)))
        elif k.record_type in ("actual-run", "selfcheck"):
            if rec["line_start"] < 1 or rec["line_end"] > len(lines):
                bad.append(("misplaced", i,
                            "line span out of range " + _key_str(k)))
                continue
            span = []
            for l in lines[rec["line_start"] - 1:rec["line_end"]]:
                # Outer CTest logs prefix every block line with "<num>: ";
                # stage logs (stage_file set) are raw and keep their own
                # text verbatim.
                if not rec.get("stage_file"):
                    mm = re.match(r"^\d+: (.*)$", l)
                    span.append(mm.group(1) if mm else l)
                else:
                    span.append(l)
            stripped = "\n".join(span)
            if rec["actual"] not in stripped:
                bad.append(("wrong_value", i,
                            "actual not in raw span " + _key_str(k)))
            if rec.get("stage_file"):
                try:
                    slines = read_lines(raw, "utf-8")
                except EvidenceError as e:
                    bad.append(("bad_source", i, "stage file unreadable: " + str(e)))
                    continue
                if not (1 <= rec["line_start"] <= len(slines)):
                    bad.append(("misplaced", i,
                                "stage line out of range " + _key_str(k)))
                elif rec.get("stage_command") and rec["stage_command"] not in slines[0]:
                    bad.append(("misplaced", i,
                                "stage command does not match stage log " +
                                _key_str(k)))
        elif k.subcase == "listing":
            llines = read_lines(raw, "utf-8")
            if not any(k.test in l for l in llines):
                bad.append(("wrong_value", i,
                            "listing name not in raw " + _key_str(k)))
        elif k.subcase == "exec-status":
            if rec["line_end"] > len(lines):
                bad.append(("misplaced", i,
                            "exec-status range " + _key_str(k)))
            elif ("Start" not in lines[rec["line_start"] - 1] or
                  k.test not in lines[rec["line_start"] - 1] or
                  "Passed" not in lines[rec["line_end"] - 1]):
                bad.append(("misplaced", i,
                            "exec-status raw mismatch " + _key_str(k)))
        elif k.subcase == "run-status":
            if rec["rc"] != 0 or rec["actual"] != "rc=0":
                bad.append(("wrong_value", i,
                            "run-status rc mismatch " + _key_str(k)))
    missing_keys = req - seen
    for k in sorted(missing_keys, key=_key_str):
        bad.append(("missing", 0, "required key missing from index " + _key_str(k)))
    # Fold index-level findings into the six-category stats (evidence stats
    # already counted missing/unexpected/duplicate for evidence problems; keep
    # the index findings as additional classified counts).
    for cat, _ln, _msg in bad:
        stats[cat] = stats.get(cat, 0) + 1
    if bad or not _is_clean(stats) or errors:
        msgs = []
        for e in errors[:20]:
            msgs.append("ERROR: %s" % e)
        for p in problems[:20]:
            msgs.append("PROBLEM %s: %s %s" % p)
        for cat, i, m in bad[:40]:
            msgs.append("INDEX line %d [%s]: %s" % (i, cat, m))
        return False, stats, "\n".join(msgs) + "\n" + _stats_line(stats)
    return True, stats, "VERIFY OK: %s index_rows=%d" % (
        _stats_line(stats), len(index_recs))


def _cmd_common(parser):
    parser.add_argument("--root", required=True)
    parser.add_argument("--candidate", required=True)
    parser.add_argument("--tools", required=True)
    parser.add_argument("--platform", required=True, choices=PLATFORMS)


def cmd_capture(args):
    argv = list(args.command)
    if argv and argv[0] == "--":
        argv = argv[1:]
    try:
        rc = capture_run(args, argv)
    except EvidenceError as e:
        print("CAPTURE FAILED: %s" % e, file=sys.stderr)
        return 2
    return rc


def cmd_build(args):
    try:
        csha = manifest_sha(args.candidate)
        readback, capture = tool_identity(args.tools)
        req = required_keys(args.platform)
        req = set(Key(csha, k.platform, k.config, k.run_id, k.test, k.subcase,
                      k.record_type) for k in req)
        obs, errors = collect_observations(args.root, args.platform, csha,
                                           capture)
        built, stats, problems = build_index(req, obs, errors, csha, readback,
                                             args.index, args.platform)
    except EvidenceError as e:
        print("BUILD FAILED: %s" % e, file=sys.stderr)
        return 1
    if built is None:
        for e in errors:
            print("ERROR: %s" % e, file=sys.stderr)
        for cat, key, why in problems[:60]:
            print("PROBLEM %s: %s %s" % (cat, key, why), file=sys.stderr)
        print(_stats_line(stats))
        return 1
    print(_stats_line(stats))
    return 0


def cmd_verify(args):
    try:
        csha = manifest_sha(args.candidate)
        readback, capture = tool_identity(args.tools)
        ok, stats, msg = verify_index(args.root, args.platform, csha, capture,
                                      readback, args.index)
        if not ok:
            print("VERIFY FAILED: %s" % msg, file=sys.stderr)
            return 1
        print("%s tool=%s" % (msg, readback))
        return 0
    except EvidenceError as e:
        print("VERIFY FAILED: %s" % e, file=sys.stderr)
        return 1


def main(argv=None):
    ap = argparse.ArgumentParser(prog="fx_evidence.py")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("capture")
    _cmd_common(p)
    p.add_argument("--config", required=True, choices=CONFIGS)
    p.add_argument("--run", required=True)
    p.add_argument("command", nargs=argparse.REMAINDER)
    p.set_defaults(func=cmd_capture)
    for name, fn in (("build", cmd_build), ("verify", cmd_verify)):
        p = sub.add_parser(name)
        _cmd_common(p)
        p.add_argument("--index", required=True)
        p.set_defaults(func=fn)
    args = ap.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
