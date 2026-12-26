# Licensed under the MIT license.
"""Tests for the parts that don't need a display: python3 -m unittest discover -s linux/tests"""

import base64
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

from claudy import config, git, host, processes, sessions  # noqa: E402
from claudy.status import CAPABILITIES, Store, StreamFilter, Status, describe, parse, plain_text  # noqa: E402

GUID = "01234567-89ab-cdef-0123-456789abcdef"


def b64(text):
    return base64.b64encode(text.encode()).decode()


class ParserTests(unittest.TestCase):
    def test_query(self):
        self.assertEqual(parse(b"?")[0], "query")
        self.assertIsNone(parse(b"?:states=idle"))

    def test_report(self):
        body = "app=claude-code:state=blocked:kind=permission:progress=40:id=a/b:msg=" + b64("approve \u2713")
        operation, record = parse(body.encode())
        self.assertEqual(operation, "replace")
        self.assertEqual((record.app, record.state, record.kind, record.progress), ("claude-code", "blocked", "permission", 40))
        self.assertEqual((record.id, record.message), ("a/b", "approve \u2713"))

    def test_clear(self):
        self.assertEqual(parse(b"state=clear:id=x")[0], "clear")

    def test_invalid(self):
        for body in (
            b"", b"state", b"state=unknown", b"app=claude", b"state=done:id=", b"state=done:id=a//b", b"state=done:id=" + b"a" * 33,
            b"state=done:msg=a", b"state=done:msg=_-8=", b"state=done:msg=QQ=", b"state=done:msg=QR==",
            b"state=done:msg=" + b64("a\x1b]0;x").encode(), b"state=done:msg=" + base64.b64encode(b"\xff"),
            b"state=done:title=" + b64("x" * 193).encode(), b"state=done:abcdefghijklmnopq=1", b"\xff\xfe", b"state=done:app=" + b"a" * 33,
            b"state=done:x=" + b"a" * 5000,
        ):  # fmt: skip
            with self.subTest(body=body[:40]):
                self.assertIsNone(parse(body))

    def test_lenient(self):
        self.assertIsNone(parse(b"state=working:progress=101")[1].progress)
        self.assertIsNone(parse(b"state=done:progress=10")[1].progress)
        self.assertIsNone(parse(b"state=working:kind=permission")[1].kind)
        self.assertEqual(parse(b" state = done :future=1:junk")[1].state, "done")
        self.assertEqual(parse(b"state=done:msg=")[1].message, "")
        self.assertEqual(parse(b"state=done:msg=QQ")[1].message, "A")


class StoreTests(unittest.TestCase):
    def report(self, store, body):
        store.apply(*parse(body.encode()))

    def test_priority(self):
        store = Store()
        for body, expected in (
            ("state=idle:app=claude-code", "idle"), ("state=done:id=a", "done"), ("state=error:id=b", "error"),
            ("state=working:id=c", "working"), ("state=blocked:id=d", "blocked"), ("state=clear:id=d", "working"),
        ):  # fmt: skip
            self.report(store, body)
            self.assertEqual(store.summarize().state, expected)
        self.assertEqual(store.summarize().app, "claude-code")

    def test_progress_needs_a_single_task(self):
        store = Store()
        self.report(store, "state=working:progress=30")
        self.assertEqual(store.summarize().progress, 30)
        self.report(store, "state=working:id=a")
        self.assertIsNone(store.summarize().progress)

    def test_exit_keeps_results(self):
        store = Store()
        self.report(store, "state=working")
        self.report(store, "state=done:id=a")
        self.assertTrue(store.program_exited())
        self.assertFalse(store.program_exited())
        self.assertEqual(store.summarize().state, "done")
        self.report(store, "state=clear")
        self.assertEqual(store.summarize(), Status())

    def test_clear_includes_children_only(self):
        store = Store()
        for name in ("a", "a/b", "ab"):
            self.report(store, "state=done:id=" + name)
        self.report(store, "state=clear:id=a")
        self.assertEqual(list(store.records), ["ab"])
        self.assertTrue(store.active)

    def test_limit(self):
        store = Store()
        for i in range(300):
            self.report(store, "state=done:id=%d" % i)
        self.assertEqual(len(store.records), 256)
        self.assertNotIn("0", store.records)


class FilterTests(unittest.TestCase):
    STREAM = (
        b"one\x1b[31m\x1b]7501;?\x1b\\two\x1b]7501;state=working\x07\x1b]0;title\x07"
        b"\x1b]133;A\x07$ \x1b]7501;state=done\x1b\\end\x1b]8;;http://x\x1b\\"
    )

    def events(self, chunks):
        stream = StreamFilter()
        output, events = b"", []
        for chunk in chunks:
            for item in stream.feed(chunk):
                if isinstance(item, bytes):
                    output += item
                else:
                    events.append((len(output), item[0], item[1] if len(item) > 1 else None, getattr(item[-1], "state", None)))
        return output + stream.flush(), events

    def test_any_split(self):
        """The result must not depend on how the output is cut into pieces."""
        expected = self.events([self.STREAM])
        self.assertNotIn(b"7501", expected[0])
        self.assertEqual([e[1:] for e in expected[1]], [
            ("status", "query", None), ("status", "replace", "working"), ("prompt", None, None), ("status", "replace", "done"),
        ])  # fmt: skip
        for i in range(len(self.STREAM)):
            for j in range(i, min(len(self.STREAM), i + 12)):
                output, events = self.events([self.STREAM[:i], self.STREAM[i:j], self.STREAM[j:]])
                self.assertEqual(output, expected[0])
                self.assertEqual([e[1:] for e in events], [e[1:] for e in expected[1]])
        self.assertEqual(self.events(bytes([b]) for b in self.STREAM)[0], expected[0])

    def test_interrupted(self):
        self.assertEqual(self.events([b"\x1b]7501;state=done\x18after"]), (b"after", []))
        self.assertEqual(self.events([b"\x1b]7501;state=done\x1b[0mafter"]), (b"\x1b[0mafter", []))
        self.assertEqual(self.events([b"\x1b]7501;state=done\x1b", b"[0mafter"]), (b"\x1b[0mafter", []))

    def test_too_long(self):
        output, events = self.events([b"a\x1b]7501;state=done:x=" + b"y" * 100000, b"y" * 100000 + b"\x07b"])
        self.assertEqual((output, events), (b"ab", []))

    def test_others_pass(self):
        data = b"\x1b]7502;x\x07\x1b]133;D\x07\x1bM\x1b(B"
        self.assertEqual(self.events([data]), (data, []))
        self.assertTrue(CAPABILITIES.startswith(b"\x1b]7501;?:states="))


class TextTests(unittest.TestCase):
    def test_plain_text(self):
        self.assertEqual(plain_text("a\u202eb\x07c"), "abc")
        self.assertEqual(plain_text("abcdef", 3), "abc\u2026")

    def test_describe(self):
        self.assertEqual(describe(Status("working", 5, "", "Fixing")), "Working (5%): Fixing")
        self.assertEqual(describe(Status("blocked")), "Waiting for you")
        self.assertEqual(describe(Status()), "")

    def test_label(self):
        self.assertEqual(sessions.to_label("  a\n\tb  \u202e c "), "a b c")
        self.assertEqual(sessions.to_label(None), "")


class FolderTests(unittest.TestCase):
    def setUp(self):
        self.folder = os.path.realpath(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.folder)
        patch = mock.patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": os.path.join(self.folder, "config")})
        patch.start()
        self.addCleanup(patch.stop)

    def write(self, *path, text=""):
        path = os.path.join(self.folder, *path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as file:
            file.write(text)
        return path

    def session(self, directory, lines, name=GUID):
        text = "\n".join(line if isinstance(line, str) else json.dumps(line) for line in lines)
        return self.write("config", "projects", directory, name + ".jsonl", text=text)

    USER = {"type": "user", "message": {"content": "First prompt"}}

    def title(self, lines):
        self.session("-home-me-my-app", lines)
        return sessions.load_title("/home/me/my.app/", GUID)

    def test_titles(self):
        meta = {"type": "user", "isMeta": True, "message": {"content": "no"}}
        command = {"type": "user", "message": {"content": "<command-name>/x</command-name>"}}
        blocks = {"type": "user", "message": {"content": [{"type": "image"}, {"type": "text", "text": "In a block"}]}}
        generated = {"type": "ai-title", "aiTitle": "Generated"}
        self.assertEqual(self.title([meta, command, self.USER]), "First prompt")
        self.assertEqual(self.title([blocks]), "In a block")
        self.assertEqual(self.title([self.USER, generated]), "Generated")
        self.assertEqual(self.title([generated, {"type": "custom-title", "customTitle": "Mine"}]), "Mine")
        self.assertEqual(self.title(["{broken \"user\"", '["user"]', '{"type":"user","message":5}', "[" * 100000 + '"user"']), "")

    def test_long_file(self):
        filler = [{"type": "assistant", "x": "y" * 1000}] * 200
        self.assertEqual(self.title([self.USER] + filler), "First prompt")
        self.assertEqual(self.title([self.USER] + filler + [{"type": "ai-title", "aiTitle": "Late"}]), "Late")

    def test_list(self):
        for i in range(20):
            path = self.session("-p", [self.USER], "%08d-0000-0000-0000-000000000000" % i)
            os.utime(path, (1000 + i, 1000 + i))
        self.session("-p", [self.USER], "not-a-guid")
        found = sessions.load("/p")
        self.assertEqual(len(found), sessions.MAX_SESSIONS)
        self.assertEqual(found[0], ("00000019-0000-0000-0000-000000000000", "First prompt", 1019))
        self.assertEqual(sessions.load("/nothing"), [])
        self.assertEqual(sessions.load(""), [])

    def test_long_folder_name(self):
        directory = "/" + "a" * 250
        self.session("-" + "a" * 199 + "-hash", [self.USER])
        self.assertEqual(sessions.load_title(directory, GUID), "First prompt")
        self.session("-" + "a" * 199 + "-other", [self.USER])
        self.assertEqual(sessions.load_title(directory, GUID), "")

    def test_bad_ids(self):
        for text in ("../x", GUID + "\n", GUID.replace("-", "_"), "", None):
            self.assertFalse(sessions.is_guid(text))
        self.assertEqual(sessions.load_title("/p", "../../secret"), "")

    def test_git(self):
        def branch(head, directory="repo/sub/deep"):
            os.makedirs(os.path.join(self.folder, "repo/sub/deep"), exist_ok=True)
            self.write("repo", ".git", "HEAD", text=head)
            return git.read_branch(os.path.join(self.folder, directory))

        self.assertEqual(branch("ref: refs/heads/feature/x\n"), "feature/x")
        self.assertEqual(branch("0123456789abcdef0123456789abcdef01234567\n"), "0123456")
        self.assertEqual(branch("ref: refs/heads/.invalid"), "")
        self.assertEqual(branch("nonsense"), "")
        self.write("repo", ".git", "worktrees", "w", "HEAD", text="ref: refs/heads/tree")
        self.write("tree", ".git", text="gitdir: ../repo/.git/worktrees/w\n")
        self.assertEqual(git.read_branch(os.path.join(self.folder, "tree")), "tree")
        self.assertEqual(git.read_branch("relative"), "")

    def test_settings(self):
        path = self.write("settings.json", text='{"theme": "light", "fontSize": 500, "mine": 1, "shortcuts": {"find": "F3", "copy": 5}}')
        settings = config.Config(path)
        self.assertEqual((settings["theme"], settings["fontSize"], settings["showBuddy"]), ("light", 12, True))
        self.assertIn("fontSize", settings.error)
        self.assertIn("shortcuts.copy", settings.error)
        self.assertEqual(settings.shortcuts, {"find": ["F3"]})
        settings.set("showBuddy", False)
        again = config.Config(path)
        self.assertFalse(again["showBuddy"])
        with open(path, encoding="utf-8") as file:
            self.assertEqual(json.load(file)["mine"], 1)
        self.write("settings.json", text="{oops")
        again.load()
        self.assertIn("Couldn't read", again.error)
        self.assertEqual(again["theme"], "light")

    @unittest.skipUnless(os.path.isdir("/proc/self"), "needs /proc")
    def test_processes(self):
        program = shutil.copy(shutil.which("sleep"), os.path.join(self.folder, "claude"))
        if os.path.realpath(shutil.which("sleep")).endswith("busybox") or os.path.getsize(program) > 1 << 20:
            self.skipTest("sleep is part of a larger program")
        shell = subprocess.Popen(["sh", "-c", '"$0" 30 & wait', program])
        try:
            deadline = time.monotonic() + 5
            info = processes.NOTHING
            while not info.running and time.monotonic() < deadline:
                info = processes.find([shell.pid])[0]
            self.assertTrue(info.running)
            self.assertEqual(info.session_id, "")
            pid = next(p for p, (_, parent, _) in processes.snapshot().items() if parent == shell.pid)
            item = {"sessionId": GUID, "cwd": "/x", "bridgeSessionId": "y"}
            path = self.write("config", "sessions", "%d.json" % pid, text=json.dumps(item))
            self.assertEqual(processes.find([shell.pid, 0, 1 << 30]), [(True, True, GUID, "/x"), processes.NOTHING, processes.NOTHING])
            os.utime(path, (1, 1))  # from an earlier process
            self.assertEqual(processes.find([shell.pid])[0].session_id, "")
        finally:
            subprocess.run(["pkill", "-P", str(shell.pid)])
            shell.wait()

    def test_remote_control(self):
        self.assertTrue(processes.is_remote_control(["claude", "rc"]))
        self.assertTrue(processes.is_remote_control(["claude", "remote-control", "--x"]))
        self.assertFalse(processes.is_remote_control(["claude", "fix", "rc"]))


class HostTests(unittest.TestCase):
    def test_environment(self):
        with mock.patch.dict(os.environ, {"TMUX": "x", "KEEP": "1", "PATH": "/usr/bin"}):
            result = host.environment({"TERM": "t"})
        self.assertNotIn("TMUX", result)
        self.assertEqual((result["KEEP"], result["TERM"]), ("1", "t"))

    def test_bundle(self):
        values = {"CLAUDY_BUNDLE": "1", "LD_LIBRARY_PATH": "/app", "CLAUDY_ORIG_LD_LIBRARY_PATH": "", "PYTHONHOME": "/app",
                  "CLAUDY_ORIG_PYTHONHOME": "/mine", "APPDIR": "/app"}  # fmt: skip
        with mock.patch.dict(os.environ, values):
            result = host.environment({})
        self.assertNotIn("LD_LIBRARY_PATH", result)
        self.assertNotIn("APPDIR", result)
        self.assertEqual(result["PYTHONHOME"], "/mine")
        self.assertFalse([name for name in result if name.startswith("CLAUDY")])

    def test_claude_command(self):
        settings = {"claudeCommand": "'/my tools/claude' --verbose"}
        self.assertEqual(host.claude_command(settings, ["--resume"]), ["/my tools/claude", "--verbose", "--resume"])


if __name__ == "__main__":
    unittest.main()
