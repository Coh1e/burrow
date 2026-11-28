"""Exercise the shared literal text plan through both CLI surfaces."""

import json
from pathlib import Path
import sys
import tempfile

sys.dont_write_bytecode = True
from archive_fixture import blueprint_args, invoke, sha, snapshot


def exercise(brw, root, cli_only):
    work = root / "workspace"
    kit = root / "kit"
    for directory in (work, kit, root / "temp"):
        directory.mkdir()
    target = work / "input.txt"
    initial = "éxxéxx".encode()
    target.write_bytes(initial)
    steps = [{"op": "search", "path": "input.txt", "text": "xx"},
             {"op": "replace", "path": "input.txt", "from": "xx", "to": "y", "count": 2},
             {"op": "search", "path": "input.txt", "text": "y"}]
    module = ("export default () => " + json.dumps(steps)).encode()
    (kit / "main.mjs").write_bytes(module)
    manifest = ("brw-blueprint-v1\nentry\tmain.mjs\nplatform\tany\narch\tany\n"
                f"requires\tsearch\nrequires\treplace\nmodule\tmain.mjs\t{sha(module)}\n").encode()
    (kit / "blueprint.manifest").write_bytes(manifest)
    options = ["--workspace", work, "--json"]
    search = [brw, "text", "search", "input.txt", "xx", *options]
    replace = [brw, "text", "replace", "input.txt", "xx", "y", *options, "--count"]
    before = snapshot(root, True)
    assert invoke(search, root, 0)["steps"][0]["offsets"] == [2, 6]
    assert invoke([*replace, "1"], root, 1)["error"] == "text-match-count"
    assert invoke([*replace, "2", "--dry-run"], root, 0)["completed"] == 0
    for mode in (() if cli_only else ("preview", "dry-run")):
        result = invoke(blueprint_args(brw, kit, sha(manifest), work, mode), root, 0)
        assert result["steps"][0]["offsets"] == [2, 6], result
        assert result["steps"][2]["status"] == "check-at-execution", result
    assert snapshot(root, True) == before
    assert invoke([*replace, "2"], root, 0)["completed"] == 1
    assert target.read_bytes() == "éyéy".encode()
    if not cli_only:
        target.write_bytes(initial)
        result = invoke(blueprint_args(brw, kit, sha(manifest), work, "apply"), root, 0)
        assert result["completed"] == 3 and result["steps"][2]["offsets"] == [2, 5], result
        assert target.read_bytes() == "éyéy".encode()
    assert invoke(search, root, 0)["steps"][0]["offsets"] == []
    for content, error in ((b"xx\x00xx", "binary-text"), (b"xx\xffxx", "invalid-utf8")):
        target.write_bytes(content)
        before = snapshot(root, True)
        assert invoke(search, root, 1)["error"] == error
        assert invoke([*replace, "2"], root, 1)["error"] == error
        assert snapshot(root, True) == before

    if not cli_only:
        target.write_bytes(b"a" * (8 * 1024 * 1024 + 1))
        module = ("export default () => " + json.dumps([steps[0], steps[0]])).encode()
        (kit / "main.mjs").write_bytes(module)
        manifest = ("brw-blueprint-v1\nentry\tmain.mjs\nplatform\tany\narch\tany\n"
                    f"requires\tsearch\nmodule\tmain.mjs\t{sha(module)}\n").encode()
        (kit / "blueprint.manifest").write_bytes(manifest)
        before = snapshot(root, True)
        result = invoke(blueprint_args(brw, kit, sha(manifest), work, "preview"), root, 1)
        assert (result["error"], result["detail"], result["completed"]) == (
            "text-result-limit", "main.mjs[2]", 0), result
        assert snapshot(root, True) == before


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="brw-blueprint-text-") as directory:
        exercise(Path(sys.argv[1]).resolve(), Path(directory), "--cli-only" in sys.argv[2:])
