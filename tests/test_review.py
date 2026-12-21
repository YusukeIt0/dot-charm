"""Review the workflow decisions with no credentials, network or model calls."""
import json
import os
import unittest
from unittest.mock import patch

from tools import review as r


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
                                     "MODEL_RESULT": '{"complete":true,"summary":"Checked.","findings":[]}'})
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
        self.render()
        r.publish(7)
        with self.assertRaises(r.Blocked):
            r.check(7)

    def test_equivalent_verified_review_is_reused_before_budget(self):
        os.environ["MODEL_RESULT"] = json.dumps(dict(complete=True, summary="Read", findings=["A defect"]))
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
        for outcome, payload in [("failure", os.environ["MODEL_RESULT"]), ("success", "invalid"),
                                 ("success", '{"complete":false,"summary":"Partial","findings":[]}')]:
            os.environ.update(MODEL_RESULT=payload, MODEL_OUTCOME=outcome)
            self.render()
            with self.assertRaises(r.Blocked):
                r.publish(7)
            with self.assertRaises(r.Blocked):
                r.check(7)

    def test_long_summary_and_untrusted_output(self):
        value = dict(complete=True, summary="x" * 1125, findings=["@me ![image](https://example.org)"])
        state, message = r.format_result("success", json.dumps(value))
        self.assertEqual(state, "findings")
        self.assertNotIn("https://", message)
        self.assertNotIn("![", message)
        self.assertNotIn("@me", message)
        value["summary"] = "x" * 2501
        self.assertEqual(r.format_result("success", json.dumps(value))[0], "failed")

    def test_findings_block_and_content_is_inert(self):
        os.environ["MODEL_RESULT"] = json.dumps(dict(complete=True, summary="Check", findings=[
            "a.cpp:2 loses data\n@owner\n<!-- invalid -->"]))
        self.render()
        r.publish(7)
        self.assertNotIn("@owner", self.comments[-1]["body"])
        with self.assertRaises(r.Blocked):
            r.check(7)

    def test_wrong_run_attempt_or_failed_checks(self):
        self.render()
        r.publish(7)
        for obj, attr, value in [(self.run, "run_attempt", 2), (self.run, "path", "other.yml"),
                                 (self.run, "head_sha", "old"), (self.ci, "conclusion", "failure"),
                                 (self.ci, "head_sha", "old"), (self.pr, "mergeable", False)]:
            with patch.dict(obj, {attr: value}), self.assertRaises(r.Blocked):
                r.check(7)
