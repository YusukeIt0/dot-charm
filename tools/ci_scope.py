"""Use the smaller check only for a verified review-only pull request merge."""
import json
import os
from pathlib import Path
import re
import subprocess

REVIEW_FILES = frozenset({
    b".github/workflows/review-request.yml", b".github/workflows/review.yml",
    b"tools/review.py", b"tests/test_review.py",
})


def git(*args):
    return subprocess.check_output(["git", *args], stderr=subprocess.DEVNULL, timeout=15)


def review_docs(before, after):
    """Only the body of the existing Independent review section may differ."""
    title = b"### Independent review\n"
    def outside(data):
        if data.count(title) != 1:
            return None
        prefix, body = data.split(title)
        end = re.search(rb"(?m)^#{1,6}[ \t]", body)
        if not prefix.endswith(b"\n") or not end or not body[end.start():].startswith(b"## Build for a watch\n"):
            return None
        return prefix, body[end.start():]
    old = outside(before)
    return old is not None and old == outside(after)


def review_only(event, sha):
    pr = event["pull_request"]
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    count = pr["changed_files"]
    if type(count) is not int or not 1 <= count <= len(REVIEW_FILES) + 1:
        return False
    if not all(isinstance(s, str) and re.fullmatch("[0-9a-f]{40}", s) for s in (sha, base, head)):
        return False
    # Checkout fetches the synthetic merge plus both parents. Compare its
    # actual tree to its first parent, without querying a mutable PR file list.
    if git("rev-list", "--parents", "-1", "HEAD").split() != [s.encode() for s in (sha, base, head)]:
        return False
    raw = git("diff", "--no-ext-diff", "--no-renames", "--ignore-submodules=none", "--raw", "-z", base, sha, "--")
    records = raw.split(b"\0")
    if len(records) != 2 * count + 1 or records[-1]:
        return False
    names = set()
    for meta, name in zip(records[::2], records[1::2]):
        # Added, removed, renamed and mode-changing files run full checks.
        if not re.fullmatch(rb":100644 100644 [0-9a-f]+ [0-9a-f]+ M", meta) or name in names:
            return False
        names.add(name)
        if name == b"README.md":
            if not review_docs(git("show", base + ":README.md"), git("show", sha + ":README.md")):
                return False
        elif name not in REVIEW_FILES:
            return False
    return True


def select(env):
    if env.get("GITHUB_EVENT_NAME") == "pull_request":
        try:
            event = json.loads(Path(env["GITHUB_EVENT_PATH"]).read_bytes())
            if review_only(event, env["GITHUB_SHA"]):
                return "review"
        except (KeyError, OSError, ValueError, TypeError, RecursionError, subprocess.SubprocessError):
            pass
    return "full"


if __name__ == "__main__":
    scope = select(os.environ)
    print("StopWatch checks selected", scope)
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as out:
        print("scope=" + scope, file=out)
