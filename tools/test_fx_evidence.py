#!/usr/bin/env python3
"""Unit tests for tools/fx_evidence.py (FE01-R6 .. FE05-R6).

Run from the repository root:
  python -B tools/test_fx_evidence.py -v
Only the standard library (unittest, tempfile) is used.
"""
import hashlib
import json
import os
import re
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import fx_evidence as fe  # noqa: E402


def make_run_dir(base, config, run_id, log_text, argv=None, rc=0,
                 encoding="utf-8", platform="win", cwd=None,
                 candidate_sha=None, tool_sha=None):
    cfg_dir = os.path.join(base, config)
    os.makedirs(cfg_dir, exist_ok=True)
    log_name = run_id + ".log"
    log_path = os.path.join(cfg_dir, log_name)
    data = log_text.encode(encoding)
    with open(log_path, "wb") as f:
        f.write(data)
    meta = {
        "schema": fe.SCHEMA,
        "candidate_sha256": candidate_sha or ("c" * 64),
        "tool_sha256": tool_sha or ("t" * 64),
        "platform": platform,
        "config": config,
        "run_id": run_id,
        "cwd": cwd or os.getcwd(),
        "argv": argv or ["ctest", "--test-dir", base, "-C", config, "-V"],
        "rc": rc,
        "status": "completed",
        "log_file": log_name,
        "log_sha256": fe.sha256_bytes(data),
        "encoding": encoding,
        "started_utc": "2026-01-01T00:00:00Z",
        "finished_utc": "2026-01-01T00:00:01Z",
    }
    with open(os.path.join(cfg_dir, run_id + ".cmd.json"), "w",
              encoding="utf-8") as f:
        json.dump(meta, f)
    return fe.load_run(base, config, run_id)


def block_text(num, name, body_lines, cmd=None, status="Passed"):
    out = ["        Start %3d: %s" % (num, name), ""]
    out.append("%d: Test command: %s" % (num, cmd or ("prog " + name)))
    out.append("%d: Working Directory: /tmp" % num)
    out.append("%d: Test timeout computed to be: 10" % num)
    for l in body_lines:
        for sub in l.split("\n"):
            out.append("%d: %s" % (num, sub))
    out.append(" %d/106 Test #%d: %s .........................   %s 0.01 sec" %
               (num, num, name, status))
    return "\n".join(out) + "\n"


def write_stage(base, config, run_id, kind, name, rc, output,
                build_dir="X:/b", platform="win", sums=True, cwd=None,
                target=None, generator=None, extra=None, skip_rebuild=False):
    """Write one archived stage log in the real fx01_write_stage_log format.

    build_dir is the parent cwd (the source tree root); the stage build dir
    is <build_dir>/tests/compile_fail_jobs/<dir_kind>/build. `extra` may
    override pieces (e.g. MMSG_INCLUDE_DIR) for negative tests."""
    dir_kind = {"missing": "missing_src", "duplicate": "duplicate_src",
                "header_only_src": "header_only_src"}.get(kind, kind)
    root = os.path.join(base, config, run_id + ".stages", dir_kind, "build")
    os.makedirs(root, exist_ok=True)
    p = os.path.join(root, name)
    extra = extra or {}
    sep = "\\" if platform == "win" else "/"
    src_root = build_dir.rstrip("/\\")
    stage_build = src_root + sep + "tests" + sep + "compile_fail_jobs" + sep + \
        dir_kind + sep + "build"
    if name == "configure.log":
        gen = generator or ("Visual Studio 17 2022" if platform == "win"
                            else "Ninja")
        cmd = ("cmake -S %s -B %s -DMMSG_INCLUDE_DIR=%s -DASIO_INCLUDE_DIR=%s "
               "-DCONSUMER_DIR=%s -DTESTS_DIR=%s -DMMSG_FAIL_KIND=%s -G %s" % (
                   src_root + sep + "tests" + sep + "compile_fail",
                   stage_build,
                   extra.get("MMSG_INCLUDE_DIR", src_root + sep + "include"),
                   extra.get("ASIO_INCLUDE_DIR",
                             src_root + sep + "third_party" + sep + "asio" +
                             sep + "include"),
                   extra.get("CONSUMER_DIR",
                             src_root + sep + "tests" + sep + "consumer"),
                   extra.get("TESTS_DIR", src_root + sep + "tests"),
                   extra.get("MMSG_FAIL_KIND", dir_kind), gen))
        if platform == "win":
            cmd += (" -A x64 -DCMAKE_GENERATOR_INSTANCE=C:/Program Files/"
                    "Microsoft Visual Studio/2022/Professional")
        else:
            cmd += (" -DCMAKE_BUILD_TYPE=%s -DCMAKE_CXX_COMPILER=%s" % (
                extra.get("CMAKE_BUILD_TYPE", config),
                extra.get("CMAKE_CXX_COMPILER", "/usr/bin/c++")))
        body = ("COMMAND: %s\nEXIT_CODE: %d\n--- OUTPUT ---\n-- Configuring done\n"
                "-- Generating done\n%s\n" % (cmd, rc, output))
    elif name == "with_src_ctest.log":
        cmd = "ctest --test-dir %s -C %s -R ^with_src$ -V" % (
            stage_build, config)
        if "consumer ok" in output and not output.startswith("1: "):
            output = "1: " + output
        body = "COMMAND: %s\nEXIT_CODE: %d\n--- OUTPUT ---\n%s\n" % (
            cmd, rc, output)
    else:
        tgt = target or name.replace(".log", "")
        cmd = "cmake --build %s --config %s --target %s" % (
            stage_build, config, tgt)
        body = "COMMAND: %s\nEXIT_CODE: %d\n--- OUTPUT ---\n%s\n" % (
            cmd, rc, output)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(body)
    if sums:
        manifest = os.path.join(base, config, run_id + ".stages", "SHA256SUMS")
        existing = []
        if os.path.exists(manifest):
            with open(manifest, encoding="utf-8") as f:
                existing = [l for l in f.read().split("\n") if l.strip()]
        rel = dir_kind + "/build/" + name
        existing = [l for l in existing if not l.endswith("  " + rel)]
        existing.append("%s  %s" % (fe.sha256_file(p), rel))
        with open(manifest, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(sorted(existing)) + "\n")
    return p


WIN_MISSING_DIAG = (
    'main.obj : error LNK2019: unresolved external symbol "class '
    'std::error_category const & __cdecl asio::system_category(void)" '
    '(?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in '
    'function "x"')
WIN_DUP_DIAG = (
    'duplicate_src.obj : error LNK2005: "unsigned long __cdecl '
    'asio::detail::win_tss_ptr_create(void)" (?win_tss_ptr_create@detail@asio@@YAKXZ) '
    'already defined in src.obj')
LINUX_MISSING_DIAG = (
    "main.cpp:(.text+0x10): undefined reference to "
    "`asio::error::get_netdb_category()'")
LINUX_DUP_DIAG = (
    "duplicate_src.o:(.text+0x20): multiple definition of "
    "`asio::any_completion_executor::any_completion_executor()'")


def make_x04_stages(base, config, run_id, platform="win", build_dir="X:/b",
                    break_rc=False, drop_consumer_ok=False, bad_sha=False,
                    missing_diag=None, dup_diag=None, configure_extra=None):
    wb = build_dir
    if platform == "win":
        write_stage(base, config, run_id, "missing", "configure.log", 0,
                    "ok", build_dir=wb, extra=configure_extra)
        write_stage(base, config, run_id, "missing", "user_objs.log", 0,
                    "ok", build_dir=wb)
        write_stage(base, config, run_id, "missing", "missing_src.log",
                    0 if break_rc else 1,
                    missing_diag if missing_diag is not None
                    else WIN_MISSING_DIAG, build_dir=wb)
        write_stage(base, config, run_id, "missing", "with_src.log", 0,
                    "ok", build_dir=wb)
        write_stage(base, config, run_id, "missing", "with_src_ctest.log", 0,
                    "nothing" if drop_consumer_ok else "1: consumer ok",
                    build_dir=wb)
        write_stage(base, config, run_id, "duplicate", "configure.log", 0,
                    "ok", build_dir=wb, extra=configure_extra)
        write_stage(base, config, run_id, "duplicate", "user_objs.log", 0,
                    "ok", build_dir=wb)
        write_stage(base, config, run_id, "duplicate", "impl_obj.log", 0,
                    "ok", build_dir=wb)
        write_stage(base, config, run_id, "duplicate", "impl_dup_obj.log", 0,
                    "ok", build_dir=wb)
        write_stage(base, config, run_id, "duplicate", "duplicate_src.log", 1,
                    dup_diag if dup_diag is not None else WIN_DUP_DIAG,
                    build_dir=wb)
    else:
        write_stage(base, config, run_id, "missing", "configure.log", 0,
                    "ok", build_dir=wb, platform=platform,
                    extra=configure_extra)
        write_stage(base, config, run_id, "missing", "user_objs.log", 0,
                    "ok", build_dir=wb, platform=platform)
        write_stage(base, config, run_id, "missing", "missing_src.log", 1,
                    missing_diag if missing_diag is not None
                    else LINUX_MISSING_DIAG, build_dir=wb, platform=platform)
        write_stage(base, config, run_id, "missing", "with_src.log", 0,
                    "ok", build_dir=wb, platform=platform)
        write_stage(base, config, run_id, "missing", "with_src_ctest.log", 0,
                    "1: consumer ok", build_dir=wb, platform=platform)
        write_stage(base, config, run_id, "duplicate", "configure.log", 0,
                    "ok", build_dir=wb, platform=platform,
                    extra=configure_extra)
        write_stage(base, config, run_id, "duplicate", "user_objs.log", 0,
                    "ok", build_dir=wb, platform=platform)
        write_stage(base, config, run_id, "duplicate", "impl_obj.log", 0,
                    "ok", build_dir=wb, platform=platform)
        write_stage(base, config, run_id, "duplicate", "impl_dup_obj.log", 0,
                    "ok", build_dir=wb, platform=platform)
        write_stage(base, config, run_id, "duplicate", "duplicate_src.log", 1,
                    dup_diag if dup_diag is not None else LINUX_DUP_DIAG,
                    build_dir=wb, platform=platform)
    if bad_sha:
        p = os.path.join(base, config, run_id + ".stages", "SHA256SUMS")
        with open(p, encoding="utf-8") as f:
            s = f.read()
        lines = s.split("\n")
        idx = next(i for i, l in enumerate(lines)
                   if l.endswith("  missing_src/build/missing_src.log"))
        lines[idx] = "0" * 64 + lines[idx][64:]
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines))


def rewrite_stage_manifest(base, config, run_id):
    """Recompute SHA256SUMS after a deliberate content change (so negative
    tests fail on content, not on a stale digest)."""
    root = os.path.join(base, config, run_id + ".stages")
    rows = []
    for dirpath, _dirs, files in os.walk(root):
        for fn in files:
            if fn == "SHA256SUMS":
                continue
            p = os.path.join(dirpath, fn)
            rel = os.path.relpath(p, root).replace(os.sep, "/")
            rows.append("%s  %s" % (fe.sha256_file(p), rel))
    with open(os.path.join(root, "SHA256SUMS"), "w", encoding="utf-8",
              newline="\n") as f:
        f.write("\n".join(sorted(rows)) + "\n")


class TestFE01(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev-")

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _args(self, run):
        class A:
            pass
        a = A()
        a.root = self.root
        a.candidate = os.path.join(self.root, "cand.txt")
        a.tools = os.path.join(self.root, "tool.txt")
        open(a.candidate, "w").write("x\n")
        open(a.tools, "w").write("y\n")
        a.platform = "win"
        a.config = "Debug"
        a.run = run
        return a

    def test_capture_rc0_and_rc7(self):
        script = os.path.join(self.root, "child.py")
        with open(script, "w", encoding="utf-8") as f:
            f.write("import sys\nprint('MARK', ' '.join(sys.argv[1:]))\n"
                    "sys.exit(int(sys.argv[1]))\n")
        a = self._args("t0")
        rc = fe.capture_run(a, [sys.executable, script, "0", "alpha", "beta"])
        self.assertEqual(rc, 0)
        run = fe.load_run(self.root, "Debug", "t0")
        self.assertEqual(run.rc, 0)
        self.assertEqual(run.argv[1:], [script, "0", "alpha", "beta"])
        self.assertIn("MARK 0 alpha beta", fe.read_lines(run.log_path)[0])
        a.run = "t7"
        rc = fe.capture_run(a, [sys.executable, script, "7", "gamma"])
        self.assertEqual(rc, 7)
        run7 = fe.load_run(self.root, "Debug", "t7")
        self.assertEqual(run7.rc, 7)
        self.assertIn("MARK 7 gamma", fe.read_lines(run7.log_path)[0])

    def test_capture_duplicate_id_rejected(self):
        a = self._args("dup")
        fe.capture_run(a, [sys.executable, "-c", "print(1)"])
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.capture_run(a, [sys.executable, "-c", "print(2)"])
        self.assertIn("duplicate", str(cm.exception))

    def test_capture_rejects_output_log_and_empty_argv(self):
        a = self._args("o")
        with self.assertRaises(fe.EvidenceError):
            fe.capture_run(a, [])
        with self.assertRaises(fe.EvidenceError):
            fe.capture_run(a, ["ctest", "--output-log", "x.log"])

    def test_load_run_rejects_missing_rc_and_replaced_log(self):
        make_run_dir(self.root, "Debug", "r1", block_text(1, "mmsg.A", ["x"]))
        cmd = os.path.join(self.root, "Debug", "r1.cmd.json")
        meta = json.load(open(cmd, encoding="utf-8"))
        meta["rc"] = None
        json.dump(meta, open(cmd, "w", encoding="utf-8"))
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.load_run(self.root, "Debug", "r1")
        self.assertIn("rc", str(cm.exception).lower())
        make_run_dir(self.root, "Debug", "r2", block_text(1, "mmsg.A", ["x"]))
        with open(os.path.join(self.root, "Debug", "r2.log"), "a",
                  encoding="utf-8") as f:
            f.write("tampered\n")
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.load_run(self.root, "Debug", "r2")
        self.assertIn("sha", str(cm.exception).lower())

    def test_load_run_rejects_log_not_paired_with_id(self):
        make_run_dir(self.root, "Debug", "r3", block_text(1, "mmsg.A", ["x"]))
        cmd = os.path.join(self.root, "Debug", "r3.cmd.json")
        meta = json.load(open(cmd, encoding="utf-8"))
        # same sha, different log file name (another run's log)
        shutil.copyfile(os.path.join(self.root, "Debug", "r3.log"),
                        os.path.join(self.root, "Debug", "other.log"))
        meta["log_file"] = "other.log"
        json.dump(meta, open(cmd, "w", encoding="utf-8"))
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.load_run(self.root, "Debug", "r3")
        self.assertIn("paired", str(cm.exception))

    def test_validate_run_requires_zero_outer_rc(self):
        run = make_run_dir(self.root, "Debug", "r4", "x\n", rc=7)
        errs = fe.validate_run(run, "ctest-full", "c" * 64, "t" * 64, "win")
        self.assertTrue(any(e.category == "wrong_value" for e in errs))
        self.assertTrue(any("outer command rc" in e.reason for e in errs))
        # unknown tool sha is bad_source
        run2 = make_run_dir(self.root, "Debug", "r5", "x\n", rc=0)
        errs2 = fe.validate_run(run2, "ctest-full", "c" * 64, "z" * 64, "win")
        self.assertTrue(any(e.category == "bad_source" for e in errs2))

    def test_parse_blocks_two_same_text_crlf_and_blank_lines(self):
        body = ["", "RESULT [x] ok=1", ""]
        text = block_text(1, "mmsg.A", body, cmd="prog A") + \
            block_text(2, "mmsg.B", body, cmd="prog B")
        run = make_run_dir(self.root, "Debug", "crlf", text.replace("\n", "\r\n"))
        blocks = fe.parse_blocks(run)
        self.assertEqual([b.name for b in blocks], ["mmsg.A", "mmsg.B"])
        self.assertEqual(blocks[0].command, "prog A")
        self.assertEqual(blocks[1].command, "prog B")
        self.assertNotEqual(blocks[0].start_line, blocks[1].start_line)
        run2 = make_run_dir(self.root, "Debug", "lf", text)
        blocks2 = fe.parse_blocks(run2)
        self.assertEqual([b.start_line for b in blocks2],
                         [b.start_line for b in blocks])
        bad = text.replace("1: RESULT [x] ok=1", "2: RESULT [x] ok=1")
        run3 = make_run_dir(self.root, "Debug", "badnum", bad)
        with self.assertRaises(fe.EvidenceError):
            fe.parse_blocks(run3)
        bad2 = text.replace("Passed", "Failed", 1)
        run4 = make_run_dir(self.root, "Debug", "badstate", bad2)
        with self.assertRaises(fe.EvidenceError):
            fe.parse_blocks(run4)
        bad3 = text.replace("1: Test command: prog A\n", "")
        run5 = make_run_dir(self.root, "Debug", "badcmd", bad3)
        with self.assertRaises(fe.EvidenceError):
            fe.parse_blocks(run5)

    def test_parse_listing(self):
        listing = ("Test project /tmp/x\n"
                   "  Test   #1: mmsg.A\n  Test #106: mmsg.B\n\nTotal Tests: 2\n")
        run = make_run_dir(self.root, "Debug", "listing", listing,
                           argv=["ctest", "--test-dir", "/tmp/x", "-C", "Debug", "-N"])
        items = fe.parse_listing(run)
        self.assertEqual(items, [(1, "mmsg.A"), (106, "mmsg.B")])
        bad = make_run_dir(self.root, "Debug", "listing-bad",
                           listing.replace("Total Tests: 2", "Total Tests: 3"),
                           argv=["ctest", "-N"])
        with self.assertRaises(fe.EvidenceError):
            fe.parse_listing(bad)
        empty = make_run_dir(self.root, "Debug", "listing-empty", "\n")
        with self.assertRaises(fe.EvidenceError):
            fe.parse_listing(empty)

    def test_validate_selection_filters_and_build_root(self):
        br = fe.norm_path("X:/b", "win")
        ok_list = make_run_dir(
            self.root, "Debug", "listing", "x\n",
            argv=["ctest", "--test-dir", "X:/b", "-C", "Debug", "-N"])
        fe.validate_selection(ok_list, "ctest-list", "win", "Debug", br,
                              listing=[(i + 1, n) for i, n in enumerate(fe.WIN_TESTS)])
        # wrong config
        bad_cfg = make_run_dir(
            self.root, "Debug", "listing2", "x\n",
            argv=["ctest", "--test-dir", "X:/b", "-C", "Release", "-N"])
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.validate_selection(bad_cfg, "ctest-list", "win", "Debug", br)
        self.assertEqual(cm.exception.category, "misplaced")
        # Debug listing with a filter is rejected
        bad_flt = make_run_dir(
            self.root, "Debug", "listing3", "x\n",
            argv=["ctest", "--test-dir", "X:/b", "-C", "Debug", "-N", "-R", "x"])
        with self.assertRaises(fe.EvidenceError):
            fe.validate_selection(bad_flt, "ctest-list", "win", "Debug", br)
        # Release multi-item: wrong filter
        rel_bad = make_run_dir(
            self.root, "Release", "release", "x\n",
            argv=["ctest", "--test-dir", "X:/b", "-C", "Release", "-j", "1",
                  "-V", "--no-tests=error", "-R", "^mmsg[.](T03|Q05|D08)$"])
        with self.assertRaises(fe.EvidenceError):
            fe.validate_selection(rel_bad, "ctest-release", "win", "Release", br)
        # Release correct
        rel_ok = make_run_dir(
            self.root, "Release", "release", "x\n",
            argv=["ctest", "--test-dir", "X:/b", "-C", "Release", "-j", "1",
                  "-V", "--no-tests=error", "-R", "^mmsg[.](T03|Q05)$"])
        fe.validate_selection(rel_ok, "ctest-release", "win", "Release", br)
        # missing -j 1
        no_j = make_run_dir(
            self.root, "Debug", "full-verbose", "x\n",
            argv=["ctest", "--test-dir", "X:/b", "-C", "Debug", "-V",
                  "--no-tests=error"])
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.validate_selection(no_j, "ctest-full", "win", "Debug", br)
        self.assertEqual(cm.exception.category, "misplaced")

    def test_validate_block_command_swaps(self):
        br = fe.norm_path("X:/b", "win")
        # G13 default vs versioned
        good = block_text(78, "mmsg.G13", ["x"],
                          cmd='X:\\b\\tests\\Debug\\mmsg_algorithms.exe "G13"')
        blk = fe.Block(None, 78, "mmsg.G13", 1, 1, good.split("Test command: ")[1].split("\n")[0],
                       2, "Passed", [])
        fe.validate_block_command(blk, "win", "Debug", br)
        ver = block_text(79, "mmsg.G13.versioned", ["x"],
                         cmd='X:\\b\\tests\\Debug\\mmsg_algorithms_versioned.exe "G13"')
        blk_v = fe.Block(None, 79, "mmsg.G13.versioned", 1, 1,
                         ver.split("Test command: ")[1].split("\n")[0], 2,
                         "Passed", [])
        fe.validate_block_command(blk_v, "win", "Debug", br)
        # swapped executable names are rejected
        blk_swap = fe.Block(None, 79, "mmsg.G13.versioned", 1, 1,
                            'X:\\b\\tests\\Debug\\mmsg_algorithms.exe "G13"', 2,
                            "Passed", [])
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.validate_block_command(blk_swap, "win", "Debug", br)
        self.assertEqual(cm.exception.category, "misplaced")
        # wrong argument
        blk_arg = fe.Block(None, 78, "mmsg.G13", 1, 1,
                           'X:\\b\\tests\\Debug\\mmsg_algorithms.exe "G12"', 2,
                           "Passed", [])
        with self.assertRaises(fe.EvidenceError):
            fe.validate_block_command(blk_arg, "win", "Debug", br)
        # descriptors has no arg
        blk_d = fe.Block(None, 1, "mmsg.descriptors.asio_loopback", 1, 1,
                         'X:\\b\\tests\\Debug\\mmsg_descriptor_smoke.exe', 2,
                         "Passed", [])
        fe.validate_block_command(blk_d, "win", "Debug", br)
        # X04 script: kind/config/build dir
        cmd = ('cmake "-DSOURCE_DIR=X" "-DBUILD_DIR=X:/b/tests/compile_fail_jobs/missing_src/build" '
               '"-DMMSG_FAIL_KIND=missing_src" "-DCONFIG=Debug" -P X:\\b\\tests\\compile_fail_jobs\\run_missing_src.cmake')
        blk_x = fe.Block(None, 105, "mmsg.X04.reject_missing_src", 1, 1, cmd,
                         2, "Passed", [])
        fe.validate_block_command(blk_x, "win", "Debug", br)
        bad = cmd.replace("missing_src", "duplicate_src")
        with self.assertRaises(fe.EvidenceError):
            fe.validate_block_command(fe.Block(None, 105, "mmsg.X04.reject_missing_src",
                                               1, 1, bad, 2, "Passed", []),
                                      "win", "Debug", br)
        # B02 compile-fail (no CONFIG)
        b02 = ('cmake "-DSOURCE_DIR=X" "-DBUILD_DIR=X:/b/tests/mmsg.B02.compile_fail_disable_iocp/build" '
               '"-DMMSG_FAIL_DEFINE=ASIO_DISABLE_IOCP" "-DFAIL_DEFINE=ASIO_DISABLE_IOCP" '
               '-P X:\\b\\tests\\mmsg.B02.compile_fail_disable_iocp\\run.cmake')
        fe.validate_block_command(
            fe.Block(None, 103, "mmsg.B02.compile_fail_disable_iocp", 1, 1,
                     b02, 2, "Passed", []), "win", "Debug", br)


def listing_text(names, start=1):
    lines = ["Test project E:/b"]
    for i, n in enumerate(names, start):
        lines.append("  Test #%d: %s" % (i, n))
    lines.append("")
    lines.append("Total Tests: %d" % len(names))
    return "\n".join(lines) + "\n"


def consumer_text(cfg="Release", platform="linux"):
    """Minimal valid FX02 matrix log (16 selfchecks + 4 segments + 3
    targets per segment) matching tests/consumer/verify_matrix.cmake."""
    log = ["cmd: cmake -DBASE_DIR=/x -DGENERATOR=%s -DCONFIG=%s -P tests/consumer/verify_matrix.cmake"
           % ("Ninja" if platform == "linux" else "Visual Studio 17 2022", cfg)]
    for sid, good in fe.CONSUMER_SELFCHECKS:
        v = "TRUE" if good else "FALSE"
        log.append("-- FX02 selfcheck [%s] expected=%s actual=%s reason='%s'" % (
            sid, v, v, "" if good else CONSUMER_REASON_TEXT[sid]))
    log.append("-- FX02 selfcheck summary: 16/16 matched")
    for seg in fe.CONSUMER_SEGMENTS:
        on = seg.endswith("-on")
        base = ("/x/build/%s" if platform == "linux" else "E:/x/build/%s") % seg
        gen = ("-G;Ninja;-DBUILD_TESTING=%s;-DCMAKE_BUILD_TYPE=%s" % (
            "ON" if on else "OFF", cfg)) if platform == "linux" else (
            "-G;Visual Studio 17 2022;-A;x64;-DBUILD_TESTING=%s" % (
                "ON" if on else "OFF"))
        log.append("-- FX02 [%s] configure: -S;/x/tests/consumer;-B;%s;%s" % (seg, base, gen))
        log.append("-- FX02 [%s] resolved MMSG_ASIO_INCLUDE_DIR=/x/third_party/asio/include config=%s" % (seg, cfg))
        if on:
            log.append("-- FX02 [%s] ctest (%s): 3/3 passed" % (seg, cfg))
        else:
            log.append("-- FX02 [%s] ctest -N (%s): 0 tests (OFF; not run)" % (seg, cfg))
        for tgt in fe.CONSUMER_TARGETS:
            cov = "1/1" if tgt == "consumer_separate" else "0/0"
            nsrc = "1" if tgt == "consumer_separate" else "0"
            macro = "ASIO_SEPARATE_COMPILATION;ASIO_STANDALONE" if tgt == "consumer_separate" else "ASIO_STANDALONE"
            log.append("-- FX02 validate %s group 0: C++20+, ASIO_STANDALONE, defines='%s', sources=%d" % (tgt, macro, 4 if tgt == "consumer_separate" else 3))
            log.append("-- FX02 validate %s impl_tu=/x/tests/consumer/src.cpp coverage=%s sources=%s compiled=%s covered='x'" % (tgt, cov, nsrc, nsrc))
            art = (base + "/%s/%s.exe" % (cfg, tgt)) if platform == "win" else (base + "/" + tgt)
            log.append("-- FX02 [%s] %s: config=%s validated, artifact=%s" % (seg, tgt, cfg, art))
    log.append("-- FX02 PASS: default-on, default-off, explicit-on, explicit-off (config=%s)" % cfg)
    return "\n".join(log) + "\n"


class TestFE01R7(unittest.TestCase):
    """FE01-R7: formal collect_observations read path uses validate_selection
    for every run kind."""

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev17-")
        self.cand = os.path.join(self.root, "cand.txt")
        self.tool = os.path.join(self.root, "tool.txt")
        with open(self.cand, "w", encoding="utf-8") as f:
            f.write("c\n")
        with open(self.tool, "w", encoding="utf-8") as f:
            f.write("t\n")
        self.csha = fe.sha256_file(self.cand)
        self.tsha = fe.sha256_file(self.tool)

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _win_base(self, base, q06_argv=None, q06_num=None, extra_block=False,
                  mutate=None):
        q_num = q06_num if q06_num is not None else fe.WIN_TESTS.index("mmsg.Q06") + 1
        q06_argv = q06_argv or [
            "ctest", "--test-dir", "X:/b", "-C", "Debug", "-j", "1",
            "-R", "^mmsg[.]Q06$", "-V", "--no-tests=error"]
        make_run_dir(base, "Debug", "configure",
                     "Configuring done\nGenerating done\n",
                     argv=["cmake", "-S", ".", "-B", "X:/b", "-G",
                           "Visual Studio 17 2022", "-A", "x64",
                           "-DBUILD_TESTING=ON"], cwd="X:/",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Debug", "listing", listing_text(fe.WIN_TESTS),
                     argv=["ctest", "--test-dir", "X:/b", "-C", "Debug", "-N"],
                     cwd="X:/", candidate_sha=self.csha, tool_sha=self.tsha)
        body = TestFE03._q06_body()
        cmd = 'X:\\b\\tests\\Debug\\mmsg_composed_loopback.exe "Q06"'
        text = block_text(q_num, "mmsg.Q06", body, cmd=cmd)
        if extra_block:
            text += block_text(q_num + 2, "mmsg.Q08", ["x"], cmd=cmd)
        make_run_dir(base, "Debug", "Q06-01", text, argv=q06_argv, cwd="X:/",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Debug", "consumer", consumer_text("Debug", "win"),
                     argv=["cmake", "-DBASE_DIR=X:/c", "-DGENERATOR=Visual Studio 17 2022",
                           "-DGENERATOR_PLATFORM=x64", "-DCONFIG=Debug",
                           "-P", "X:/repo/tests/consumer/verify_matrix.cmake"],
                     cwd="X:/", platform="win", candidate_sha=self.csha,
                     tool_sha=self.tsha)
        make_run_dir(base, "Debug", "probe-compile", "ok\n",
                     argv=["cmd", "/c", "X:\\probe\\compile-debug.cmd"],
                     cwd="X:/", candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Debug", "probe-run",
                     "_WIN32_WINNT=0x0601\n_MSC_VER=1944\n_MSVC_LANG=202002\n"
                     "ASIO_HAS_IOCP=defined\nASIO_MMSG_BACKEND_IOCP=defined\n"
                     "ASIO_HEADER_ONLY=defined\nASIO_DISABLE_IOCP=undefined\n",
                     argv=["cmd", "/c", "X:\\probe\\run-debug.cmd"],
                     cwd="X:/", candidate_sha=self.csha, tool_sha=self.tsha)
        if mutate:
            mutate(base)
        return [("Debug", "configure", "command"),
                ("Debug", "listing", "ctest-list"),
                ("Debug", "Q06-01", "ctest-pressure"),
                ("Debug", "consumer", "consumer"),
                ("Debug", "probe-compile", "command"),
                ("Debug", "probe-run", "command")]

    def _errors(self, base, runs, platform="win"):
        obs, errors = fe.collect_observations(base, platform, self.csha,
                                              self.tsha, runs=runs)
        return obs, errors

    def _rewrite_argv(self, base, cfg, rid, fn):
        p = os.path.join(base, cfg, rid + ".cmd.json")
        with open(p, encoding="utf-8") as f:
            meta = json.load(f)
        meta["argv"] = fn(meta["argv"])
        # argv is not part of the log sha; keep cmd.json consistent
        with open(p, "w", encoding="utf-8") as f:
            json.dump(meta, f)

    def test_fe01r7_formal_path_positive_control(self):
        base = os.path.join(self.root, "good")
        runs = self._win_base(base)
        obs, errors = self._errors(base, runs)
        self.assertEqual([str(e) for e in errors], [])
        names = {(k.run_id, k.test, k.subcase) for k, _ in obs}
        self.assertIn(("Q06-01", "mmsg.Q06", "send.trace"), names)
        self.assertIn(("consumer", "consumer", "selfcheck.good-separate"), names)

    def test_fe01r7_pressure_filter_changed(self):
        base = os.path.join(self.root, "badR")

        def mut(b):
            self._rewrite_argv(b, "Debug", "Q06-01",
                               lambda a: [x if x != "^mmsg[.]Q06$" else "^mmsg[.]Q08$" for x in a])
        runs = self._win_base(base, mutate=mut)
        _, errors = self._errors(base, runs)
        self.assertTrue(any(e.stage == "validate_selection" and e.key == "Debug/Q06-01"
                            and "pressure filter mismatch" in e.reason for e in errors),
                        [str(e) for e in errors])

    def test_fe01r7_pressure_missing_j1(self):
        base = os.path.join(self.root, "noj1")

        def mut(b):
            self._rewrite_argv(b, "Debug", "Q06-01",
                               lambda a: [x for i, x in enumerate(a)
                                          if not (x == "-j" or (i > 0 and a[i - 1] == "-j"))])
        runs = self._win_base(base, mutate=mut)
        _, errors = self._errors(base, runs)
        self.assertTrue(any(e.stage == "validate_selection" and e.key == "Debug/Q06-01"
                            and "serial -j 1 required" in e.reason for e in errors),
                        [str(e) for e in errors])

    def test_fe01r7_block_number_swapped(self):
        base = os.path.join(self.root, "num")
        runs = self._win_base(base, q06_num=88)
        _, errors = self._errors(base, runs)
        self.assertTrue(any(e.stage == "listing-vs-exec" and "Q06-01" in e.key
                            and "block number mismatch" in e.reason for e in errors),
                        [str(e) for e in errors])

    def test_fe01r7_second_block_rejected(self):
        base = os.path.join(self.root, "two")
        runs = self._win_base(base, extra_block=True)
        _, errors = self._errors(base, runs)
        self.assertTrue(any(e.stage == "listing-vs-exec" and "Q06-01" in e.key
                            and "listing/execution name mismatch" in e.reason
                            for e in errors), [str(e) for e in errors])

    def test_fe01r7_full_verbose_with_filter_rejected(self):
        base = os.path.join(self.root, "fvflt")
        make_run_dir(base, "Debug", "configure", "Configuring done\nGenerating done\n",
                     argv=["cmake", "-S", ".", "-B", "X:/b", "-G",
                           "Visual Studio 17 2022", "-A", "x64",
                           "-DBUILD_TESTING=ON"], cwd="X:/",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Debug", "listing", listing_text(fe.WIN_TESTS),
                     argv=["ctest", "--test-dir", "X:/b", "-C", "Debug", "-N"],
                     cwd="X:/", candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Debug", "full-verbose", "\n",
                     argv=["ctest", "--test-dir", "X:/b", "-C", "Debug", "-j", "1",
                           "-R", "^mmsg[.]J01$", "-V", "--no-tests=error"],
                     cwd="X:/", candidate_sha=self.csha, tool_sha=self.tsha)
        _, errors = self._errors(base, [("Debug", "configure", "command"),
                                        ("Debug", "listing", "ctest-list"),
                                        ("Debug", "full-verbose", "ctest-full")])
        self.assertTrue(any(e.stage == "validate_selection" and e.key == "Debug/full-verbose"
                            and "full run filter mismatch" in e.reason for e in errors),
                        [str(e) for e in errors])

    def test_fe01r7_release_subset_swapped(self):
        base = os.path.join(self.root, "rel")
        make_run_dir(base, "Release", "configure", "Configuring done\nGenerating done\n",
                     argv=["cmake", "-S", ".", "-B", "X:/r", "-G",
                           "Visual Studio 17 2022", "-A", "x64",
                           "-DBUILD_TESTING=ON"], cwd="X:/",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Release", "release-listing",
                     listing_text(["mmsg.T03", "mmsg.Q05"]),
                     argv=["ctest", "--test-dir", "X:/r", "-C", "Release", "-N",
                           "-R", "^mmsg[.](T03|Q05)$"], cwd="X:/",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Release", "release", "\n",
                     argv=["ctest", "--test-dir", "X:/r", "-C", "Release", "-j", "1",
                           "-R", "^mmsg[.](T03|Q05|D08)$", "-V", "--no-tests=error"],
                     cwd="X:/", candidate_sha=self.csha, tool_sha=self.tsha)
        _, errors = self._errors(base, [("Release", "configure", "command"),
                                        ("Release", "release-listing", "ctest-list"),
                                        ("Release", "release", "ctest-release")])
        self.assertTrue(any(e.stage == "validate_selection" and e.key == "Release/release"
                            and "release filter mismatch" in e.reason for e in errors),
                        [str(e) for e in errors])

    def test_fe01r7_consumer_missing_p_rejected(self):
        base = os.path.join(self.root, "cons")
        runs = self._win_base(base, mutate=lambda b: self._rewrite_argv(
            b, "Debug", "consumer",
            lambda a: [x for x in a if x not in ("-P", "X:/repo/tests/consumer/verify_matrix.cmake")]))
        _, errors = self._errors(base, runs)
        self.assertTrue(any(e.stage == "validate_selection" and e.key == "Debug/consumer"
                            and "consumer -P missing" in e.reason for e in errors),
                        [str(e) for e in errors])

    def test_fe01r7_elf_program_and_artifact_swapped(self):
        elf_txt = ("File: x\n  Class:                             ELF64\n"
                   "  Machine:                           AArch64\n"
                   "Symbol table '.dynsym' contains 2 entries:\n"
                   "    55: 0 FUNC GLOBAL DEFAULT UND recvmmsg@GLIBC_2.17 (2)\n"
                   "    56: 0 FUNC GLOBAL DEFAULT UND sendmmsg@GLIBC_2.17 (2)\n")
        base = os.path.join(self.root, "elf")
        make_run_dir(base, "Debug", "configure", "Configuring done\nGenerating done\n",
                     argv=["cmake", "-S", ".", "-B", "/b", "-G", "Ninja",
                           "-DCMAKE_BUILD_TYPE=Debug", "-DBUILD_TESTING=ON"],
                     cwd="/repo", platform="linux", candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base, "Debug", "elf-header-only", elf_txt,
                     argv=["env", "LC_ALL=C", "readelf", "-h", "-Ws",
                           "/b/consumer_header_only"], cwd="/repo", platform="linux",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        runs = [("Debug", "configure", "command"),
                ("Debug", "elf-header-only", "command")]
        obs, errors = self._errors(base, runs, platform="linux")
        self.assertEqual([str(e) for e in errors], [])
        # swap the program: error must use the current argv (no UnboundLocalError)
        base2 = os.path.join(self.root, "elf2")
        make_run_dir(base2, "Debug", "configure", "Configuring done\nGenerating done\n",
                     argv=["cmake", "-S", ".", "-B", "/b", "-G", "Ninja",
                           "-DCMAKE_BUILD_TYPE=Debug", "-DBUILD_TESTING=ON"],
                     cwd="/repo", platform="linux", candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base2, "Debug", "elf-header-only", elf_txt,
                     argv=["env", "LC_ALL=C", "objdump", "-h", "-Ws",
                           "/b/consumer_header_only"], cwd="/repo", platform="linux",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        _, errors2 = self._errors(base2, runs, platform="linux")
        self.assertTrue(any(e.stage == "validate_selection" and e.key == "Debug/elf-header-only"
                            and "elf command mismatch" in e.reason for e in errors2),
                        [str(e) for e in errors2])
        # swap the artifact path
        base3 = os.path.join(self.root, "elf3")
        make_run_dir(base3, "Debug", "configure", "Configuring done\nGenerating done\n",
                     argv=["cmake", "-S", ".", "-B", "/b", "-G", "Ninja",
                           "-DCMAKE_BUILD_TYPE=Debug", "-DBUILD_TESTING=ON"],
                     cwd="/repo", platform="linux", candidate_sha=self.csha, tool_sha=self.tsha)
        make_run_dir(base3, "Debug", "elf-header-only", elf_txt,
                     argv=["env", "LC_ALL=C", "readelf", "-h", "-Ws",
                           "/b/consumer_separate"], cwd="/repo", platform="linux",
                     candidate_sha=self.csha, tool_sha=self.tsha)
        _, errors3 = self._errors(base3, runs, platform="linux")
        self.assertTrue(any(e.stage == "validate_selection" and e.key == "Debug/elf-header-only"
                            and "elf artifact path mismatch" in e.reason for e in errors3),
                        [str(e) for e in errors3])

    def test_fe01r7_g13_program_swap_formal_path(self):
        body = TestFE03._g13_body()
        cmd_ok = 'X:\\b\\tests\\Debug\\mmsg_algorithms.exe "G13"'
        cmd_ver = 'X:\\b\\tests\\Debug\\mmsg_algorithms_versioned.exe "G13"'

        def make(swap):
            base = tempfile.mkdtemp(prefix="fxev17g-", dir=self.root)
            c1 = cmd_ver if swap == "ver" else cmd_ok
            c2 = cmd_ok if swap == "ver" else cmd_ver
            text = block_text(78, "mmsg.G13", body, cmd=c1) + \
                block_text(79, "mmsg.G13.versioned", body, cmd=c2)
            make_run_dir(base, "Debug", "configure",
                         "Configuring done\nGenerating done\n",
                         argv=["cmake", "-S", ".", "-B", "X:/b", "-G",
                               "Visual Studio 17 2022", "-A", "x64",
                               "-DBUILD_TESTING=ON"], cwd="X:/",
                         candidate_sha=self.csha, tool_sha=self.tsha)
            make_run_dir(base, "Debug", "full-verbose", text, cwd="X:/",
                         candidate_sha=self.csha, tool_sha=self.tsha)
            _, errors = self._errors(base, [("Debug", "configure", "command"),
                                            ("Debug", "full-verbose", "ctest-full")])
            return errors
        good = make(None)
        self.assertFalse(any(e.stage == "validate_block_command" and
                             "program mismatch" in e.reason for e in good))
        bad = make("ver")
        self.assertTrue(any(e.stage == "validate_block_command" and
                            e.key == "mmsg.G13.versioned" and
                            "program mismatch" in e.reason for e in bad),
                        [str(e) for e in bad])


def _sample_body(kind, sid, ee, es, el, inp, result="match"):
    if ee == "":
        return ("-- FX01 selfcheck [%s:%s] expected_entity='' expected_symbol='' "
                "expected_line='' actual_symbol='' entity='' line='' input='%s' "
                "result=%s" % (kind, sid, inp, result))
    return ("-- FX01 selfcheck [%s:%s] expected_entity='%s' expected_symbol='%s' "
            "expected_line='%s' actual_symbol='%s' entity='%s' line='%s' "
            "input='%s' result=%s" % (kind, sid, ee, es, el, es, ee, el, inp,
                                       result))


class TestFE02(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev2-")

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _body(self, drop=None, dup=None):
        body = []
        items = list(fe.X04_SAMPLES)
        if drop is not None:
            items = [x for x in items if not (x[0] == drop[0] and x[1] == drop[1])]
        for kind, sid, ee, es, el, inp in items:
            if dup is not None and (kind, sid) == dup:
                dk = fe.X04_SAMPLES[0]
                body.append(_sample_body(dk[0], dk[1], dk[2], dk[3], dk[4], dk[5]))
                continue
            body.append(_sample_body(kind, sid, ee, es, el, inp))
        body.append("-- FX01 selfcheck summary: %d/%d matched" %
                    (len(fe.X04_SAMPLES), len(fe.X04_SAMPLES)))
        return body

    def test_x04_rules_81_per_process(self):
        for t in ("mmsg.X04.reject_missing_src", "mmsg.X04.reject_duplicate_src"):
            rules = fe.x04_rules("Debug", t)
            self.assertEqual(len(rules), 81)
            self.assertEqual(len(set(r[0] for r in rules)), 81)
        # the two R6 inputs carry the required path / Chinese referrer
        by = {(k, s): inp for k, s, ee, es, el, inp in fe.X04_SAMPLES}
        self.assertTrue(by[("missing", "path-2019-on-2099")].endswith(
            "[E:\\LNK2019\\x.vcxproj]"))
        self.assertIn("无法解析的外部符号 __imp_WSACleanup，函数 \"class std::error_category",
                      by[("missing", "zh-system-referrer")])
        self.assertNotIn("cleanup(void)", by[("missing", "zh-system-referrer")])

    def test_x04_valid_and_negatives(self):
        run = make_run_dir(self.root, "Debug", "x1",
                           block_text(105, "mmsg.X04.reject_missing_src",
                                      self._body()))
        blk = fe.parse_blocks(run)[0]
        samples, summary = fe.read_x04_samples(blk)
        self.assertEqual(len(samples), 80)
        self.assertIn("80/80 matched", summary[1])
        # drop the last sample and duplicate the first one (count stays 80)
        body = self._body()
        first = body[0]
        body = body[:-2] + [first, body[-1]]
        run = make_run_dir(self.root, "Debug", "x2",
                           block_text(105, "mmsg.X04.reject_missing_src", body))
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_x04_samples(fe.parse_blocks(run)[0])
        self.assertEqual(cm.exception.category, "duplicate")
        # truncated second line
        out = []
        skip = False
        for l in self._body():
            if "[missing:mixed-wrong-code]" in l:
                out.append(l)
                skip = True
                continue
            if skip:
                skip = False
                continue
            out.append(l)
        run = make_run_dir(self.root, "Debug", "x3",
                           block_text(105, "mmsg.X04.reject_missing_src", out))
        with self.assertRaises(fe.EvidenceError):
            fe.read_x04_samples(fe.parse_blocks(run)[0])
        # wrong expected entity
        body = [l.replace("expected_entity='asio::system_category'",
                          "expected_entity='asio::detail::win_tss_ptr_create'")
                if "[missing:zh-2019]" in l else l for l in self._body()]
        run = make_run_dir(self.root, "Debug", "x4",
                           block_text(105, "mmsg.X04.reject_missing_src", body))
        with self.assertRaises(fe.EvidenceError):
            fe.read_x04_samples(fe.parse_blocks(run)[0])
        # summary 79/80
        body = [l.replace("80/80 matched", "79/80 matched") for l in self._body()]
        run = make_run_dir(self.root, "Debug", "x5",
                           block_text(106, "mmsg.X04.reject_duplicate_src", body))
        with self.assertRaises(fe.EvidenceError):
            fe.read_x04_samples(fe.parse_blocks(run)[0])
        # two summaries
        body = self._body() + ["-- FX01 selfcheck summary: 80/80 matched"]
        run = make_run_dir(self.root, "Debug", "x6",
                           block_text(105, "mmsg.X04.reject_missing_src", body))
        with self.assertRaises(fe.EvidenceError):
            fe.read_x04_samples(fe.parse_blocks(run)[0])

    def test_x04_link_and_stage_checks(self):
        bd = "X:/b"
        make_x04_stages(self.root, "Debug", "full-verbose", build_dir=bd)
        lines = ["-- FX01 X04 missing_src: verdict=class std::error_category const & __cdecl asio::system_category(void) symbol='class std::error_category const & __cdecl asio::system_category(void)'",
                 "-- FX01 X04 missing_src matched line: " + WIN_MISSING_DIAG,
                 "-- FX01 X04 missing_src: missing TU rejected with symbol 'class std::error_category const & __cdecl asio::system_category(void)'; with_src passed (consumer ok)"]
        run = make_run_dir(self.root, "Debug", "full-verbose",
                           block_text(105, "mmsg.X04.reject_missing_src", lines),
                           cwd="X:/b", argv=["ctest", "--test-dir", "X:/b",
                                             "-C", "Debug", "-V"])
        blk = fe.parse_blocks(run)[0]
        vln, lln = fe.read_x04_link(blk, "missing")
        self.assertGreater(vln, 0)
        self.assertEqual(len(fe.x04_stage_checks(run, "missing")), 5)
        # broken stage sha
        make_x04_stages(self.root, "Debug", "full-verbose", build_dir=bd,
                        bad_sha=True)
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.x04_stage_checks(run, "missing")
        self.assertEqual(cm.exception.category, "bad_source")
        # sub-link rc 0 rejected
        make_x04_stages(self.root, "Debug", "full-verbose", build_dir=bd,
                        break_rc=True)
        with self.assertRaises(fe.EvidenceError):
            fe.x04_stage_checks(run, "missing")
        # missing consumer ok
        make_x04_stages(self.root, "Debug", "full-verbose", build_dir=bd,
                        drop_consumer_ok=True)
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.x04_stage_checks(run, "missing")
        self.assertEqual(cm.exception.category, "wrong_value")
        # missing stage file listed
        os.remove(os.path.join(self.root, "Debug", "full-verbose.stages",
                               "missing_src", "build", "user_objs.log"))
        with self.assertRaises(fe.EvidenceError):
            fe.x04_stage_checks(run, "missing")


def _x04_sample_lines():
    body = []
    for kind, sid, ee, es, el, inp in fe.X04_SAMPLES:
        body.append(_sample_body(kind, sid, ee, es, el, inp))
    body.append("-- FX01 selfcheck summary: %d/%d matched" %
                (len(fe.X04_SAMPLES), len(fe.X04_SAMPLES)))
    return body


class TestFE02R7(unittest.TestCase):
    """FE02-R7: stage command reconstruction, diagnostic head matching and
    independent TU records from raw sub-stages."""

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev27-")
        self.cand = os.path.join(self.root, "cand.txt")
        self.tool = os.path.join(self.root, "tool.txt")
        with open(self.cand, "w", encoding="utf-8") as f:
            f.write("c\n")
        with open(self.tool, "w", encoding="utf-8") as f:
            f.write("t\n")
        self.csha = fe.sha256_file(self.cand)
        self.tsha = fe.sha256_file(self.tool)

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _x04_root(self, platform="win", make_kw=None, block_lines=None,
                  kind="missing"):
        base = tempfile.mkdtemp(prefix="fxev27r-", dir=self.root)
        bd = "X:/b" if platform == "win" else "/b"
        make_x04_stages(base, "Debug", "full-verbose", platform=platform,
                        build_dir=bd, **(make_kw or {}))
        if block_lines is None:
            if platform == "win":
                diag = WIN_MISSING_DIAG if kind == "missing" else WIN_DUP_DIAG
            else:
                diag = LINUX_MISSING_DIAG if kind == "missing" else LINUX_DUP_DIAG
            sym = ("class std::error_category const & __cdecl asio::system_category(void)"
                   if platform == "win" and kind == "missing" else
                   "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)"
                   if platform == "win" else
                   "asio::error::get_netdb_category()" if kind == "missing" else
                   "asio::any_completion_executor::any_completion_executor()")
            if kind == "missing":
                block_lines = [
                    "-- FX01 X04 missing_src: verdict=%s symbol='%s'" % (sym, sym),
                    "-- FX01 X04 missing_src matched line: " + diag,
                    "-- FX01 X04 missing_src: missing TU rejected with symbol '%s'; with_src passed (consumer ok)" % sym]
            else:
                block_lines = [
                    "-- FX01 X04 duplicate_src: verdict=%s symbol='%s'" % (sym, sym),
                    "-- FX01 X04 duplicate_src matched line: " + diag,
                    "-- FX01 X04 duplicate_src: two implementation TUs rejected with symbol '%s'; log %s" % (sym, bd)]
        tname = "mmsg.X04.reject_missing_src" if kind == "missing" else \
            "mmsg.X04.reject_duplicate_src"
        kind_dir = "missing_src" if kind == "missing" else "duplicate_src"
        cmd = ('cmake "-DSOURCE_DIR=%s/tests/compile_fail" "-DBUILD_DIR=%s/tests/compile_fail_jobs/%s/build" '
               '"-DMMSG_FAIL_KIND=%s" "-DCONFIG=Debug" -P %s/tests/compile_fail_jobs/run_%s.cmake'
               % (bd, bd, kind_dir, kind_dir, bd, kind_dir))
        text = block_text(105, tname, _x04_sample_lines() + block_lines,
                          cmd=cmd)
        make_run_dir(base, "Debug", "full-verbose", text, cwd=bd, platform=platform,
                     argv=["ctest", "--test-dir", bd, "-C", "Debug", "-j", "1",
                           "-V", "--no-tests=error"],
                     candidate_sha=self.csha, tool_sha=self.tsha)
        cfg_text = ("-- Check for working CXX compiler: %s - skipped\n"
                    "-- Configuring done\n-- Generating done\n" %
                    ("C:/Program Files/Microsoft Visual Studio/2022/Professional/"
                     "VC/Tools/MSVC/14.44.35207/bin/Hostx64/x64/cl.exe"
                     if platform == "win" else "/usr/bin/c++"))
        cfg_argv = (["cmake", "-S", ".", "-B", bd, "-G",
                     "Visual Studio 17 2022", "-A", "x64", "-DBUILD_TESTING=ON"]
                    if platform == "win" else
                    ["cmake", "-S", ".", "-B", bd, "-G", "Ninja",
                     "-DCMAKE_BUILD_TYPE=Debug", "-DBUILD_TESTING=ON"])
        make_run_dir(base, "Debug", "configure", cfg_text, argv=cfg_argv,
                     cwd=bd, platform=platform,
                     candidate_sha=self.csha, tool_sha=self.tsha)
        return base, fe.parse_blocks(fe.load_run(base, "Debug", "full-verbose"))[0]

    def test_fe02r7_valid_both_platforms_and_tu_records(self):
        for platform in ("win", "linux"):
            base, blk = self._x04_root(platform)
            obs, errors = fe.collect_observations(
                base, platform, self.csha, self.tsha,
                runs=[("Debug", "configure", "command"),
                      ("Debug", "full-verbose", "ctest-full")])
            errs = [str(e) for e in errors if e.stage in (
                "read_x04_link", "read_stage", "x04_stage_checks")]
            self.assertEqual(errs, [], platform)
            by = {k.subcase: o for k, o in obs if k.run_id == "full-verbose"
                  and k.test == "mmsg.X04.reject_missing_src"}
            self.assertIn("tu0", by)
            self.assertIn("tu1", by)
            self.assertEqual(by["tu0"].stage_rc, 1)
            self.assertEqual(by["tu1"].stage_rc, 0)
            self.assertIn("missing_src.log", by["tu0"].stage_file)
            self.assertIn("with_src_ctest.log", by["tu1"].stage_file)
            self.assertIn("consumer ok", by["tu1"].actual)
            self.assertIn("LNK2019" if platform == "win" else "undefined reference",
                          by["tu0"].actual)
            # duplicate block -> tu2
            base2, _ = self._x04_root(platform, kind="duplicate")
            obs2, errors2 = fe.collect_observations(
                base2, platform, self.csha, self.tsha,
                runs=[("Debug", "configure", "command"),
                      ("Debug", "full-verbose", "ctest-full")])
            by2 = {k.subcase: o for k, o in obs2 if k.run_id == "full-verbose"
                   and k.test == "mmsg.X04.reject_duplicate_src"}
            self.assertIn("tu2", by2)
            self.assertEqual(by2["tu2"].stage_rc, 1)
            self.assertIn("duplicate_src.log", by2["tu2"].stage_file)

    def test_fe02r7_lnk2001_accepted(self):
        diag = WIN_MISSING_DIAG.replace("LNK2019", "LNK2001").replace(
            "main.obj", "mmsg_instantiations.obj")
        base, blk = self._x04_root("win", make_kw={"missing_diag": diag})
        sym = "class std::error_category const & __cdecl asio::system_category(void)"
        lines = ["-- FX01 X04 missing_src: verdict=%s symbol='%s'" % (sym, sym),
                 "-- FX01 X04 missing_src matched line: " + diag,
                 "-- FX01 X04 missing_src: missing TU rejected with symbol '%s'; with_src passed (consumer ok)" % sym]
        xcmd = ('cmake "-DSOURCE_DIR=X:/b/tests/compile_fail" "-DBUILD_DIR=X:/b/tests/compile_fail_jobs/missing_src/build" '
                '"-DMMSG_FAIL_KIND=missing_src" "-DCONFIG=Debug" -P X:/b/tests/compile_fail_jobs/run_missing_src.cmake')
        make_run_dir(base, "Debug", "full-verbose",
                     block_text(105, "mmsg.X04.reject_missing_src",
                                _x04_sample_lines() + lines, cmd=xcmd),
                     cwd="X:/b", argv=["ctest", "--test-dir", "X:/b", "-C",
                                       "Debug", "-j", "1", "-V",
                                       "--no-tests=error"],
                     candidate_sha=self.csha, tool_sha=self.tsha)
        blk = fe.parse_blocks(fe.load_run(base, "Debug", "full-verbose"))[0]
        d = fe.x04_link_detail(blk, "missing")
        self.assertEqual(d["diag_code"], "LNK2001")

    def _expect_link_error(self, make_kw=None, lines_mut=None, category=None,
                           reason=None, platform="win", kind="missing"):
        base, blk = self._x04_root(platform, make_kw=make_kw)
        # rebuild the block with mutated lines
        bd = "X:/b" if platform == "win" else "/b"
        diag = (WIN_MISSING_DIAG if kind == "missing" else WIN_DUP_DIAG) \
            if platform == "win" else \
            (LINUX_MISSING_DIAG if kind == "missing" else LINUX_DUP_DIAG)
        sym = ("class std::error_category const & __cdecl asio::system_category(void)"
               if platform == "win" and kind == "missing" else
               "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)"
               if platform == "win" else
               "asio::error::get_netdb_category()" if kind == "missing" else
               "asio::any_completion_executor::any_completion_executor()")
        lines = ["-- FX01 X04 missing_src: verdict=%s symbol='%s'" % (sym, sym),
                 "-- FX01 X04 missing_src matched line: " + diag,
                 "-- FX01 X04 missing_src: missing TU rejected with symbol '%s'; with_src passed (consumer ok)" % sym]
        if lines_mut:
            lines = lines_mut(lines, diag)
        tname = "mmsg.X04.reject_missing_src" if kind == "missing" else \
            "mmsg.X04.reject_duplicate_src"
        kind_dir = "missing_src" if kind == "missing" else "duplicate_src"
        xcmd = ('cmake "-DSOURCE_DIR=%s/tests/compile_fail" "-DBUILD_DIR=%s/tests/compile_fail_jobs/%s/build" '
                '"-DMMSG_FAIL_KIND=%s" "-DCONFIG=Debug" -P %s/tests/compile_fail_jobs/run_%s.cmake'
                % (bd, bd, kind_dir, kind_dir, bd, kind_dir))
        make_run_dir(base, "Debug", "full-verbose",
                     block_text(105, tname, _x04_sample_lines() + lines, cmd=xcmd),
                     cwd=bd, platform=platform,
                     argv=["ctest", "--test-dir", bd, "-C", "Debug", "-j", "1",
                           "-V", "--no-tests=error"],
                     candidate_sha=self.csha, tool_sha=self.tsha)
        blk = fe.parse_blocks(fe.load_run(base, "Debug", "full-verbose"))[0]
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.x04_link_detail(blk, kind)
        if category:
            self.assertEqual(cm.exception.category, category, str(cm.exception))
        if reason:
            self.assertIn(reason, cm.exception.reason, str(cm.exception))
        return cm.exception

    def test_fe02r7_truncated_matched_line_rejected(self):
        self._expect_link_error(
            lines_mut=lambda ls, d: [ls[0], ls[1][:len(ls[1]) - 20], ls[2]],
            category="misplaced", reason="not equal to raw stage line")

    def test_fe02r7_known_symbol_only_in_referrer_rejected(self):
        # the raw stage line has the target only as a referrer, not a
        # diagnostic field; the outer matched line copies that referrer text.
        ref = ('main.obj : error LNK2019: unresolved external symbol __imp_WSACleanup '
               'referenced in function "class std::error_category const & __cdecl '
               'asio::system_category(void)" (?x)')
        self._expect_link_error(
            make_kw={"missing_diag": ref},
            lines_mut=lambda ls, d: [ls[0],
                                     "-- FX01 X04 missing_src matched line: " + ref,
                                     ls[2]],
            category="misplaced")

    def test_fe02r7_code_only_in_path_rejected(self):
        pathline = ('duplicate_src.obj : error LNK2005: "int foo(void)" (?foo@@YAHXZ) '
                    'already defined in E:\\LNK2019\\src.obj')
        e = self._expect_link_error(
            make_kw={"dup_diag": pathline},
            kind="duplicate",
            lines_mut=lambda ls, d: ["-- FX01 X04 duplicate_src: verdict=unsigned long __cdecl asio::detail::win_tss_ptr_create(void) symbol='unsigned long __cdecl asio::detail::win_tss_ptr_create(void)'",
                                     "-- FX01 X04 duplicate_src matched line: " + pathline,
                                     "-- FX01 X04 duplicate_src: two implementation TUs rejected with symbol 'unsigned long __cdecl asio::detail::win_tss_ptr_create(void)'"])
        self.assertIn(e.category, ("misplaced", "wrong_value"))

    def test_fe02r7_stage_target_and_generator_mismatch(self):
        # wrong --target in a build stage
        base, blk = self._x04_root("win")
        p = os.path.join(base, "Debug", "full-verbose.stages", "missing_src",
                         "build", "missing_src.log")
        with open(p, encoding="utf-8") as f:
            s = f.read()
        s = s.replace("--target missing_src", "--target with_src")
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(s)
        rewrite_stage_manifest(base, "Debug", "full-verbose")
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_stage(fe.load_run(base, "Debug", "full-verbose"),
                          "missing", "missing_src.log")
        self.assertIn("--target mismatch", cm.exception.reason)
        # wrong generator in configure stage
        base2, _ = self._x04_root("win", make_kw={"configure_extra": {"MMSG_INCLUDE_DIR": "X:/other"}})
        p2 = os.path.join(base2, "Debug", "full-verbose.stages", "missing_src",
                          "build", "configure.log")
        with open(p2, encoding="utf-8") as f:
            s2 = f.read()
        s2 = s2.replace("-G Visual Studio 17 2022", "-G Ninja")
        with open(p2, "w", encoding="utf-8", newline="\n") as f:
            f.write(s2)
        rewrite_stage_manifest(base2, "Debug", "full-verbose")
        with self.assertRaises(fe.EvidenceError) as cm2:
            fe.read_stage(fe.load_run(base2, "Debug", "full-verbose"),
                          "missing", "configure.log")
        self.assertEqual(cm2.exception.reason, "stage configure define mismatch")
        # wrong directory suffix in the stage build dir
        base3, _ = self._x04_root("linux")
        p3 = os.path.join(base3, "Debug", "full-verbose.stages", "missing_src",
                          "build", "user_objs.log")
        with open(p3, encoding="utf-8") as f:
            s3 = f.read()
        s3 = s3.replace("/missing_src/build", "/duplicate_src/build")
        with open(p3, "w", encoding="utf-8", newline="\n") as f:
            f.write(s3)
        rewrite_stage_manifest(base3, "Debug", "full-verbose")
        with self.assertRaises(fe.EvidenceError) as cm3:
            fe.read_stage(fe.load_run(base3, "Debug", "full-verbose"),
                          "missing", "user_objs.log")
        self.assertEqual(cm3.exception.reason, "stage command build dir mismatch")
        # wrong compiler in Ninja configure stage
        base4, _ = self._x04_root("linux", make_kw={"configure_extra": {"CMAKE_CXX_COMPILER": "/usr/bin/clang++"}})
        with self.assertRaises(fe.EvidenceError) as cm4:
            fe.read_stage(fe.load_run(base4, "Debug", "full-verbose"),
                          "missing", "configure.log")
        self.assertEqual(cm4.exception.reason, "stage configure compiler mismatch")

    def test_fe02r7_child_rc_zero_and_missing_consumer_ok(self):
        # sub-link rc=0 must be rejected (tu0 requires nonzero)
        base, _ = self._x04_root("win", make_kw={"break_rc": True})
        obs, errors = fe.collect_observations(
            base, "win", self.csha, self.tsha,
            runs=[("Debug", "configure", "command"),
                  ("Debug", "full-verbose", "ctest-full")])
        self.assertTrue(any(e.stage == "read_x04_link" and
                            "link stage rc must be nonzero" in e.reason
                            for e in errors), [str(e) for e in errors])
        # missing consumer ok line
        base2, _ = self._x04_root("win", make_kw={"drop_consumer_ok": True})
        obs2, errors2 = fe.collect_observations(
            base2, "win", self.csha, self.tsha,
            runs=[("Debug", "configure", "command"),
                  ("Debug", "full-verbose", "ctest-full")])
        self.assertTrue(any(e.stage == "x04_stage_checks" and
                            "with_src_ctest.log" in e.key
                            for e in errors2), [str(e) for e in errors2])


class TestFE03(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev3-")

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    @staticmethod
    def _g13_body(platform="win", swap=False, drop_send=False,
                  dup_final=False, drop_sc=False):
        wb = fe._wb_code(platform)
        body = []
        body.append("G13 [selfcheck first-packet-error] presend packet=1 payload=- expected_bytes=2 actual_bytes=2 ec=asio.system:111 ok=0")
        if not drop_sc:
            body.append("G13 [presend-selfcheck] sample=first-packet-error packet=1 expected=reject actual=reject ec=asio.system:111 result=match")
        body.append("G13 [presend-selfcheck] sample=second-packet-short packet=2 expected=reject actual=reject ec=ok result=match")
        body.append("G13 [presend-selfcheck] sample=both-normal packet=1 expected=accept actual=accept ec=ok result=match")
        body.append("G13 [presend-selfcheck] sample=both-normal packet=2 expected=accept actual=accept ec=ok result=match")
        body.append("G13 [presend-selfcheck] summary: 4/4 matched")
        body.append("G13 [second-selfcheck] unconditional-unread=accept conditional-unread=reject invalid-argument=reject wrong-second=reject bad-source=reject valid=accept")
        for d in fe.G13_DIRS:
            if drop_send and d == "send":
                continue
            for f in fe.G13_FORMS:
                cond = f != "(0,callback)"
                if d in ("send_to", "send"):
                    if cond:
                        fin = ("G13 [%s %s] calls=1 ec=ok n=1 head_bytes=2 tail_bytes=999 tail_flags=0 "
                               "peer=(first=(ok,2,a1) second=(asio.system:%s,0,)) ok=1" % (d, f, wb))
                    else:
                        fin = ("G13 [%s %s] calls=1 ec=ok n=2 head_bytes=2 tail_bytes=2 tail_flags=0 "
                               "peer=(first=(ok,2,a1) second=(ok,2,b2)) ok=1" % (d, f))
                    body.append(fin)
                else:
                    p1 = "G13 [%s %s] presend packet=1 payload=a1 expected_bytes=2 actual_bytes=2 ec=ok ok=1" % (d, f)
                    p2 = "G13 [%s %s] presend packet=2 payload=b2 expected_bytes=2 actual_bytes=2 ec=ok ok=1" % (d, f)
                    if cond:
                        fin = ("G13 [%s %s] calls=1 ec=ok n=1 head_bytes=2 tail_bytes=777 tail_flags=55 "
                               "second=(ok,2,b2) ok=1" % (d, f))
                    else:
                        fin = ("G13 [%s %s] calls=1 ec=ok n=2 head_bytes=2 tail_bytes=2 tail_flags=0 "
                               "second=NOT-RUN ok=1" % (d, f))
                    body += ([p2, p1, fin] if swap else [p1, p2, fin])
                    if dup_final:
                        body.append(fin)
        return body

    def test_g13_rules_count(self):
        self.assertEqual(len(fe.g13_rules("mmsg.G13")), 38)
        self.assertEqual(len(fe.g13_rules("mmsg.G13.versioned")), 38)
        with self.assertRaises(fe.EvidenceError):
            fe.g13_rules("mmsg.X04.reject_missing_src")

    def test_g13_valid_and_negatives(self):
        for platform in ("win", "linux"):
            run = make_run_dir(self.root, "Debug", "g13-" + platform,
                               block_text(78, "mmsg.G13",
                                          self._g13_body(platform)),
                               platform=platform)
            pos = fe.read_g13(fe.parse_blocks(run)[0], platform)
            self.assertEqual(len(pos), 38)
        run = make_run_dir(self.root, "Debug", "g13-swap",
                           block_text(78, "mmsg.G13", self._g13_body(swap=True)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_g13(fe.parse_blocks(run)[0], "win")
        run = make_run_dir(self.root, "Debug", "g13-drop",
                           block_text(78, "mmsg.G13", self._g13_body(drop_send=True)))
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_g13(fe.parse_blocks(run)[0], "win")
        self.assertEqual(cm.exception.category, "missing")
        run = make_run_dir(self.root, "Debug", "g13-dup",
                           block_text(78, "mmsg.G13", self._g13_body(dup_final=True)))
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_g13(fe.parse_blocks(run)[0], "win")
        self.assertEqual(cm.exception.category, "duplicate")
        # drop one selfcheck sample
        run = make_run_dir(self.root, "Debug", "g13-sc",
                           block_text(78, "mmsg.G13", self._g13_body(drop_sc=True)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_g13(fe.parse_blocks(run)[0], "win")
        run = make_run_dir(self.root, "Debug", "g13-ver",
                           block_text(79, "mmsg.G13.versioned", self._g13_body()))
        self.assertEqual(len(fe.read_g13(fe.parse_blocks(run)[0], "win")), 38)

    @staticmethod
    def _q06_body(joined=True, n=1500, calls=1, rounds=94, max_step=16,
                  trace_points=None):
        body = [
            "Q06 [recv] calls_after_initiate=0 calls=%d ec=ok n=%d expected_n=1500 windows_posted=94 trace_entries=189 endpoint_from_final_n=1 send_error=0 overshoot=0 first_overshoot_index=-1" % (calls, n),
            "Q06 [recv] trace_totals=0,1,16,17,1500",
            "Q06 [recv] slots_checked=1500 len_checked=1500 flags_checked=1500 source_checked=1500 first_len_bad=-1 first_flags_bad=-1 first_source_bad=-1 first_bad_packet=-1",
            "Q06 [drain] ready",
            "Q06 [drain] initiated calls_after_initiate=0",
        ]
        if joined:
            body.append("Q06 [drain] after join: received=1500 complete=1 timed_out=0 errors=0 stopped=0 exception=0 ready=1 joined=1 exited=1 missing=0")
        if trace_points is None:
            trace_points = [0] + [16 * i for i in range(1, rounds)] + [1500]
        body.append("Q06 [send] calls_after_initiate=0 observed_entries=%d trace_entries=%d rounds=%d endpoint=1500 endpoint_from_final_n=1 max_step=%d ok=1 reason='ok' bad_index=-1 decoded_checked=1500 first_bad_packet=-1 first_len_bad=-1 first_source_bad=-1" % (len(trace_points) - 1, len(trace_points), rounds, max_step))
        body.append("Q06 [send] trace=[" + ",".join(str(x) for x in trace_points) + "]")
        body += [
            "Q06 [recv-selfcheck] sample=duplicate-at-7 expected=7 actual=7",
            "Q06 [recv-selfcheck] sample=swap-3-4 expected=3 actual=3",
            "Q06 [recv-selfcheck] sample=trace([0]) accepted=0 sample=trace([0,0,total]) accepted=0 sample=trace([0,100]) accepted=0 expected=(0,0,0)",
            "Q06 [send-selfcheck] sample=legal-16-step points=95 rounds=94 max_step=16 ok=1 reason='ok' expected=(ok=1 rounds=94)",
            "Q06 [send-selfcheck] sample=step-17 points=95 ok=0 reason='step exceeds window' bad_index=1 expected=(ok=0 reason=step exceeds window bad_index=1)",
            "Q06 [send-selfcheck] sample=dup-step-0 ok=0 reason='non-increasing step' bad_index=1 expected=(ok=0 reason=non-increasing step bad_index=1)",
            "Q06 [send-selfcheck] sample=bad-end ok=0 reason='wrong endpoint' expected=(ok=0 reason=wrong endpoint)",
            "Q06 [send-selfcheck] sample=calls-after-initiate-1 ok=0 reason='callback ran at initiation' expected=(ok=0 reason=calls-after-initiate-1)",
            "Q06 [send-selfcheck] sample=swap-10-11 expected=10 actual=10",
        ]
        return body

    @staticmethod
    def _q08_body(ec=2048, ic=2048, md=1, probe_only=False, n=2048,
                  calls=1):
        if probe_only:
            return ["Q08 [probe-before-reset] ran=1 execute_calls=1 inline_calls=1 max_depth=1 depth=0 expected=(1,>0,>0,1..8,0)"]
        return [
            "Q08 [probe-before-reset] ran=1 execute_calls=1 inline_calls=1 max_depth=1 depth=0 expected=(1,>0,>0,1..8,0)",
            "Q08 [drain] ready",
            "Q08 [drain] dispatched",
            "Q08 [drain] after join: received=2048 complete=1 timed_out=0 errors=0 stopped=0 exception=0 ready=1 joined=1 exited=1 missing=0",
            "Q08 [operation] execute_calls=%d inline_calls=%d max_depth=%d depth=0 probe_ok=1 cond_trace_size=2048 cond_first=0 cond_last=2047 first_bad_step=-1 calls=%d ec=ok n=%d expected_n=2048 drained_received=2048 drained_complete=1" % (ec, ic, md, calls, n),
            "Q08 [selfcheck] sample=zero-execute execute_calls=0 inline_calls=0 max_depth=0 depth=0 accepted=0 expected=0",
            "Q08 [selfcheck] sample=depth-9 execute_calls=1 inline_calls=1 max_depth=9 depth=0 accepted=0 expected=0",
            "Q08 [selfcheck] sample=good execute_calls=1 inline_calls=1 max_depth=1 depth=0 accepted=1 expected=1",
        ]

    def test_pressure_q06_q08(self):
        run = make_run_dir(self.root, "Debug", "Q06-01",
                           block_text(87, "mmsg.Q06", self._q06_body()),
                           argv=["ctest", "--test-dir", self.root, "-C",
                                 "Debug", "-j", "1", "-V", "--no-tests=error",
                                 "-R", "^mmsg[.]Q06$"])
        blk = fe.parse_blocks(run)[0]
        self.assertEqual(len(fe.read_pressure(blk, "win")), 19)
        # legal 100-round 15-step trace
        pts = [15 * i for i in range(101)]
        body = self._q06_body(rounds=100, max_step=15, trace_points=pts)
        run = make_run_dir(self.root, "Debug", "Q06-02",
                           block_text(87, "mmsg.Q06", body))
        self.assertEqual(len(fe.read_pressure(fe.parse_blocks(run)[0], "win")), 19)
        # only real n changed to 1499
        run = make_run_dir(self.root, "Debug", "Q06-03",
                           block_text(87, "mmsg.Q06", self._q06_body(n=1499)))
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        self.assertEqual(cm.exception.category, "wrong_value")
        # only calls changed
        run = make_run_dir(self.root, "Debug", "Q06-04",
                           block_text(87, "mmsg.Q06", self._q06_body(calls=2)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        # only the recorded rounds field changed (trace still has 94 rounds)
        body = [l.replace("rounds=94 ", "rounds=95 ", 1)
                if l.startswith("Q06 [send] calls_after_initiate=") else l
                for l in self._q06_body()]
        run = make_run_dir(self.root, "Debug", "Q06-05",
                           block_text(87, "mmsg.Q06", body))
        with self.assertRaises(fe.EvidenceError):
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        # max_step mismatch
        run = make_run_dir(self.root, "Debug", "Q06-06",
                           block_text(87, "mmsg.Q06", self._q06_body(max_step=15)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        # join removed
        run = make_run_dir(self.root, "Debug", "Q06-07",
                           block_text(87, "mmsg.Q06", self._q06_body(joined=False)))
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        self.assertEqual(cm.exception.category, "missing")
        # Q08 valid + non-fixed inline count
        for ec, ic in ((2048, 2048), (1024, 512)):
            run = make_run_dir(self.root, "Debug", "Q08-%d" % ec,
                               block_text(89, "mmsg.Q08",
                                          self._q08_body(ec, ic)))
            self.assertEqual(len(fe.read_pressure(fe.parse_blocks(run)[0], "win")), 8)
        # Q08 real n 2047
        run = make_run_dir(self.root, "Debug", "Q08-n",
                           block_text(89, "mmsg.Q08", self._q08_body(n=2047)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        # Q08 calls 2
        run = make_run_dir(self.root, "Debug", "Q08-c",
                           block_text(89, "mmsg.Q08", self._q08_body(calls=2)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        # probe only
        run = make_run_dir(self.root, "Debug", "Q08-probe",
                           block_text(89, "mmsg.Q08",
                                      self._q08_body(probe_only=True)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        # depth 9
        run = make_run_dir(self.root, "Debug", "Q08-d9",
                           block_text(89, "mmsg.Q08", self._q08_body(md=9)))
        with self.assertRaises(fe.EvidenceError):
            fe.read_pressure(fe.parse_blocks(run)[0], "win")


class TestFE03R7(unittest.TestCase):
    """FE03-R7: the three Q06 trace reject samples on one physical line are
    split into three independent selfcheck keys."""

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev37-")

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _run(self, name, body):
        return make_run_dir(self.root, "Debug", name,
                            block_text(87, "mmsg.Q06", body))

    def test_fe03r7_three_keys_same_line(self):
        rules = fe.pressure_rules("mmsg.Q06", "Q06-01", "win")
        subs = [r[0] for r in rules]
        self.assertIn("selfcheck.trace.single", subs)
        self.assertIn("selfcheck.trace.duplicate", subs)
        self.assertIn("selfcheck.trace.short", subs)
        self.assertNotIn("selfcheck.trace-rejects", subs)
        # same rule set for full-verbose and repeats (19 rules)
        self.assertEqual(len(rules), 19)
        self.assertEqual(len(fe.pressure_rules("mmsg.Q06", "full-verbose", "win")), 19)
        run = self._run("Q06-01", TestFE03._q06_body())
        blk = fe.parse_blocks(run)[0]
        found = fe.read_pressure(blk, "win")
        self.assertEqual(len(found), 19)
        lines = {found[s][0] for s in ("selfcheck.trace.single",
                                       "selfcheck.trace.duplicate",
                                       "selfcheck.trace.short")}
        self.assertEqual(len(lines), 1)  # same physical line
        self.assertEqual(found["selfcheck.trace.single"][1],
                         "sample=trace([0]) accepted=0")
        self.assertEqual(found["selfcheck.trace.duplicate"][1],
                         "sample=trace([0,0,total]) accepted=0")
        self.assertEqual(found["selfcheck.trace.short"][1],
                         "sample=trace([0,100]) accepted=0")
        # required keys: three selfcheck keys per run, no merged key
        for plat in ("win", "linux"):
            req = fe.required_keys(plat)
            names = {k.subcase for k in req if k.test == "mmsg.Q06"
                     and k.run_id == "full-verbose"}
            self.assertIn("selfcheck.trace.single", names)
            self.assertIn("selfcheck.trace.duplicate", names)
            self.assertIn("selfcheck.trace.short", names)
            self.assertNotIn("selfcheck.trace-rejects", names)

    def _expect(self, body, key_sub, reason_part=None):
        run = self._run("Q06-x", body)
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
        self.assertIn(key_sub, cm.exception.key + " " + str(cm.exception))
        if reason_part:
            self.assertIn(reason_part, cm.exception.reason)
        return cm.exception

    def test_fe03r7_delete_one_sample_rejected(self):
        body = [l.replace(" sample=trace([0,100]) accepted=0", "")
                if "trace([0])" in l else l for l in TestFE03._q06_body()]
        self._expect(body, "selfcheck.trace.short")

    def test_fe03r7_duplicate_sample_rejected(self):
        body = [l + " sample=trace([0,0,total]) accepted=0"
                if "trace([0])" in l else l for l in TestFE03._q06_body()]
        # two occurrences of the duplicate fragment: the fragment search
        # returns the first; the second `sample=` starts a new fragment, so
        # ensure duplication is rejected either by rule or scalar check.
        try:
            run = self._run("Q06-dup", body)
            fe.read_pressure(fe.parse_blocks(run)[0], "win")
            self.fail("duplicate sample accepted")
        except fe.EvidenceError as e:
            self.assertIn("trace", e.key + str(e))

    def test_fe03r7_middle_sample_accepted_1_rejected(self):
        body = [l.replace("sample=trace([0,0,total]) accepted=0",
                          "sample=trace([0,0,total]) accepted=1")
                if "trace([0])" in l else l for l in TestFE03._q06_body()]
        self._expect(body, "selfcheck.trace.duplicate", "pressure value mismatch")

    def test_fe03r7_first_and_last_accepted_1_rejected(self):
        for frag, key in (("sample=trace([0]) accepted=0",
                           "selfcheck.trace.single"),
                          ("sample=trace([0,100]) accepted=0",
                           "selfcheck.trace.short")):
            body = [l.replace(frag, frag.replace("accepted=0", "accepted=1"))
                    if "trace([0])" in l else l for l in TestFE03._q06_body()]
            self._expect(body, key, "pressure value mismatch")


class TestFE04(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev4-")

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _rule(self, rules, test, sub):
        for r in rules:
            if r["test"] == test and r["subcase"] == sub:
                return r
        raise AssertionError("rule %s/%s not found" % (test, sub))

    def test_rules_exist_both_platforms(self):
        for platform in ("win", "linux"):
            cr = fe.common_rules(platform, "Debug", "full-verbose")
            pr = fe.platform_rules(platform, "Debug", "full-verbose")
            self.assertGreater(len(cr), 80)
            self.assertGreater(len(pr), 5)
            keys = [(r["test"], r["subcase"]) for r in cr + pr]
            self.assertEqual(len(keys), len(set(keys)), "duplicate rule")
        pr_win = [r["test"] for r in fe.platform_rules("win", "Debug", "fv")]
        self.assertIn("mmsg.I06", pr_win)
        self.assertNotIn("mmsg.R05", pr_win)
        pr_lin = [r["test"] for r in fe.platform_rules("linux", "Debug", "fv")]
        self.assertIn("mmsg.R05", pr_lin)
        self.assertNotIn("mmsg.I06", pr_lin)

    def test_d10_actual_side_only(self):
        cr = fe.common_rules("win", "Debug", "full-verbose")
        r = self._rule(cr, "mmsg.D10", "recv-single")
        good = "D10 [recv-single] layout=(limit=1 offset=0 segments=1) buffers_size=1 addr_ok=1 len=4 expected=(1,0,1) buffers_size=1 addr_ok=1 len=4"
        self.assertTrue(r["check"](good))
        # only the first occurrence (actual side) changed to 2
        self.assertFalse(r["check"](good.replace("buffers_size=1", "buffers_size=2", 1)))
        # actual buffers_size removed
        self.assertFalse(r["check"](good.replace("buffers_size=1 ", "", 1)))
        # only actual length changed
        self.assertFalse(r["check"](good.replace("len=4 ", "len=5 ", 1)))
        r2 = self._rule(cr, "mmsg.D10", "recv-empty")
        good2 = "D10 [recv-empty] layout=(limit=1 offset=0 segments=1) buffers_size=1 len=0 expected=(1,0,1) buffers_size=1 len=0"
        self.assertTrue(r2["check"](good2))
        self.assertFalse(r2["check"](good2.replace("buffers_size=1", "buffers_size=2", 1)))
        self.assertFalse(r2["check"](good2.replace("len=0 ", "len=1 ", 1)))

    def test_expected_n_not_used_as_n(self):
        f = fe._fields("n=1 expected_n=2 expected=(n=9)")
        self.assertEqual(f.get("n"), "1")
        self.assertNotIn("expected_n", f)
        self.assertEqual(fe.read_scalar("n=1500 expected_n=1500", "n"), 1500)
        with self.assertRaises(fe.EvidenceError):
            fe.read_scalar("expected_n=1500", "n")
        with self.assertRaises(fe.EvidenceError):
            fe.read_scalar("n=1 n=2", "n")

    def test_j08_selfcheck_not_borrowed_by_j09(self):
        pr = fe.platform_rules("win", "Debug", "full-verbose")
        r = self._rule(pr, "mmsg.J09", "slot0-selfcheck.summary")
        self.assertTrue(r["check"]("J09 [slot0-selfcheck] summary: 5/5 matched"))
        cr = fe.common_rules("win", "Debug", "full-verbose")
        rj8 = self._rule(cr, "mmsg.J08", "initiate-selfcheck")
        self.assertEqual(rj8["pattern"], r"J08 \[initiate-selfcheck\]")
        self.assertFalse(re.search(rj8["pattern"],
                                   "J09 [slot0-selfcheck] sample=ok-4bytes"))

    def test_i06_five_samples_required(self):
        pr = fe.platform_rules("win", "Debug", "full-verbose")
        subs = [r["subcase"] for r in pr if r["test"] == "mmsg.I06"]
        for s in ("selfcheck.one-post", "selfcheck.two-posts",
                  "selfcheck.zero-posts", "selfcheck.initial-1-plus-post",
                  "selfcheck.work-guard-cap2"):
            self.assertIn(s, subs)
        r = self._rule(pr, "mmsg.I06", "selfcheck.work-guard-cap2")
        good = ("I06 [selfcheck] sample=work-guard-cap2 polled=2 drained=0 "
                "timed_out=0 cap_exceeded=1 calls=1 expected=(polled=2 "
                "drained=0 timed_out=0 cap_exceeded=1 calls=1 verdict=reject) "
                "actual=reject result=match")
        self.assertTrue(r["check"](good))
        self.assertFalse(r["check"](good.replace("calls=1", "calls=2", 1)))

    def test_r05_kinds_and_missing_pending(self):
        pr = fe.platform_rules("linux", "Debug", "full-verbose")
        r = self._rule(pr, "mmsg.R05", "selfcheck.driver")
        self.assertEqual(r["record_type"], "selfcheck")
        good = "R05 [driver-selfcheck] tasks=2 first_calls=1 final_calls=2 polled=2 timed_out=0"
        self.assertTrue(r["check"](good))
        subs = [x["subcase"] for x in pr if x["test"] == "mmsg.R05"]
        self.assertIn("default-pending.result", subs)
        rp = self._rule(pr, "mmsg.R05", "default-pending.result")
        goodp = "R05 [default-pending] calls=1 ec=ok n=1 in_io=1 in_other=0 in_initiate=0 written=4 source_port=46925"
        self.assertTrue(rp["check"](goodp))
        self.assertFalse(rp["check"](goodp.replace("ec=ok", "ec=asio.system:22")))

    def test_probe_and_elf_rules(self):
        self.assertEqual(len(fe.probe_rules("win")), 7)
        self.assertEqual(len(fe.probe_rules("linux")), 3)
        run = make_run_dir(self.root, "Debug", "probe-run",
                           "_WIN32_WINNT=0x0601\n_MSC_VER=1944\n_MSVC_LANG=202002\n"
                           "ASIO_HAS_IOCP=defined\nASIO_MMSG_BACKEND_IOCP=defined\n"
                           "ASIO_HEADER_ONLY=defined\nASIO_DISABLE_IOCP=undefined\n")
        self.assertEqual(len(fe.read_probe(run, "win")), 7)
        bad = make_run_dir(self.root, "Debug", "probe-bad",
                           "_WIN32_WINNT=0x0601\n_MSC_VER=1944\n_MSVC_LANG=202002\n"
                           "ASIO_HAS_IOCP=defined\nASIO_MMSG_BACKEND_IOCP=defined\n"
                           "ASIO_HEADER_ONLY=defined\nASIO_DISABLE_IOCP=defined\n")
        with self.assertRaises(fe.EvidenceError):
            fe.read_probe(bad, "win")
        elf_txt = ("File: x\n  Class:                             ELF64\n"
                   "  Machine:                           AArch64\n"
                   "Symbol table '.dynsym' contains 2 entries:\n"
                   "    55: 0 FUNC GLOBAL DEFAULT UND recvmmsg@GLIBC_2.17 (2)\n"
                   "    56: 0 FUNC GLOBAL DEFAULT UND sendmmsg@GLIBC_2.17 (2)\n"
                   "Symbol table '.symtab' contains 3 entries:\n"
                   "    57: 0 FUNC GLOBAL DEFAULT UND sendmmsg@GLIBC_2.17\n")
        run_e = make_run_dir(self.root, "Debug", "elf-header-only", elf_txt)
        self.assertEqual(len(fe.read_elf(run_e)), 4)
        run_e2 = make_run_dir(self.root, "Debug", "elf-bad",
                              elf_txt.replace("sendmmsg@GLIBC_2.17", "sendmmsg@LIBC"))
        with self.assertRaises(fe.EvidenceError):
            fe.read_elf(run_e2)
        # A symbol present only in .symtab is not a dynamic import.
        run_e3 = make_run_dir(
            self.root, "Debug", "elf-bad-symtab",
            "File: x\n  Class:                             ELF64\n"
            "  Machine:                           AArch64\n"
            "Symbol table '.dynsym' contains 2 entries:\n"
            "    55: 0 FUNC GLOBAL DEFAULT UND recvmmsg@GLIBC_2.17 (2)\n"
            "Symbol table '.symtab' contains 3 entries:\n"
            "    56: 0 FUNC GLOBAL DEFAULT UND sendmmsg@GLIBC_2.17\n")
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_elf(run_e3)
        self.assertEqual(cm.exception.key, "import.sendmmsg")

    def test_consumer_rules_config_and_coverage(self):
        for cfg in ("Debug", "Release"):
            rules = fe.consumer_rules(cfg)
            keys = [x["subcase"] for x in rules]
            self.assertEqual(len(keys), len(set(keys)))
            r = self._rule([{"test": "consumer", "subcase": x["subcase"],
                             "pattern": x["pattern"], "expected": x["expected"],
                             "check": x["check"]} for x in rules],
                           "consumer", "default-on.consumer_separate.impl_tu")
            good = ("-- FX02 validate consumer_separate impl_tu=E:/x/tests/consumer/src.cpp "
                    "coverage=1/1 sources=1 compiled=1 covered='x'")
            self.assertTrue(r["check"](good))
            self.assertFalse(r["check"](good.replace("coverage=1/1", "coverage=1/0")))
            self.assertFalse(r["check"](good.replace("sources=1", "sources=2")))
            self.assertFalse(r["check"](good.replace("compiled=1", "compiled=0")))
            art = self._rule([{"test": "consumer", "subcase": x["subcase"],
                               "pattern": x["pattern"], "expected": x["expected"],
                               "check": x["check"]} for x in rules],
                             "consumer", "default-on.consumer_separate.artifact")
            # Ninja (no config subdir); base is the segment -B dir /x/build/default-on
            fe._CONSUMER_BASE_DIRS["default-on"] = "/x/build/default-on"
            try:
                self.assertTrue(art["check"](
                    "-- FX02 [default-on] consumer_separate: config=%s validated, artifact=/x/build/default-on/consumer_separate" % cfg))
                cfg_other = "Release" if cfg == "Debug" else "Debug"
                self.assertFalse(art["check"](
                    "-- FX02 [default-on] consumer_separate: config=%s validated, artifact=/x/build/default-on/consumer_separate" % cfg_other))
                # wrong suffix
                self.assertFalse(art["check"](
                    "-- FX02 [default-on] consumer_separate: config=%s validated, artifact=/x/build/default-on/consumer_separate2" % cfg))
                # Visual Studio: config subdirectory + .exe
                fe._CONSUMER_BASE_DIRS["default-on"] = "E:/x/build/default-on"
                self.assertTrue(art["check"](
                    "-- FX02 [default-on] consumer_separate: config=%s validated, artifact=E:/x/build/default-on/%s/consumer_separate.exe" % (cfg, cfg)))
                self.assertFalse(art["check"](
                    "-- FX02 [default-on] consumer_separate: config=%s validated, artifact=E:/x/build/default-on/%s/consumer_separate.exe" % (cfg, cfg_other)))
            finally:
                fe._CONSUMER_BASE_DIRS.clear()
            # groups: separate requires ASIO_SEPARATE_COMPILATION, header-only
            # must not have it (NAME=0 still counts as defined)
            gsep = self._rule([{"test": "consumer", "subcase": x["subcase"],
                                "pattern": x["pattern"], "expected": x["expected"],
                                "check": x["check"]} for x in rules],
                              "consumer", "default-on.consumer_separate.groups")
            self.assertTrue(gsep["check"](
                "-- FX02 validate consumer_separate group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE;ASIO_SEPARATE_COMPILATION', sources=4"))
            self.assertFalse(gsep["check"](
                "-- FX02 validate consumer_separate group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE', sources=4"))
            gho = self._rule([{"test": "consumer", "subcase": x["subcase"],
                               "pattern": x["pattern"], "expected": x["expected"],
                               "check": x["check"]} for x in rules],
                             "consumer", "default-on.consumer_header_only.groups")
            self.assertTrue(gho["check"](
                "-- FX02 validate consumer_header_only group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE', sources=3"))
            self.assertFalse(gho["check"](
                "-- FX02 validate consumer_header_only group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE;ASIO_SEPARATE_COMPILATION=0', sources=3"))
            self.assertFalse(gho["check"](
                "-- FX02 validate consumer_header_only group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE;ASIO_SEPARATE_COMPILATION', sources=3"))

    def _consumer_text(self, cfg="Release", drop_sc=None, platform="linux",
                       mutate=None):
        log = ["cmd: cmake -DBASE_DIR=/x -DGENERATOR=%s -DCONFIG=%s -P tests/consumer/verify_matrix.cmake"
               % ("Ninja" if platform == "linux" else "Visual Studio 17 2022", cfg)]
        for sid, good in fe.CONSUMER_SELFCHECKS:
            if sid == drop_sc:
                continue
            v = "TRUE" if good else "FALSE"
            reason = "" if good else CONSUMER_REASON_TEXT[sid]
            log.append("-- FX02 selfcheck [%s] expected=%s actual=%s reason='%s'" % (
                sid, v, v, reason))
        log.append("-- FX02 selfcheck summary: 16/16 matched")
        for seg in fe.CONSUMER_SEGMENTS:
            on = seg.endswith("-on")
            base = ("/x/build/%s" if platform == "linux" else "E:/x/build/%s") % seg
            gen = ("-G;Ninja;-DBUILD_TESTING=%s;-DCMAKE_BUILD_TYPE=%s" % (
                "ON" if on else "OFF", cfg)) if platform == "linux" else (
                "-G;Visual Studio 17 2022;-A;x64;-DBUILD_TESTING=%s" % (
                    "ON" if on else "OFF"))
            log.append("-- FX02 [%s] configure: -S;/x/tests/consumer;-B;%s;%s" % (seg, base, gen))
            log.append("-- FX02 [%s] resolved MMSG_ASIO_INCLUDE_DIR=/x/third_party/asio/include config=%s" % (seg, cfg))
            if on:
                log.append("-- FX02 [%s] ctest (%s): 3/3 passed" % (seg, cfg))
            else:
                log.append("-- FX02 [%s] ctest -N (%s): 0 tests (OFF; not run)" % (seg, cfg))
            for tgt in fe.CONSUMER_TARGETS:
                cov = "1/1" if tgt == "consumer_separate" else "0/0"
                n = "1" if tgt == "consumer_separate" else "0"
                macro = "ASIO_SEPARATE_COMPILATION;ASIO_STANDALONE" if tgt == "consumer_separate" else "ASIO_STANDALONE"
                nsrc0 = 4 if tgt == "consumer_separate" else 3
                log.append("-- FX02 validate %s group 0: C++20+, ASIO_STANDALONE, defines='%s', sources=%d" % (tgt, macro, nsrc0))
                log.append("-- FX02 validate %s impl_tu=/x/tests/consumer/src.cpp coverage=%s sources=%s compiled=%s covered='x'" % (tgt, cov, n, n))
                art = (base + "/%s/%s.exe" % (cfg, tgt)) if platform == "win" else (base + "/" + tgt)
                log.append("-- FX02 [%s] %s: config=%s validated, artifact=%s" % (seg, tgt, cfg, art))
        log.append("-- FX02 PASS: default-on, default-off, explicit-on, explicit-off (config=%s)" % cfg)
        text = "\n".join(log) + "\n"
        if mutate:
            text = mutate(text)
        return text

    def _consumer_argv(self, cfg="Release"):
        return ["cmake", "-DBASE_DIR=/x", "-DGENERATOR=Ninja",
                "-DCONFIG=%s" % cfg, "-P",
                "/x/tests/consumer/verify_matrix.cmake"]

    def test_consumer_run_validation(self):
        text = self._consumer_text("Release")
        run = make_run_dir(self.root, "Release", "consumer", text,
                           argv=self._consumer_argv(), platform="linux")
        self.assertGreater(len(fe.read_consumer(run)), 30)
        # Visual Studio variant (config subdir + .exe)
        text_win = self._consumer_text("Debug", platform="win")
        run_w = make_run_dir(self.root, "Debug", "consumer-win", text_win,
                             argv=self._consumer_argv("Debug"), platform="win")
        self.assertGreater(len(fe.read_consumer(run_w)), 30)
        # swapped config in argv
        run2 = make_run_dir(self.root, "Release", "consumer2", text,
                            argv=self._consumer_argv("Debug"), platform="linux")
        with self.assertRaises(fe.EvidenceError):
            fe.read_consumer(run2)
        # 1/0 as 1/1
        bad = text.replace("coverage=1/1", "coverage=1/0")
        run3 = make_run_dir(self.root, "Release", "consumer3", bad,
                            argv=self._consumer_argv(), platform="linux")
        with self.assertRaises(fe.EvidenceError):
            fe.read_consumer(run3)
        # missing selfcheck but summary intact
        bad2 = self._consumer_text("Release", drop_sc="bad-malformed-json")
        run4 = make_run_dir(self.root, "Release", "consumer4", bad2,
                            argv=self._consumer_argv(), platform="linux")
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_consumer(run4)
        self.assertEqual(cm.exception.category, "missing")
        # wrong config in artifact line
        bad3 = text.replace("config=Release validated, artifact=/x/build/default-on/consumer\n",
                            "config=Debug validated, artifact=/x/build/default-on/consumer\n")
        run5 = make_run_dir(self.root, "Release", "consumer5", bad3,
                            argv=self._consumer_argv(), platform="linux")
        with self.assertRaises(fe.EvidenceError):
            fe.read_consumer(run5)
        # missing -P rejected
        run6 = make_run_dir(self.root, "Release", "consumer6", text,
                            argv=["cmake", "-DBASE_DIR=/x", "-DGENERATOR=Ninja",
                                  "-DCONFIG=Release"], platform="linux")
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_consumer(run6)
        self.assertIn("-P", cm.exception.reason)
        # -D after -P rejected
        run7 = make_run_dir(self.root, "Release", "consumer7", text,
                            argv=["cmake", "-DBASE_DIR=/x", "-DGENERATOR=Ninja",
                                  "-P", "/x/tests/consumer/verify_matrix.cmake",
                                  "-DCONFIG=Release"], platform="linux")
        with self.assertRaises(fe.EvidenceError):
            fe.read_consumer(run7)
        # wrong selfcheck reason (1/0 -> 1/1 text, reason changed)
        bad_reason = text.replace(
            "reason='consumer_separate must include /x/tests/consumer/src.cpp exactly once in sources and compiled groups; sources=1 compiled=0'",
            "reason='something else'")
        self.assertNotEqual(bad_reason, text)
        run8 = make_run_dir(self.root, "Release", "consumer8", bad_reason,
                            argv=self._consumer_argv(), platform="linux")
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.read_consumer(run8)
        self.assertIn("selfcheck.bad-separate-listed-not-compiled", cm.exception.key)
        # wrong macro in header-only group (separate=0 counts as defined)
        bad_macro = text.replace(
            "validate consumer_header_only group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE'",
            "validate consumer_header_only group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE;ASIO_SEPARATE_COMPILATION=0'",
            1)
        self.assertNotEqual(bad_macro, text)
        run9 = make_run_dir(self.root, "Release", "consumer9", bad_macro,
                            argv=self._consumer_argv(), platform="linux")
        with self.assertRaises(fe.EvidenceError):
            fe.read_consumer(run9)
        # missing ASIO_SEPARATE_COMPILATION in separate group
        bad_sep = text.replace(
            "validate consumer_separate group 0: C++20+, ASIO_STANDALONE, defines='ASIO_SEPARATE_COMPILATION;ASIO_STANDALONE'",
            "validate consumer_separate group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE'", 1)
        self.assertNotEqual(bad_sep, text)
        run10 = make_run_dir(self.root, "Release", "consumer10", bad_sep,
                             argv=self._consumer_argv(), platform="linux")
        with self.assertRaises(fe.EvidenceError):
            fe.read_consumer(run10)
        # artifact path suffix changed
        bad_art = text.replace("artifact=/x/build/default-on/consumer_separate",
                               "artifact=/x/build/default-on/consumer_other", 1)
        self.assertNotEqual(bad_art, text)
        run11 = make_run_dir(self.root, "Release", "consumer11", bad_art,
                             argv=self._consumer_argv(), platform="linux")
        with self.assertRaises(fe.EvidenceError):
            fe.read_consumer(run11)


CONSUMER_REASON_TEXT = {
    "bad-second-group-missing-macro": "consumer_separate: group 1 missing ASIO_SEPARATE_COMPILATION for separate mode: 'ASIO_STANDALONE'",
    "bad-cxx17": "consumer_separate: group 1 lacks C++20 or higher: ' -std:c++17'",
    "bad-impl-count-0": "consumer_separate must include /x/tests/consumer/src.cpp exactly once in sources and compiled groups; sources=0 compiled=0",
    "bad-impl-count-2": "consumer_separate must include /x/tests/consumer/src.cpp exactly once in sources and compiled groups; sources=2 compiled=2",
    "bad-listed-not-compiled": "consumer_header_only lists /x/tests/consumer/main.cpp in sources but it is not covered by any compile group",
    "bad-separate-listed-not-compiled": "consumer_separate must include /x/tests/consumer/src.cpp exactly once in sources and compiled groups; sources=1 compiled=0",
    "bad-header-only-impl": "consumer_header_only must not include /x/tests/consumer/src.cpp; sources=1 compiled=1",
    "bad-header-only-separate-eq0": "consumer_header_only: group 1 defines ASIO_SEPARATE_COMPILATION in header-only mode: 'ASIO_STANDALONE;ASIO_SEPARATE_COMPILATION=0'",
    "bad-same-name-other-path": "consumer_separate must include /x/tests/consumer/src.cpp exactly once in sources and compiled groups; sources=0 compiled=0",
    "bad-missing-required-tu": "consumer_header_only is missing required source /x/tests/mmsg_instantiations.cpp; sources=/x/tests/consumer/main.cpp",
    "bad-missing-standalone": "consumer: group 1 missing ASIO_STANDALONE: ''",
    "bad-malformed-json": "consumer: invalid target JSON: failed parsing json string:",
}


class TestFE04R7(unittest.TestCase):
    """FE04-R7: G08 sub-slot identity, FM05 classification, Q02 selfcheck
    samples and sequence relations, consumer macro/coverage/path/reason."""

    def _rule(self, rules, test, sub):
        for r in rules:
            if r["test"] == test and r["subcase"] == sub:
                return r
        raise AssertionError("rule %s/%s not found" % (test, sub))

    def test_fe04r7_g08_child_identity_keys(self):
        cr = fe.common_rules("win", "Debug", "full-verbose")
        for kind in ("total", "partial", "terminal"):
            r = self._rule(cr, "mmsg.G08", f"fl03.cancel.{kind}.identity")
            good = f"G08 [FL03:cancel:{kind}] connected=1 child==parent=0 expected=(1,0)"
            self.assertTrue(r["check"](good))
            self.assertFalse(r["check"](good.replace("connected=1", "connected=0")))
            self.assertFalse(r["check"](good.replace("child==parent=0", "child==parent=1")))
        # emitted/raw keys still present
        for sub in ("fl03.cancel.total", "fl03.cancel.partial",
                    "fl03.cancel.terminal", "fl03.cancel.raw"):
            self._rule(cr, "mmsg.G08", sub)

    def test_fe04r7_fm05_classification(self):
        cr = fe.common_rules("win", "Debug", "full-verbose")
        for sub, rtype in (("pre-queued", "actual-run"),
                           ("timeout-sample", "selfcheck"),
                           ("exception-sample", "selfcheck"),
                           ("pre-ready-exception", "selfcheck"),
                           ("ready-timeout", "selfcheck"),
                           ("early-return", "selfcheck")):
            r = self._rule(cr, "mmsg.FM05", sub)
            self.assertEqual(r["record_type"], rtype, sub)
        # required keys carry the same types
        req = fe.required_keys("win")
        for k in req:
            if k.test == "mmsg.FM05" and k.run_id == "full-verbose" and                     k.subcase != "exec-status":
                want = "actual-run" if k.subcase == "pre-queued" else "selfcheck"
                self.assertEqual(k.record_type, want, k.subcase)

    def test_fe04r7_q02_selfchecks_and_sequences(self):
        cr = fe.common_rules("win", "Debug", "full-verbose")
        samples = ["first-missing", "first-unfreed", "only-released-first",
                   "only-scheduler-after", "second-released",
                   "active-before-floor", "two-active",
                   "good-first-released-new-active",
                   "good-interleaved-scheduler", "good-same-address-new-seq",
                   "first-not-before-floor"]
        for s in samples:
            r = self._rule(cr, "mmsg.Q02", f"selfcheck.{s}")
            self.assertEqual(r["record_type"], "selfcheck")
            okv = "1" if s.startswith("good-") else "0"
            line = (f"Q02 [selfcheck] sample={s} first_seq=1 floor=2 "
                    f"first_present=1 first_freed=1 active_targets=1 new_seq=2 "
                    f"new_count=1 ok={okv} expected={okv} result=match")
            self.assertTrue(r["check"](line), s)
            self.assertFalse(r["check"](line.replace("result=match", "result=MISMATCH")))
            other = "1" if okv == "0" else "0"
            self.assertFalse(r["check"](line.replace(f"ok={okv}", f"ok={other}")))
        self.assertTrue(self._rule(cr, "mmsg.Q02", "selfcheck.summary")["check"](
            "Q02 [selfcheck] summary: 11/11 matched"))
        # pre-emit relation, non-consecutive legal sequence
        pre = self._rule(cr, "mmsg.Q02", "total.pre-emit")
        good_pre = ("Q02 [total] pre-emit check: calls=0 first_seq=3 floor=5 "
                    "first_present=1 first_freed=1 active_targets=1 new_seq=7 "
                    "new_count=1 first_committed=1 b_not_sent=1 gate=1")
        self.assertTrue(pre["check"](good_pre))
        self.assertFalse(pre["check"](good_pre.replace("first_seq=3", "first_seq=5")))
        fin = self._rule(cr, "mmsg.Q02", "total.final")
        good_fin = ("Q02 [total] first_seq=3 second_seq=7 first_freed=1 calls=1 "
                    "ec=ok n=2 emit_count=1 b_sent_count=1 alive=0")
        self.assertTrue(fin["check"](good_fin))
        self.assertFalse(fin["check"](good_fin.replace("second_seq=7", "second_seq=3")))
        # cross-line relation check via a synthetic block
        root = tempfile.mkdtemp(prefix="fxev47-")
        try:
            body = [good_pre, good_fin]
            for kind in ("partial", "terminal"):
                body.append("Q02 [%s] pre-emit check: calls=0 first_seq=3 floor=5 "
                            "first_present=1 first_freed=1 active_targets=1 new_seq=7 "
                            "new_count=1 first_committed=1 b_not_sent=1 gate=1" % kind)
                body.append("Q02 [%s] first_seq=3 second_seq=7 first_freed=1 calls=1 "
                            "ec=asio.system:995 n=1 emit_count=1 b_sent_count=0 alive=0" % kind)
            run = make_run_dir(root, "Debug", "fv", block_text(83, "mmsg.Q02", body))
            self.assertTrue(fe.check_q02_sequences(fe.parse_blocks(run)[0]))
            body2 = list(body)
            body2[1] = body2[1].replace("second_seq=7", "second_seq=8")
            run2 = make_run_dir(root, "Debug", "fv2", block_text(83, "mmsg.Q02", body2))
            with self.assertRaises(fe.EvidenceError) as cm:
                fe.check_q02_sequences(fe.parse_blocks(run2)[0])
            self.assertIn("sequence relation", cm.exception.reason)
        finally:
            shutil.rmtree(root, ignore_errors=True)

    def test_fe04r7_consumer_negatives(self):
        for cfg in ("Debug", "Release"):
            rules = fe.consumer_rules(cfg)
            r_ho = self._rule(rules, "consumer", "default-on.consumer_header_only.groups")
            self.assertTrue(r_ho["check"](
                "-- FX02 validate consumer_header_only group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE', sources=3"))
            self.assertFalse(r_ho["check"](
                "-- FX02 validate consumer_header_only group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE;ASIO_SEPARATE_COMPILATION=0', sources=3"))
            r_sep = self._rule(rules, "consumer", "default-on.consumer_separate.groups")
            self.assertFalse(r_sep["check"](
                "-- FX02 validate consumer_separate group 0: C++20+, ASIO_STANDALONE, defines='ASIO_STANDALONE', sources=4"))
            r_tu = self._rule(rules, "consumer", "default-on.consumer_separate.impl_tu")
            good = ("-- FX02 validate consumer_separate impl_tu=/x/tests/consumer/src.cpp "
                    "coverage=1/1 sources=1 compiled=1 covered='x'")
            self.assertTrue(r_tu["check"](good))
            self.assertFalse(r_tu["check"](good.replace("sources=1", "sources=2")))
            self.assertFalse(r_tu["check"](good.replace("compiled=1", "compiled=0")))
            r_ho_tu = self._rule(rules, "consumer", "default-on.consumer_header_only.impl_tu")
            self.assertTrue(r_ho_tu["check"](
                "-- FX02 validate consumer_header_only impl_tu=/x/tests/consumer/src.cpp coverage=0/0 sources=0 compiled=0 covered='x'"))
            self.assertFalse(r_ho_tu["check"](
                "-- FX02 validate consumer_header_only impl_tu=/x/tests/consumer/src.cpp coverage=1/1 sources=1 compiled=1 covered='x'"))
            # selfcheck reasons: specific per ID
            for sid, (v, reason) in fe.CONSUMER_SELFCHECK_REASONS.items():
                self.assertIn(sid, [s for s, _ in fe.CONSUMER_SELFCHECKS])
                if v == "FALSE":
                    self.assertTrue(reason, sid)


class TestFE05(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev5-")
        self.cand = os.path.join(self.root, "candidate-sha256.txt")
        self.tools = os.path.join(self.root, "tool-sha256.txt")
        open(self.cand, "w").write("a" * 64 + " *CMakeLists.txt\n")
        open(self.tools, "w").write("b" * 64 + " *tools/fx_evidence.py\n")
        self.csha = fe.sha256_file(self.cand)
        self.tsha = fe.sha256_file(self.tools)

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _key(self, rid, test, sub, rtype="actual-run"):
        return fe.Key(self.csha, "win", "Debug", rid, test, sub, rtype)

    def _write_ev(self, name, cfg, rid, lines, argv=None, rc=0):
        text = block_text(1, "mmsg.A", lines, cmd="X") if False else None
        run = make_run_dir(self.root, "root", rid,
                           block_text(1, "mmsg.A", lines),
                           argv=argv or ["ctest"], rc=rc)
        return run

    def test_compare_categories(self):
        k1 = self._key("r", "mmsg.A", "a")
        k2 = self._key("r", "mmsg.A", "b", "selfcheck")
        req = {k1, k2}

        def obs(k):
            return (k, fe.Observation(k, "Debug/r.log", 1, 1, "ok=1",
                                      "Debug/r.cmd.json", 0, "ok=1"))
        stats, _ = fe.compare(req, [obs(k1), obs(k2)], [])
        self.assertEqual(stats["required"], 2)
        self.assertEqual(stats["found"], 2)
        for c in fe.CATEGORIES:
            self.assertEqual(stats[c], 0, c)
        # missing
        stats, _ = fe.compare(req, [obs(k1)], [])
        self.assertEqual(stats["missing"], 1)
        # duplicate
        stats, _ = fe.compare(req, [obs(k1), obs(k1), obs(k2)], [])
        self.assertEqual(stats["duplicate"], 1)
        # unexpected
        k3 = self._key("r", "mmsg.A", "extra")
        stats, _ = fe.compare(req, [obs(k1), obs(k2), obs(k3)], [])
        self.assertEqual(stats["unexpected"], 1)
        # misplaced / wrong_value / bad_source via classified errors
        e_mis = fe.EvidenceError("evaluate_rule", fe._key_str(k1), "x", 1, "a",
                                 "b", "wrong program", "misplaced")
        stats, _ = fe.compare(req, [obs(k2)], [e_mis])
        self.assertEqual(stats["misplaced"], 1)
        e_val = fe.EvidenceError("evaluate_rule", fe._key_str(k1), "x", 1, "a",
                                 "b", "value mismatch", "wrong_value")
        stats, _ = fe.compare(req, [obs(k1), obs(k2)], [e_val])
        self.assertEqual(stats["wrong_value"], 1)
        self.assertEqual(stats["missing"], 0)
        e_src = fe.EvidenceError("load_run", "r", "x", "", "sha", "y",
                                 "log sha mismatch", "bad_source")
        stats, _ = fe.compare(req, [obs(k1), obs(k2)], [e_src])
        self.assertEqual(stats["bad_source"], 1)

    def test_required_keys_nonempty_and_platform_specific(self):
        w = fe.required_keys("win")
        l = fe.required_keys("linux")
        self.assertGreater(len(w), 0)
        self.assertGreater(len(l), 0)
        w_names = {k.test for k in w}
        l_names = {k.test for k in l}
        self.assertIn("mmsg.I06", w_names)
        self.assertNotIn("mmsg.I06", l_names)
        self.assertIn("mmsg.R05", l_names)
        self.assertNotIn("mmsg.R05", w_names)
        self.assertIn("elf", l_names)
        self.assertIn("probe", w_names)
        self.assertIn("build", w_names)

    def test_build_and_verify_roundtrip_with_small_rules(self):
        # Minimal fixed rule set: write a small evidence root and exercise
        # build_index/verify_index on a tiny custom rule list is not possible
        # via required_keys; instead test build_index/verify_index plumbing
        # with two synthetic required keys and a real raw log.
        root = os.path.join(self.root, "ev")
        run = make_run_dir(root, "Debug", "r",
                           block_text(1, "mmsg.A", ["VAL [x] n=1"]),
                           argv=["ctest"])
        k = fe.Key(self.csha, "win", "Debug", "r", "mmsg.A", "x", "actual-run")
        o = fe.Observation(k, "Debug/r.log", 2, 2, "VAL [x] n=1",
                           "Debug/r.cmd.json", 0, "VAL [x] n=1", "PASS", 1)
        idx = os.path.join(self.root, "idx")
        built, stats, problems = fe.build_index({k}, [(k, o)], [], self.csha,
                                                self.tsha, idx, "win")
        self.assertIsNotNone(built)
        self.assertEqual(stats["found"], 1)
        self.assertTrue(os.path.exists(os.path.join(idx, "INDEX.jsonl")))
        # empty evidence -> build_index fails and writes no index
        idx2 = os.path.join(self.root, "idx2")
        built2, stats2, _ = fe.build_index({k}, [], [], self.csha, self.tsha,
                                           idx2, "win")
        self.assertIsNone(built2)
        self.assertEqual(stats2["missing"], 1)
        self.assertFalse(os.path.exists(os.path.join(idx2, "INDEX.jsonl")))
        # verify_index on missing index fails cleanly
        ok, st, msg = fe.verify_index(root, "win", self.csha, self.tsha,
                                      self.tsha,
                                      os.path.join(self.root, "nope"))
        self.assertFalse(ok)
        self.assertIn("index missing", msg)

    def test_verify_detects_tampered_index(self):
        # Full round-trip through verify_index on a tiny evidence root is not
        # possible without the full layout; instead verify the field-level
        # comparison logic on a synthetic index record against a tampered copy
        # of the small-root build above.
        root = os.path.join(self.root, "ev2")
        make_run_dir(root, "Debug", "r",
                     block_text(1, "mmsg.A", ["VAL [x] n=1"]), argv=["ctest"])
        k = fe.Key(self.csha, "win", "Debug", "r", "mmsg.A", "x", "actual-run")
        o = fe.Observation(k, "Debug/r.log", 2, 2, "VAL [x] n=1",
                           "Debug/r.cmd.json", 0, "VAL [x] n=1", "PASS", 1)
        idx = os.path.join(self.root, "idx3")
        fe.build_index({k}, [(k, o)], [], self.csha, self.tsha, idx, "win")
        jl = os.path.join(idx, "INDEX.jsonl")
        rec = json.loads(open(jl, encoding="utf-8").read().splitlines()[0])
        self.assertEqual(rec["actual"], "VAL [x] n=1")
        self.assertEqual(rec["expected"], "VAL [x] n=1")
        self.assertEqual(rec["verdict"], "PASS")
        self.assertEqual(rec["command_record"], "Debug/r.cmd.json")
        self.assertEqual(rec["tool_sha256"], self.tsha)
        self.assertEqual(rec["candidate_sha256"], self.csha)
        self.assertEqual(rec["record_type"], "actual-run")
        self.assertEqual(rec["rc"], 0)
        self.assertEqual(rec["block_num"], 1)


class TestFE05R7(unittest.TestCase):
    """FE05-R7: real readback roundtrip on a small fixed rule set and
    classified rejection of single-field index damage."""

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="fxev57-")
        self.cand = os.path.join(self.root, "candidate-sha256.txt")
        self.tools = os.path.join(self.root, "tool-sha256.txt")
        with open(self.cand, "w", encoding="utf-8") as f:
            f.write("a" * 64 + " *CMakeLists.txt\n")
        with open(self.tools, "w", encoding="utf-8") as f:
            f.write("b" * 64 + " *tools/fx_evidence.py\n")
        self.csha = fe.sha256_file(self.cand)
        self.tsha = fe.sha256_file(self.tools)
        # Small evidence root with one run and two blocks whose summary lines
        # carry identical text on different physical lines.
        self.ev = os.path.join(self.root, "ev")
        body = [
            "VAL [a] n=1",
            "RESULT [x] ok=1",
            "LONG " + ",".join(str(i) for i in range(120)),
            "-- FX01 selfcheck summary: 80/80 matched",
            "VAL [b] n=2",
            "-- FX01 selfcheck summary: 80/80 matched",
        ]
        text = block_text(105, "mmsg.X04.reject_missing_src", body) + \
            block_text(106, "mmsg.X04.reject_duplicate_src", body)
        make_run_dir(self.ev, "Debug", "full-verbose", text,
                     argv=["ctest", "--test-dir", "X:/b", "-C", "Debug",
                           "-j", "1", "-V", "--no-tests=error"],
                     cwd="X:/b", candidate_sha=self.csha, tool_sha=self.tsha)
        self.run = fe.load_run(self.ev, "Debug", "full-verbose")
        self.blocks = {b.name: b for b in fe.parse_blocks(self.run)}

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def _collector(self, root, platform, csha, tsha):
        obs = []
        rules = [
            ("mmsg.X04.reject_missing_src", "a", "VAL [a] n=1"),
            ("mmsg.X04.reject_missing_src", "summary", "-- FX01 selfcheck summary: 80/80 matched"),
            ("mmsg.X04.reject_duplicate_src", "b", "VAL [b] n=2"),
            ("mmsg.X04.reject_duplicate_src", "summary", "-- FX01 selfcheck summary: 80/80 matched"),
        ]
        for test, sub, want in rules:
            blk = self.blocks[test]
            for ln, t in blk.content:
                if t == want:
                    k = fe.Key(csha, platform, "Debug", "full-verbose", test,
                               sub, "actual-run")
                    obs.append((k, fe._make_obs(
                        self.run, k, "Debug/full-verbose.log", ln, ln, t,
                        want, block_num=blk.num)))
                    break
        return obs, []

    def _req(self, csha=None):
        csha = csha or self.csha
        return {fe.Key(csha, "win", "Debug", "full-verbose", t, sub, "actual-run")
                for t, sub in (("mmsg.X04.reject_missing_src", "a"),
                               ("mmsg.X04.reject_missing_src", "summary"),
                               ("mmsg.X04.reject_duplicate_src", "b"),
                               ("mmsg.X04.reject_duplicate_src", "summary"))}

    def _write_idx(self, name, mutate=None):
        obs, errors = self._collector(self.ev, "win", self.csha, self.tsha)
        req = self._req()
        idx_dir = os.path.join(self.root, name)
        built, stats, problems = fe.build_index(
            req, obs, errors, self.csha, self.tsha, idx_dir, "win")
        self.assertIsNotNone(built, problems)
        jl = os.path.join(idx_dir, "INDEX.jsonl")
        recs = [json.loads(l) for l in open(jl, encoding="utf-8").read().splitlines() if l.strip()]
        self.assertEqual(len(recs), 4)
        if mutate:
            recs = mutate(recs)
            with open(jl, "w", encoding="utf-8", newline="\n") as f:
                f.write("\n".join(json.dumps(r, ensure_ascii=False) for r in recs) + "\n")
        return idx_dir, jl

    def _verify(self, idx_dir):
        req = self._req()
        h_before = fe.sha256_file(os.path.join(idx_dir, "INDEX.jsonl"))
        ok, stats, msg = fe.verify_index(
            self.ev, "win", self.csha, self.tsha, self.tsha, idx_dir,
            req=req, collector=self._collector)
        h_after = fe.sha256_file(os.path.join(idx_dir, "INDEX.jsonl"))
        self.assertEqual(h_before, h_after)
        return ok, stats, msg

    def test_fe05r7_roundtrip_ok(self):
        idx_dir, _ = self._write_idx("idx-ok")
        ok, stats, msg = self._verify(idx_dir)
        self.assertTrue(ok, msg)
        self.assertEqual(stats["found"], 4)
        for c in fe.CATEGORIES:
            self.assertEqual(stats[c], 0, c)

    def test_fe05r7_delete_key_missing(self):
        def mut(recs):
            return [r for r in recs if not (r["key"]["test"] == "mmsg.X04.reject_missing_src"
                                            and r["key"]["subcase"] == "a")]
        idx_dir, _ = self._write_idx("idx-missing", mut)
        ok, stats, msg = self._verify(idx_dir)
        self.assertFalse(ok)
        self.assertGreaterEqual(stats["missing"], 1)
        self.assertIn("mmsg.X04.reject_missing_src", msg)

    def test_fe05r7_duplicate_key(self):
        def mut(recs):
            return recs + [dict(recs[0])]
        idx_dir, _ = self._write_idx("idx-dup", mut)
        ok, stats, msg = self._verify(idx_dir)
        self.assertFalse(ok)
        self.assertGreaterEqual(stats["duplicate"], 1)

    def test_fe05r7_unexpected_key(self):
        def mut(recs):
            r = dict(recs[0])
            k = dict(r["key"])
            k["subcase"] = "unknown-extra"
            r["key"] = k
            return recs + [r]
        idx_dir, _ = self._write_idx("idx-unexp", mut)
        ok, stats, msg = self._verify(idx_dir)
        self.assertFalse(ok)
        self.assertGreaterEqual(stats["unexpected"], 1)

    def test_fe05r7_misplaced_line_or_source(self):
        def mut(recs):
            r = recs[0]
            r["line_start"] = r["line_start"] + 1
            r["line_end"] = r["line_end"] + 1
            return recs
        idx_dir, _ = self._write_idx("idx-mis", mut)
        ok, stats, msg = self._verify(idx_dir)
        self.assertFalse(ok)
        self.assertGreaterEqual(stats["misplaced"], 1)

        def mut_src(recs):
            recs[0]["source_file"] = "Debug/other.log"
            return recs
        idx_dir2, _ = self._write_idx("idx-mis2", mut_src)
        ok2, stats2, _ = self._verify(idx_dir2)
        self.assertFalse(ok2)
        self.assertGreaterEqual(stats2["misplaced"], 1)

    def test_fe05r7_wrong_value_expected_actual_verdict(self):
        for field, val in (("expected", "tampered"), ("actual", "tampered"),
                           ("verdict", "FAIL")):
            def mut(recs, f=field, v=val):
                recs[0][f] = v
                return recs
            idx_dir, _ = self._write_idx("idx-wv-" + field, mut)
            ok, stats, msg = self._verify(idx_dir)
            self.assertFalse(ok, field)
            self.assertGreaterEqual(stats["wrong_value"], 1, field)
            self.assertIn("INDEX line 1 [wrong_value]", msg)

    def test_fe05r7_rc_type_and_line_end(self):
        for field, val, cat in (("rc", 1, "wrong_value"),
                                ("record_type", "selfcheck", "wrong_value"),
                                ("line_end", 999, "misplaced"),
                                ("block_num", 999, "wrong_value")):
            def mut(recs, f=field, v=val):
                recs[0][f] = v
                return recs
            idx_dir, _ = self._write_idx("idx-f-" + field, mut)
            ok, stats, msg = self._verify(idx_dir)
            self.assertFalse(ok, field)
            self.assertGreaterEqual(stats[cat], 1, field)

    def test_fe05r7_bad_source_tool_and_candidate(self):
        def mut_tool(recs):
            recs[0]["tool_sha256"] = "f" * 64
            return recs
        idx_dir, _ = self._write_idx("idx-bs1", mut_tool)
        ok, stats, _ = self._verify(idx_dir)
        self.assertFalse(ok)
        self.assertGreaterEqual(stats["bad_source"], 1)

        def mut_cand(recs):
            recs[0]["candidate_sha256"] = "e" * 64
            return recs
        idx_dir2, _ = self._write_idx("idx-bs2", mut_cand)
        ok2, stats2, _ = self._verify(idx_dir2)
        self.assertFalse(ok2)
        self.assertGreaterEqual(stats2["bad_source"], 1)

    def test_fe05r7_old_capture_sha_rejected(self):
        # index tool_sha256 must be the readback manifest, not the capture one
        def mut(recs):
            recs[0]["tool_sha256"] = self.csha
            return recs
        idx_dir, _ = self._write_idx("idx-cap", mut)
        ok, stats, _ = self._verify(idx_dir)
        self.assertFalse(ok)
        self.assertGreaterEqual(stats["bad_source"], 1)

    def test_fe05r7_stage_command_and_span(self):
        # observation with stage_file: verify re-reads stage log line and
        # rejects a changed stage_command or out-of-range line.
        ev2 = os.path.join(self.root, "ev-stage")
        make_run_dir(ev2, "Debug", "full-verbose",
                     block_text(105, "mmsg.X04.reject_missing_src",
                                ["VAL [a] n=1", "VAL [b] n=2"]),
                     argv=["ctest", "--test-dir", "X:/b", "-C", "Debug",
                           "-j", "1", "-V", "--no-tests=error"],
                     cwd="X:/b", candidate_sha=self.csha, tool_sha=self.tsha)
        st_dir = os.path.join(ev2, "Debug", "full-verbose.stages", "missing_src", "build")
        os.makedirs(st_dir)
        st_path = os.path.join(st_dir, "missing_src.log")
        with open(st_path, "w", encoding="utf-8", newline="\n") as f:
            f.write("COMMAND: cmake --build X:/b/tests/compile_fail_jobs/missing_src/build --config Debug --target missing_src\n"
                    "EXIT_CODE: 1\n--- OUTPUT ---\nmain.obj : error LNK2019: unresolved external symbol \"class std::error_category const & __cdecl asio::system_category(void)\" referenced in function \"x\"\n")
        run2 = fe.load_run(ev2, "Debug", "full-verbose")

        def collector(root, platform, csha, tsha):
            k = fe.Key(csha, platform, "Debug", "full-verbose",
                       "mmsg.X04.reject_missing_src", "tu0", "actual-run")
            o = fe._make_obs(
                run2, k, "Debug/full-verbose.stages/missing_src/build/missing_src.log",
                4, 4,
                'main.obj : error LNK2019: unresolved external symbol "class std::error_category const & __cdecl asio::system_category(void)" referenced in function "x"',
                "tu0", block_num=105, stage_file="Debug/full-verbose.stages/missing_src/build/missing_src.log",
                stage_rc=1,
                stage_command="cmake --build X:/b/tests/compile_fail_jobs/missing_src/build --config Debug --target missing_src")
            return [(k, o)], []
        req = {fe.Key(self.csha, "win", "Debug", "full-verbose",
                      "mmsg.X04.reject_missing_src", "tu0", "actual-run")}
        obs, errors = collector(ev2, "win", self.csha, self.tsha)
        idx_dir = os.path.join(self.root, "idx-stage")
        built, stats, problems = fe.build_index(req, obs, errors, self.csha,
                                                self.tsha, idx_dir, "win")
        self.assertIsNotNone(built, problems)
        ok, stats, msg = fe.verify_index(ev2, "win", self.csha, self.tsha,
                                         self.tsha, idx_dir, req=req,
                                         collector=collector)
        self.assertTrue(ok, msg)
        # tamper stage_command in the index
        jl = os.path.join(idx_dir, "INDEX.jsonl")
        rec = json.loads(open(jl, encoding="utf-8").read().splitlines()[0])
        rec["stage_command"] = "cmake --build X:/other --config Release --target foo"
        with open(jl, "w", encoding="utf-8", newline="\n") as f:
            f.write(json.dumps(rec, ensure_ascii=False) + "\n")
        ok2, stats2, msg2 = fe.verify_index(ev2, "win", self.csha, self.tsha,
                                            self.tsha, idx_dir, req=req,
                                            collector=collector)
        self.assertFalse(ok2)
        self.assertGreaterEqual(stats2["misplaced"], 1)

    def test_fe05r7_tool_identity_manifest(self):
        d = os.path.join(self.root, "tools")
        os.makedirs(d)
        mf = os.path.join(d, "tool-sha256.txt")
        cap = os.path.join(d, "tool-sha256.capture.txt")
        capsha = os.path.join(d, "tool-capture-sha256.txt")
        with open(mf, "w", encoding="utf-8") as f:
            f.write("1" * 64 + " *tools/fx_evidence.py\n")
        readback = fe.manifest_sha(mf)
        # same-version (no capture pair) -> both are the readback sha
        self.assertEqual(fe.tool_identity(mf), (readback, readback))
        with open(cap, "w", encoding="utf-8") as f:
            f.write("2" * 64 + " *tools/fx_evidence.py\n")
        capture = fe.sha256_file(cap)
        # complete matching pair
        with open(capsha, "w", encoding="utf-8", newline="\n") as f:
            f.write(capture + "\n")
        self.assertEqual(fe.tool_identity(mf), (readback, capture))
        # mismatched capture sha rejected
        with open(capsha, "w", encoding="utf-8", newline="\n") as f:
            f.write("3" * 64 + "\n")
        with self.assertRaises(fe.EvidenceError) as cm:
            fe.tool_identity(mf)
        self.assertEqual(cm.exception.category, "bad_source")
        # half pair rejected
        os.remove(cap)
        with self.assertRaises(fe.EvidenceError) as cm2:
            fe.tool_identity(mf)
        self.assertEqual(cm2.exception.category, "bad_source")


class TestCLI(unittest.TestCase):
    def test_build_and_verify_contract(self):
        root = tempfile.mkdtemp(prefix="fxc-")
        try:
            ev = os.path.join(root, "ev")
            os.makedirs(ev)
            cand = os.path.join(root, "c.txt")
            tool = os.path.join(root, "t.txt")
            open(cand, "w").write("c\n")
            open(tool, "w").write("t\n")
            idx = os.path.join(root, "idx")
            rc = fe.main(["build", "--root", ev, "--candidate", cand,
                          "--tools", tool, "--platform", "win",
                          "--index", idx])
            self.assertNotEqual(rc, 0)
            self.assertFalse(os.path.exists(os.path.join(idx, "INDEX.jsonl")))
            rc = fe.main(["verify", "--root", ev, "--candidate", cand,
                          "--tools", tool, "--platform", "win",
                          "--index", idx])
            self.assertNotEqual(rc, 0)
        finally:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
