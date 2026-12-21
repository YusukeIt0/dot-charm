"""Review the workflow decisions with no credentials, network or model calls."""
import json
import os
import unittest
from unittest.mock import patch

from tools import review as r


def finding(**changes):
    item = dict(severity="medium", title="Retry loses the draft", file="mac/Client/Setup.swift",
                line=42, trigger="Retry offline.", impact="The owner must start over.",
                fix="Keep the draft.", verification="Retry and check the form.")
    return {**item, **changes}


def result(*items, **changes):
    value = dict(complete=True, summary="Checked.", findings=list(items), next_steps="", limitations="")
    return json.dumps({**value, **changes})


class PublishingTests(unittest.TestCase):
    def test_error_reports_only_phase_and_http_status(self):
        with patch.dict(os.environ, {"PUBLISHER": r.APP, "PUBLISH_TOKEN": "publisher"}), \
                patch.object(r.subprocess, "run") as request:
            request.return_value.returncode = 1
            request.return_value.stderr = b"gh: private server text (HTTP 403)"
            with self.assertRaises(r.Blocked) as caught:
                r.api("issues/7/comments", method="POST", body={"body": "private input"})
            self.assertEqual(str(caught.exception),
                             "GitHub comment publication failed (HTTP 403). Check access and input limits.")
            request.return_value.stderr = b"gh: private details"
            with self.assertRaises(r.Blocked) as caught:
                r.api("issues/7")
            self.assertEqual(str(caught.exception), "GitHub read failed. Check access and input limits.")

    def test_only_app_token_can_write_only_comments(self):
        with patch.dict(os.environ, {"PUBLISHER": "charmsweeper", "PUBLISH_TOKEN": "publisher",
                                    "GH_TOKEN": "reader"}), patch.object(r.subprocess, "run") as request:
            request.return_value.returncode = 0
            request.return_value.stdout = b"{}"
            r.api("issues/7")
            env = request.call_args.kwargs["env"]
            self.assertEqual(env["GH_TOKEN"], "reader")
            self.assertNotIn("PUBLISH_TOKEN", env)
            r.api("issues/7/comments", method="POST", body={"body": "Report"})
            self.assertEqual(request.call_args.kwargs["env"]["GH_TOKEN"], "publisher")
            r.api("issues/comments/44", method="PATCH", body={"body": "Updated report"})
            with self.assertRaises(r.Blocked):
                r.api("issues/7", method="PATCH", body={"state": "closed"})
            os.environ["PUBLISHER"] = "unrelated"
            with self.assertRaises(r.Blocked):
                r.api("issues/7/comments", method="POST", body={"body": "Report"})
            self.assertEqual(request.call_count, 3)


class ReviewTests(unittest.TestCase):
    def setUp(self):
        env = patch.dict(os.environ, {"GITHUB_RUN_ID": "17", "GITHUB_RUN_ATTEMPT": "1",
                                     "GITHUB_SHA": "main1", "MODEL_OUTCOME": "success",
                                     "KIND": "pull request", "MODEL_RESULT": result()})
        env.start()
        self.addCleanup(env.stop)
        self.values = {}
        for name, handler in [("output", self.values.__setitem__), ("api", self.api)]:
            mocked = patch.object(r, name, handler)
            mocked.start()
            self.addCleanup(mocked.stop)
        self.actor = {"type": "User", "login": "contributor", "id": 1}
        self.pr = dict(number=7, state="open", draft=False, mergeable=True, changed_files=1,
                       base=dict(ref="main", sha="main1", repo=dict(full_name=r.REPO)),
                       head=dict(sha="new", ref="fix", repo=dict(full_name="contributor/dot-charm")))
        self.item = dict(state="open", title="Title", body="Description", pull_request={})
        self.patch = "diff --git a/a b/a\n@@ -1 +1 @@\n-old\n+new\n"
        self.signal = dict(event="pull_request", conclusion="success", path=r.REQUEST,
                           head_repository=self.pr["head"]["repo"], head_branch="fix",
                           actor=self.actor, head_sha="new")
        self.run = dict(id=17, run_attempt=1, path=r.WORKFLOW, event="workflow_run",
                        head_sha="main1", conclusion="success", created_at="2026-01-01T00:00:00Z")
        self.ci = dict(id=20, run_attempt=1, conclusion="success", head_sha="new")
        self.comments = []
        self.permission, self.activity = "read", {}
        self.job = ""

    def api(self, path, *, method="GET", body=None, diff=False):
        if method == "POST":
            self.assertEqual(path, "issues/7/comments")
            self.comments.append(dict(id=55, body=body["body"], user=dict(type="Bot", login=r.BOT)))
            return {}
        if method == "PATCH":
            self.assertEqual(path, "issues/comments/55")
            self.comments[-1].update(body)
            return {}
        if path.startswith("pulls?"):
            return [self.pr]
        if path.startswith("actions/workflows/review.yml/runs?"):
            self.assertNotIn("event=issue_comment", path)
            runs = [dict(id=i, actor=self.actor, conclusion=info[0]) for i, info in self.activity.items()
                    if "event=issues" in path]
            return dict(total_count=len(runs), workflow_runs=runs)
        if path.endswith("/jobs?per_page=10"):
            _, name, outcome = self.activity[int(path.split("/")[2])]
            return {"jobs": [{"name": name, "steps": [
                dict(name="Generate review", status="completed", conclusion=outcome)]}]}
        if path.startswith("actions/workflows/checks.yml/runs?"):
            return dict(workflow_runs=[self.ci])
        return {
            "issues/7": dict(self.item, comments=len(self.comments)),
            "issues/7/comments?per_page=100": self.comments,
            "commits/main": dict(sha="main1"),
            "pulls/7": self.patch if diff else self.pr,
            "collaborators/contributor/permission": dict(permission=self.permission),
            "actions/runs/17": self.run,
            "actions/runs/17/attempts/1/jobs?per_page=100": dict(jobs=[dict(name=self.job, conclusion="success")]),
            "actions/runs/20/attempts/1/jobs?per_page=100": dict(jobs=[dict(name="StopWatch checks", conclusion="success")])
        }[path]

    def render(self):
        current, _ = r.snapshot(7, "main1")
        os.environ["FINGERPRINT"] = r.digest(r.encode(current))
        r.render(7)
        self.job = "Report " + self.values["digest"]
        os.environ.update(REPORT=self.values["report"], DIGEST=self.values["digest"])

    def test_fork_identity_and_drafts(self):
        self.assertEqual(r.match_request(self.signal), 7)
        for changed in [dict(head_sha="old"), dict(head_branch="other"), dict(event="push"),
                        dict(path="other.yml"), dict(head_repository=None), dict(conclusion="skipped")]:
            self.assertIsNone(r.match_request(dict(self.signal, **changed)))
        self.pr["draft"] = True
        self.assertIsNone(r.match_request(self.signal))

    def test_publisher_scope_uses_the_fetched_item(self):
        self.permission = "write"
        event = dict(issue=dict(number=7), sender=self.actor, action="created",
                     comment=dict(body=r.COMMAND, user=self.actor))
        r.select("workflow_run", dict(sender=self.actor, workflow_run=self.signal))
        self.assertEqual(self.values.pop("kind"), "pull request")
        r.select("issue_comment", event)
        self.assertEqual(self.values.pop("kind"), "pull request")
        del self.item["pull_request"]
        r.select("issue_comment", event)
        self.assertEqual(self.values.pop("kind"), "issue")

    def test_public_limit_and_command_authority(self):
        event = dict(issue=dict(number=7), sender=self.actor, action="opened")
        r.select("issues", event)
        self.assertEqual(self.values.pop("number"), "7")
        self.activity = {i: ("success", "Public review", "success") for i in range(3)}
        with self.assertRaises(r.Blocked):
            r.select("workflow_run", dict(sender=self.actor, workflow_run=self.signal))
        event.update(action="created", comment=dict(body=r.COMMAND, user=self.actor))
        r.select("issue_comment", event)
        self.assertNotIn("number", self.values)
        self.permission = "write"
        r.select("issue_comment", event)
        self.assertEqual(self.values["number"], "7")

    def test_only_started_public_reviews_count(self):
        self.activity = {i: ("success", "Public review", "success") for i in range(2)}
        self.activity.update({5: ("skipped", "", ""), 6: ("success", "Maintainer review", "success"),
                              7: ("failure", "Public review", "skipped")})
        r.public_budget(1)
        self.activity[8] = ("failure", "Public review", "failure")
        with self.assertRaisesRegex(r.Blocked, "limit"):
            r.public_budget(1)

    def test_issue_is_not_a_merge_pass(self):
        del self.item["pull_request"]
        os.environ["KIND"] = "issue"
        self.render()
        r.publish(7)
        with self.assertRaises(r.Blocked):
            r.check(7)

    def test_equivalent_verified_review_is_reused_before_budget(self):
        os.environ["MODEL_RESULT"] = result(finding())
        self.render()
        r.publish(7)
        self.activity = {i: ("success", "Public review", "success") for i in range(3)}
        event = dict(sender=self.actor, workflow_run=self.signal)
        r.select("workflow_run", event)
        self.assertNotIn("number", self.values)
        self.permission = "admin"
        r.select("issue_comment", dict(issue=dict(number=7), sender=self.actor, action="created",
                                       comment=dict(body=r.COMMAND, user=self.actor)))
        self.assertEqual(self.values.pop("number"), "7")
        self.item["body"] = "Changed context"
        r.select("workflow_run", event)
        self.assertEqual(self.values["number"], "7")

    def test_changed_inputs_stop_before_inference(self):
        os.environ["EXPECTED_INPUT"] = "stale"
        with self.assertRaisesRegex(r.Blocked, "Inputs changed"):
            r.prepare(7)

    def test_stale_before_publication(self):
        self.render()
        self.pr["head"]["sha"] = "other"
        with self.assertRaises(r.Blocked):
            r.publish(7)
        self.assertFalse(self.comments)

    def test_maintain_one_comment_and_check_bot_identity(self):
        self.comments.append(dict(id=2, user=self.actor, body=r.MARKER + "fake -->"))
        self.comments.append(dict(id=3, user=dict(type="Bot", login="github-actions[bot]"),
                                  body=r.MARKER + "fake -->"))
        self.render()
        r.publish(7)
        self.render()
        r.publish(7)
        self.assertEqual(len(self.comments), 3)
        r.check(7)
        self.comments[-1]["body"] += "edited"
        with self.assertRaisesRegex(r.Blocked, "not verified"):
            r.check(7)

    def test_main_patch_and_discussion_must_still_match(self):
        self.render()
        r.publish(7)
        self.comments.insert(0, dict(id=3, user=self.actor, body=r.COMMAND))
        r.check(7)
        self.comments[0]["body"] = "New evidence"
        with self.assertRaises(r.Blocked):
            r.check(7)
        self.comments.pop(0)
        with self.assertRaises(r.Blocked):
            r.snapshot(7, "main2")
        with self.assertRaises(r.Blocked):
            r.snapshot(7, "main1", "old")
        self.patch += "+one more change\n"
        with self.assertRaises(r.Blocked):
            r.check(7)

    def test_invalid_or_partial_diff(self):
        self.patch += '+if "GIT binary patch" in text:\n'
        self.assertEqual(r.snapshot(7, "main1")[0]["diff"], self.patch)
        for content in ["", "diff --git a/a b/a\nBinary files a/a and b/a differ",
                        "diff --git a/a b/a\nGIT binary patch\nliteral 30\n", self.patch * 8000]:
            self.patch = content
            with self.assertRaises(r.Blocked):
                r.snapshot(7, "main1")

    def test_no_pass_on_incomplete_or_failed_review(self):
        duplicate = result(finding())[:-1] + ', "findings": []}'
        for outcome, payload in [("failure", os.environ["MODEL_RESULT"]), ("success", "invalid"),
                                 ("success", duplicate),
                                 ("success", result(complete=False, limitations="Partial."))]:
            os.environ.update(MODEL_RESULT=payload, MODEL_OUTCOME=outcome)
            self.render()
            with self.assertRaises(r.Blocked):
                r.publish(7)
            with self.assertRaises(r.Blocked):
                r.check(7)

    def test_conflicting_fields_inside_one_finding_block_the_review(self):
        # Both values are valid individually. A permissive parser could
        # silently display a lower severity or attribute the wrong line.
        for key, replacement in [("severity", "low"), ("line", 1)]:
            with self.subTest(field=key):
                item = json.dumps(finding(severity="high"))
                duplicate = item[:-1] + ", " + json.dumps(key) + ": " + json.dumps(replacement) + "}"
                payload = result(finding(severity="high")).replace(item, duplicate)
                self.assertEqual(json.loads(payload)["findings"][0][key], replacement)
                self.assertEqual(r.format_result("success", payload, "pull request")[0], "failed")

    def test_all_six_findings_survive_at_the_schema_limit(self):
        levels = ["low", "high", "medium"] * 2
        items = [finding(title=f"Problem {i}", severity=level) for i, level in enumerate(levels)]
        state, body = r.format_result("success", result(*items), "pull request")
        self.assertEqual(state, "findings")
        for level in set(levels):
            self.assertIn(f"**{level.title()} 2**", body)
        for item in items:
            self.assertEqual(body.count("**" + item["title"] + "**"), 1)

    def test_severity_counts_order_and_details(self):
        items = [finding(severity=level, title=title) for level, title in
                 [("low", "First"), ("medium", "Second"), ("high", "Third"), ("low", "Fourth")]]
        state, text = r.format_result("success", result(*items, next_steps="Repeat.",
                                                         limitations="Static only."), "pull request")
        self.assertEqual(state, "findings")
        self.assertTrue(text.startswith("**High 1** · **Medium 1** · **Low 2**"))
        parts = ["#### High", "Third", "#### Medium", "Second", "#### Low", "First", "Fourth",
                 "#### Next steps", "Repeat.", "#### Scope and limitations", "Static only."]
        self.assertEqual([text.index(p) for p in parts], sorted(text.index(p) for p in parts))
        self.assertIn("mac/Client/Setup.swift:42", text)
        for field in ("trigger", "impact", "fix", "verification"):
            self.assertEqual(text.count(items[0][field]), 4)
        self.assertEqual(r.format_result("success", result(), "pull request"), ("clear", "Checked."))

    def test_issue_location_and_partial_review(self):
        issue = result(finding(file="", line=0), next_steps="Check recovery.")
        state, text = r.format_result("success", issue, "issue")
        self.assertEqual(state, "findings")
        self.assertIn("Check recovery.", text)
        self.assertNotIn(":0", text)
        self.assertNotIn("#### Low", text)
        self.assertEqual(r.format_result("success", issue, "pull request")[0], "failed")
        partial = result(finding(), complete=False, limitations="Missing context.")
        state, text = r.format_result("success", partial, "pull request")
        self.assertEqual(state, "incomplete")
        self.assertIn("Missing context.", text)
        self.assertIn("#### Medium", text)

    def test_malformed_findings_cannot_pass(self):
        for bad in ["text", None, {}, finding(line=True), finding(line=-1), finding(file=""),
                    finding(line=0), finding(severity="critical"), finding(impact="   "),
                    finding(trigger=None), finding(verification=[]), finding(extra="unexpected")]:
            with self.subTest(item=bad):
                state, message = r.format_result("success", result(finding(), bad), "pull request")
                self.assertEqual(state, "failed")
                self.assertNotIn("Retry", message)
        for bad in [result(*[finding()] * 7), result(complete=1), result(limitations=None),
                    result(next_steps=[]), result(findings={}), result(findings=[], finding="lost"),
                    result(*[finding(impact="語" * 2300, trigger="字" * 1800)] * 6)]:
            self.assertEqual(r.format_result("success", bad, "pull request")[0], "failed")

    def test_long_summary_and_untrusted_output(self):
        untrusted = "@me ![image](https://example.org)\n#### Low <!-- comment --> www.example.org"
        item = finding(**{k: untrusted for k in ("title", "file", "trigger", "impact", "fix", "verification")})
        data = result(item, summary="x" * 1125, next_steps=untrusted, limitations=untrusted)
        state, message = r.format_result("success", data, "pull request")
        self.assertEqual(state, "findings")
        self.assertNotIn("https://", message)
        self.assertNotIn("![", message)
        self.assertNotIn("@me", message)
        self.assertNotIn("www.", message)
        self.assertNotIn("#### Low", message)
        self.assertNotIn("<!--", message)
        self.assertEqual(r.format_result("success", result(summary="x" * 2501), "issue")[0], "failed")

    def test_each_severity_blocks_until_a_complete_clean_rereview(self):
        for level in ("high", "medium", "low"):
            os.environ["MODEL_RESULT"] = result(finding(severity=level))
            self.render()
            r.publish(7)
            self.assertEqual(len(self.comments), 1)
            self.assertIn("#### " + level.title(), self.comments[0]["body"])
            with self.assertRaisesRegex(r.Blocked, "Resolve review findings"):
                r.check(7)
        os.environ["MODEL_RESULT"] = result()
        self.render()
        r.publish(7)
        r.check(7)
        self.assertEqual(len(self.comments), 1)
        self.assertNotIn("#### Low", self.comments[0]["body"])

    def test_wrong_run_attempt_or_failed_checks(self):
        self.render()
        r.publish(7)
        for obj, attr, value in [(self.run, "run_attempt", 2), (self.run, "path", "other.yml"),
                                 (self.run, "head_sha", "old"), (self.ci, "conclusion", "failure"),
                                 (self.ci, "head_sha", "old"), (self.pr, "mergeable", False)]:
            with patch.dict(obj, {attr: value}), self.assertRaises(r.Blocked):
                r.check(7)
