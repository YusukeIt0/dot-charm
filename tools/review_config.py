"""Validate the request handoff and the structured review contract offline."""
import json
from pathlib import Path
import shlex

from jsonschema import Draft202012Validator
from referencing import Registry
from ruamel.yaml import YAML

from tools import review


def check():
    yaml = YAML(typ="safe", pure=True)
    request = yaml.load(Path(review.REQUEST))
    workflow = yaml.load(Path(review.WORKFLOW))
    if workflow["on"]["workflow_run"]["workflows"] != [request["name"]]:
        raise ValueError("Review workflow does not listen for the request workflow")
    steps = workflow["jobs"]["review"]["steps"]
    model, = [step["with"] for step in steps if step.get("id") == "model"]
    args = shlex.split(model["claude_args"])
    if args.count("--json-schema") != 1:
        raise ValueError("Expected one structured review schema")
    schema = json.loads(args[args.index("--json-schema") + 1], object_pairs_hook=review.unique_fields)
    Draft202012Validator.check_schema(schema)
    validator = Draft202012Validator(schema, registry=Registry())
    example = dict(complete=True, summary="Checked.", findings=[], next_steps="", limitations="")
    validator.validate(example)
    for severity in review.SEVERITIES:
        item = dict(severity=severity, title="Missing feedback", file="src/main.cpp", line=1,
                    trigger="Tap.", impact="No feedback.", fix="Show status.", verification="Repeat.")
        example["findings"] = [item]
        validator.validate(example)
        if review.format_result("success", json.dumps(example), "pull request")[0] != "findings":
            raise ValueError("Renderer did not accept a valid finding")
    if validator.is_valid({}) or validator.is_valid(dict(example, findings=[dict(item, severity="other")])):
        raise ValueError("The schema must reject missing results and unknown severity")
    print("Validated review handoff, JSON schema and severity examples")


if __name__ == "__main__":
    check()
