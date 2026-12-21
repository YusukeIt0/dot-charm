"""Static review for public Dot charm items. Only publish can write to GitHub."""
import argparse
from datetime import datetime, timedelta, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from urllib.parse import quote, urlencode

REPO = os.getenv("GITHUB_REPOSITORY", "YusukeIt0/dot-charm")
WORKFLOW = ".github/workflows/review.yml"
REQUEST = ".github/workflows/review-request.yml"
COMMAND = "/charm review"
MARKER = "<!-- charm-review:v1 "
APP = "charmsweeper"
BOT = APP + "[bot]"
SEVERITIES = ("high", "medium", "low")
DETAILS = {"trigger": "Trigger", "impact": "Impact", "fix": "Fix", "verification": "How to verify"}


class Blocked(Exception):
    """Only fixed, public diagnostics may reach the runner log."""


def require(condition, message):
    if not condition:
        raise Blocked(message)


def api(path, *, diff=False, method="GET", body=None):
    command = ["gh", "api", "--method", method, f"repos/{REPO}/{path}"]
    if diff:
        command += ["-H", "Accept: application/vnd.github.diff"]
    if body is not None:
        command += ["--input", "-"]
    env = os.environ.copy()
    token = env.pop("PUBLISH_TOKEN", "")
    if method != "GET":
        require(token and env.get("PUBLISHER") == APP and
                ((method == "POST" and re.fullmatch(r"issues/\d+/comments", path)) or
                 (method == "PATCH" and re.fullmatch(r"issues/comments/\d+", path))),
                "Only charmsweeper may publish review comments.")
        env["GH_TOKEN"] = token
    response = subprocess.run(command, input=json.dumps(body).encode() if body is not None else None,
                              capture_output=True, timeout=45, env=env)
    if response.returncode:
        # Never echo gh output or a server error body. Report only the phase
        # and status code so a publication error is distinct from a read error.
        status = re.search(rb"\(HTTP ([45][0-9]{2})\)", response.stderr or b"")
        reason = " (HTTP " + status[1].decode("ascii") + ")" if status else ""
        action = "read" if method == "GET" else "comment publication"
        raise Blocked(f"GitHub {action} failed{reason}. Check access and input limits.")
    return response.stdout.decode() if diff else json.loads(response.stdout)


def encode(value):
    return json.dumps(value, sort_keys=True, ensure_ascii=False, separators=(",", ":"))


def digest(text):
    return hashlib.sha256(text.encode()).hexdigest()


def output(name, value):
    require("\n" not in value and "\r" not in value, "Invalid workflow output.")
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf8") as out:
        print(name + "=" + value, file=out)


def match_request(run):
    # A fork can supply its own workflow and arbitrary artifacts. Only use
    # GitHub's run identity to resolve an independently fetched open PR.
    source = run.get("head_repository") or {}
    if (run["path"] != REQUEST or run["event"] != "pull_request" or
            run["conclusion"] != "success" or not source.get("full_name")):
        return None
    owner = source["full_name"].split("/")[0]
    query = urlencode(dict(state="open", base="main", head=owner + ":" + run["head_branch"]))
    pulls = api("pulls?" + query)
    matches = [p for p in pulls if not p["draft"] and p["base"]["ref"] == "main"
               and p["base"]["repo"]["full_name"] == REPO
               and (p["head"]["repo"] or {}).get("full_name") == source["full_name"]
               and p["head"]["ref"] == run["head_branch"] and p["head"]["sha"] == run["head_sha"]]
    return matches[0]["number"] if len(matches) == 1 else None


def public_budget(actor_id):
    # Ordinary comments, maintainers, and skipped or rejected requests do
    # not spend a contributor's allowance. Count actual inference starts.
    current = int(os.environ["GITHUB_RUN_ID"])
    start = datetime.now(timezone.utc) - timedelta(days=1)
    since = quote(start.strftime(">=%Y-%m-%dT%H:%M:%SZ"))
    total = personal = 0
    for event in ("issues", "workflow_run"):
        path = f"actions/workflows/review.yml/runs?created={since}&event={event}&per_page=100"
        page = api(path)
        require(page["total_count"] <= 100, "High activity. A maintainer can request review.")
        for run in page["workflow_runs"]:
            if run["id"] == current or run["conclusion"] == "skipped":
                continue
            jobs = api(f"actions/runs/{run['id']}/jobs?per_page=10")["jobs"]
            if any(job["name"] == "Public review" and
                   any(step["name"] == "Generate review" and step["status"] != "queued" and
                       step["conclusion"] != "skipped" for step in job["steps"]) for job in jobs):
                total += 1
                personal += run["actor"]["id"] == actor_id
                require(personal < 3 and total < 10,
                        "Public review limit reached for 24 hours. A maintainer can request review.")


def select(event, data):
    actor = data["sender"]
    head = ""
    if event == "workflow_run":
        run = data["workflow_run"]
        actor = run["actor"]
        head = run["head_sha"]
        number = match_request(run)
    elif event == "issues" and data["action"] == "opened":
        number = data["issue"]["number"]
    elif event == "issue_comment" and data["action"] == "created":
        if data["comment"]["body"] != COMMAND or data["comment"]["user"]["id"] != actor["id"]:
            return
        number = data["issue"]["number"]
    else:
        return
    if not number or actor["type"] != "User":
        return
    login = quote(actor["login"], safe="")
    permission = api(f"collaborators/{login}/permission")["permission"]
    public = permission not in {"admin", "write", "maintain"}
    if public and event == "issue_comment":
        return
    context, prior = snapshot(number, os.environ["GITHUB_SHA"], head)
    signature = digest(encode(context))
    if event != "issue_comment" and prior:
        previous = metadata(prior["body"])
        if (previous["number"] == number and previous["fingerprint"] == signature and
                previous["state"] in {"clear", "findings"} and
                verified_run(previous, prior["body"], context["main"])):
            print("Identical input already reviewed. Keeping the existing result.")
            return
    if public:
        public_budget(actor["id"])
    output("source", "Public" if public else "Maintainer")
    output("kind", context["kind"])
    output("number", str(int(number)))
    output("signature", signature)


def snapshot(number, main, expected=""):
    item = api(f"issues/{number}")
    require(item["state"] == "open", "Item closed.")
    require(api("commits/main")["sha"] == main, "Main changed. Request a new review.")
    context = dict(number=number, main=main, title=item["title"], body=item["body"] or "",
                   kind="issue", comments=[])
    require(item["comments"] < 100, "Discussion too large for automatic review.")
    comments = api(f"issues/{number}/comments?per_page=100")
    require(len(comments) == item["comments"], "Discussion changed or was incomplete.")
    reports = []
    for comment in comments:
        user, text = comment["user"], comment["body"] or ""
        if user["login"] == BOT and user["type"] == "Bot" and text.startswith(MARKER):
            reports.append(comment)
        elif user["type"] == "User" and text.strip() != COMMAND:
            context["comments"].append(text)
    require(len(reports) <= 1, "Resolve duplicate review comments first.")
    require(len(encode(context).encode()) <= 60000, "Item too large for automatic review.")
    if "pull_request" in item:
        pr = api(f"pulls/{number}")
        require(pr["state"] == "open" and not pr["draft"] and pr["base"]["ref"] == "main"
                and pr["base"]["sha"] == main, "Only ready PRs against current main can be reviewed.")
        head = pr["head"]["sha"]
        require(not expected or expected == head, "Superseded PR revision.")
        require(0 < pr["changed_files"] <= 50, "Review requires 1 to 50 files.")
        patch = api(f"pulls/{number}", diff=True)
        require(len(patch.encode()) <= 240000
                and not re.search(r"^(?:GIT binary patch$|Binary files )", patch, re.M)
                and len(re.findall("^diff --git ", patch, re.M)) == pr["changed_files"],
                "The patch is incomplete, binary or too large to review.")
        require(api(f"pulls/{number}")["head"]["sha"] == head, "Head changed while reading.")
        context.update(kind="pull request", head=head, diff=patch)
    else:
        require(not expected, "Expected a pull request.")
    return context, reports[0] if reports else None


def prepare(number):
    context, _ = snapshot(number, os.environ["GITHUB_SHA"])
    text = encode(context)
    require(digest(text) == os.environ["EXPECTED_INPUT"], "Inputs changed before review.")
    # Pretty print by line for ranged reads. Diff is data, never a checkout.
    if "diff" in context:
        context["diff"] = context["diff"].splitlines(keepends=True)
    Path("review-input.json").write_text(json.dumps(context, ensure_ascii=False, indent=2),
                                         encoding="utf8")
    output("fingerprint", digest(text))


def plain(text):
    # Only the renderer supplies Markdown. Neutralize mentions, links and HTML.
    if not isinstance(text, str) or not 0 < len(text.strip()) <= 2500:
        raise ValueError
    line = " ".join(text.split()).replace("@", "＠").replace("://", "∶//")
    line = re.sub(r"\bwww\.", "www．", line, flags=re.I)
    return re.sub(r"([\\\x60*_~#<>|&\[\]!])", r"\\\1", line)


def finding_text(item, kind):
    if not isinstance(item, dict) or set(item) != {"severity", "title", "file", "line", *DETAILS}:
        raise ValueError
    path, line = item["file"], item["line"]
    if type(line) is not int or line < 0 or (line and not path):
        raise ValueError
    if kind == "pull request" and not line:
        raise ValueError
    title = "**" + plain(item["title"]) + "**"
    if path != "":
        title += " · " + plain(path) + (f":{line}" if line else "")
    details = [f"- **{label}** · {plain(item[key])}" for key, label in DETAILS.items()]
    return title + "\n\n" + "\n".join(details)


def unique_fields(pairs):
    # A second findings field must never hide an earlier list of defects.
    fields = dict(pairs)
    if len(fields) != len(pairs):
        raise ValueError
    return fields


def format_result(outcome, result, kind):
    failure = "failed", "Review unavailable. Check the workflow run and request a fresh review."
    if outcome != "success" or kind not in ("issue", "pull request"):
        return failure

    try:
        value = json.loads(result, object_pairs_hook=unique_fields)
        if not isinstance(value, dict) or set(value) != {
                "complete", "summary", "findings", "next_steps", "limitations"}:
            return failure
        findings = value["findings"]
        if not isinstance(findings, list) or len(findings) > 6 or type(value["complete"]) is not bool:
            return failure
        groups = {level: [] for level in SEVERITIES}
        for item in findings:
            groups[item["severity"]].append(finding_text(item, kind))

        sections = []
        if findings:
            sections.append(" · ".join(f"**{level.title()} {len(items)}**"
                                       for level, items in groups.items()))
        sections.append(plain(value["summary"]))
        for level, items in groups.items():
            if items:
                sections.extend([f"#### {level.title()}", *items])
        for key, heading in (("next_steps", "Next steps"), ("limitations", "Scope and limitations")):
            if value[key] != "":
                sections.append(f"#### {heading}\n\n" + plain(value[key]))
        state = "clear" if not findings else "findings"
        content = "\n\n".join(sections)
        if len(content.encode()) > 53000:
            return failure
        return (state if value["complete"] else "incomplete"), content
    except (ValueError, TypeError, KeyError, RecursionError):
        return failure


def render(number):
    state, content = format_result(os.getenv("MODEL_OUTCOME"), os.getenv("MODEL_RESULT"),
                                   os.getenv("KIND"))
    run, attempt = int(os.environ["GITHUB_RUN_ID"]), int(os.environ["GITHUB_RUN_ATTEMPT"])
    meta = dict(number=number, run=run, attempt=attempt, state=state,
                fingerprint=os.environ["FINGERPRINT"])
    label = {"clear": "No findings", "findings": "Findings", "failed": "Failed",
             "incomplete": "Incomplete"}[state]
    link = f"https://github.com/{REPO}/actions/runs/{run}/attempts/{attempt}"
    body = (f"{MARKER}{encode(meta)} -->\n### Dot charm review · {label}\n\n{content}\n\n"
            f"[Review run]({link}) · Maintainers can request another review with `{COMMAND}`.")
    require(len(body.encode()) <= 55000, "Review is too large to publish.")
    output("report", encode(body))
    output("digest", digest(body))


def metadata(body):
    line = body.splitlines()[0]
    require(line.startswith(MARKER) and line.endswith(" -->"), "Malformed review comment.")
    return json.loads(line[len(MARKER):-4])


def publish(number):
    body = json.loads(os.environ["REPORT"])
    meta = metadata(body)
    require(digest(body) == os.environ["DIGEST"] and meta["number"] == number and
            meta["run"] == int(os.environ["GITHUB_RUN_ID"]) and
            meta["attempt"] == int(os.environ["GITHUB_RUN_ATTEMPT"]), "Report mismatch.")
    current, old = snapshot(number, os.environ["GITHUB_SHA"])
    require(digest(encode(current)) == meta["fingerprint"], "Inputs changed. Request a fresh review.")
    if old:
        previous = metadata(old["body"])
        require((previous["run"], previous["attempt"]) <= (meta["run"], meta["attempt"]),
                "A newer result is already published.")
        api(f"issues/comments/{old['id']}", method="PATCH", body={"body": body})
    else:
        api(f"issues/{number}/comments", method="POST", body={"body": body})
    require(meta["state"] in {"clear", "findings"}, "Review failed or incomplete.")


def successful_job(run, name):
    path = f"actions/runs/{run['id']}/attempts/{run['run_attempt']}/jobs?per_page=100"
    return any(job["name"] == name and job["conclusion"] == "success" for job in api(path)["jobs"])


def verified_run(meta, body, main):
    # Check the trusted workflow and the exact comment, even for our bot.
    run = api(f"actions/runs/{int(meta['run'])}")
    return (run["path"] == WORKFLOW and run["head_sha"] == main and
            run["event"] in {"issues", "issue_comment", "workflow_run"} and
            run["run_attempt"] == meta["attempt"] and run["conclusion"] == "success" and
            successful_job(run, "Report " + digest(body)))


def check(number):
    main = api("commits/main")["sha"]
    current, comment = snapshot(number, main)
    require(current["kind"] == "pull request" and comment, "Missing PR review.")
    body = comment["body"]
    meta = metadata(body)
    require(meta["number"] == number and meta["fingerprint"] == digest(encode(current)),
            "Review is out of date. Comment /charm review.")
    require(meta["state"] == "clear", "Resolve review findings or incomplete review first.")
    require(verified_run(meta, body, main), "Review run is not verified.")
    head = current["head"]
    runs = api(f"actions/workflows/checks.yml/runs?event=pull_request&head_sha={head}&per_page=1")
    require(runs["workflow_runs"], "Missing StopWatch checks.")
    ci = runs["workflow_runs"][0]
    require(ci["head_sha"] == head and ci["conclusion"] == "success" and
            successful_job(ci, "StopWatch checks"), "StopWatch checks are pending or failed.")
    pr = api(f"pulls/{number}")
    require(pr["state"] == "open" and not pr["draft"] and pr["mergeable"] is True and
            pr["head"]["sha"] == head and pr["base"]["sha"] == main and pr["base"]["ref"] == "main",
            "PR changed or cannot be merged.")
    print(f"Review and StopWatch checks passed for {head}. Confirm device evidence and approval.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["select", "prepare", "render", "publish", "check"])
    parser.add_argument("number", type=int, nargs="?")
    args = parser.parse_args()
    try:
        if args.action == "check":
            require(args.number and args.number > 0, "Provide the PR number.")
            check(args.number)
        elif args.action == "select":
            select(os.environ["GITHUB_EVENT_NAME"], json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text()))
        else:
            {"prepare": prepare, "render": render, "publish": publish}[args.action](int(os.environ["NUMBER"]))
    except Blocked as error:
        sys.exit(str(error))
    except (OSError, KeyError, TypeError, ValueError, subprocess.TimeoutExpired):
        sys.exit("Review unavailable. Check the request, configuration and GitHub access.")


if __name__ == "__main__":
    main()
